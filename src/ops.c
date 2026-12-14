#define _GNU_SOURCE
#include "ops.h"
#include "trash.h"
#include "xfer.h"
#include "slow.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <SDL2/SDL.h>

static Tree *T;
static Scanner *S;
static SayFn say;

/* ---- undo -------------------------------------------------------------------- */

enum { U_MOVE, U_TRASH, U_RENAME, U_NEWDIR, U_XFER, U_RESTORE, U_NEWFILE, U_NEWLINK, U_RENAMES };

typedef struct {
    int kind, n;
    uint32_t *id, *from;      /* the nodes, and where they were (moves, Trash) */
    char **name;              /* Trash: name inside the Trash; rename: old name; restore: where it went */
    XferDone *x;              /* a background copy or move: what it made (NULL until it's done) */
    unsigned job;             /* that copy or move: its place is kept from when it started */
    char *tmpl;               /* a new file: the template it was made from (NULL: empty) */
} Op;

#define UNDO_MAX 64
static Op undo[UNDO_MAX];
static int nundo;

/* redo: what each undo took back, to do again. Anything new done empties it. */
typedef struct {
    int kind, n;
    uint32_t *id, to;         /* the nodes; where they go */
    char **a, **b, **c;       /* by kind: names, paths, Trash names, link targets */
} Redo;
static Redo redo[UNDO_MAX];
static int nredo, redoing;    /* redoing: what it does is not "something new" */

static void drop_redo(Redo *r)
{
    for (int k = 0; k < r->n; k++) { free(r->a[k]); free(r->b[k]); free(r->c[k]); }
    free(r->id); free(r->a); free(r->b); free(r->c);
    memset(r, 0, sizeof *r);
}

static Redo *push_redo(int kind, int n)
{
    if (nredo == UNDO_MAX) {
        drop_redo(&redo[0]);
        memmove(redo, redo + 1, (UNDO_MAX - 1) * sizeof *redo);
        nredo--;
    }
    Redo *r = &redo[nredo++];
    r->kind = kind; r->n = n; r->to = NONE;
    r->id = calloc((size_t)n + 1, sizeof *r->id);
    r->a = calloc((size_t)n + 1, sizeof *r->a);
    r->b = calloc((size_t)n + 1, sizeof *r->b);
    r->c = calloc((size_t)n + 1, sizeof *r->c);
    return r;
}

static void something_new(void)            /* the redo list no longer follows on */
{
    if (redoing) return;
    while (nredo) drop_redo(&redo[--nredo]);
}

static void drop_op(Op *o)
{
    for (int k = 0; k < o->n; k++) if (o->name) free(o->name[k]);
    free(o->id); free(o->from); free(o->name); free(o->tmpl);
    xfer_free(o->x);
    o->x = NULL; o->tmpl = NULL;
}

static Op *push_op(int kind, int n)
{
    something_new();
    if (nundo == UNDO_MAX) {                  /* forget the oldest */
        drop_op(&undo[0]);
        memmove(undo, undo + 1, (UNDO_MAX - 1) * sizeof *undo);
        nundo--;
    }
    Op *o = &undo[nundo++];
    o->kind = kind; o->n = n; o->x = NULL; o->tmpl = NULL; o->job = 0;
    o->id = calloc((size_t)n + 1, sizeof *o->id);
    o->from = calloc((size_t)n + 1, sizeof *o->from);
    o->name = calloc((size_t)n + 1, sizeof *o->name);
    return o;
}

static void xfer_record(unsigned job)   /* a copy or move just started: its undo's place is here, in order */
{
    if (!job) return;
    Op *o = push_op(U_XFER, 0);
    o->job = job;
}

/* ---- small helpers ----------------------------------------------------------- */

static const char *nm(uint32_t i)
{
    const char *n = tree_name(T, i);
    const char *sl = T->n[i].parent == NONE ? strrchr(n, '/') : NULL;
    return sl && sl[1] ? sl + 1 : n;
}

static void sayf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void sayf(const char *fmt, ...)
{
    char buf[PATH_MAX * 2];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    say(buf);
}

static int join(char *out, size_t len, const char *dir, const char *name)
{
    return snprintf(out, len, "%s/%s", dir, name) >= (int)len;
}

static int exists(const char *path) { struct stat st; return safe_lstat(path, &st) == 0; }

/* a node's full path; -1 if it's no longer on the map (a folder above it left), when
 * its path would only be its name, read from wherever Atlas was started */
static int path_of(uint32_t i, char *buf, size_t len)
{
    if (!tree_alive(T, i) || tree_path(T, i, buf, len)) return -1;
    return buf[0] == '/' ? 0 : -1;
}

/* is something other than src already at dst? (on a drive that ignores case,
 * "A.txt" for "a.txt" is the same file: renaming it only changes the case) */
static int taken(const char *src, const char *dst)
{
    struct stat a, b;
    if (safe_lstat(dst, &b) != 0) return 0;
    return safe_lstat(src, &a) != 0 || a.st_dev != b.st_dev || a.st_ino != b.st_ino;
}

/* the drive this is on answers (a network one that doesn't: a second at most, then
 * nothing is done and Atlas says so, instead of the window hanging on it) */
static int answering(const char *path)
{
    if (slow_ok(path)) return 1;
    say("Nothing done: that network drive isn't answering");
    return 0;
}

/* why something failed, in words: a network drive that gave up is said so */
static const char *why(int e)
{
    return e == ETIMEDOUT ? "that network drive isn't answering (it may still happen once it's back)" : strerror(e);
}

/* the Trash, with the time limit on network drives */
typedef struct { char path[PATH_MAX], out[PATH_MAX], name[PATH_MAX]; } TBlob;
static int put_fn(void *b) { TBlob *t = b; char *r = trash_put(t->path); if (!r) return -1; snprintf(t->out, sizeof t->out, "%s", r); free(r); return 0; }
static int back_fn(void *b) { TBlob *t = b; return trash_take_back(t->name, t->path); }
static int restore_fn(void *b) { TBlob *t = b; return trash_restore(t->path, t->out, sizeof t->out); }
static char *trash_put_t(const char *path)
{
    TBlob *t = calloc(1, sizeof *t);
    snprintf(t->path, sizeof t->path, "%s", path);
    char *r = slow_call(path, put_fn, t, sizeof *t) ? NULL : strdup(t->out);
    int e = errno;
    free(t);
    errno = e;
    return r;
}
static int trash_take_back_t(const char *name, const char *path)
{
    TBlob *t = calloc(1, sizeof *t);
    snprintf(t->name, sizeof t->name, "%s", name); snprintf(t->path, sizeof t->path, "%s", path);
    int r = slow_call(path, back_fn, t, sizeof *t), e = errno;
    free(t);
    errno = e;
    return r;
}
static int trash_restore_t(const char *path, char *out, size_t len)
{
    TBlob *t = calloc(1, sizeof *t);
    snprintf(t->path, sizeof t->path, "%s", path);
    int r = slow_call(path, restore_fn, t, sizeof *t), e = errno;
    if (!r) snprintf(out, len, "%s", t->out);
    free(t);
    errno = e;
    return r;
}

static const char *base_of(const char *p) { const char *s = strrchr(p, '/'); return s && s[1] ? s + 1 : p; }

static void parent_of(const char *p, char *out, size_t len)
{
    snprintf(out, len, "%s", p);
    char *s = strrchr(out, '/');
    if (s && s != out) *s = 0;
}

static void plural(char *out, size_t len, int n, uint32_t one)
{
    if (n == 1) snprintf(out, len, "%s", tree_name(T, one));
    else snprintf(out, len, "%d items", n);
}

/* a folder changed by path: read it again if it's in the picture */
static int resync_path(const char *dir)
{
    uint32_t f = tree_find(T, dir);
    return f != NONE ? ops_resync(f) : 0;
}

/* a folder and everything in it, read again: what a copy made may have been
 * glimpsed half-made while it was being filled (the folder watcher reads a new
 * folder the moment it appears) */
static int resync_deep(uint32_t dir, int depth)
{
    if (dir == NONE || !tree_alive(T, dir) || T->n[dir].kind != K_DIR || depth > 64) return 0;
    int changed = ops_resync(dir);
    for (uint32_t c = T->n[dir].first; c != NONE; c = T->n[c].next)
        if (T->n[c].kind == K_DIR && T->n[c].scanned) changed |= resync_deep(c, depth + 1);
    return changed;
}

static int resync_trash(void)
{
    char td[PATH_MAX], f[PATH_MAX];
    trash_home(td, sizeof td);
    snprintf(f, sizeof f, "%s/files", td);
    return resync_path(f);
}

static unsigned ops_wake;
void ops_init(Tree *t, Scanner *s, SayFn fn, unsigned wake) { T = t; S = s; say = fn; ops_wake = wake; xfer_init(wake); }

/* ---- move -------------------------------------------------------------------- */

/* 1 moved; 2 needs the background mover (another drive, or the name's taken); 0 not */
static int move_one(uint32_t i, uint32_t to, int quiet)
{
    char src[PATH_MAX], dst[PATH_MAX];
    const char *n = tree_name(T, i);
    if (i == 0 || T->n[i].parent == NONE || to == T->n[i].parent) return 0;
    if (tree_within(T, to, i)) { if (!quiet) say("Can't move a folder into itself"); return 0; }
    if (T->n[to].other_fs) return 2;
    if (path_of(i, src, sizeof src) || path_of(to, dst, sizeof dst)) return 0;
    if (!answering(src) || !answering(dst)) return 0;
    size_t l = strlen(dst);
    if (l + strlen(n) + 2 > sizeof dst) return 0;
    snprintf(dst + l, sizeof dst - l, "/%s", n);
    if (exists(dst)) return 2;
    if (slow_rename(src, dst) != 0) {
        if (errno == EXDEV) return 2;
        sayf("Couldn't move %s: %s", n, why(errno));
        return 0;
    }
    trash_forget(src);                        /* out of the Trash this way: its record goes */
    tree_move(T, i, to);
    return 1;
}

int ops_move(const uint32_t *ids, int n, uint32_t to)
{
    if (to == NONE || n <= 0) return 0;
    if (scan_busy(S)) { say("Still scanning: wait a moment before moving things"); return 0; }
    Op *o = push_op(U_MOVE, n);
    int done = 0, nbg = 0;
    char **bg = calloc((size_t)n, sizeof *bg), path[PATH_MAX];
    for (int k = 0; k < n; k++) {
        uint32_t from = T->n[ids[k]].parent;
        int r = move_one(ids[k], to, n > 1);
        if (r == 1) { o->id[done] = ids[k]; o->from[done] = from; done++; }
        else if (r == 2 && !path_of(ids[k], path, sizeof path)) bg[nbg++] = strdup(path);
    }
    o->n = done;
    if (!done) { drop_op(o); nundo--; }
    if (nbg && !path_of(to, path, sizeof path)) {
        char *dst[1] = {path};
        xfer_record(xfer_start(X_MOVE, bg, nbg, dst, 1, NULL, 0, NULL, NULL, 0));
    }
    for (int k = 0; k < nbg; k++) free(bg[k]);
    free(bg);
    if (done) {
        char what[PATH_MAX];
        plural(what, sizeof what, done, o->id[0]);
        sayf("Moved %s into %s   Ctrl+Z: undo", what, nm(to));
    }
    resync_trash();
    return done > 0;
}

/* ---- copy, and things from other programs (in the background) ------------------- */

void ops_copy(const uint32_t *ids, int n, uint32_t to)
{
    char dst[PATH_MAX];
    if (to == NONE || n <= 0 || path_of(to, dst, sizeof dst)) return;
    something_new();
    char **src = calloc((size_t)n, sizeof *src), path[PATH_MAX];
    int m = 0;
    for (int k = 0; k < n; k++)
        if (ids[k] != 0 && !path_of(ids[k], path, sizeof path)) src[m++] = strdup(path);
    char *d[1] = {dst};
    xfer_record(xfer_start(X_COPY, src, m, d, 1, NULL, 0, NULL, NULL, 0));
    for (int k = 0; k < m; k++) free(src[k]);
    free(src);
}

void ops_paths(char *const *src, int n, uint32_t to, int move)
{
    char dst[PATH_MAX];
    if (to == NONE || n <= 0 || path_of(to, dst, sizeof dst)) return;
    something_new();
    char *d[1] = {dst};
    xfer_record(xfer_start(move ? X_MOVE : X_COPY, src, n, d, 1, NULL, 0, NULL, NULL, 0));
}

void ops_to_path(char *const *src, int n, const char *dst, int move)   /* into a folder that isn't on the map */
{
    if (n <= 0 || !dst) return;
    something_new();
    char *d[1] = {(char *)dst};
    xfer_record(xfer_start(move ? X_MOVE : X_COPY, src, n, d, 1, NULL, 0, NULL, NULL, 0));
}

int ops_copying(void) { return xfer_busy(); }

/* ---- Trash ------------------------------------------------------------------- */

int ops_trash(const uint32_t *ids, int n)
{
    if (n <= 0) return 0;
    Op *o = push_op(U_TRASH, n);
    int done = 0, undoable = 1;
    char path[PATH_MAX];
    for (int k = 0; k < n; k++) {
        uint32_t i = ids[k];
        if (i == 0 || T->n[i].parent == NONE || path_of(i, path, sizeof path) || !answering(path)) continue;
        char *tn = trash_put_t(path);
        if (!tn) { sayf("Couldn't put %s in the Trash: %s", tree_name(T, i), why(errno)); continue; }
        if (!*tn) undoable = 0;
        o->id[done] = i; o->from[done] = T->n[i].parent; o->name[done] = tn;
        tree_remove(T, i);
        done++;
    }
    o->n = done;
    if (!done) { drop_op(o); nundo--; return 0; }
    char what[PATH_MAX];
    plural(what, sizeof what, done, o->id[0]);
    sayf("Put %s in the Trash%s", what, undoable ? "   Ctrl+Z: undo" : "");
    resync_trash();
    return 1;
}

int ops_restore(const uint32_t *ids, int n)
{
    if (n <= 0) return 0;
    Op *o = push_op(U_RESTORE, n);
    int done = 0;
    char path[PATH_MAX], out[PATH_MAX], dir[PATH_MAX], last[PATH_MAX] = "";
    for (int k = 0; k < n; k++) {
        uint32_t i = ids[k];
        if (i >= T->count || T->n[i].parent == NONE || path_of(i, path, sizeof path)) continue;
        if (trash_restore_t(path, out, sizeof out)) { sayf("Couldn't put %s back: %s", tree_name(T, i), why(errno)); continue; }
        uint32_t p = T->n[i].parent;
        tree_remove(T, i);
        o->name[done++] = strdup(out);
        ops_resync(p);
        parent_of(out, dir, sizeof dir);
        resync_path(dir);
        snprintf(last, sizeof last, "%s", dir);
    }
    o->n = done;
    if (!done) { drop_op(o); nundo--; return 0; }
    if (done == 1) sayf("Put %s back in %s   Ctrl+Z: undo", base_of(o->name[0]), base_of(last));
    else sayf("Put %d items back where they were   Ctrl+Z: undo", done);
    return 1;
}

void ops_purge(const uint32_t *ids, int n)
{
    char **src = calloc((size_t)n + 1, sizeof *src), path[PATH_MAX];
    int m = 0;
    for (int k = 0; k < n; k++)
        if (ids[k] < T->count && T->n[ids[k]].parent != NONE && !path_of(ids[k], path, sizeof path)) src[m++] = strdup(path);
    ops_purge_paths(src, m);
    for (int k = 0; k < m; k++) free(src[k]);
    free(src);
}

void ops_purge_paths(char *const *src, int n)
{
    if (n > 0) xfer_start(X_PURGE, src, n, NULL, 0, NULL, 0, NULL, NULL, 0);
}

/* ---- rename and new folder --------------------------------------------------- */

int ops_rename(uint32_t i, const char *name)
{
    char src[PATH_MAX], dst[PATH_MAX], dir[PATH_MAX];
    if (i == 0 || i == NONE || T->n[i].parent == NONE) return 0;
    if (!name[0] || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..")) {
        say("That name can't be used (no / and not empty)"); return 0;
    }
    const char *old = tree_name(T, i);
    if (!strcmp(old, name)) return 0;
    if (path_of(i, src, sizeof src) || path_of(T->n[i].parent, dir, sizeof dir) ||
        join(dst, sizeof dst, dir, name)) return 0;
    if (!answering(dir)) return 0;
    if (taken(src, dst)) { sayf("There's already a %s here", name); return 0; }
    if (slow_rename(src, dst) != 0) { sayf("Couldn't rename %s: %s", old, why(errno)); return 0; }
    Op *o = push_op(U_RENAME, 1);
    o->id[0] = i; o->name[0] = strdup(old);
    tree_rename(T, i, name);
    sayf("Renamed to %s   Ctrl+Z: undo", name);
    return 1;
}

/* several at once: each ids[k] to names[k]. All or none: first each to a
 * temporary name, then each to its new one (so names can trade places); if
 * anything fails, whatever was done is put back. err: why not. */
static int rename_set(const uint32_t *ids, char *const *names, int n, char *err, size_t el)
{
    char (*src)[PATH_MAX] = calloc((size_t)n, PATH_MAX), (*tmp)[PATH_MAX] = calloc((size_t)n, PATH_MAX),
         (*dst)[PATH_MAX] = calloc((size_t)n, PATH_MAX);
    int ok = 0, k, done1 = 0, done2 = 0;
    if (!src || !tmp || !dst) { snprintf(err, el, "out of memory"); goto out; }
    for (k = 0; k < n; k++) {
        char dir[PATH_MAX];
        const char *nm = names[k];
        if (!nm[0] || strchr(nm, '/') || !strcmp(nm, ".") || !strcmp(nm, "..") || strlen(nm) > NAME_MAX) {
            snprintf(err, el, "\"%s\" can't be a name", nm); goto out;
        }
        if (!tree_alive(T, ids[k]) || T->n[ids[k]].parent == NONE || path_of(ids[k], src[k], PATH_MAX) ||
            path_of(T->n[ids[k]].parent, dir, sizeof dir) || join(dst[k], PATH_MAX, dir, nm) ||
            snprintf(tmp[k], PATH_MAX, "%s/.atlas-renaming-%d-%d", dir, (int)getpid(), k) >= PATH_MAX) {
            snprintf(err, el, "couldn't find %s", tree_name(T, ids[k])); goto out;
        }
        if (!slow_ok(dir)) { snprintf(err, el, "that network drive isn't answering"); goto out; }
    }
    for (k = 0; k < n; k++) {                     /* no two the same, and nothing else in the way */
        for (int q = 0; q < k; q++) if (!strcmp(dst[q], dst[k])) { snprintf(err, el, "two would both be called %s", names[k]); goto out; }
        int theirs = 0;
        for (int q = 0; q < n; q++) if (!strcmp(src[q], dst[k])) theirs = 1;
        if (!theirs && taken(src[k], dst[k])) { snprintf(err, el, "there's already a %s there", names[k]); goto out; }
    }
    for (; done1 < n; done1++) if (slow_rename(src[done1], tmp[done1])) break;
    if (done1 == n) for (; done2 < n; done2++) if (slow_rename(tmp[done2], dst[done2])) break;
    if (done1 < n || done2 < n) {                  /* put back what was done */
        snprintf(err, el, "%s", why(errno));
        for (k = done2 - 1; k >= 0; k--) slow_rename(dst[k], tmp[k]);
        for (k = done1 - 1; k >= 0; k--) slow_rename(tmp[k], src[k]);
        goto out;
    }
    for (k = 0; k < n; k++) tree_rename(T, ids[k], names[k]);
    ok = 1;
out:
    free(src); free(tmp); free(dst);
    return ok;
}

int ops_rename_many(const uint32_t *ids, char *const *names, int n)
{
    char err[300] = "";
    if (n <= 0) return 0;
    char **old = calloc((size_t)n, sizeof *old);
    for (int k = 0; k < n; k++) old[k] = strdup(tree_alive(T, ids[k]) ? tree_name(T, ids[k]) : "");
    int ok = rename_set(ids, names, n, err, sizeof err);
    if (ok) {
        Op *o = push_op(U_RENAMES, n);
        for (int k = 0; k < n; k++) { o->id[k] = ids[k]; o->name[k] = old[k]; }
        sayf("Renamed %d   Ctrl+Z: undo", n);
    } else {
        for (int k = 0; k < n; k++) free(old[k]);
        sayf("Didn't rename them: %s", err);
    }
    free(old);
    return ok;
}

uint32_t ops_new_folder(uint32_t parent) { return ops_make_folder(parent, NULL); }

uint32_t ops_make_folder(uint32_t parent, const char *base)
{
    char dir[PATH_MAX], path[PATH_MAX], name[NAME_MAX + 1];
    if (parent == NONE || path_of(parent, dir, sizeof dir) || !answering(dir)) return NONE;
    for (int k = 1; k < 1000; k++) {
        if (!base) { if (k == 1) snprintf(name, sizeof name, "New Folder"); else snprintf(name, sizeof name, "New Folder %d", k); }
        else if (k == 1) snprintf(name, sizeof name, "%s", base);
        else snprintf(name, sizeof name, "%.240s (%d)", base, k);
        if (join(path, sizeof path, dir, name)) return NONE;
        if (slow_mkdir(path, 0755) == 0) {
            struct stat st;
            safe_lstat(path, &st);
            uint32_t i = tree_add_sorted(T, parent, name, K_DIR, 0, st.st_mtime, 0);
            if (i == NONE) return NONE;
            T->n[i].scanned = 1;
            Op *o = push_op(U_NEWDIR, 1);
            o->id[0] = i;
            return i;
        }
        if (errno != EEXIST) { sayf("Couldn't make a folder here: %s", why(errno)); return NONE; }
    }
    return NONE;
}

/* a new file in parent: empty, or a copy of a template. Named base ("Notes.txt"),
 * or "Notes (2).txt" and so on when that's taken. The new node, or NONE. */
/* making the file: on the helper when the drive is a network one */
typedef struct { char dir[PATH_MAX], tmpl[PATH_MAX], base[NAME_MAX + 1], name[NAME_MAX + 1], path[PATH_MAX];
                 int has_tmpl, stage; struct stat st; } NewFile;   /* stage: 1 template, 2 making, 3 filling */
static int new_file_fn(void *b)
{
    NewFile *f = b;
    const char *base = f->base, *dot = strrchr(base, '.');
    if (!dot || dot == base) dot = base + strlen(base);   /* no extension (or a hidden name) */
    int in = -1;
    f->stage = 1;
    if (f->has_tmpl && (in = open(f->tmpl, O_RDONLY | O_CLOEXEC)) < 0) return -1;
    int out = -1;
    mode_t mode = 0666;
    struct stat ts;
    if (in >= 0 && !fstat(in, &ts) && (ts.st_mode & 0111)) mode = 0777;   /* a script template stays runnable */
    f->stage = 2;
    for (int k = 1; k < 1000 && out < 0; k++) {
        if (k == 1) snprintf(f->name, sizeof f->name, "%s", base);
        else snprintf(f->name, sizeof f->name, "%.*s (%d)%s", (int)(dot - base) > 200 ? 200 : (int)(dot - base), base, k, dot);
        if (join(f->path, sizeof f->path, f->dir, f->name)) break;
        out = open(f->path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);   /* by the umask */
        if (out < 0 && errno != EEXIST) break;
    }
    if (out < 0) { int e = errno; if (in >= 0) close(in); errno = e; return -1; }
    f->stage = 3;
    char buf[65536];
    ssize_t r;
    int bad = 0;
    while (in >= 0 && (r = read(in, buf, sizeof buf)) != 0) {
        if (r < 0) { if (errno == EINTR) continue; bad = 1; break; }
        for (ssize_t w = 0; w < r;) {
            ssize_t m = write(out, buf + w, (size_t)(r - w));
            if (m < 0) { if (errno == EINTR) continue; bad = 1; break; }
            w += m;
        }
        if (bad) break;
    }
    int e = errno;
    if (in >= 0) close(in);
    if (close(out) != 0) { bad = 1; e = errno; }
    if (bad) { unlink(f->path); errno = e; return -1; }
    lstat(f->path, &f->st);
    return 0;
}

uint32_t ops_new_file(uint32_t parent, const char *tmpl, const char *base)
{
    NewFile *f = calloc(1, sizeof *f);
    if (parent == NONE || path_of(parent, f->dir, sizeof f->dir) || !answering(f->dir)) { free(f); return NONE; }
    snprintf(f->base, sizeof f->base, "%s", base);
    if (tmpl) { f->has_tmpl = 1; snprintf(f->tmpl, sizeof f->tmpl, "%s", tmpl); }
    if (slow_call(f->dir, new_file_fn, f, sizeof *f)) {
        int e = errno;
        if (e == ETIMEDOUT) sayf("Couldn't make a file here: %s", why(e));
        else if (f->stage == 1) sayf("Couldn't read the template: %s", why(e));
        else if (f->stage == 2) sayf("Couldn't make a file here: %s", why(e));
        else sayf("Couldn't make %s: %s", f->name, why(e));
        free(f);
        return NONE;
    }
    char name[NAME_MAX + 1];
    snprintf(name, sizeof name, "%s", f->name);
    struct stat st = f->st;
    free(f);
    uint32_t i = tree_add_sorted(T, parent, name, K_FILE, (uint64_t)st.st_size, st.st_mtime, 0);
    if (i == NONE) return NONE;
    Op *o = push_op(U_NEWFILE, 1);
    o->id[0] = i;
    o->tmpl = tmpl ? strdup(tmpl) : NULL;
    char was[64];                               /* as it was made: undo only takes it back unchanged */
    snprintf(was, sizeof was, "%lld %lld", (long long)st.st_size, (long long)st.st_mtime);
    o->name[0] = strdup(was);
    return i;
}

/* links (symbolic, to each one's full path) to ids, made in dir: beside the thing
 * itself "Link to X"; elsewhere X's own name while that's free. How many made. */
int ops_make_links(const uint32_t *ids, int n, uint32_t dir)
{
    char where[PATH_MAX], src[PATH_MAX], path[PATH_MAX], name[NAME_MAX + 1];
    if (dir == NONE || path_of(dir, where, sizeof where) || !answering(where)) return 0;
    uint32_t made[n > 0 ? n : 1];
    int nm = 0, bad = 0, err = 0;
    for (int k = 0; k < n; k++) {
        if (path_of(ids[k], src, sizeof src)) continue;
        const char *b = base_of(src);
        int beside = T->n[ids[k]].parent == dir;
        int ok = 0;
        for (int c = beside ? 1 : 0; c < 1000 && !ok; c++) {
            if (c == 0) snprintf(name, sizeof name, "%s", b);
            else if (c == 1) snprintf(name, sizeof name, "Link to %.240s", b);
            else snprintf(name, sizeof name, "Link to %.230s (%d)", b, c);
            if (join(path, sizeof path, where, name)) break;
            if (slow_symlink(src, path) == 0) ok = 1;
            else if (errno != EEXIST) { err = errno; break; }
        }
        if (!ok) { bad++; continue; }
        struct stat st;
        safe_lstat(path, &st);
        uint32_t i = tree_add_sorted(T, dir, name, K_LINK, (uint64_t)st.st_size, st.st_mtime, 0);
        if (i != NONE) made[nm++] = i;
    }
    if (nm) {
        Op *o = push_op(U_NEWLINK, nm);
        for (int k = 0; k < nm; k++) o->id[k] = made[k];
    }
    if (bad) sayf("Couldn't make %d link%s: %s", bad, bad == 1 ? "" : "s", err ? why(err) : "no free name");
    else if (nm == 1) sayf("Made a link: %s   Ctrl+Z: undo", tree_name(T, made[0]));
    else if (nm) sayf("Made %d links   Ctrl+Z: undo", nm);
    return nm;
}

/* ---- background jobs finishing -------------------------------------------------- */

int ops_hush, ops_hushed;               /* hush: a clean finish says nothing (the picture shows it); counted */

int ops_poll(void)
{
    int changed = 0;
    XferDone *d;
    while ((d = xfer_take())) {
        for (int k = 0; k < d->ndirs; k++) changed |= resync_path(d->dirs[k]);
        for (int k = 0; k < d->n; k++)           /* and all of what it made, all the way down */
            if (d->made && d->made[k]) changed |= resync_deep(tree_find(T, d->made[k]), 0);
        if (d->nrep || d->kind == X_PURGE) changed |= resync_trash();
        char into[PATH_MAX] = "", extra[700] = "";
        if (d->n) { parent_of(d->made ? d->made[0] : "", into, sizeof into); }
        const char *in = into[0] ? base_of(into) : "";
        if (d->skipped) snprintf(extra, sizeof extra, "; %d left as they were", d->skipped);
        if (d->failed) snprintf(extra + strlen(extra), sizeof extra - strlen(extra), "; %s", d->err);
        const char *verb = d->kind == X_COPY ? "Copied" : d->kind == X_MOVE ? (d->undo ? "Moved back" : "Moved") : "Deleted";
        char what[PATH_MAX + 32];
        if (d->n == 1 && d->kind != X_PURGE) snprintf(what, sizeof what, "%s", base_of(d->made[0]));
        else snprintf(what, sizeof what, "%d item%s", d->n, d->n == 1 ? "" : "s");
        int keep = !d->undo && d->kind != X_PURGE && (d->n || d->nrep);
        if (d->cancelled && !d->n) sayf("Stopped: nothing was %s", d->kind == X_COPY ? "copied" : d->kind == X_MOVE ? "moved" : "deleted");
        else if (d->cancelled) sayf("Stopped. %s %s before that%s%s", verb, what, extra, keep ? "   Ctrl+Z: undo" : "");
        else if (!d->n && d->failed) sayf("Couldn't do that: %s", d->err);
        else if (!d->n && d->skipped) sayf("Nothing done: %d left as they were", d->skipped);
        else if (d->kind == X_PURGE) sayf("Deleted %s for good%s", what, extra);
        else if (d->n && ops_hush && !d->skipped && !d->failed) ops_hushed++;
        else if (d->n) sayf("%s %s%s%s%s%s", verb, what, in[0] ? " into " : "", in, extra, keep ? "   Ctrl+Z: undo" : "");
        int at = -1;                             /* its place, kept since it started */
        for (int k = nundo - 1; k >= 0 && at < 0; k--) if (undo[k].kind == U_XFER && undo[k].job == d->id && !undo[k].x) at = k;
        if (keep && at >= 0) undo[at].x = d;
        else {
            if (at >= 0) {                       /* nothing to take back: its place goes */
                drop_op(&undo[at]);
                memmove(undo + at, undo + at + 1, (size_t)(nundo - at - 1) * sizeof *undo);
                nundo--;
            }
            xfer_free(d);
        }
        changed = 1;
    }
    return changed;
}

/* ---- undo -------------------------------------------------------------------- */

int ops_undo(void)
{
    if (ops_copying()) { say("Wait for the copy to finish"); return 0; }
    if (!nundo) { say("Nothing to undo"); return 0; }
    if (undo[nundo - 1].kind == U_XFER && !undo[nundo - 1].x) { say("Wait for the copy to finish"); return 0; }
    Op *o = &undo[--nundo];
    int changed = 0, failed = 0, redo_was = nredo;
    char path[PATH_MAX], dir[PATH_MAX], from[PATH_MAX];
    switch (o->kind) {
    case U_MOVE: {
        Redo *r = push_redo(U_MOVE, o->n);
        r->n = 0;
        r->to = o->n && tree_alive(T, o->id[0]) ? T->n[o->id[0]].parent : NONE;
        for (int k = o->n - 1; k >= 0; k--)
            if (tree_alive(T, o->id[k]) && tree_alive(T, o->from[k]) && move_one(o->id[k], o->from[k], 1) == 1) { changed = 1; r->id[r->n++] = o->id[k]; }
            else failed++;
        if (changed) sayf("Moved %s back   Ctrl+Y: redo", o->n == 1 ? tree_name(T, o->id[0]) : "them");
        break;
    }
    case U_TRASH: {
        Redo *r = push_redo(U_TRASH, o->n);
        r->n = 0;
        for (int k = 0; k < o->n; k++) {
            uint32_t i = o->id[k], p = o->from[k];
            if (!o->name[k][0] || !tree_alive(T, p) || path_of(p, dir, sizeof dir) ||
                join(path, sizeof path, dir, tree_name(T, i)) || !answering(dir) || trash_take_back_t(o->name[k], path)) { failed++; continue; }
            tree_restore(T, i, p);
            r->id[r->n++] = i;
            changed = 1;
        }
        if (changed) { sayf("Took %s back out of the Trash   Ctrl+Y: redo", o->n == 1 ? tree_name(T, o->id[0]) : "them"); resync_trash(); }
        break;
    }
    case U_RENAMES: {
        char err[300] = "";
        char **now = calloc((size_t)o->n + 1, sizeof *now);
        for (int k = 0; k < o->n; k++) now[k] = strdup(tree_alive(T, o->id[k]) ? tree_name(T, o->id[k]) : "");
        if (rename_set(o->id, o->name, o->n, err, sizeof err)) {
            sayf("Renamed %d back   Ctrl+Y: redo", o->n); changed = 1;
            Redo *r = push_redo(U_RENAMES, o->n);
            for (int k = 0; k < o->n; k++) { r->id[k] = o->id[k]; r->a[k] = now[k]; now[k] = NULL; }
        }
        else sayf("Couldn't rename them back: %s", err);
        for (int k = 0; k < o->n; k++) free(now[k]);
        free(now);
        break;
    }
    case U_RENAME: {
        uint32_t i = o->id[0];
        if (!tree_alive(T, i) || path_of(i, from, sizeof from) ||
            path_of(T->n[i].parent, dir, sizeof dir) || join(path, sizeof path, dir, o->name[0]) || !answering(dir) ||
            taken(from, path) || slow_rename(from, path) != 0) { failed++; break; }
        Redo *r = push_redo(U_RENAME, 1);
        r->id[0] = i; r->a[0] = strdup(tree_name(T, i));
        tree_rename(T, i, o->name[0]);
        sayf("Renamed back to %s   Ctrl+Y: redo", o->name[0]);
        changed = 1;
        break;
    }
    case U_NEWDIR: {
        uint32_t i = o->id[0];
        if (!tree_alive(T, i) || path_of(i, path, sizeof path)) break;
        if (!answering(path)) { failed++; break; }
        if (slow_rmdir(path) != 0) {
            if (errno == ETIMEDOUT) sayf("Couldn't remove the new folder: %s", why(errno));
            else say("The new folder isn't empty any more: left it");
            break;
        }
        Redo *r = push_redo(U_NEWDIR, 1);
        r->to = T->n[i].parent; r->a[0] = strdup(tree_name(T, i));
        tree_remove(T, i);
        say("Removed the new folder   Ctrl+Y: redo");
        changed = 1;
        break;
    }
    case U_NEWLINK: {                          /* only what is still a link */
        int gone = 0;
        Redo *r = push_redo(U_NEWLINK, o->n);
        for (int k = 0; k < o->n; k++) {
            uint32_t i = o->id[k];
            struct stat st;
            char to[PATH_MAX];
            ssize_t tl;
            if (!tree_alive(T, i) || path_of(i, path, sizeof path) || !answering(path) || safe_lstat(path, &st) || !S_ISLNK(st.st_mode)) continue;
            if ((tl = slow_readlink(path, to, sizeof to - 1)) < 0) continue;
            to[tl] = 0;
            uint32_t d = T->n[i].parent;
            char *name = strdup(tree_name(T, i));
            if (slow_unlink(path) == 0) {
                tree_remove(T, i);
                r->id[gone] = d; r->a[gone] = name; r->c[gone] = strdup(to);
                gone++;
            } else free(name);
        }
        r->n = gone;
        sayf("Removed %d link%s%s", gone, gone == 1 ? "" : "s", gone ? "   Ctrl+Y: redo" : "");
        changed = gone > 0;
        break;
    }
    case U_NEWFILE: {
        uint32_t i = o->id[0];
        struct stat st;
        char now[64];
        if (!tree_alive(T, i) || path_of(i, path, sizeof path)) { say("The new file isn't there any more"); break; }
        if (!answering(path)) { failed++; break; }
        if (safe_lstat(path, &st)) { say("The new file isn't there any more"); break; }
        snprintf(now, sizeof now, "%lld %lld", (long long)st.st_size, (long long)st.st_mtime);
        if (strcmp(now, o->name[0])) { say("The new file has been changed since: left it"); break; }
        if (slow_unlink(path) != 0) { sayf("Couldn't remove the new file: %s", why(errno)); break; }
        Redo *r = push_redo(U_NEWFILE, 1);
        r->to = T->n[i].parent; r->a[0] = strdup(tree_name(T, i)); r->b[0] = o->tmpl ? strdup(o->tmpl) : NULL;
        tree_remove(T, i);
        say("Removed the new file   Ctrl+Y: redo");
        changed = 1;
        break;
    }
    case U_RESTORE: {                          /* back into the Trash */
        int n = 0;
        Redo *r = push_redo(U_RESTORE, o->n);
        for (int k = 0; k < o->n; k++) {
            char *tn = answering(o->name[k]) ? trash_put_t(o->name[k]) : NULL;
            if (!tn) { failed++; continue; }
            r->b[n] = strdup(o->name[k]); r->c[n] = tn; n++;   /* where it was; its name in the Trash */
            parent_of(o->name[k], dir, sizeof dir);
            resync_path(dir);
        }
        r->n = n;
        if (n) { sayf("Put %s back in the Trash   Ctrl+Y: redo", n == 1 ? base_of(o->name[0]) : "them"); resync_trash(); changed = 1; }
        break;
    }
    case U_XFER: {
        XferDone *x = o->x;
        Redo *r = push_redo(U_XFER, x->n);     /* again: the same from the same places to the same places */
        r->to = x->kind;
        for (int k = 0; k < x->n; k++) {
            parent_of(x->made[k], dir, sizeof dir);
            r->a[k] = strdup(x->orig[k]); r->b[k] = strdup(dir); r->c[k] = strdup(base_of(x->made[k]));
        }
        if (x->kind == X_COPY) {               /* the copies go to the Trash; anything they replaced comes back */
            int n = 0;
            for (int k = 0; k < x->n; k++) {
                char *tn = answering(x->made[k]) ? trash_put_t(x->made[k]) : NULL;
                if (!tn) { failed++; continue; }
                free(tn); n++;
                parent_of(x->made[k], dir, sizeof dir);
                resync_path(dir);
            }
            for (int k = 0; k < x->nrep; k++)
                if (!trash_take_back_t(x->rep_name[k], x->rep_path[k])) { parent_of(x->rep_path[k], dir, sizeof dir); resync_path(dir); }
            resync_trash();
            if (n) { sayf("Put the %d cop%s in the Trash   Ctrl+Y: redo", n, n == 1 ? "y" : "ies"); changed = 1; }
        } else {                               /* a move: back where each came from, in the background */
            char **dst = calloc((size_t)x->n + 1, sizeof *dst), **name = calloc((size_t)x->n + 1, sizeof *name);
            for (int k = 0; k < x->n; k++) {
                parent_of(x->orig[k], dir, sizeof dir);
                dst[k] = strdup(dir);
                name[k] = strdup(base_of(x->orig[k]));
            }
            xfer_start(X_MOVE, x->made, x->n, dst, x->n, name, 1, x->rep_name, x->rep_path, x->nrep);
            for (int k = 0; k < x->n; k++) { free(dst[k]); free(name[k]); }
            free(dst); free(name);
            say("Moving them back…");
            changed = 1;
        }
        break;
    }
    }
    if (failed && !changed) say("Couldn't undo that: things have changed since");
    while (nredo > redo_was && (!changed || !redo[nredo - 1].n)) drop_redo(&redo[--nredo]);   /* nothing to do again */
    drop_op(o);
    return changed;
}

/* ---- redo: do again what undo took back -------------------------------------------- */

int ops_redo(void)
{
    if (ops_copying()) { say("Wait for the copy to finish"); return 0; }
    if (!nredo) { say("Nothing to redo"); return 0; }
    Redo r = redo[--nredo];
    int changed = 0;
    char path[PATH_MAX], dir[PATH_MAX];
    redoing = 1;
    switch (r.kind) {
    case U_MOVE: {
        int m = 0;
        for (int k = 0; k < r.n; k++) if (tree_alive(T, r.id[k])) r.id[m++] = r.id[k];
        if (m && tree_alive(T, r.to)) changed = ops_move(r.id, m, r.to);
        break;
    }
    case U_TRASH: {
        int m = 0;
        for (int k = 0; k < r.n; k++) if (tree_alive(T, r.id[k])) r.id[m++] = r.id[k];
        changed = ops_trash(r.id, m);
        break;
    }
    case U_RENAME:
        if (tree_alive(T, r.id[0])) changed = ops_rename(r.id[0], r.a[0]);
        break;
    case U_RENAMES:
        changed = ops_rename_many(r.id, r.a, r.n);
        break;
    case U_NEWDIR:
        if (tree_alive(T, r.to) && ops_make_folder(r.to, r.a[0]) != NONE) { say("Made the folder again"); changed = 1; }
        break;
    case U_NEWFILE:
        if (tree_alive(T, r.to) && ops_new_file(r.to, r.b[0], r.a[0]) != NONE) { say("Made the file again"); changed = 1; }
        break;
    case U_NEWLINK: {
        uint32_t made[r.n > 0 ? r.n : 1];
        int nm = 0;
        for (int k = 0; k < r.n; k++) {
            struct stat st;
            if (!tree_alive(T, r.id[k]) || path_of(r.id[k], dir, sizeof dir) || join(path, sizeof path, dir, r.a[k]) ||
                !answering(dir) || slow_symlink(r.c[k], path) != 0 || safe_lstat(path, &st)) continue;
            uint32_t i = tree_add_sorted(T, r.id[k], r.a[k], K_LINK, (uint64_t)st.st_size, st.st_mtime, 0);
            if (i != NONE) made[nm++] = i;
        }
        if (nm) {
            Op *o = push_op(U_NEWLINK, nm);
            for (int k = 0; k < nm; k++) o->id[k] = made[k];
            sayf("Made %d link%s again", nm, nm == 1 ? "" : "s");
            changed = 1;
        }
        break;
    }
    case U_RESTORE: {                          /* out of the Trash again, to where they'd gone */
        int m = 0;
        Op *o = push_op(U_RESTORE, r.n);
        for (int k = 0; k < r.n; k++) {
            if (!r.c[k] || !r.c[k][0] || !answering(r.b[k]) || trash_take_back_t(r.c[k], r.b[k])) continue;
            o->name[m++] = strdup(r.b[k]);
            parent_of(r.b[k], dir, sizeof dir);
            resync_path(dir);
        }
        o->n = m;
        if (!m) { drop_op(o); nundo--; break; }
        resync_trash();
        sayf("Put %s back again", m == 1 ? base_of(o->name[0]) : "them");
        changed = 1;
        break;
    }
    case U_XFER:
        if (r.n) {
            xfer_record(xfer_start(r.to == X_COPY ? X_COPY : X_MOVE, r.a, r.n, r.b, r.n, r.c, 0, NULL, NULL, 0));
            say(r.to == X_COPY ? "Copying them again…" : "Moving them again…");
            changed = 1;
        }
        break;
    }
    redoing = 0;
    if (!changed) say("Couldn't redo that: things have changed since");
    drop_redo(&r);
    return changed;
}

/* ---- live updates: re-read one folder and fix the picture -------------------- */

typedef struct { char *name; struct stat st; int seen; } Disk;

static int cmp_disk(const void *a, const void *b) { return strcmp(((const Disk *)a)->name, ((const Disk *)b)->name); }

/* what's in a folder on disk, sorted by name; -1 if it can't be read */
static int read_disk(const char *path, Disk **out, size_t *nout)
{
    *out = NULL; *nout = 0;
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    DIR *d = fdopendir(fd);
    if (!d) { close(fd); return -1; }
    Disk *e = NULL;
    size_t n = 0, cap = 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        const char *s = de->d_name;
        if (s[0] == '.' && (!s[1] || (s[1] == '.' && !s[2]))) continue;
        struct stat st;
        if (fstatat(fd, s, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;
        if (n == cap) { cap = cap ? cap * 2 : 64; e = realloc(e, cap * sizeof *e); }
        e[n].name = strdup(s); e[n].st = st; e[n].seen = 0; n++;
    }
    closedir(d);
    if (n) qsort(e, n, sizeof *e, cmp_disk);
    *out = e; *nout = n;
    return 0;
}

static int apply_disk(uint32_t dir, const char *path, Disk *e, size_t n);

/* A folder on the network is read by a thread of its own: over a slow link, or
 * one busy with a copy, reading it can take seconds, and the window mustn't
 * wait for that. What it finds is fitted in by ops_resync_poll. */
typedef struct RJob { uint32_t dir; char *path; Disk *e; size_t n; int ok; struct RJob *next; } RJob;
static pthread_mutex_t rmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t rcv = PTHREAD_COND_INITIALIZER;
static RJob *rwant, *rgot, *rnow;              /* to read; read; being read */
static int rstarted;

static void *reader(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&rmu);
    for (;;) {
        while (!rwant) pthread_cond_wait(&rcv, &rmu);
        RJob *j = rwant;
        rwant = j->next;
        rnow = j;
        pthread_mutex_unlock(&rmu);
        j->ok = read_disk(j->path, &j->e, &j->n) == 0;
        pthread_mutex_lock(&rmu);
        rnow = NULL;
        int first = !rgot;                       /* one nudge per batch: a whole drive's folders would flood the queue */
        j->next = rgot; rgot = j;
        if (first) {
            SDL_Event ev = {0};
            ev.type = ops_wake;
            SDL_PushEvent(&ev);
        }
    }
    return NULL;
}

static void read_later(uint32_t dir, const char *path)
{
    pthread_mutex_lock(&rmu);
    for (RJob *j = rwant; j; j = j->next)        /* already waiting its turn */
        if (j->dir == dir && !strcmp(j->path, path)) { pthread_mutex_unlock(&rmu); return; }
    RJob *j = calloc(1, sizeof *j), **end = &rwant;
    j->dir = dir; j->path = strdup(path);
    while (*end) end = &(*end)->next;
    *end = j;
    if (!rstarted) {
        pthread_t th;
        rstarted = pthread_create(&th, NULL, reader, NULL) == 0;
        if (rstarted) pthread_detach(th);
    }
    pthread_cond_signal(&rcv);
    pthread_mutex_unlock(&rmu);
}

/* a drive back (or mounted again): every folder of it Atlas has read, read
 * again in the background, so what changed while it was away shows */
void ops_refresh(uint32_t root)
{
    if (root == NONE || !tree_alive(T, root)) return;
    RJob *head = NULL, **end = &head;
    char path[PATH_MAX];
    for (uint32_t i = root; i != NONE;) {
        const Node *n = &T->n[i];
        int dir = n->kind == K_DIR && !n->arch && !n->inarch;
        if (dir && n->scanned && !n->ghost && !path_of(i, path, sizeof path)) {
            RJob *j = calloc(1, sizeof *j);
            j->dir = i; j->path = strdup(path);
            *end = j; end = &j->next;
        }
        if (dir && n->first != NONE) { i = n->first; continue; }
        while (i != root && T->n[i].next == NONE) i = T->n[i].parent;
        i = i == root ? NONE : T->n[i].next;
    }
    if (!head) return;
    pthread_mutex_lock(&rmu);
    RJob **tail = &rwant;
    while (*tail) tail = &(*tail)->next;
    *tail = head;
    if (!rstarted) {
        pthread_t th;
        rstarted = pthread_create(&th, NULL, reader, NULL) == 0;
        if (rstarted) pthread_detach(th);
    }
    pthread_cond_signal(&rcv);
    pthread_mutex_unlock(&rmu);
}

int ops_resync_poll(void)
{
    pthread_mutex_lock(&rmu);
    RJob *got = rgot;
    rgot = NULL;
    pthread_mutex_unlock(&rmu);
    int changed = 0;
    char path[PATH_MAX];
    while (got) {
        RJob *j = got;
        got = j->next;
        if (j->ok && tree_alive(T, j->dir) && T->n[j->dir].kind == K_DIR && T->n[j->dir].scanned &&
            !path_of(j->dir, path, sizeof path) && !strcmp(path, j->path))   /* still that folder, still there */
            changed |= apply_disk(j->dir, path, j->e, j->n);
        else { for (size_t k = 0; k < j->n; k++) free(j->e[k].name); free(j->e); }
        free(j->path); free(j);
    }
    return changed;
}

int ops_resyncing(void)
{
    pthread_mutex_lock(&rmu);
    int b = rwant || rgot || rnow;
    pthread_mutex_unlock(&rmu);
    return b;
}

int ops_resync(uint32_t dir)
{
    if (dir == NONE || !tree_alive(T, dir) || T->n[dir].kind != K_DIR || !T->n[dir].scanned) return 0;
    char path[PATH_MAX];
    if (path_of(dir, path, sizeof path)) return 0;
    if (T->n[dir].net || slow_net(path)) { read_later(dir, path); return 0; }   /* any network drive: never read here */
    Disk *e;
    size_t n;
    if (read_disk(path, &e, &n)) return 0;
    return apply_disk(dir, path, e, n);
}

/* fit what's on disk into the tree; frees e */
static int apply_disk(uint32_t dir, const char *path, Disk *e, size_t n)
{
    int changed = 0;
    for (uint32_t c = T->n[dir].first, next; c != NONE; c = next) {
        next = T->n[c].next;
        Disk key = {(char *)tree_name(T, c), {0}, 0};
        Disk *f = n ? bsearch(&key, e, n, sizeof *e, cmp_disk) : NULL;
        Node *k = &T->n[c];
        if (k->ghost) continue;                  /* the file about to be saved */
        int isdir = f && S_ISDIR(f->st.st_mode);
        if (!f || isdir != (k->kind == K_DIR && !k->arch)) { tree_remove(T, c); changed = 1; continue; }   /* an opened archive is still its file */
        f->seen = 1;
        if (!isdir) {
            uint64_t size = S_ISREG(f->st.st_mode) ? (uint64_t)f->st.st_size : 0;
            if (size != k->size || f->st.st_mtime != k->mtime) { tree_set_file(T, c, size, f->st.st_mtime); changed = 1; }
        }
    }
    char sub[PATH_MAX];
    for (size_t k = 0; k < n; k++) {
        if (!e[k].seen) {
            struct stat *st = &e[k].st;
            int kind = S_ISDIR(st->st_mode) ? K_DIR : S_ISREG(st->st_mode) ? K_FILE : S_ISLNK(st->st_mode) ? K_LINK : K_OTHER;
            uint32_t i = tree_add_sorted(T, dir, e[k].name, kind, S_ISREG(st->st_mode) ? (uint64_t)st->st_size : 0,
                                         st->st_mtime, (st->st_mode & 0111) && S_ISREG(st->st_mode));
            if (i != NONE) {
                changed = 1;
                if (kind == K_DIR && !join(sub, sizeof sub, path, e[k].name)) scan_folder(S, i, sub);
            }
        }
        free(e[k].name);
    }
    free(e);
    return changed;
}

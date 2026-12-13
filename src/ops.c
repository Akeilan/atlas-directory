#define _GNU_SOURCE
#include "ops.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static Tree *T;
static Scanner *S;
static SayFn say;

/* ---- undo -------------------------------------------------------------------- */

enum { U_MOVE, U_TRASH, U_RENAME, U_NEWDIR, U_COPY };

typedef struct {
    int kind, n;
    uint32_t *id, *from;      /* the nodes, and where they were (moves, Trash) */
    char **name;              /* Trash: name inside the Trash; rename: old name */
} Op;

#define UNDO_MAX 64
static Op undo[UNDO_MAX];
static int nundo;

static Op *push_op(int kind, int n)
{
    if (nundo == UNDO_MAX) {                  /* forget the oldest */
        Op *o = &undo[0];
        for (int k = 0; k < o->n; k++) if (o->name) free(o->name[k]);
        free(o->id); free(o->from); free(o->name);
        memmove(undo, undo + 1, (UNDO_MAX - 1) * sizeof *undo);
        nundo--;
    }
    Op *o = &undo[nundo++];
    o->kind = kind; o->n = n;
    o->id = calloc((size_t)n, sizeof *o->id);
    o->from = calloc((size_t)n, sizeof *o->from);
    o->name = calloc((size_t)n, sizeof *o->name);
    return o;
}

static void drop_op(Op *o)
{
    for (int k = 0; k < o->n; k++) free(o->name[k]);
    free(o->id); free(o->from); free(o->name);
}

/* ---- small helpers ----------------------------------------------------------- */

static const char *nm(uint32_t i)
{
    const char *n = tree_name(T, i);
    const char *sl = i == 0 ? strrchr(n, '/') : NULL;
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

static int exists(const char *path) { struct stat st; return lstat(path, &st) == 0; }

static uint32_t child_named(uint32_t dir, const char *name)
{
    for (uint32_t c = T->n[dir].first; c != NONE; c = T->n[c].next)
        if (!strcmp(tree_name(T, c), name)) return c;
    return NONE;
}

static void plural(char *out, size_t len, int n, uint32_t one)
{
    if (n == 1) snprintf(out, len, "%s", tree_name(T, one));
    else snprintf(out, len, "%d items", n);
}

void ops_init(Tree *t, Scanner *s, SayFn fn) { T = t; S = s; say = fn; }

/* ---- move -------------------------------------------------------------------- */

static int move_one(uint32_t i, uint32_t to, int quiet)
{
    char src[PATH_MAX], dst[PATH_MAX];
    const char *n = tree_name(T, i);
    if (i == 0 || to == T->n[i].parent) return 0;
    if (tree_within(T, to, i)) { if (!quiet) say("Can't move a folder into itself"); return 0; }
    if (T->n[to].other_fs) { if (!quiet) sayf("%s is on another drive: not moved", nm(to)); return 0; }
    if (tree_path(T, i, src, sizeof src) || tree_path(T, to, dst, sizeof dst)) return 0;
    size_t l = strlen(dst);
    if (l + strlen(n) + 2 > sizeof dst) return 0;
    snprintf(dst + l, sizeof dst - l, "/%s", n);
    if (exists(dst)) { sayf("There's already a %s in %s: not moved", n, nm(to)); return 0; }
    if (rename(src, dst) != 0) {
        if (errno == EXDEV) sayf("%s is on another drive: not moved", nm(to));
        else sayf("Couldn't move %s: %s", n, strerror(errno));
        return 0;
    }
    tree_move(T, i, to);
    return 1;
}

int ops_move(const uint32_t *ids, int n, uint32_t to)
{
    if (to == NONE || n <= 0) return 0;
    if (scan_busy(S)) { say("Still scanning: wait a moment before moving things"); return 0; }
    Op *o = push_op(U_MOVE, n);
    int done = 0;
    for (int k = 0; k < n; k++) {
        uint32_t from = T->n[ids[k]].parent;
        if (move_one(ids[k], to, n > 1)) { o->id[done] = ids[k]; o->from[done] = from; done++; }
    }
    o->n = done;
    if (!done) { drop_op(o); nundo--; return 0; }
    char what[PATH_MAX];
    plural(what, sizeof what, done, o->id[0]);
    sayf("Moved %s into %s   Ctrl+Z: undo", what, nm(to));
    return 1;
}

/* ---- Trash (the freedesktop.org Trash, the same one Nemo shows) ------------- */

static void trash_dir(char *out, size_t len)
{
    const char *x = getenv("XDG_DATA_HOME");
    if (x && *x) snprintf(out, len, "%s/Trash", x);
    else snprintf(out, len, "%s/.local/share/Trash", getenv("HOME") ? getenv("HOME") : "");
}

static void uri_escape(const char *in, char *out, size_t len)
{
    size_t o = 0;
    for (const unsigned char *c = (const unsigned char *)in; *c && o + 4 < len; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') ||
            strchr("/-._~", *c)) out[o++] = (char)*c;
        else o += (size_t)snprintf(out + o, len - o, "%%%02X", *c);
    }
    out[o] = 0;
}

/* put one path in the Trash; returns its name in the Trash ("" when another tool
 * had to do it and it can't be undone here), or NULL on failure */
static char *trash_path(const char *path)
{
    char td[PATH_MAX], files[PATH_MAX], info[PATH_MAX], target[PATH_MAX], esc[PATH_MAX * 3];
    trash_dir(td, sizeof td);
    snprintf(files, sizeof files, "%s/files", td);
    snprintf(info, sizeof info, "%s/info", td);
    mkdir(td, 0700); mkdir(files, 0700); mkdir(info, 0700);

    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char name[NAME_MAX + 16], ipath[PATH_MAX];
    int fd = -1;
    for (int k = 1; k < 10000 && fd < 0; k++) {          /* claim a name: the info file */
        if (k == 1) snprintf(name, sizeof name, "%s", base);
        else snprintf(name, sizeof name, "%s.%d", base, k);
        if (snprintf(ipath, sizeof ipath, "%s/%s.trashinfo", info, name) >= (int)sizeof ipath) return NULL;
        snprintf(target, sizeof target, "%s/%s", files, name);
        if (exists(target)) continue;
        fd = open(ipath, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST) return NULL;
    }
    if (fd < 0) return NULL;
    char when[32];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", localtime(&now));
    uri_escape(path, esc, sizeof esc);
    dprintf(fd, "[Trash Info]\nPath=%s\nDeletionDate=%s\n", esc, when);
    close(fd);

    if (rename(path, target) == 0) return strdup(name);
    int err = errno;
    unlink(ipath);
    if (err == EXDEV) {                       /* on another drive: let gio use that drive's Trash */
        pid_t pid;
        char *argv[] = {"gio", "trash", "--", (char *)path, NULL};
        int st = 0;
        if (posix_spawnp(&pid, "gio", NULL, NULL, argv, environ) == 0 && waitpid(pid, &st, 0) > 0 &&
            WIFEXITED(st) && WEXITSTATUS(st) == 0) return strdup("");
    }
    errno = err;
    return NULL;
}

int ops_trash(const uint32_t *ids, int n)
{
    if (n <= 0) return 0;
    Op *o = push_op(U_TRASH, n);
    int done = 0, undoable = 1;
    char path[PATH_MAX];
    for (int k = 0; k < n; k++) {
        uint32_t i = ids[k];
        if (i == 0 || T->n[i].parent == NONE || tree_path(T, i, path, sizeof path)) continue;
        char *tn = trash_path(path);
        if (!tn) { sayf("Couldn't put %s in the Trash: %s", tree_name(T, i), strerror(errno)); continue; }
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
    return 1;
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
    if (tree_path(T, i, src, sizeof src) || tree_path(T, T->n[i].parent, dir, sizeof dir) ||
        join(dst, sizeof dst, dir, name)) return 0;
    if (strcasecmp(old, name) && exists(dst)) { sayf("There's already a %s here", name); return 0; }
    if (rename(src, dst) != 0) { sayf("Couldn't rename %s: %s", old, strerror(errno)); return 0; }
    Op *o = push_op(U_RENAME, 1);
    o->id[0] = i; o->name[0] = strdup(old);
    tree_rename(T, i, name);
    sayf("Renamed to %s   Ctrl+Z: undo", name);
    return 1;
}

uint32_t ops_new_folder(uint32_t parent)
{
    char dir[PATH_MAX], path[PATH_MAX], name[64];
    if (parent == NONE || tree_path(T, parent, dir, sizeof dir)) return NONE;
    for (int k = 1; k < 1000; k++) {
        if (k == 1) snprintf(name, sizeof name, "New Folder");
        else snprintf(name, sizeof name, "New Folder %d", k);
        if (join(path, sizeof path, dir, name)) return NONE;
        if (mkdir(path, 0755) == 0) {
            struct stat st;
            lstat(path, &st);
            uint32_t i = tree_add_sorted(T, parent, name, K_DIR, 0, st.st_mtime, 0);
            if (i == NONE) return NONE;
            T->n[i].scanned = 1;
            Op *o = push_op(U_NEWDIR, 1);
            o->id[0] = i;
            return i;
        }
        if (errno != EEXIST) { sayf("Couldn't make a folder here: %s", strerror(errno)); return NONE; }
    }
    return NONE;
}

/* ---- copy (one cp at a time, in the background) ------------------------------ */

typedef struct { char src[PATH_MAX]; uint32_t to; } Job;
static Job *jobs;
static int njobs, jobs_cap, job_at;
static pid_t job_pid = -1;
static char job_dst[PATH_MAX], job_name[NAME_MAX + 32];
static uint32_t *copied;
static int ncopied, copied_cap, copy_fail;

int ops_copying(void) { return job_pid > 0 || job_at < njobs; }

void ops_copy(const uint32_t *ids, int n, uint32_t to)
{
    if (to == NONE || n <= 0) return;
    for (int k = 0; k < n; k++) {
        uint32_t i = ids[k];
        if (i == 0 || T->n[i].parent == NONE) continue;
        if (T->n[i].kind == K_DIR && tree_within(T, to, i)) { say("Can't copy a folder into itself"); continue; }
        if (njobs == jobs_cap) { jobs_cap = jobs_cap ? jobs_cap * 2 : 16; jobs = realloc(jobs, (size_t)jobs_cap * sizeof *jobs); }
        if (tree_path(T, i, jobs[njobs].src, sizeof jobs[njobs].src)) continue;
        jobs[njobs++].to = to;
    }
}

/* "name (copy).ext", "name (copy 2).ext", ... */
static int copy_name(const char *dir, const char *base, int is_dir, char *out, size_t outlen, char *path, size_t plen)
{
    char path0[PATH_MAX];
    if (!join(path0, sizeof path0, dir, base) && !exists(path0)) {
        snprintf(out, outlen, "%s", base); snprintf(path, plen, "%s", path0); return 0;
    }
    const char *dot = is_dir ? NULL : strrchr(base, '.');
    if (dot == base) dot = NULL;
    int stem = dot ? (int)(dot - base) : (int)strlen(base);
    for (int k = 1; k < 1000; k++) {
        if (k == 1) snprintf(out, outlen, "%.*s (copy)%s", stem, base, dot ? dot : "");
        else snprintf(out, outlen, "%.*s (copy %d)%s", stem, base, k, dot ? dot : "");
        if (join(path, plen, dir, out)) return -1;
        if (!exists(path)) return 0;
    }
    return -1;
}

static void start_job(void)
{
    while (job_at < njobs) {
        Job *j = &jobs[job_at++];
        char dir[PATH_MAX];
        if (!tree_alive(T, j->to) || tree_path(T, j->to, dir, sizeof dir)) continue;
        const char *base = strrchr(j->src, '/');
        base = base ? base + 1 : j->src;
        struct stat st;
        if (lstat(j->src, &st) != 0) { copy_fail++; continue; }
        if (copy_name(dir, base, S_ISDIR(st.st_mode), job_name, sizeof job_name, job_dst, sizeof job_dst)) { copy_fail++; continue; }
        char *argv[] = {"cp", "-a", "-T", "--", j->src, job_dst, NULL};
        if (posix_spawnp(&job_pid, "cp", NULL, NULL, argv, environ) != 0) { job_pid = -1; copy_fail++; continue; }
        return;
    }
}

int ops_poll(void)
{
    int changed = 0;
    if (job_pid <= 0) {
        if (job_at < njobs) start_job();
        if (job_pid <= 0) return 0;
    }
    int st;
    pid_t r = waitpid(job_pid, &st, WNOHANG);
    if (r == 0) return 0;
    Job *j = &jobs[job_at - 1];
    job_pid = -1;
    if (r > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0 && tree_alive(T, j->to)) {
        uint32_t old = child_named(j->to, job_name);   /* live updates may have seen it half done */
        if (old != NONE) tree_remove(T, old);
        struct stat s2;
        if (lstat(job_dst, &s2) == 0) {
            int kind = S_ISDIR(s2.st_mode) ? K_DIR : S_ISREG(s2.st_mode) ? K_FILE : S_ISLNK(s2.st_mode) ? K_LINK : K_OTHER;
            uint32_t i = tree_add_sorted(T, j->to, job_name, kind, S_ISREG(s2.st_mode) ? (uint64_t)s2.st_size : 0,
                                         s2.st_mtime, (s2.st_mode & 0111) && S_ISREG(s2.st_mode));
            if (i != NONE) {
                if (kind == K_DIR) scan_folder(S, i, job_dst);
                if (ncopied == copied_cap) { copied_cap = copied_cap ? copied_cap * 2 : 16; copied = realloc(copied, (size_t)copied_cap * sizeof *copied); }
                copied[ncopied++] = i;
                changed = 1;
            }
        }
    } else copy_fail++;

    start_job();
    if (job_pid <= 0 && job_at >= njobs) {     /* all done */
        if (ncopied) {
            Op *o = push_op(U_COPY, ncopied);
            memcpy(o->id, copied, (size_t)ncopied * sizeof *copied);
            char what[PATH_MAX];
            plural(what, sizeof what, ncopied, copied[0]);
            if (copy_fail) sayf("Copied %s; %d couldn't be copied   Ctrl+Z: undo", what, copy_fail);
            else sayf("Copied %s into %s   Ctrl+Z: undo", what, nm(T->n[copied[0]].parent));
        } else if (copy_fail) say("Couldn't copy that");
        njobs = job_at = ncopied = copy_fail = 0;
    }
    return changed;
}

/* ---- undo -------------------------------------------------------------------- */

int ops_undo(void)
{
    if (ops_copying()) { say("Wait for the copy to finish"); return 0; }
    if (!nundo) { say("Nothing to undo"); return 0; }
    Op *o = &undo[--nundo];
    int changed = 0, failed = 0;
    char path[PATH_MAX], dir[PATH_MAX], td[PATH_MAX], from[PATH_MAX];
    switch (o->kind) {
    case U_MOVE:
        for (int k = o->n - 1; k >= 0; k--)
            if (tree_alive(T, o->id[k]) && tree_alive(T, o->from[k]) && move_one(o->id[k], o->from[k], 1)) changed = 1;
            else failed++;
        if (changed) sayf("Moved %s back", o->n == 1 ? tree_name(T, o->id[0]) : "them");
        break;
    case U_TRASH:
        trash_dir(td, sizeof td);
        for (int k = 0; k < o->n; k++) {
            uint32_t i = o->id[k], p = o->from[k];
            if (!o->name[k][0] || !tree_alive(T, p) || tree_path(T, p, dir, sizeof dir) ||
                join(path, sizeof path, dir, tree_name(T, i)) || exists(path)) { failed++; continue; }
            snprintf(from, sizeof from, "%s/files/%s", td, o->name[k]);
            if (rename(from, path) != 0) { failed++; continue; }
            snprintf(from, sizeof from, "%s/info/%s.trashinfo", td, o->name[k]);
            unlink(from);
            tree_restore(T, i, p);
            changed = 1;
        }
        if (changed) sayf("Took %s back out of the Trash", o->n == 1 ? tree_name(T, o->id[0]) : "them");
        break;
    case U_RENAME: {
        uint32_t i = o->id[0];
        if (!tree_alive(T, i) || tree_path(T, i, from, sizeof from) ||
            tree_path(T, T->n[i].parent, dir, sizeof dir) || join(path, sizeof path, dir, o->name[0]) ||
            (strcasecmp(o->name[0], tree_name(T, i)) && exists(path)) || rename(from, path) != 0) { failed++; break; }
        tree_rename(T, i, o->name[0]);
        sayf("Renamed back to %s", o->name[0]);
        changed = 1;
        break;
    }
    case U_NEWDIR: {
        uint32_t i = o->id[0];
        if (!tree_alive(T, i) || tree_path(T, i, path, sizeof path) || rmdir(path) != 0) {
            say("The new folder isn't empty any more: left it"); break;
        }
        tree_remove(T, i);
        say("Removed the new folder");
        changed = 1;
        break;
    }
    case U_COPY: {                             /* the copies go to the Trash */
        int n = 0;
        for (int k = 0; k < o->n; k++) {
            uint32_t i = o->id[k];
            if (!tree_alive(T, i) || tree_path(T, i, path, sizeof path)) continue;
            char *tn = trash_path(path);
            if (!tn) { failed++; continue; }
            free(tn);
            tree_remove(T, i);
            n++;
        }
        if (n) { sayf("Put the %d cop%s in the Trash", n, n == 1 ? "y" : "ies"); changed = 1; }
        break;
    }
    }
    if (failed && !changed) say("Couldn't undo that: things have changed since");
    drop_op(o);
    return changed;
}

/* ---- live updates: re-read one folder and fix the picture -------------------- */

typedef struct { char *name; struct stat st; int seen; } Disk;

static int cmp_disk(const void *a, const void *b) { return strcmp(((const Disk *)a)->name, ((const Disk *)b)->name); }

int ops_resync(uint32_t dir)
{
    if (dir == NONE || !tree_alive(T, dir) || T->n[dir].kind != K_DIR || !T->n[dir].scanned) return 0;
    char path[PATH_MAX];
    if (tree_path(T, dir, path, sizeof path)) return 0;
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return 0;
    DIR *d = fdopendir(fd);
    if (!d) { close(fd); return 0; }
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
    qsort(e, n, sizeof *e, cmp_disk);

    int changed = 0;
    for (uint32_t c = T->n[dir].first, next; c != NONE; c = next) {
        next = T->n[c].next;
        Disk key = {(char *)tree_name(T, c), {0}, 0};
        Disk *f = n ? bsearch(&key, e, n, sizeof *e, cmp_disk) : NULL;
        Node *k = &T->n[c];
        if (k->ghost) continue;                  /* the file about to be saved */
        int isdir = f && S_ISDIR(f->st.st_mode);
        if (!f || isdir != (k->kind == K_DIR)) { tree_remove(T, c); changed = 1; continue; }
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

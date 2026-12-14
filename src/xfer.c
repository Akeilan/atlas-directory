#define _GNU_SOURCE
#include "xfer.h"
#include "trash.h"
#include <SDL.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* what a copy's permissions should be. Out of an archive, gvfs says everything
 * is read-only for you alone: that's its way of saying the archive can't be
 * changed, not how the files were meant to be, so the copy gets the usual
 * ones (keeping programs runnable) */
static mode_t mode_for(const char *src, mode_t m)
{
    if (!strstr(src, "/gvfs/archive:")) return m & 07777;
    static mode_t mask = (mode_t)-1;
    if (mask == (mode_t)-1) {                   /* read, not set: setting it would touch other threads */
        mask = 022;
        FILE *f = fopen("/proc/self/status", "r");
        char l[128];
        unsigned u;
        while (f && fgets(l, sizeof l, f)) if (sscanf(l, "Umask: %o", &u) == 1) { mask = (mode_t)u; break; }
        if (f) fclose(f);
    }
    return (S_ISDIR(m) || (m & 0111) ? 0777 : 0666) & ~mask;
}

typedef struct Job {
    int kind, undo, n, nr, dead;
    char **src, **dst, **name, **rname, **rpath;
    struct Job *next;
} Job;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int paused;
static Job *head, *tail;
static XferState st;                    /* guarded by mu */
static int answer, answer_all, stop;    /* guarded by mu (stop also read without it) */
static XferDone *done_head[64];
static int ndone;
static unsigned wake_ev;
static pthread_t thr;
static int started;

/* this job's */
static XferDone *cur;
static int all_file, all_dir;           /* "the same for all the rest" */

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void poke(void)
{
    SDL_Event e = {0};
    e.type = wake_ev;
    SDL_PushEvent(&e);
}

static char **dupv(char *const *v, int n, int one)
{
    if (!v) return NULL;
    char **o = calloc((size_t)n + 1, sizeof *o);
    for (int k = 0; k < n; k++) { const char *s = v[one ? 0 : k]; o[k] = s ? strdup(s) : NULL; }
    return o;
}

void xfer_start(int kind, char *const *src, int n, char *const *dst, int ndst, char *const *name, int undo,
                char *const *rname, char *const *rpath, int nr)
{
    if (n <= 0 && nr <= 0) return;
    Job *j = calloc(1, sizeof *j);
    j->kind = kind; j->undo = undo; j->n = n; j->nr = nr;
    j->src = dupv(src, n, 0);
    j->dst = dst ? dupv(dst, n, ndst == 1) : NULL;
    j->name = name ? dupv(name, n, 0) : NULL;
    j->rname = dupv(rname, nr, 0); j->rpath = dupv(rpath, nr, 0);
    pthread_mutex_lock(&mu);
    if (tail) tail->next = j; else head = j;
    tail = j;
    st.queued++;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}

void xfer_state(XferState *out) { pthread_mutex_lock(&mu); *out = st; pthread_mutex_unlock(&mu); }

void xfer_answer(int ans, int for_all)
{
    pthread_mutex_lock(&mu);
    answer = ans; answer_all = for_all;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}

void xfer_cancel(void)
{
    pthread_mutex_lock(&mu);
    stop = 1; paused = 0; st.paused = 0;
    for (Job *j = head; j; j = j->next) j->dead = 1;        /* and what's waiting */
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}

int xfer_busy(void)
{
    pthread_mutex_lock(&mu);
    int b = st.busy || head || ndone;
    pthread_mutex_unlock(&mu);
    return b;
}

XferDone *xfer_take(void)
{
    pthread_mutex_lock(&mu);
    XferDone *d = NULL;
    if (ndone) { d = done_head[0]; memmove(done_head, done_head + 1, (size_t)--ndone * sizeof *done_head); }
    pthread_mutex_unlock(&mu);
    return d;
}

static void freev(char **v, int n) { if (!v) return; for (int k = 0; k < n; k++) free(v[k]); free(v); }

void xfer_free(XferDone *d)
{
    if (!d) return;
    freev(d->made, d->n); freev(d->orig, d->n);
    freev(d->rep_name, d->nrep); freev(d->rep_path, d->nrep);
    freev(d->dirs, d->ndirs);
    free(d);
}

/* ---- the record of what happened ---------------------------------------------------- */

static void push2(char ***a, char ***b, int *n, const char *x, const char *y)
{
    *a = realloc(*a, (size_t)(*n + 1) * sizeof **a);
    *b = realloc(*b, (size_t)(*n + 1) * sizeof **b);
    (*a)[*n] = strdup(x); (*b)[*n] = strdup(y ? y : "");
    (*n)++;
}

static void note_dir(const char *d)
{
    for (int k = 0; k < cur->ndirs; k++) if (!strcmp(cur->dirs[k], d)) return;
    cur->dirs = realloc(cur->dirs, (size_t)(cur->ndirs + 1) * sizeof *cur->dirs);
    cur->dirs[cur->ndirs++] = strdup(d);
}

static void fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void fail(const char *fmt, ...)
{
    cur->failed++;
    if (cur->err[0]) return;                     /* the first says enough */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cur->err, sizeof cur->err, fmt, ap);
    va_end(ap);
}

static const char *base_of(const char *p) { const char *s = strrchr(p, '/'); return s && s[1] ? s + 1 : p; }

static void parent_of(const char *p, char *out, size_t len)
{
    snprintf(out, len, "%s", p);
    char *s = strrchr(out, '/');
    if (s && s != out) *s = 0; else if (s) s[1] = 0;
}

static int join(char *out, size_t len, const char *dir, const char *name)
{
    return snprintf(out, len, "%s/%s", strcmp(dir, "/") ? dir : "", name) >= (int)len;
}

static int stopped(void) { return __atomic_load_n(&stop, __ATOMIC_RELAXED); }

/* paused: wait here (between pieces of a file) until it goes on or stops */
static int hold(void)
{
    if (__atomic_load_n(&paused, __ATOMIC_RELAXED)) {
        pthread_mutex_lock(&mu);
        while (paused && !stop) pthread_cond_wait(&cv, &mu);
        pthread_mutex_unlock(&mu);
    }
    return stopped();
}

void xfer_pause(int on)
{
    pthread_mutex_lock(&mu);
    paused = on; st.paused = on;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}

static void add_bytes(uint64_t b)
{
    pthread_mutex_lock(&mu);
    st.bytes_done += b;
    pthread_mutex_unlock(&mu);
}

static void on_file(const char *name)
{
    pthread_mutex_lock(&mu);
    snprintf(st.now, sizeof st.now, "%s", name);
    st.files_done++;
    pthread_mutex_unlock(&mu);
}

/* ---- measuring first, for the progress ---------------------------------------------- */

static void measure(int dfd, const char *name, uint64_t *bytes, uint32_t *files)
{
    struct stat s;
    if (hold() || fstatat(dfd, name, &s, AT_SYMLINK_NOFOLLOW) != 0) return;
    (*files)++;
    if (!S_ISDIR(s.st_mode)) { if (S_ISREG(s.st_mode)) *bytes += (uint64_t)s.st_size; return; }
    int fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return;
    DIR *d = fdopendir(fd);
    if (!d) { close(fd); return; }
    struct dirent *e;
    while ((e = readdir(d)))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) measure(fd, e->d_name, bytes, files);
    closedir(d);
}

/* ---- removing (a move's originals, what a cancelled copy left, the Trash) ----------- */

static int remove_at(int dfd, const char *name, int count)
{
    struct stat s;
    if (fstatat(dfd, name, &s, AT_SYMLINK_NOFOLLOW) != 0) return errno == ENOENT ? 0 : -1;
    int bad = 0;
    if (S_ISDIR(s.st_mode)) {
        int fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) return -1;
        DIR *d = fdopendir(fd);
        if (!d) { close(fd); return -1; }
        struct dirent *e;
        while ((e = readdir(d)))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && remove_at(fd, e->d_name, count)) bad = 1;
        closedir(d);
        if (!bad && unlinkat(dfd, name, AT_REMOVEDIR) != 0) bad = 1;
    } else if (unlinkat(dfd, name, 0) != 0) bad = 1;
    if (count) on_file(name);
    return bad ? -1 : 0;
}

static int remove_tree(const char *path, int count)
{
    if (path[0] != '/' || !path[1]) return -1;   /* never the root */
    char dir[PATH_MAX];
    parent_of(path, dir, sizeof dir);
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return -1;
    int r = remove_at(fd, base_of(path), count);
    close(fd);
    return r;
}

/* ---- copying ------------------------------------------------------------------------- */

static int copy_file(const char *src, const char *dst, const struct stat *s)
{
    int in = open(src, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (in < 0) { fail("Couldn't read %s: %s", base_of(src), strerror(errno)); return -1; }
    pthread_mutex_lock(&mu);
    parent_of(dst, st.at, sizeof st.at);
    pthread_mutex_unlock(&mu);
    int out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (out < 0) { fail("Couldn't write %s: %s", base_of(dst), strerror(errno)); close(in); return -1; }
    posix_fadvise(in, 0, 0, POSIX_FADV_SEQUENTIAL);
    static char *buf;
    if (!buf) buf = malloc(1 << 20);
    off_t at = 0, flushed = 0;
    int fast = 1, r = 0;
    for (;;) {
        if (hold()) { r = 1; break; }
        ssize_t n = -1;
        if (fast) {
            n = copy_file_range(in, NULL, out, NULL, 1 << 20, 0);
            if (n < 0 && (errno == EXDEV || errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP || errno == EBADF)) {
                fast = 0; continue;
            }
        } else {
            n = read(in, buf, 1 << 20);
            for (ssize_t w = 0, k; n > 0 && w < n; w += k)
                if ((k = write(out, buf + w, (size_t)(n - w))) < 0) { n = -1; break; }
        }
        if (n < 0) { if (errno == EINTR) continue; fail("Couldn't copy %s: %s", base_of(src), strerror(errno)); r = -1; break; }
        if (n == 0) break;
        at += n;
        add_bytes((uint64_t)n);
        if (at - flushed >= (16 << 20)) {        /* keep the progress honest on slow drives */
            sync_file_range(out, flushed, at - flushed, SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER);
            flushed = at;
        }
    }
    close(in);
    if (r == 0) {
        if (fchown(out, s->st_uid, s->st_gid)) { /* only root may give files away; fine */ }
        fchmod(out, mode_for(src, s->st_mode));
        struct timespec t[2] = {s->st_atim, s->st_mtim};
        futimens(out, t);
    }
    if (close(out) != 0 && r == 0) { fail("Couldn't finish %s: %s", base_of(dst), strerror(errno)); r = -1; }
    if (r) unlink(dst);
    return r;
}

/* dst doesn't exist: make it a copy of src. 0 done, -1 failed, 1 stopped */
static int copy_new(const char *src, const char *dst)
{
    struct stat s;
    if (lstat(src, &s) != 0) { fail("Couldn't read %s: %s", base_of(src), strerror(errno)); return -1; }
    on_file(base_of(src));
    if (S_ISREG(s.st_mode)) return copy_file(src, dst, &s);
    if (S_ISLNK(s.st_mode)) {
        char to[PATH_MAX];
        ssize_t l = readlink(src, to, sizeof to - 1);
        if (l < 0 || (to[l] = 0, symlink(to, dst) != 0)) { fail("Couldn't copy the link %s: %s", base_of(src), strerror(errno)); return -1; }
        struct timespec t[2] = {s.st_atim, s.st_mtim};
        utimensat(AT_FDCWD, dst, t, AT_SYMLINK_NOFOLLOW);
        return 0;
    }
    if (S_ISFIFO(s.st_mode)) return mkfifo(dst, s.st_mode & 07777) ? (fail("Couldn't copy %s", base_of(src)), -1) : 0;
    if (!S_ISDIR(s.st_mode)) { fail("%s is a special file: not copied", base_of(src)); return -1; }
    if (mkdir(dst, 0700) != 0) { fail("Couldn't make %s: %s", base_of(dst), strerror(errno)); return -1; }
    DIR *d = opendir(src);
    if (!d) { fail("Couldn't read %s: %s", base_of(src), strerror(errno)); return -1; }
    struct dirent *e;
    int r = 0;
    char a[PATH_MAX], b[PATH_MAX];
    while (!r && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (join(a, sizeof a, src, e->d_name) || join(b, sizeof b, dst, e->d_name)) { fail("A name is too long"); r = -1; break; }
        r = copy_new(a, b);
    }
    closedir(d);
    if (chown(dst, s.st_uid, s.st_gid)) { /* as above */ }
    chmod(dst, mode_for(src, s.st_mode));
    struct timespec t[2] = {s.st_atim, s.st_mtim};
    utimensat(AT_FDCWD, dst, t, 0);
    return r;
}

/* ---- names taken --------------------------------------------------------------------- */

/* "name (copy).ext", "name (copy 2).ext", ... */
static int copy_name(const char *dir, const char *base, int is_dir, char *path, size_t plen)
{
    const char *dot = is_dir ? NULL : strrchr(base, '.');
    if (dot == base) dot = NULL;
    int stem = dot ? (int)(dot - base) : (int)strlen(base);
    char nm[NAME_MAX + 32];
    struct stat s;
    for (int k = 1; k < 1000; k++) {
        if (k == 1) snprintf(nm, sizeof nm, "%.*s (copy)%s", stem, base, dot ? dot : "");
        else snprintf(nm, sizeof nm, "%.*s (copy %d)%s", stem, base, k, dot ? dot : "");
        if (join(path, plen, dir, nm)) return -1;
        if (lstat(path, &s) != 0) return 0;
    }
    return -1;
}

static int ask(const char *dir, const char *name, const struct stat *nw, const struct stat *old, int undo)
{
    int folders = S_ISDIR(nw->st_mode) && S_ISDIR(old->st_mode);
    if (undo) return folders ? ANS_REPLACE : ANS_SKIP;     /* putting back: merge folders, never overwrite */
    int *all = folders ? &all_dir : &all_file;
    if (*all) return *all;
    pthread_mutex_lock(&mu);
    st.asking = 1; st.ask_folders = folders;
    snprintf(st.ask_name, sizeof st.ask_name, "%s", name);
    snprintf(st.ask_dir, sizeof st.ask_dir, "%s", dir);
    st.ask_new = *nw; st.ask_old = *old;
    answer = ANS_NONE;
    pthread_mutex_unlock(&mu);
    poke();
    pthread_mutex_lock(&mu);
    while (answer == ANS_NONE && !stop) pthread_cond_wait(&cv, &mu);
    int a = stop ? ANS_CANCEL : answer;
    if (a != ANS_CANCEL && answer_all) *all = a;
    st.asking = 0;
    pthread_mutex_unlock(&mu);
    if (a == ANS_CANCEL) __atomic_store_n(&stop, 1, __ATOMIC_RELAXED);
    poke();
    return a;
}

/* ---- one thing to its new place --------------------------------------------------------- */

static void item(int move, const char *src, const char *dir, const char *name, int top, int undo);

static void merge(int move, const char *src, const char *dst, int undo)
{
    DIR *d = opendir(src);
    if (!d) { fail("Couldn't read %s: %s", base_of(src), strerror(errno)); return; }
    char **names = NULL;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { names = realloc(names, (size_t)(n + 1) * sizeof *names); names[n++] = strdup(e->d_name); }
    closedir(d);
    char a[PATH_MAX];
    for (int k = 0; k < n; k++) {
        if (!stopped() && !join(a, sizeof a, src, names[k])) item(move, a, dst, names[k], 0, undo);
        free(names[k]);
    }
    free(names);
    if (move && !stopped()) rmdir(src);          /* only if everything left it */
}

static void item(int move, const char *src, const char *dir, const char *name, int top, int undo)
{
    struct stat s, ds, old;
    char dst[PATH_MAX], sdir[PATH_MAX];
    if (lstat(src, &s) != 0) { fail("%s isn't there any more", base_of(src)); return; }
    if (stat(dir, &ds) != 0) { fail("The folder %s isn't there any more", base_of(dir)); return; }
    if (join(dst, sizeof dst, dir, name)) { fail("A name is too long"); return; }
    parent_of(src, sdir, sizeof sdir);
    size_t sl = strlen(src);
    if (S_ISDIR(s.st_mode) && !strncmp(dst, src, sl) && dst[sl] == '/') { fail("Can't put a folder inside itself"); return; }
    if (!strcmp(src, dst)) {
        if (move) return;                        /* already there */
        if (copy_name(dir, name, S_ISDIR(s.st_mode), dst, sizeof dst)) { fail("No free name for a copy of %s", name); return; }
    } else if (lstat(dst, &old) == 0) {
        if (old.st_dev == s.st_dev && old.st_ino == s.st_ino) return;
        int a = ask(dir, name, &s, &old, undo);
        if (a == ANS_CANCEL) return;
        if (a == ANS_SKIP) { cur->skipped++; return; }
        if (a == ANS_BOTH && copy_name(dir, name, S_ISDIR(s.st_mode), dst, sizeof dst)) { fail("No free name for %s", name); return; }
        if (a == ANS_REPLACE) {
            if (S_ISDIR(s.st_mode) && S_ISDIR(old.st_mode)) { merge(move, src, dst, undo); note_dir(dst); return; }
            char *tn = trash_put(dst);           /* the one replaced goes to the Trash: Ctrl+Z brings it back */
            if (!tn) { fail("Couldn't move the old %s out of the way: %s", name, strerror(errno)); return; }
            if (tn[0]) push2(&cur->rep_name, &cur->rep_path, &cur->nrep, tn, dst);
            free(tn);
        }
    }
    if (move && s.st_dev == ds.st_dev) {          /* same drive: just its name changes */
        if (rename(src, dst) == 0) {
            if (top) trash_forget(src);
            on_file(base_of(src));
            push2(&cur->made, &cur->orig, &cur->n, dst, src);
            note_dir(sdir);
            return;
        }
        if (errno != EXDEV) { fail("Couldn't move %s: %s", base_of(src), strerror(errno)); return; }
    }
    int r = copy_new(src, dst);
    if (r) { remove_tree(dst, 0); return; }       /* stopped or failed: nothing half-made stays */
    push2(&cur->made, &cur->orig, &cur->n, dst, src);   /* where each came from: undo moves it back, redo copies it again */
    if (move) {
        if (remove_tree(src, 0)) fail("Copied %s, but couldn't remove the original", base_of(src));
        else if (top) trash_forget(src);
        note_dir(sdir);
    }
}

/* ---- the worker ------------------------------------------------------------------------- */

static void run(Job *j)
{
    cur = calloc(1, sizeof *cur);
    cur->kind = j->kind; cur->undo = j->undo;
    pthread_mutex_lock(&mu);
    if (!j->dead) stop = 0;                      /* a stop was for the jobs before */
    else stop = 1;
    pthread_mutex_unlock(&mu);
    all_file = all_dir = 0;
    uint64_t bytes = 0;
    uint32_t files = 0;
    pthread_mutex_lock(&mu);
    st.busy = 1; st.kind = j->kind; st.measuring = 1;
    st.bytes_done = st.bytes_total = 0; st.files_done = st.files_total = 0; st.rate = 0;
    st.now[0] = 0;
    snprintf(st.into, sizeof st.into, "%s", j->dst && j->n ? j->dst[0] : "");
    st.at[0] = 0;
    if (j->n) parent_of(j->src[0], st.from, sizeof st.from); else st.from[0] = 0;
    pthread_mutex_unlock(&mu);
    poke();

    /* what's to copy (a move on one drive only changes names: nothing to measure) */
    for (int k = 0; k < j->n && !stopped(); k++) {
        struct stat s, d;
        if (j->kind == X_MOVE && j->dst && lstat(j->src[k], &s) == 0 && stat(j->dst[k], &d) == 0 && s.st_dev == d.st_dev) { files++; continue; }
        char dir[PATH_MAX];
        parent_of(j->src[k], dir, sizeof dir);
        int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd >= 0) { measure(fd, base_of(j->src[k]), &bytes, &files); close(fd); }
    }
    pthread_mutex_lock(&mu);
    st.measuring = 0; st.bytes_total = bytes; st.files_total = files;
    pthread_mutex_unlock(&mu);

    for (int k = 0; k < j->n && !stopped(); k++) {
        if (j->kind == X_PURGE) {
            char dir[PATH_MAX];
            parent_of(j->src[k], dir, sizeof dir);
            if (remove_tree(j->src[k], 1)) fail("Couldn't delete all of %s", base_of(j->src[k]));
            else { trash_forget(j->src[k]); cur->n++; }
            note_dir(dir);
            continue;
        }
        const char *name = j->name && j->name[k] ? j->name[k] : base_of(j->src[k]);
        pthread_mutex_lock(&mu);
        snprintf(st.into, sizeof st.into, "%s", j->dst[k]);
        parent_of(j->src[k], st.from, sizeof st.from);
        pthread_mutex_unlock(&mu);
        item(j->kind == X_MOVE, j->src[k], j->dst[k], name, 1, j->undo);
        note_dir(j->dst[k]);
    }
    for (int k = 0; k < j->nr && !j->dead; k++)  /* undoing a replace: the old ones come back */
        if (!trash_take_back(j->rname[k], j->rpath[k])) {
            char dir[PATH_MAX];
            parent_of(j->rpath[k], dir, sizeof dir);
            note_dir(dir);
        }
    cur->cancelled = stopped();
    cur->done = 1;

    pthread_mutex_lock(&mu);
    if (ndone < 64) done_head[ndone++] = cur; else xfer_free(cur);
    cur = NULL;
    st.busy = 0; st.queued--;
    pthread_mutex_unlock(&mu);
    poke();
}

/* the speed, worked out now and then by whoever asks */
static void *rate_watch(void *arg)
{
    (void)arg;
    uint64_t last = 0;
    double lt = now_s();
    for (;;) {
        struct timespec ts = {0, 500 * 1000 * 1000};
        nanosleep(&ts, NULL);
        pthread_mutex_lock(&mu);
        double t = now_s();
        if (st.busy && !st.measuring) {
            double r = (double)(st.bytes_done - (st.bytes_done >= last ? last : 0)) / (t - lt);
            st.rate = st.rate > 0 ? st.rate * 0.7 + r * 0.3 : r;
            last = st.bytes_done;
            pthread_mutex_unlock(&mu);
            poke();
        } else { last = 0; st.rate = 0; pthread_mutex_unlock(&mu); }
        lt = t;
    }
    return NULL;
}

static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&mu);
        while (!head) pthread_cond_wait(&cv, &mu);
        Job *j = head;
        head = j->next;
        if (!head) tail = NULL;
        pthread_mutex_unlock(&mu);
        run(j);
        freev(j->src, j->n); freev(j->dst, j->n); freev(j->name, j->n);
        freev(j->rname, j->nr); freev(j->rpath, j->nr);
        free(j);
    }
    return NULL;
}

void xfer_init(unsigned wake)
{
    if (started) return;
    wake_ev = wake;
    pthread_t r;
    pthread_create(&thr, NULL, worker, NULL);
    pthread_detach(thr);
    pthread_create(&r, NULL, rate_watch, NULL);
    pthread_detach(r);
    started = 1;
}

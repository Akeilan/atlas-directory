/* slow.c: file checks on network drives that can't hang the window (see slow.h).
 *
 * Which drives are on the network comes from /proc/self/mountinfo, which the
 * kernel answers from memory: reading it never waits on a drive. A gvfs share
 * (/run/user/N/gvfs/smb-share:…) counts as a drive of its own. */
#define _GNU_SOURCE
#include "slow.h"
#include "log.h"
#include <SDL.h>
#include <glib.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WAIT_US     (1000 * 1000)      /* the longest the window waits for a drive */
#define TRUST_US    (2000 * 1000)      /* a drive that answered this recently is asked no more for now */

typedef struct { char *dir; size_t len; int shares; } Mount;   /* shares: gvfs, each folder in it a drive */
typedef struct { int hung, probing; gint64 answered; char name[256]; } Drive;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static Mount *mounts; static int nmounts;
static gint64 mounts_at = -1;
static char gvfs[PATH_MAX];
static GHashTable *drives;             /* drive key → Drive */
static unsigned wake;
static char note[512];

static int net_type(const char *t)
{
    static const char *net[] = {"cifs", "smb3", "smbfs", "nfs", "nfs4", "9p", "afs", "ceph", "glusterfs", "davfs",
                                "fuse.sshfs", "fuse.rclone", "fuse.s3fs", "fuse.davfs2", "fuse.curlftpfs", NULL};
    for (int k = 0; net[k]; k++) if (!strcmp(t, net[k])) return 1;
    return 0;
}

static void unescape(char *s)          /* mountinfo writes " " as \040 and so on */
{
    char *o = s;
    for (; *s; s++) {
        if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] >= '0' && s[2] <= '7' && s[3] >= '0' && s[3] <= '7') {
            *o++ = (char)((s[1] - '0') * 64 + (s[2] - '0') * 8 + (s[3] - '0'));
            s += 3;
        } else *o++ = *s;
    }
    *o = 0;
}

static void read_mounts(void)          /* under mu */
{
    gint64 now = g_get_monotonic_time();
    if (mounts_at >= 0 && now - mounts_at < 1000 * 1000) return;
    mounts_at = now;
    for (int k = 0; k < nmounts; k++) free(mounts[k].dir);
    nmounts = 0;
    FILE *f = fopen("/proc/self/mountinfo", "re");
    if (!f) return;
    char line[4096];
    while (fgets(line, sizeof line, f)) {
        char *sep = strstr(line, " - ");
        if (!sep) continue;
        char type[64] = "";
        sscanf(sep + 3, "%63s", type);
        int shares = !strcmp(type, "fuse.gvfsd-fuse");   /* shares, phones, cameras: all through gvfs */
        if (!net_type(type) && !shares) continue;
        char *save = NULL, *tok = strtok_r(line, " ", &save);
        for (int k = 0; tok && k < 4; k++) tok = strtok_r(NULL, " ", &save);   /* the 5th: where it's mounted */
        if (!tok) continue;
        unescape(tok);
        mounts = realloc(mounts, (size_t)(nmounts + 1) * sizeof *mounts);
        mounts[nmounts].dir = strdup(tok); mounts[nmounts].len = strlen(tok); mounts[nmounts].shares = shares;
        nmounts++;
    }
    fclose(f);
}

/* the drive a path is on, if it's a network one: its key (where it's mounted) into key */
static int drive_of(const char *path, char *key, size_t len)
{
    size_t g = strlen(gvfs);
    if (g && !strncmp(path, gvfs, g) && path[g] == '/' && path[g + 1] && strncmp(path + g + 1, "archive:", 8)) {
        const char *e = strchr(path + g + 1, '/');
        size_t n = e ? (size_t)(e - path) : strlen(path);
        if (n >= len) n = len - 1;
        memcpy(key, path, n); key[n] = 0;
        return 1;
    }
    pthread_mutex_lock(&mu);
    read_mounts();
    size_t best = 0;
    for (int k = 0; k < nmounts; k++) {
        size_t l = mounts[k].len;
        if (l > best && !strncmp(path, mounts[k].dir, l) && (path[l] == '/' || !path[l] || l == 1)) {
            if (mounts[k].shares) {              /* gvfs itself: only what's in a share counts, each its own */
                if (path[l] != '/' || !path[l + 1] || !strncmp(path + l + 1, "archive:", 8)) continue;
                const char *e = strchr(path + l + 1, '/');
                size_t n = e ? (size_t)(e - path) : strlen(path);
                if (n >= len) n = len - 1;
                memcpy(key, path, n); key[n] = 0;
            } else snprintf(key, len, "%s", mounts[k].dir);
            best = l;
        }
    }
    pthread_mutex_unlock(&mu);
    return best > 0;
}

static Drive *drive_get(const char *key)   /* under mu */
{
    if (!drives) drives = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    Drive *d = g_hash_table_lookup(drives, key);
    if (!d) {
        d = g_new0(Drive, 1);
        const char *b = strrchr(key, '/');
        b = b ? b + 1 : key;
        /* gvfs names: "smb-share:server=nas,share=music", "ftp:host=nas,port=21", "sftp:host=pi,user=me" */
        const char *srv = strstr(b, "server="), *hst = strstr(b, "host="), *shr = strstr(b, "share=");
        const char *who = srv ? srv + 7 : hst ? hst + 5 : NULL;
        if (who && shr)
            snprintf(d->name, sizeof d->name, "%.*s on %.*s", (int)strcspn(shr + 6, ","), shr + 6, (int)strcspn(who, ","), who);
        else if (who) snprintf(d->name, sizeof d->name, "%.*s", (int)strcspn(who, ","), who);
        else snprintf(d->name, sizeof d->name, "%s", *b ? b : key);   /* a mount: its folder's name */
        g_hash_table_insert(drives, g_strdup(key), d);
    }
    return d;
}

static void tell(const char *msg)
{
    pthread_mutex_lock(&mu);
    snprintf(note, sizeof note, "%s", msg);
    pthread_mutex_unlock(&mu);
    if (wake) { SDL_Event e = {.type = wake}; SDL_PushEvent(&e); }
}

/* ---- a call on a helper thread, waited for a second at most -------------------------- */

enum { OP_STAT, OP_LSTAT, OP_ACCESS, OP_REALPATH, OP_RENAME, OP_MKDIR, OP_RMDIR, OP_UNLINK, OP_SYMLINK, OP_READLINK, OP_FN };
typedef struct {
    int op, mode, ret, err, done, left;
    char path[PATH_MAX], path2[PATH_MAX], res[PATH_MAX];
    struct stat st;
    int (*fn)(void *); void *blob; size_t blen;   /* OP_FN: fn(blob), blob the helper's own copy */
} Call;

static void *call_run(void *arg)
{
    Call *c = arg;
    int r = -1;
    errno = 0;
    switch (c->op) {
    case OP_STAT:     r = stat(c->path, &c->st); break;
    case OP_LSTAT:    r = lstat(c->path, &c->st); break;
    case OP_ACCESS:   r = access(c->path, c->mode); break;
    case OP_REALPATH: r = realpath(c->path, c->res) ? 0 : -1; break;
    case OP_RENAME:   r = rename(c->path, c->path2); break;
    case OP_MKDIR:    r = mkdir(c->path, (mode_t)c->mode); break;
    case OP_RMDIR:    r = rmdir(c->path); break;
    case OP_UNLINK:   r = unlink(c->path); break;
    case OP_SYMLINK:  r = symlink(c->path2, c->path); break;
    case OP_READLINK: { ssize_t l = readlink(c->path, c->res, sizeof c->res - 1); if (l >= 0) c->res[l] = 0; r = (int)l; break; }
    case OP_FN:       r = c->fn(c->blob); break;
    }
    int err = errno;
    pthread_mutex_lock(&mu);
    c->ret = r; c->err = err; c->done = 1;
    int left = c->left;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
    if (left) { if (c->op == OP_FN) free(c->blob); free(c); }   /* nobody's waiting for it any more */
    return NULL;
}

static void *probe(void *arg)          /* a drive that stopped answering: wait for it, however long */
{
    char *key = arg, ask[PATH_MAX];
    struct stat st;
    static unsigned asked;
    for (;;) {             /* a name never there: the drive itself must say so (its own root may come from a cache) */
        snprintf(ask, sizeof ask, "%s/.atlas-probe-%d-%u", key, (int)getpid(), __atomic_add_fetch(&asked, 1, __ATOMIC_RELAXED));
        int r = stat(ask, &st);
        if (r == 0 || (errno != ETIMEDOUT && errno != EINTR)) break;   /* it answered (even "no") */
        sleep(2);
    }
    pthread_mutex_lock(&mu);
    Drive *d = drive_get(key);
    d->hung = 0; d->probing = 0; d->answered = g_get_monotonic_time();
    char msg[400];
    snprintf(msg, sizeof msg, "%s answers again", d->name);
    pthread_mutex_unlock(&mu);
    tell(msg);
    g_free(key);
    return NULL;
}

static void went_quiet(const char *key)
{
    pthread_mutex_lock(&mu);
    Drive *d = drive_get(key);
    int was = d->hung, start = !d->probing;
    d->hung = 1; d->probing = 1;
    char name[256];
    snprintf(name, sizeof name, "%s", d->name);
    pthread_mutex_unlock(&mu);
    if (start) {
        pthread_t t;
        char *k = g_strdup(key);
        if (pthread_create(&t, NULL, probe, k) == 0) pthread_detach(t);
        else g_free(k);
    }
    if (!was) {
        char msg[400];
        snprintf(msg, sizeof msg, "%s isn't answering: Atlas leaves it be till it does", name);
        log_error("a network drive", "%s stopped answering for more than a second", name);
        tell(msg);
    }
}

/* -1 with errno ETIMEDOUT if the drive isn't answering; otherwise the call's own result */
static int timed(Call *c)
{
    char key[PATH_MAX];
    if (!drive_of(c->path, key, sizeof key)) {   /* this computer's own: the plain call */
        call_run(c);
        errno = c->err;
        return c->ret;
    }
    pthread_mutex_lock(&mu);
    Drive *d = drive_get(key);
    if (d->hung) { pthread_mutex_unlock(&mu); errno = ETIMEDOUT; return -1; }
    pthread_mutex_unlock(&mu);
    Call *h = malloc(sizeof *h);
    *h = *c;
    h->done = h->left = 0;
    if (c->op == OP_FN) { h->blob = malloc(c->blen ? c->blen : 1); memcpy(h->blob, c->blob, c->blen); }
    pthread_t t;
    if (pthread_create(&t, NULL, call_run, h)) {
        if (c->op == OP_FN) free(h->blob);
        free(h); call_run(c); errno = c->err; return c->ret;
    }
    pthread_detach(t);
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += (WAIT_US % 1000000) * 1000;
    until.tv_sec += WAIT_US / 1000000 + until.tv_nsec / 1000000000;
    until.tv_nsec %= 1000000000;
    pthread_mutex_lock(&mu);
    while (!h->done && pthread_cond_timedwait(&cv, &mu, &until) != ETIMEDOUT) {}
    if (!h->done) {                    /* still waiting on the drive: leave the helper to it */
        h->left = 1;
        pthread_mutex_unlock(&mu);
        went_quiet(key);
        errno = ETIMEDOUT;
        return -1;
    }
    drive_get(key)->answered = g_get_monotonic_time();
    pthread_mutex_unlock(&mu);
    c->ret = h->ret; c->err = h->err; c->st = h->st;
    memcpy(c->res, h->res, sizeof c->res);
    if (c->op == OP_FN) { memcpy(c->blob, h->blob, c->blen); free(h->blob); }
    free(h);
    errno = c->err;
    return c->ret;
}

static Call *call_new(int op, const char *path)
{
    Call *c = calloc(1, sizeof *c);
    c->op = op;
    snprintf(c->path, sizeof c->path, "%s", path);
    return c;
}

int safe_stat(const char *path, struct stat *st)
{
    Call *c = call_new(OP_STAT, path);
    int r = timed(c), e = errno;
    if (!r) *st = c->st;
    free(c);
    errno = e;
    return r;
}

int safe_lstat(const char *path, struct stat *st)
{
    Call *c = call_new(OP_LSTAT, path);
    int r = timed(c), e = errno;
    if (!r) *st = c->st;
    free(c);
    errno = e;
    return r;
}

int safe_access(const char *path, int mode)
{
    Call *c = call_new(OP_ACCESS, path);
    c->mode = mode;
    int r = timed(c), e = errno;
    free(c);
    errno = e;
    return r;
}

char *safe_realpath(const char *path, char *resolved)
{
    Call *c = call_new(OP_REALPATH, path);
    int r = timed(c), e = errno;
    if (!r) memcpy(resolved, c->res, PATH_MAX);
    free(c);
    errno = e;
    return r ? NULL : resolved;
}

static int simple(int op, const char *path, const char *path2, int mode)
{
    Call *c = call_new(op, path);
    if (path2) snprintf(c->path2, sizeof c->path2, "%s", path2);
    c->mode = mode;
    int r = timed(c), e = errno;
    free(c);
    errno = e;
    return r;
}

int slow_rename(const char *from, const char *to) { return simple(OP_RENAME, from, to, 0); }
int slow_mkdir(const char *path, mode_t mode) { return simple(OP_MKDIR, path, NULL, (int)mode); }
int slow_rmdir(const char *path) { return simple(OP_RMDIR, path, NULL, 0); }
int slow_unlink(const char *path) { return simple(OP_UNLINK, path, NULL, 0); }
int slow_symlink(const char *target, const char *path) { return simple(OP_SYMLINK, path, target, 0); }

ssize_t slow_readlink(const char *path, char *buf, size_t len)
{
    Call *c = call_new(OP_READLINK, path);
    int r = timed(c), e = errno;
    if (r >= 0) { snprintf(buf, len, "%s", c->res); r = (int)strlen(buf); }
    free(c);
    errno = e;
    return r;
}

int slow_call(const char *path, int (*fn)(void *), void *blob, size_t len)
{
    Call *c = call_new(OP_FN, path);
    c->fn = fn; c->blob = blob; c->blen = len;
    int r = timed(c), e = errno;
    free(c);
    errno = e;
    return r;
}

int safe_exists(const char *path) { struct stat st; return safe_stat(path, &st) == 0; }
int safe_is_dir(const char *path) { struct stat st; return safe_stat(path, &st) == 0 && S_ISDIR(st.st_mode); }

int slow_net(const char *path)
{
    char key[PATH_MAX];
    return path && drive_of(path, key, sizeof key);
}

int slow_ok(const char *path)
{
    char key[PATH_MAX];
    if (!path || !drive_of(path, key, sizeof key)) return 1;
    pthread_mutex_lock(&mu);
    Drive *d = drive_get(key);
    int hung = d->hung, fresh = g_get_monotonic_time() - d->answered < TRUST_US;
    pthread_mutex_unlock(&mu);
    if (hung) return 0;
    if (fresh) return 1;
    struct stat st;
    return !(safe_stat(path, &st) && errno == ETIMEDOUT);
}

int slow_note(char *out, size_t len)
{
    pthread_mutex_lock(&mu);
    int had = note[0] != 0;
    if (had) { snprintf(out, len, "%s", note); note[0] = 0; }
    pthread_mutex_unlock(&mu);
    return had;
}

void slow_init(unsigned wake_event)
{
    wake = wake_event;
    snprintf(gvfs, sizeof gvfs, "%s/gvfs", g_get_user_runtime_dir());
}

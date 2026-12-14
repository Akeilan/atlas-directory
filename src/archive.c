/* Atlas: archives.
 *
 * Opening one is gvfs's job: its archive backend (libarchive) shows the
 * archive as an ordinary read-only folder under $XDG_RUNTIME_DIR/gvfs, which
 * the scanner then reads like any other. Making one runs 7z or tar into a
 * hidden file beside where it goes, renamed into place once it's whole. */
#define _GNU_SOURCE
#include "archive.h"
#include <SDL2/SDL.h>
#include <gio/gio.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>

static unsigned wake_ev;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct Node_ { ArchiveJob j; struct Node_ *next; } Done;
static Done *done_head, *done_tail;

static const char *const EXTS[] = {   /* longest first, so ".tar.gz" wins over ".gz" */
    ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar.lz", ".tar.Z",
    ".zip", ".jar", ".7z", ".rar", ".tar", ".tgz", ".tbz2", ".tbz", ".txz", ".tzst",
    ".gz", ".bz2", ".xz", ".zst", ".deb", ".rpm", ".iso", ".cpio", ".cab", NULL };

void archive_init(unsigned wake) { wake_ev = wake; }

static const char *ext_of(const char *name)
{
    size_t l = strlen(name);
    for (int k = 0; EXTS[k]; k++) {
        size_t e = strlen(EXTS[k]);
        if (l > e && !strcasecmp(name + l - e, EXTS[k])) return name + l - e;
    }
    return NULL;
}

int archive_can_open(const char *name) { return ext_of(name) != NULL; }

const char *archive_ext(int fmt) { return fmt == AR_TXZ ? ".tar.xz" : fmt == AR_7Z ? ".7z" : ".zip"; }

void archive_stem(const char *name, char *out, size_t n)
{
    const char *e = ext_of(name);
    snprintf(out, n, "%.*s", e ? (int)(e - name) : (int)strlen(name), name);
}

static void finish(const ArchiveJob *j)
{
    Done *d = malloc(sizeof *d);
    d->j = *j; d->next = NULL;
    pthread_mutex_lock(&lock);
    if (done_tail) done_tail->next = d; else done_head = d;
    done_tail = d;
    pthread_mutex_unlock(&lock);
    SDL_Event ev = {.type = wake_ev};
    SDL_PushEvent(&ev);
}

int archive_poll(ArchiveJob *j)
{
    pthread_mutex_lock(&lock);
    Done *d = done_head;
    if (d) { done_head = d->next; if (!done_head) done_tail = NULL; }
    pthread_mutex_unlock(&lock);
    if (!d) return 0;
    *j = d->j;
    free(d);
    return 1;
}

static char *uri_for(const char *path)          /* archive://<the file's own uri, escaped twice> */
{
    GFile *f = g_file_new_for_path(path);
    char *fu = g_file_get_uri(f), *once = g_uri_escape_string(fu, NULL, FALSE), *esc = g_uri_escape_string(once, NULL, FALSE);
    char *u = g_strconcat("archive://", esc, "/", NULL);   /* the way gvfs keeps it: unmounting needs it just so */
    g_free(fu); g_free(once); g_free(esc); g_object_unref(f);
    return u;
}

static void first_line(const char *in, char *out, size_t n)   /* what went wrong, in a word or two */
{
    const char *s = in && *in ? in : "it didn't open";
    const char *c = strstr(s, ": ");
    if (c && strstr(s, "gio:") == s) s = c + 2;   /* "gio: archive://…: the reason" */
    c = strrchr(s, ':');
    if (c && c[1] == ' ' && strlen(c) > 3) s = c + 2;
    snprintf(out, n, "%.*s", (int)strcspn(s, "\n"), s);
}

typedef struct { uint32_t id; char *path; } MountArg;

/* gvfs's ordinary folder for an opened archive: an entry "archive:host=<its uri,
 * escaped twice>" in $XDG_RUNTIME_DIR/gvfs. Found by name: asking gvfs for it
 * from a thread can wait forever. */
static int fuse_dir(const char *path, char *out, size_t n)
{
    GFile *f = g_file_new_for_path(path);
    char *want = g_file_get_uri(f);
    g_object_unref(f);
    char *root = g_build_filename(g_get_user_runtime_dir(), "gvfs", NULL);
    int found = 0;
    for (int tries = 0; tries < 20 && !found; tries++) {   /* it can take a moment to show */
        GDir *d = g_dir_open(root, 0, NULL);
        const char *e;
        while (d && (e = g_dir_read_name(d)) && !found) {
            if (strncmp(e, "archive:host=", 13)) continue;
            char host[4096];
            snprintf(host, sizeof host, "%.*s", (int)strcspn(e + 13, ","), e + 13);
            char *once = g_uri_unescape_string(host, NULL), *twice = once ? g_uri_unescape_string(once, NULL) : NULL;
            if (twice && !strcmp(twice, want)) { snprintf(out, n, "%s/%s", root, e); found = 1; }
            g_free(once); g_free(twice);
        }
        if (d) g_dir_close(d);
        if (!found) g_usleep(100000);
    }
    g_free(root); g_free(want);
    return found;
}

static void *mount_job(void *arg)
{
    MountArg *a = arg;
    ArchiveJob j = {.kind = AJ_MOUNTED, .id = a->id};
    char *u = uri_for(a->path), *err = NULL;
    char *argv[] = {"gio", "mount", u, NULL};
    int st = 0;
    if (g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL, NULL, &err, &st, NULL) &&
        g_spawn_check_wait_status(st, NULL)) {
        if (fuse_dir(a->path, j.path, sizeof j.path)) j.ok = 1;
        else snprintf(j.err, sizeof j.err, "gvfs shows it nowhere");
    } else first_line(err, j.err, sizeof j.err);
    g_free(err); g_free(u); free(a->path); free(a);
    finish(&j);
    return NULL;
}

void archive_mount(uint32_t id, const char *path)
{
    MountArg *a = malloc(sizeof *a);
    a->id = id; a->path = strdup(path);
    pthread_t t;
    if (pthread_create(&t, NULL, mount_job, a) == 0) pthread_detach(t);
    else { free(a->path); free(a); }
}

void archive_unmount(const char *path)
{
    char *u = uri_for(path);
    char *argv[] = {"gio", "mount", "-u", u, NULL};
    g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                  NULL, NULL, NULL, NULL);
    g_free(u);
}

typedef struct { char **names; int n; char *dir, *out; int fmt; } MakeArg;

/* the made file into place under its name, never over another one: "Name (2).zip" and so on if
 * that's taken by now (two at once, or something new meanwhile). fin: the name it got. */
static int put_new(const char *tmp, const char *dir, const char *out, char *fin, size_t len)
{
    const char *ext = strstr(out, ".tar.");
    if (!ext) ext = strrchr(out, '.');
    if (!ext || ext == out) ext = out + strlen(out);
    for (int k = 1; k < 1000; k++) {
        if (k == 1) snprintf(fin, len, "%s/%s", dir, out);
        else snprintf(fin, len, "%s/%.*s (%d)%s", dir, (int)(ext - out), out, k, ext);
        if (renameat2(AT_FDCWD, tmp, AT_FDCWD, fin, RENAME_NOREPLACE) == 0) return 0;
        if (errno == EEXIST) continue;
        if (errno != EINVAL && errno != ENOSYS) return -1;
        if (link(tmp, fin) == 0) { unlink(tmp); return 0; }   /* drives without "no replace" */
        if (errno == EEXIST) continue;
        struct stat st;                                         /* no links either (FAT): look, then move */
        if (lstat(fin, &st) == 0) continue;
        return rename(tmp, fin);
    }
    errno = EEXIST;
    return -1;
}

static void *make_job(void *arg)
{
    MakeArg *a = arg;
    ArchiveJob j = {.kind = AJ_MADE};
    char tmp[4096], fin[4096];
    static int seq;                                  /* hidden till it's whole; each job its own */
    snprintf(tmp, sizeof tmp, "%s/.%s.%d-%d.part", a->dir, a->out, (int)getpid(), __atomic_add_fetch(&seq, 1, __ATOMIC_RELAXED));
    snprintf(fin, sizeof fin, "%s/%s", a->dir, a->out);
    char **argv = calloc((size_t)a->n + 10, sizeof *argv);
    int k = 0;
    if (a->fmt == AR_TXZ) { argv[k++] = "tar"; argv[k++] = "-cJf"; argv[k++] = tmp; argv[k++] = "--"; }
    else {
        argv[k++] = "7z"; argv[k++] = "a"; argv[k++] = a->fmt == AR_7Z ? "-t7z" : "-tzip";
        argv[k++] = "-bd"; argv[k++] = "-y"; argv[k++] = tmp; argv[k++] = "--";
    }
    for (int i = 0; i < a->n; i++) argv[k++] = a->names[i];
    char *err = NULL, *out = NULL;
    int st = 0;
    unlink(tmp);
    if (g_spawn_sync(a->dir, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &out, &err, &st, NULL) &&
        g_spawn_check_wait_status(st, NULL) && put_new(tmp, a->dir, a->out, fin, sizeof fin) == 0) j.ok = 1;
    else {
        unlink(tmp);
        const char *why = err && *err ? err : out;   /* 7z says what's wrong on stdout */
        const char *e = why ? strstr(why, "ERROR") : NULL;
        first_line(e ? e : why, j.err, sizeof j.err);
    }
    snprintf(j.path, sizeof j.path, "%s", fin);
    g_free(err); g_free(out); free(argv);
    for (int i = 0; i < a->n; i++) free(a->names[i]);
    free(a->names); free(a->dir); free(a->out); free(a);
    finish(&j);
    return NULL;
}

void archive_compress(char *const *names, int n, const char *dir, const char *out, int fmt)
{
    MakeArg *a = malloc(sizeof *a);
    a->names = calloc((size_t)n, sizeof *a->names);
    for (int i = 0; i < n; i++) a->names[i] = strdup(names[i]);
    a->n = n; a->dir = strdup(dir); a->out = strdup(out); a->fmt = fmt;
    pthread_t t;
    if (pthread_create(&t, NULL, make_job, a) == 0) pthread_detach(t);
}

#define _GNU_SOURCE
#include "scan.h"
#include <SDL2/SDL.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct Work { struct Work *next; uint32_t dir; dev_t dev; char path[]; } Work;

typedef struct { char *name; uint64_t size; int64_t mtime; uint8_t kind, exec; } Entry;

typedef struct Result {
    struct Result *next;
    uint32_t dir;
    char *path;
    uint8_t other_fs, failed;  /* failed: it couldn't be opened (gone, or renamed meanwhile) */
    dev_t dev;
    size_t n;
    Entry *e;
    char *pool;            /* all entry names, one allocation */
} Result;

struct Scanner {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    Work *todo, *todo_tail;
    Result *done, *done_tail;
    int stop, working;
    unsigned wake;
    int shallow;                   /* the network's: a folder's subfolders aren't read till they're opened */
};

static Scanner *net_reader;
static int (*on_net)(const char *path);

static void push_work(Scanner *s, uint32_t dir, dev_t dev, const char *path)
{
    size_t len = strlen(path) + 1;
    Work *w = malloc(sizeof *w + len);
    w->next = NULL; w->dir = dir; w->dev = dev;
    memcpy(w->path, path, len);
    if (s->todo_tail) s->todo_tail->next = w; else s->todo = w;
    s->todo_tail = w;
}

static int cmp_entry(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    if ((x->kind == K_DIR) != (y->kind == K_DIR)) return x->kind == K_DIR ? 1 : -1;
    return strcasecmp(x->name, y->name);
}

static Result *read_folder(Scanner *s, Work *w)
{
    Result *r = calloc(1, sizeof *r);
    r->dir = w->dir;
    r->dev = w->dev;
    r->path = strdup(w->path);
    int fd = open(w->path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) { r->failed = errno == ENOENT || errno == ENOTDIR; return r; }
    struct stat st;
    if (fstat(fd, &st) == 0 && st.st_dev != w->dev) {   /* another drive or /proc: leave it */
        r->other_fs = 1;
        close(fd);
        return r;
    }
    DIR *d = fdopendir(fd);
    if (!d) { close(fd); return r; }
    size_t cap = 64, pool_cap = 4096, pool_len = 0;
    r->e = malloc(cap * sizeof *r->e);
    r->pool = malloc(pool_cap);
    struct dirent *de;
    while ((de = readdir(d))) {
        const char *nm = de->d_name;
        if (nm[0] == '.' && (!nm[1] || (nm[1] == '.' && !nm[2]))) continue;
        if (fstatat(fd, nm, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;
        if (r->n == cap) { cap *= 2; r->e = realloc(r->e, cap * sizeof *r->e); }
        size_t len = strlen(nm) + 1;
        if (pool_len + len > pool_cap) {
            while (pool_len + len > pool_cap) pool_cap *= 2;
            char *np = realloc(r->pool, pool_cap);
            for (size_t i = 0; i < r->n; i++) r->e[i].name = np + (r->e[i].name - r->pool);
            r->pool = np;
        }
        memcpy(r->pool + pool_len, nm, len);
        Entry *e = &r->e[r->n++];
        e->name = r->pool + pool_len;
        pool_len += len;
        e->kind = S_ISDIR(st.st_mode) ? K_DIR : S_ISREG(st.st_mode) ? K_FILE : S_ISLNK(st.st_mode) ? K_LINK : K_OTHER;
        e->size = S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0;
        e->mtime = st.st_mtime;
        e->exec = (st.st_mode & 0111) && S_ISREG(st.st_mode);
    }
    closedir(d);
    qsort(r->e, r->n, sizeof *r->e, cmp_entry);   /* files first, then folders, by name */
    return r;
}

static void *thread_main(void *arg)
{
    Scanner *s = arg;
    pthread_mutex_lock(&s->lock);
    for (;;) {
        while (!s->todo && !s->stop) pthread_cond_wait(&s->cond, &s->lock);
        if (s->stop) break;
        Work *w = s->todo;
        s->todo = w->next;
        if (!s->todo) s->todo_tail = NULL;
        s->working = 1;
        pthread_mutex_unlock(&s->lock);

        Result *r = read_folder(s, w);
        free(w);

        pthread_mutex_lock(&s->lock);
        int was_empty = s->done == NULL;
        if (s->done_tail) s->done_tail->next = r; else s->done = r;
        s->done_tail = r;
        s->working = 0;
        if (was_empty) {               /* wake the main thread once per batch */
            SDL_Event ev = { .type = s->wake };
            SDL_PushEvent(&ev);
        }
    }
    pthread_mutex_unlock(&s->lock);
    return NULL;
}

Scanner *scan_start(Tree *t, const char *root, unsigned wake_event)
{
    Scanner *s = calloc(1, sizeof *s);
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->cond, NULL);
    s->wake = wake_event;
    pthread_create(&s->thread, NULL, thread_main, s);
    scan_add_root(s, t, root);
    return s;
}

Scanner *scan_start_net(unsigned wake_event, int (*is_net)(const char *path))
{
    Scanner *s = calloc(1, sizeof *s);
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->cond, NULL);
    s->wake = wake_event;
    s->shallow = 1;
    pthread_create(&s->thread, NULL, thread_main, s);
    net_reader = s; on_net = is_net;
    return s;
}

uint32_t scan_add_root(Scanner *s, Tree *t, const char *path)
{
    if (net_reader && s != net_reader && on_net(path)) {
        uint32_t r = scan_add_root(net_reader, t, path);
        if (r != NONE) t->n[r].net = 1;
        return r;
    }
    struct stat st;
    if (stat(path, &st) != 0) memset(&st, 0, sizeof st);
    uint32_t r = tree_add(t, NONE, path, K_DIR, 0, st.st_mtime, 0);
    if (r == NONE) return NONE;
    tree_add_root(t, r);
    pthread_mutex_lock(&s->lock);
    push_work(s, r, st.st_dev, path);
    pthread_cond_signal(&s->cond);
    pthread_mutex_unlock(&s->lock);
    return r;
}

uint32_t scan_merge(Scanner *s, Tree *t)
{
    pthread_mutex_lock(&s->lock);
    Result *list = s->done;
    s->done = s->done_tail = NULL;
    pthread_mutex_unlock(&s->lock);

    uint32_t added = 0;
    char path[4096];
    while (list) {
        Result *r = list;
        list = r->next;
        char now_at[4096];                       /* where it is now: renamed or moved since it was asked for? */
        int moved = r->dir < t->count && tree_alive(t, r->dir) && !tree_path(t, r->dir, now_at, sizeof now_at) &&
                    strcmp(now_at, r->path);
        if (moved) {
            free(r->path);
            r->path = strdup(now_at);
            if (r->failed) {                     /* read it again, there */
                pthread_mutex_lock(&s->lock);
                push_work(s, r->dir, r->dev, r->path);
                pthread_cond_signal(&s->cond);
                pthread_mutex_unlock(&s->lock);
                free(r->e); free(r->pool); free(r->path); free(r);
                continue;
            }
        }
        Node *dir = &t->n[r->dir];
        dir->scanned = 1;
        dir->other_fs = r->other_fs;
        size_t base = strlen(r->path);
        pthread_mutex_lock(&s->lock);
        for (size_t i = 0; i < r->n; i++) {
            Entry *e = &r->e[i];
            uint32_t id = tree_add(t, r->dir, e->name, e->kind, e->size, e->mtime, e->exec);
            if (id == NONE) break;
            added++;
            if (e->kind == K_DIR && !s->shallow && base + strlen(e->name) + 2 < sizeof path) {
                memcpy(path, r->path, base);
                size_t p = base;
                if (p == 0 || path[p - 1] != '/') path[p++] = '/';
                strcpy(path + p, e->name);
                push_work(s, id, r->dev, path);
            }
        }
        pthread_cond_signal(&s->cond);
        pthread_mutex_unlock(&s->lock);
        free(r->e); free(r->pool); free(r->path); free(r);
    }
    return added;
}

int scan_busy(Scanner *s)
{
    pthread_mutex_lock(&s->lock);
    int busy = s->todo || s->done || s->working;
    pthread_mutex_unlock(&s->lock);
    return busy;
}

void scan_stop(Scanner *s)
{
    pthread_mutex_lock(&s->lock);
    s->stop = 1;
    pthread_cond_signal(&s->cond);
    pthread_mutex_unlock(&s->lock);
    pthread_join(s->thread, NULL);
}

/* read one more folder later on (made, copied or moved in after the scan) */
void scan_folder(Scanner *s, uint32_t dir, const char *path)
{
    if (net_reader && s != net_reader && on_net(path)) s = net_reader;
    struct stat st;
    if (stat(path, &st) != 0) return;
    pthread_mutex_lock(&s->lock);
    push_work(s, dir, st.st_dev, path);
    pthread_cond_signal(&s->cond);
    pthread_mutex_unlock(&s->lock);
}

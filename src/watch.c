#define _GNU_SOURCE
#include "watch.h"
#include "slow.h"
#include <SDL2/SDL.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

/* One inotify watch per folder on screen (the ones whose files you can see).
 * A thread reads the events and wakes the main thread, which re-reads those
 * folders a moment later. */

#define MASK (IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ONLYDIR | IN_DONT_FOLLOW)

static int fd = -1;
static unsigned wake;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t *node, *wdv;          /* watched folders and their watch ids, sorted by node */
static uint32_t nw, capw;
static int *fired;                    /* watch ids with events, not yet taken */
static int nfired, capfired;

static void *reader(void *arg)
{
    (void)arg;
    char buf[64 * 1024] __attribute__((aligned(__alignof__(struct inotify_event))));
    for (;;) {
        ssize_t len = read(fd, buf, sizeof buf);
        if (len <= 0) { if (len < 0) SDL_Delay(100); continue; }
        pthread_mutex_lock(&lock);
        int was = nfired;
        for (char *p = buf; p < buf + len;) {
            struct inotify_event *ev = (struct inotify_event *)p;
            p += sizeof *ev + ev->len;
            if (ev->wd < 0) continue;
            int dup = 0;
            for (int k = 0; k < nfired; k++) if (fired[k] == ev->wd) { dup = 1; break; }
            if (dup) continue;
            if (nfired == capfired) { capfired = capfired ? capfired * 2 : 64; fired = realloc(fired, (size_t)capfired * sizeof *fired); }
            fired[nfired++] = ev->wd;
        }
        int now = nfired;
        pthread_mutex_unlock(&lock);
        if (now > was) { SDL_Event e = {.type = wake}; SDL_PushEvent(&e); }
    }
    return NULL;
}

int watch_init(unsigned wake_event)
{
    wake = wake_event;
    fd = inotify_init1(IN_CLOEXEC);
    if (fd < 0) return -1;
    pthread_t th;
    if (pthread_create(&th, NULL, reader, NULL)) return -1;
    pthread_detach(th);
    return 0;
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

void watch_set(Tree *t, const uint32_t *dirs, uint32_t n)
{
    if (fd < 0) return;
    uint32_t *want = malloc((n ? n : 1) * sizeof *want);
    memcpy(want, dirs, n * sizeof *want);
    qsort(want, n, sizeof *want, cmp_u32);

    uint32_t *nn = malloc((n + nw + 1) * sizeof *nn), *nwd = malloc((n + nw + 1) * sizeof *nwd), m = 0;
    uint32_t a = 0, b = 0;
    char path[PATH_MAX];
    pthread_mutex_lock(&lock);
    while (a < nw || b < n) {
        if (b < n && b > 0 && want[b] == want[b - 1]) { b++; continue; }
        if (b >= n || (a < nw && node[a] < want[b])) {          /* no longer on screen */
            inotify_rm_watch(fd, (int)wdv[a]);
            a++;
        } else if (a >= nw || want[b] < node[a]) {              /* newly on screen */
            if (!tree_path(t, want[b], path, sizeof path) && !slow_net(path)) {   /* network drives: no news from them, and a hung one would hang this */
                int wd = inotify_add_watch(fd, path, MASK);
                if (wd >= 0) { nn[m] = want[b]; nwd[m] = (uint32_t)wd; m++; }
            }
            b++;
        } else { nn[m] = node[a]; nwd[m] = wdv[a]; m++; a++; b++; }
    }
    free(node); free(wdv);
    node = nn; wdv = nwd; nw = m; capw = m;
    pthread_mutex_unlock(&lock);
    free(want);
}

int watch_waiting(void)
{
    pthread_mutex_lock(&lock);
    int n = nfired;
    pthread_mutex_unlock(&lock);
    return n;
}

int watch_take(uint32_t *out, int max)
{
    int k = 0;
    pthread_mutex_lock(&lock);
    int f = 0;
    for (; f < nfired && k < max; f++)
        for (uint32_t i = 0; i < nw; i++)
            if ((int)wdv[i] == fired[f]) { out[k++] = node[i]; break; }
    memmove(fired, fired + f, (size_t)(nfired - f) * sizeof *fired);   /* the rest: next time, not lost */
    nfired -= f;
    pthread_mutex_unlock(&lock);
    return k;
}

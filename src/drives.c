#define _GNU_SOURCE
#include "drives.h"
#include <SDL2/SDL.h>
#include <fcntl.h>
#include <libudev.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Drive list[MAX_DRIVES];
static int nlist;
static unsigned wake;
static char note[512];

static void poke(void)
{
    SDL_Event ev = { .type = wake };
    SDL_PushEvent(&ev);
}

/* ---- reading lsblk ------------------------------------------------------------- */

typedef struct {
    char name[64], pk[64], type[16], fstype[24], label[128], mount[PATH_MAX], model[96], partn[8];
    uint64_t size;
    int rm, ro;
} Row;

static void unescape(char *s)                      /* lsblk writes odd characters as \xHH */
{
    char *o = s;
    for (char *c = s; *c; c++) {
        if (c[0] == '\\' && c[1] == 'x' && c[2] && c[3]) {
            char hex[3] = {c[2], c[3], 0};
            *o++ = (char)strtol(hex, NULL, 16);
            c += 3;
        } else *o++ = *c;
    }
    *o = 0;
}

static void field(Row *r, const char *k, char *v)
{
    unescape(v);
    #define S(key, dst) if (!strcmp(k, key)) { snprintf(dst, sizeof dst, "%s", v); return; }
    S("NAME", r->name) S("PKNAME", r->pk) S("TYPE", r->type) S("FSTYPE", r->fstype) S("LABEL", r->label)
    S("MOUNTPOINT", r->mount) S("MODEL", r->model) S("PARTN", r->partn)
    #undef S
    if (!strcmp(k, "SIZE")) r->size = strtoull(v, NULL, 10);
    else if (!strcmp(k, "RM")) r->rm = atoi(v);
    else if (!strcmp(k, "RO")) r->ro = atoi(v);
}

static int parse(char *line, Row *r)               /* KEY="value" KEY="value" ... */
{
    memset(r, 0, sizeof *r);
    char *c = line;
    while (*c) {
        while (*c == ' ') c++;
        char *eq = strchr(c, '=');
        if (!eq || eq[1] != '"') break;
        *eq = 0;
        char *v = eq + 2, *end = strchr(v, '"');
        if (!end) break;
        *end = 0;
        field(r, c, v);
        c = end + 1;
    }
    return r->name[0] != 0;
}

/* the kernel's own number for the mount, never used twice (the one in
 * mountinfo is handed out again as soon as it's free) */
long long drives_mount_id(const char *path)
{
#ifdef STATX_MNT_ID_UNIQUE
    struct statx sx;
    if (statx(AT_FDCWD, path, AT_NO_AUTOMOUNT, STATX_MNT_ID_UNIQUE, &sx) == 0 && (sx.stx_mask & STATX_MNT_ID_UNIQUE))
        return (long long)sx.stx_mnt_id;
#endif
    return -1;
}

static int mounted_ro(const char *mnt)             /* mounted read-only? (/proc/self/mountinfo) */
{
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return 0;
    char line[8192];
    int ro = 0;
    while (fgets(line, sizeof line, f)) {
        char *tok[7]; int n = 0;
        for (char *s = strtok(line, " "); s && n < 7; s = strtok(NULL, " ")) tok[n++] = s;
        if (n < 6) continue;
        char *o = tok[4], *w = tok[4];            /* the mount point, with \040 for spaces */
        while (*o) {
            if (o[0] == '\\' && o[1] >= '0' && o[1] <= '3' && o[2] && o[3]) { *w++ = (char)((o[1]-'0')*64 + (o[2]-'0')*8 + (o[3]-'0')); o += 4; }
            else *w++ = *o++;
        }
        *w = 0;
        if (!strcmp(tok[4], mnt)) ro = !strncmp(tok[5], "ro", 2) && (tok[5][2] == ',' || !tok[5][2]);
    }
    fclose(f);
    return ro;
}

static void fill_part(Part *p, const Row *r, const char *dev)
{
    snprintf(p->dev, sizeof p->dev, "%s", dev);
    snprintf(p->fstype, sizeof p->fstype, "%s", r->fstype);
    snprintf(p->mount, sizeof p->mount, "%s", r->mount);
    p->mounted = r->mount[0] != 0;
    p->ro = r->ro;
    if (p->mounted) {
        struct statvfs v;
        if (statvfs(r->mount, &v) == 0) {
            p->used = (uint64_t)(v.f_blocks - v.f_bfree) * v.f_frsize;
            p->avail = (uint64_t)v.f_bavail * v.f_frsize;
        }
        if (mounted_ro(r->mount)) p->ro = 1;
    }
}

static int read_all(Drive *out)
{
    FILE *f = popen("lsblk -P -b -p -o NAME,PKNAME,TYPE,SIZE,FSTYPE,LABEL,MOUNTPOINT,RM,RO,MODEL,PARTN 2>/dev/null", "r");
    if (!f) return 0;
    static Row rows[256];
    int nr = 0;
    char line[PATH_MAX + 1024];
    while (nr < 256 && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (parse(line, &rows[nr])) nr++;
    }
    pclose(f);

    int nd = 0;
    for (int i = 0; i < nr && nd < MAX_DRIVES; i++) {
        Row *r = &rows[i];
        int rom = !strcmp(r->type, "rom");
        if ((strcmp(r->type, "disk") && !rom) || !strncmp(r->name, "/dev/zram", 9) || (!r->size && !rom)) continue;
        Drive *d = &out[nd];
        memset(d, 0, sizeof *d);
        snprintf(d->dev, sizeof d->dev, "%s", r->name);
        snprintf(d->model, sizeof d->model, "%s", r->model[0] ? r->model : r->name + 5);
        d->size = r->size; d->removable = (uint8_t)r->rm; d->rom = (uint8_t)rom;
        for (int j = 0; j < nr && d->nparts < MAX_PARTS; j++) {
            Row *p = &rows[j];
            if (strcmp(p->type, "part") || strcmp(p->pk, r->name)) continue;
            if (!p->fstype[0] || !strcmp(p->fstype, "swap")) continue;   /* nothing to look at in there */
            Part *q = &d->parts[d->nparts++];
            memset(q, 0, sizeof *q);
            q->size = p->size;
            if (p->label[0]) snprintf(q->name, sizeof q->name, "%s", p->label);
            else snprintf(q->name, sizeof q->name, "partition %s", p->partn[0] ? p->partn : "?");
            fill_part(q, p, p->name);
            if (!strcmp(p->fstype, "crypto_LUKS")) {           /* encrypted: open once unlocked */
                q->locked = 1;
                for (int k = 0; k < nr; k++)
                    if (!strcmp(rows[k].type, "crypt") && !strcmp(rows[k].pk, p->name)) {
                        fill_part(q, &rows[k], rows[k].name);
                        q->locked = 0;
                    }
            }
        }
        if (!d->nparts && (r->fstype[0] || rom)) {            /* a filesystem on the whole disk, or a disc drive */
            Part *q = &d->parts[d->nparts++];
            memset(q, 0, sizeof *q);
            q->size = r->size;
            q->nodisc = rom && !r->fstype[0];
            snprintf(q->name, sizeof q->name, "%s", q->nodisc ? "no disc" : r->label[0] ? r->label : "disc");
            fill_part(q, r, r->name);
        }
        nd++;
    }
    return nd;
}

/* ---- watching ------------------------------------------------------------------ */

static void refresh(void)
{
    static Drive fresh[MAX_DRIVES];
    int n = read_all(fresh);
    pthread_mutex_lock(&lock);
    int same = n == nlist && !memcmp(fresh, list, sizeof(Drive) * (size_t)n);
    if (!same) { memcpy(list, fresh, sizeof(Drive) * (size_t)n); nlist = n; }
    pthread_mutex_unlock(&lock);
    if (!same) poke();
}

static void *watcher(void *arg)
{
    struct udev *u = arg;
    struct udev_monitor *m = udev_monitor_new_from_netlink(u, "udev");
    if (m) {
        udev_monitor_filter_add_match_subsystem_devtype(m, "block", NULL);
        udev_monitor_enable_receiving(m);
    }
    int mi = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
    for (;;) {
        struct pollfd pf[2] = {{m ? udev_monitor_get_fd(m) : -1, POLLIN, 0}, {mi, POLLPRI, 0}};
        if (poll(pf, 2, -1) < 0) continue;
        if (pf[0].revents & POLLIN) { struct udev_device *d = udev_monitor_receive_device(m); if (d) udev_device_unref(d); }
        if (pf[1].revents & (POLLPRI | POLLERR)) { lseek(mi, 0, SEEK_SET); char b[4096]; while (read(mi, b, sizeof b) > 0) {} }
        usleep(250000);                                        /* let a burst of changes settle */
        for (;;) {                                             /* and swallow what came meanwhile */
            struct pollfd q[2] = {{pf[0].fd, POLLIN, 0}, {mi, POLLPRI, 0}};
            if (poll(q, 2, 0) <= 0) break;
            if (q[0].revents & POLLIN) { struct udev_device *d = udev_monitor_receive_device(m); if (d) udev_device_unref(d); }
            if (q[1].revents & (POLLPRI | POLLERR)) { lseek(mi, 0, SEEK_SET); char b[4096]; while (read(mi, b, sizeof b) > 0) {} }
        }
        refresh();
    }
    return NULL;
}

int drives_init(unsigned wake_event)
{
    wake = wake_event;
    nlist = read_all(list);
    struct udev *u = udev_new();
    if (!u) return 1;
    pthread_t th;
    if (pthread_create(&th, NULL, watcher, u)) return 1;
    pthread_detach(th);
    return 0;
}

int drives_get(Drive *out, int max)
{
    pthread_mutex_lock(&lock);
    int n = nlist < max ? nlist : max;
    memcpy(out, list, sizeof(Drive) * (size_t)n);
    pthread_mutex_unlock(&lock);
    return n;
}

int drives_note(char *out, size_t len)
{
    pthread_mutex_lock(&lock);
    int got = note[0] != 0;
    if (got) { snprintf(out, len, "%s", note); note[0] = 0; }
    pthread_mutex_unlock(&lock);
    return got;
}

/* ---- asking the system --------------------------------------------------------- */

typedef struct { char *argv[24]; char what[160]; } Job;

static void *run_job(void *arg)
{
    Job *j = arg;
    int fd[2];
    if (pipe2(fd, O_CLOEXEC)) { free(j); return NULL; }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 2);           /* its complaints, to tell the user */
    posix_spawn_file_actions_adddup2(&fa, fd[1], 1);
    pid_t pid;
    int ok = posix_spawnp(&pid, j->argv[0], &fa, NULL, j->argv, environ) == 0;
    posix_spawn_file_actions_destroy(&fa);
    close(fd[1]);
    char out[2048] = "";
    size_t l = 0;
    ssize_t r;
    while ((r = read(fd[0], out + l, sizeof out - 1 - l)) > 0) l += (size_t)r;
    out[l] = 0;
    close(fd[0]);
    int st = 0;
    if (ok) waitpid(pid, &st, 0);
    int code = ok && WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    if (code != 0 && code != 3) {                              /* 3: the user cancelled */
        const char *why = strstr(out, "target is busy") || strstr(out, "busy") ? "it's still in use: close what's using it and try again"
                        : strstr(out, "Not authorized") || strstr(out, "NotAuthorized") ? "not allowed"
                        : strstr(out, "No key available") || strstr(out, "passphrase") ? "that password didn't work"
                        : "the system said no";
        pthread_mutex_lock(&lock);
        snprintf(note, sizeof note, "Couldn't %s: %s", j->what, why);
        pthread_mutex_unlock(&lock);
        poke();
    }
    for (int k = 0; j->argv[k]; k++) free(j->argv[k]);
    free(j);
    return NULL;
}

static void start_job(const char *what, const char *script, const char *const args[])
{
    Job *j = calloc(1, sizeof *j);
    snprintf(j->what, sizeof j->what, "%s", what);
    int n = 0;
    j->argv[n++] = strdup("sh");
    j->argv[n++] = strdup("-c");
    j->argv[n++] = strdup(script);
    j->argv[n++] = strdup("atlas");
    for (int k = 0; args[k] && n < 23; k++) j->argv[n++] = strdup(args[k]);
    pthread_t th;
    if (pthread_create(&th, NULL, run_job, j)) { for (int k = 0; k < n; k++) free(j->argv[k]); free(j); return; }
    pthread_detach(th);
}

void drives_mount(const char *dev)
{
    char what[128];
    snprintf(what, sizeof what, "mount %s", dev);
    start_job(what, "exec udisksctl mount -b \"$1\"", (const char *[]){dev, NULL});
}

/* The password goes from the system's password box straight to udisksctl;
 * Atlas never sees it. */
void drives_unlock(const char *dev, const char *name)
{
    char what[192], title[192];
    snprintf(what, sizeof what, "unlock %s", name);
    snprintf(title, sizeof title, "Unlock %s", name);
    start_job(what,
              "p=$(zenity --password --title=\"$2\" 2>/dev/null) || exit 3\n"
              "out=$(printf '%s' \"$p\" | udisksctl unlock -b \"$1\" --key-file /dev/stdin) || exit 1\n"
              "p=\n"
              "d=${out##* as }; d=${d%.}\n"
              "exec udisksctl mount -b \"$d\"",
              (const char *[]){dev, title, NULL});
}

/* unmount everything on it (locking what was unlocked), then make it safe to pull out */
void drives_eject(const Drive *d)
{
    const char *args[MAX_PARTS + 4];
    int n = 0;
    char what[160];
    snprintf(what, sizeof what, "eject %s", d->model);
    args[n++] = d->dev;
    args[n++] = d->rom ? "rom" : "disk";
    for (int k = 0; k < d->nparts; k++)
        if (d->parts[k].mounted) args[n++] = d->parts[k].dev;
    args[n] = NULL;
    start_job(what,
              "drive=$1 kind=$2; shift 2\n"
              "for p in \"$@\"; do udisksctl unmount -b \"$p\" || exit 1; done\n"
              "for c in $(lsblk -nrpo NAME,TYPE \"$drive\" | awk '$2==\"crypt\"{print $1}'); do\n"
              "  b=$(lsblk -nrpo PKNAME \"$c\"); udisksctl lock -b \"$b\" || exit 1; done\n"
              "if [ \"$kind\" = rom ]; then exec eject \"$drive\"; fi\n"
              "exec udisksctl power-off -b \"$drive\"",
              args);
}

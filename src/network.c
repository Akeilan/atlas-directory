#define _GNU_SOURCE
#include "network.h"
#include <SDL2/SDL.h>
#include <gio/gio.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netdb.h>
#include <poll.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* ---- what's known ------------------------------------------------------------------ */

#define MAX_PLACES 64
#define MAX_SHARES 128

typedef struct { char uri[512], name[128]; int saved, found; } Place;          /* a computer's address, or one folder on it */
typedef struct { char server[512], uri[512], name[128]; } Share;              /* what a computer shares, from when it was asked */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  kick = PTHREAD_COND_INITIALIZER;
static Place places[MAX_PLACES]; static int nplaces;
static Share shares[MAX_SHARES]; static int nshares;
static Drive list[MAX_DRIVES];   static int nlist;
static char  note[512];
static char  self_exe[4096];
static char  fuse_root[4096];
static unsigned wake;
static int   poked_again;

static void poke(void)
{
    SDL_Event ev = { .type = wake };
    SDL_PushEvent(&ev);
}

static void state_file(char *out, size_t n)
{
    snprintf(out, n, "%s/atlas/network", g_get_user_state_dir());
}

static void save_state(void)               /* lock held */
{
    char f[4096];
    state_file(f, sizeof f);
    GString *s = g_string_new(NULL);
    for (int k = 0; k < nplaces; k++) if (places[k].saved) g_string_append_printf(s, "place\t%s\n", places[k].uri);
    for (int k = 0; k < nshares; k++) g_string_append_printf(s, "share\t%s\t%s\t%s\n", shares[k].server, shares[k].uri, shares[k].name);
    char *dir = g_path_get_dirname(f);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    g_file_set_contents(f, s->str, (gssize)s->len, NULL);
    g_string_free(s, TRUE);
}

static Place *place_for(const char *uri)    /* lock held */
{
    for (int k = 0; k < nplaces; k++) if (!strcmp(places[k].uri, uri)) return &places[k];
    if (nplaces == MAX_PLACES) return NULL;
    Place *p = &places[nplaces++];
    memset(p, 0, sizeof *p);
    snprintf(p->uri, sizeof p->uri, "%s", uri);
    return p;
}

static void load_state(void)
{
    char f[4096], *text = NULL;
    state_file(f, sizeof f);
    if (!g_file_get_contents(f, &text, NULL, NULL)) return;
    char **lines = g_strsplit(text, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char **w = g_strsplit(lines[i], "\t", 4);
        int nw = (int)g_strv_length(w);
        if (nw >= 2 && !strcmp(w[0], "place")) { Place *p = place_for(w[1]); if (p) p->saved = 1; }
        else if (nw == 4 && !strcmp(w[0], "share") && nshares < MAX_SHARES) {
            Share *s = &shares[nshares++];
            snprintf(s->server, sizeof s->server, "%s", w[1]);
            snprintf(s->uri, sizeof s->uri, "%s", w[2]);
            snprintf(s->name, sizeof s->name, "%s", w[3]);
        }
        g_strfreev(w);
    }
    g_strfreev(lines);
    g_free(text);
}

/* ---- addresses ------------------------------------------------------------------------ */

/* smb://user@Host.local:445/share/x → "host.local"; scheme into sch */
static void host_of(const char *uri, char *host, size_t n, char *sch, size_t sn)
{
    host[0] = 0;
    if (sch) sch[0] = 0;
    const char *c = strstr(uri, "://");
    if (!c) { snprintf(host, n, "%s", uri); return; }
    if (sch) snprintf(sch, sn, "%.*s", (int)(c - uri), uri);
    const char *h = c + 3, *e = h + strcspn(h, "/");
    const char *at = memchr(h, '@', (size_t)(e - h));
    if (at) h = at + 1;
    const char *colon = memchr(h, ':', (size_t)(e - h));
    if (colon && h[0] != '[') e = colon;
    snprintf(host, n, "%.*s", (int)(e - h), h);
    for (char *p = host; *p; p++) *p = (char)g_ascii_tolower(*p);
}

static int is_server(const char *uri)       /* smb://host/ (or with a port): a computer, not one of its shares */
{
    if (strncmp(uri, "smb://", 6)) return 0;
    const char *sl = strchr(uri + 6, '/');
    return !sl || !sl[1];
}

static const char *kind_word(const char *sch)
{
    if (!strcmp(sch, "sftp") || !strcmp(sch, "ssh")) return "over SSH";
    if (!strcmp(sch, "ftp") || !strcmp(sch, "ftps")) return "FTP";
    if (!strcmp(sch, "dav") || !strcmp(sch, "davs")) return "WebDAV";
    if (!strcmp(sch, "nfs")) return "NFS";
    if (!strcmp(sch, "mtp")) return "phone";
    if (!strcmp(sch, "gphoto2")) return "camera";
    if (!strcmp(sch, "afp")) return "AFP";
    return sch;
}

/* the name a folder place goes by: the last part of its path, and how it's reached */
static void part_name(const char *uri, const char *sch, char *out, size_t n)
{
    const char *c = strstr(uri, "://");
    const char *path = c ? strchr(c + 3, '/') : NULL;
    char last[128] = "";
    if (path && path[1]) {
        char *dec = g_uri_unescape_string(path, NULL);
        const char *d = dec ? dec : path;
        size_t l = strlen(d);
        while (l > 1 && d[l - 1] == '/') l--;
        const char *s = d + l;
        while (s > d && s[-1] != '/') s--;
        snprintf(last, sizeof last, "%.*s", (int)(d + l - s), s);
        g_free(dec);
    }
    if (!strcmp(sch, "mtp") || !strcmp(sch, "gphoto2")) snprintf(out, n, "%s", last[0] ? last : "Files");
    else if (last[0]) snprintf(out, n, "%s (%s)", last, kind_word(sch));
    else snprintf(out, n, "%s", kind_word(sch));
}

/* where gvfs shows a connected place as an ordinary folder; "" if it isn't connected */
static void local_path(const char *uri, char *out, size_t n)
{
    out[0] = 0;
    GFile *f = g_file_new_for_uri(uri);
    GMount *m = g_file_find_enclosing_mount(f, NULL, NULL);
    if (m) {
        char *p = g_file_get_path(f);
        if (p) {                                /* gvfs can be slow to say it's gone: its folder can't */
            size_t l = strlen(fuse_root);
            const char *e = !strncmp(p, fuse_root, l) && p[l] == '/' ? strchr(p + l + 1, '/') : NULL;
            char top[4096];
            struct stat sb;
            snprintf(top, sizeof top, "%.*s", e ? (int)(e - p) : (int)strlen(p), p);
            if (!lstat(top, &sb)) snprintf(out, n, "%s", p);
        }
        g_free(p);
        g_object_unref(m);
    }
    g_object_unref(f);
}

/* ---- looking round ---------------------------------------------------------------- */

static void discover(void)                   /* what the network says is out there */
{
    GFile *net = g_file_new_for_uri("network:///");
    GFileEnumerator *en = g_file_enumerate_children(net, "standard::target-uri,standard::display-name", 0, NULL, NULL);
    pthread_mutex_lock(&lock);
    for (int k = 0; k < nplaces; k++) places[k].found = 0;
    pthread_mutex_unlock(&lock);
    if (en) {
        GFileInfo *fi;
        while ((fi = g_file_enumerator_next_file(en, NULL, NULL))) {
            const char *t = g_file_info_get_attribute_string(fi, G_FILE_ATTRIBUTE_STANDARD_TARGET_URI);
            const char *dn = g_file_info_get_display_name(fi);
            if (t && strncmp(t, "network:", 8)) {
                pthread_mutex_lock(&lock);
                Place *p = place_for(t);
                if (p) { p->found = 1; snprintf(p->name, sizeof p->name, "%s", dn ? dn : ""); }
                pthread_mutex_unlock(&lock);
            }
            g_object_unref(fi);
        }
        g_object_unref(en);
    }
    g_object_unref(net);
}

/* phones and cameras on USB: gvfs offers them as volumes to mount */
static int usb_devices(char uris[][512], char names[][128], int max)
{
    int n = 0;
    GVolumeMonitor *vm = g_volume_monitor_get();
    GList *vols = g_volume_monitor_get_volumes(vm);
    for (GList *l = vols; l; l = l->next) {
        GVolume *v = l->data;
        GFile *ar = g_volume_get_activation_root(v);
        if (ar && n < max) {
            char *u = g_file_get_uri(ar);
            if (u && (!strncmp(u, "mtp://", 6) || !strncmp(u, "gphoto2://", 10))) {
                char *nm = g_volume_get_name(v);
                snprintf(uris[n], 512, "%s", u);
                snprintf(names[n], 128, "%s", nm ? nm : "Phone");
                g_free(nm);
                n++;
            }
            g_free(u);
        }
        if (ar) g_object_unref(ar);
    }
    g_list_free_full(vols, g_object_unref);
    g_object_unref(vm);
    return n;
}

/* places connected some other way (Nemo, say): gvfs's folder has one entry each */
static int connected_elsewhere(char uris[][512], int max)
{
    int n = 0;
    GDir *d = g_dir_open(fuse_root, 0, NULL);
    if (!d) return 0;
    const char *e;
    while ((e = g_dir_read_name(d)) && n < max) {
        if (!strncmp(e, "archive:", 8)) continue;     /* archives opened in place aren't places */
        char *p = g_build_filename(fuse_root, e, NULL);
        GFile *f = g_file_new_for_path(p);
        char *u = g_file_get_uri(f);
        if (u && strncmp(u, "file:", 5)) snprintf(uris[n++], 512, "%s", u);
        g_free(u);
        g_object_unref(f);
        g_free(p);
    }
    g_dir_close(d);
    return n;
}

/* ---- is it there? --------------------------------------------------------------------
 * Every 30 s each computer is knocked on: a connection to the port its sharing
 * listens on (the address's own port, else the usual one for how it's reached),
 * all at once, a second to answer. Nothing is sent, nothing mounted. A computer
 * that doesn't answer on any is offline. Until first asked, it's taken as there. */

#define MAX_PROBES MAX_PLACES
typedef struct { char host[128]; int port[6], nport; int state, seen; } Probe;   /* state: 0 not asked, 1 there, 2 offline */
static Probe probes[MAX_PROBES]; static int nprobes;
static pthread_cond_t probe_kick = PTHREAD_COND_INITIALIZER;
static int probe_new;
static void look_again(void);

static int port_of(const char *uri, const char *sch)
{
    const char *c = strstr(uri, "://");
    if (c) {
        const char *h = c + 3, *e = h + strcspn(h, "/");
        const char *at = memchr(h, '@', (size_t)(e - h));
        if (at) h = at + 1;
        const char *colon = h[0] != '[' ? memchr(h, ':', (size_t)(e - h)) : NULL;
        if (colon && colon + 1 < e) { int p = atoi(colon + 1); if (p > 0 && p < 65536) return p; }
    }
    static const struct { const char *s; int p; } usual[] = {
        {"smb", 445}, {"sftp", 22}, {"ssh", 22}, {"ftp", 21}, {"ftps", 990}, {"dav", 80}, {"davs", 443},
        {"http", 80}, {"https", 443}, {"nfs", 2049}, {"afp", 548}};
    for (size_t k = 0; k < sizeof usual / sizeof *usual; k++) if (!strcmp(sch, usual[k].s)) return usual[k].p;
    return 0;                                     /* USB and the like: not knocked on */
}

static void want_probe(const char *host, int port)   /* lock held */
{
    if (!port) return;
    Probe *p = NULL;
    for (int k = 0; k < nprobes; k++) if (!strcmp(probes[k].host, host)) p = &probes[k];
    if (!p) {
        if (nprobes == MAX_PROBES) return;
        p = &probes[nprobes++];
        memset(p, 0, sizeof *p);
        snprintf(p->host, sizeof p->host, "%s", host);
        probe_new = 1;
        pthread_cond_signal(&probe_kick);
    }
    p->seen = 1;
    for (int k = 0; k < p->nport; k++) if (p->port[k] == port) return;
    if (p->nport < 6) p->port[p->nport++] = port;
    if (port == 445 && p->nport < 6) p->port[p->nport++] = 139;   /* older Windows sharing */
}

static int probe_state(const char *host)        /* lock held */
{
    for (int k = 0; k < nprobes; k++) if (!strcmp(probes[k].host, host)) return probes[k].state;
    return 0;
}

static int knock(const char *host, const int *ports, int nport)   /* 1 if anything answers within a second */
{
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_socktype = SOCK_STREAM;
    char h[128];
    snprintf(h, sizeof h, "%s", host);
    if (h[0] == '[') { memmove(h, h + 1, strlen(h)); char *e = strchr(h, ']'); if (e) *e = 0; }
    if (getaddrinfo(h, NULL, &hints, &res) || !res) return 0;
    struct pollfd fds[32];
    int n = 0;
    for (struct addrinfo *a = res; a && n < 32; a = a->ai_next)
        for (int k = 0; k < nport && n < 32; k++) {
            int fd = socket(a->ai_family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
            if (fd < 0) continue;
            struct sockaddr_storage sa;
            memcpy(&sa, a->ai_addr, a->ai_addrlen);
            if (sa.ss_family == AF_INET) ((struct sockaddr_in *)&sa)->sin_port = htons((uint16_t)ports[k]);
            else if (sa.ss_family == AF_INET6) ((struct sockaddr_in6 *)&sa)->sin6_port = htons((uint16_t)ports[k]);
            else { close(fd); continue; }
            if (connect(fd, (struct sockaddr *)&sa, a->ai_addrlen) == 0) { close(fd); for (int q = 0; q < n; q++) close(fds[q].fd); freeaddrinfo(res); return 1; }
            if (errno != EINPROGRESS) { close(fd); continue; }
            fds[n].fd = fd; fds[n].events = POLLOUT; fds[n].revents = 0; n++;
        }
    freeaddrinfo(res);
    int up = 0;
    gint64 end = g_get_monotonic_time() + G_USEC_PER_SEC;
    while (n && !up) {
        int left = (int)((end - g_get_monotonic_time()) / 1000);
        if (left <= 0 || poll(fds, (nfds_t)n, left) <= 0) break;
        for (int q = 0; q < n; q++) {
            if (!fds[q].revents) continue;
            int err = 1; socklen_t l = sizeof err;
            if (!getsockopt(fds[q].fd, SOL_SOCKET, SO_ERROR, &err, &l) && err == 0) up = 1;
            close(fds[q].fd);
            fds[q--] = fds[--n];                  /* done with it */
        }
    }
    for (int q = 0; q < n; q++) close(fds[q].fd);
    return up;
}

static void *prober(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&lock);
        Probe snap[MAX_PROBES]; int ns = nprobes;
        memcpy(snap, probes, sizeof snap);
        probe_new = 0;
        pthread_mutex_unlock(&lock);
        int changed = 0;
        for (int k = 0; k < ns; k++) {
            if (!snap[k].seen) continue;          /* not on the map any more */
            int st = knock(snap[k].host, snap[k].port, snap[k].nport) ? 1 : 2;
            pthread_mutex_lock(&lock);
            for (int q = 0; q < nprobes; q++)
                if (!strcmp(probes[q].host, snap[k].host) && probes[q].state != st) { probes[q].state = st; changed = 1; }
            pthread_mutex_unlock(&lock);
        }
        if (changed) look_again();
        pthread_mutex_lock(&lock);
        if (!probe_new) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 30;
            pthread_cond_timedwait(&probe_kick, &lock, &ts);
        }
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}

typedef struct { char key[128], name[128]; Drive d; } Host;

static void rebuild(void)
{
    static Host hosts[MAX_DRIVES];
    int nh = 0;
    char usb_u[8][512], usb_n[8][128], other[32][512];
    int nusb = usb_devices(usb_u, usb_n, 8);
    int nother = connected_elsewhere(other, 32);

    pthread_mutex_lock(&lock);
    for (int k = 0; k < nprobes; k++) probes[k].seen = 0;   /* marked again below, if still wanted */
    Place snap[MAX_PLACES]; int np = nplaces;
    memcpy(snap, places, sizeof snap);
    Share sh[MAX_SHARES]; int ns = nshares;
    memcpy(sh, shares, sizeof sh);
    pthread_mutex_unlock(&lock);

    /* every address worth showing, with the name it goes by */
    typedef struct { char uri[512], name[128]; } Want;
    static Want want[MAX_PLACES + 48];
    int nw = 0;
    for (int k = 0; k < np; k++) if (snap[k].saved || snap[k].found) { snprintf(want[nw].uri, 512, "%s", snap[k].uri); snprintf(want[nw++].name, 128, "%s", snap[k].name); }
    for (int k = 0; k < nusb; k++) { snprintf(want[nw].uri, 512, "%s", usb_u[k]); snprintf(want[nw++].name, 128, "%s", usb_n[k]); }
    for (int k = 0; k < nother; k++) { snprintf(want[nw].uri, 512, "%s", other[k]); want[nw++].name[0] = 0; }

    for (int w = 0; w < nw; w++) {
        char host[128], sch[16];
        host_of(want[w].uri, host, sizeof host, sch, sizeof sch);
        if (!host[0]) continue;
        Host *h = NULL;
        for (int k = 0; k < nh; k++) if (!strcmp(hosts[k].key, host)) h = &hosts[k];
        if (!h) {
            if (nh == MAX_DRIVES) continue;
            h = &hosts[nh++];
            memset(h, 0, sizeof *h);
            snprintf(h->key, sizeof h->key, "%s", host);
            snprintf(h->d.dev, sizeof h->d.dev, "net:%s", host);
            h->d.net = 1; h->d.removable = 1;
        }
        if (w < nw - nusb - nother || w >= nw - nother) {   /* knock on it (not USB things) */
            pthread_mutex_lock(&lock);
            want_probe(host, port_of(want[w].uri, sch));
            pthread_mutex_unlock(&lock);
        }
        /* a name with small letters in it reads better than one shouted */
        const char *nm = want[w].name;
        if (nm[0] && (!h->name[0] || (strpbrk(nm, "abcdefghijklmnopqrstuvwxyz") && !strpbrk(h->name, "abcdefghijklmnopqrstuvwxyz"))))
            snprintf(h->name, sizeof h->name, "%s", nm);

        /* its parts: a computer's shares (or, not asked yet, the computer), else the place itself */
        const char *uris[64]; const char *names[64]; char made[64][128];
        int nu = 0;
        if (is_server(want[w].uri)) {
            for (int k = 0; k < ns && nu < 64; k++) {
                char sh_host[128];
                host_of(sh[k].server, sh_host, sizeof sh_host, NULL, 0);
                if (!strcmp(sh_host, host)) { uris[nu] = sh[k].uri; names[nu++] = sh[k].name; }
            }
            if (!nu) { uris[nu] = want[w].uri; names[nu++] = "Shared folders"; }
        } else {
            part_name(want[w].uri, sch, made[0], sizeof made[0]);
            uris[nu] = want[w].uri; names[nu++] = made[0];
        }
        for (int k = 0; k < nu; k++) {
            int dup = 0;
            for (int q = 0; q < h->d.nparts; q++) {
                char lp[4096];
                if (!strcmp(h->d.parts[q].dev, uris[k])) dup = 1;
                else if (h->d.parts[q].mounted) {      /* the same folder by another address */
                    local_path(uris[k], lp, sizeof lp);
                    if (lp[0] && !strcmp(lp, h->d.parts[q].mount)) dup = 1;
                }
            }
            if (dup || h->d.nparts == MAX_PARTS) continue;
            Part *pt = &h->d.parts[h->d.nparts++];
            memset(pt, 0, sizeof *pt);
            snprintf(pt->dev, sizeof pt->dev, "%s", uris[k]);
            snprintf(pt->name, sizeof pt->name, "%s", names[k]);
            snprintf(pt->fstype, sizeof pt->fstype, "%s", sch);
            if (!is_server(uris[k])) {
                local_path(uris[k], pt->mount, sizeof pt->mount);
                pt->mounted = pt->mount[0] != 0;
            }
        }
    }
    Drive out[MAX_DRIVES];
    int n = 0;
    for (int k = 0; k < nh; k++) {
        Host *h = &hosts[k];
        if (!h->d.nparts) continue;
        out[n] = h->d;
        pthread_mutex_lock(&lock);
        out[n].offline = probe_state(h->key) == 2;
        pthread_mutex_unlock(&lock);
        snprintf(out[n].model, sizeof out[n].model, "%s", h->name[0] ? h->name : h->key);
        n++;
    }
    pthread_mutex_lock(&lock);
    int changed = n != nlist || memcmp(out, list, (size_t)n * sizeof *out);
    if (changed) { memcpy(list, out, (size_t)n * sizeof *out); nlist = n; }
    pthread_mutex_unlock(&lock);
    if (changed) poke();
}

static void *watcher(void *arg)
{
    gint64 last_found = 0;
    GMainContext *ctx = g_main_context_default();   /* nobody else runs it: gvfs's news of mounts coming and going arrives here */
    int own = g_main_context_acquire(ctx);
    for (;;) {
        gint64 now = g_get_monotonic_time();
        if (own) while (g_main_context_iteration(ctx, FALSE)) {}
        if (!last_found || now - last_found > 30 * G_USEC_PER_SEC) { discover(); last_found = now; }
        rebuild();
        pthread_mutex_lock(&lock);
        if (!poked_again) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 3;
            pthread_cond_timedwait(&kick, &lock, &ts);
        }
        poked_again = 0;
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}

static void look_again(void)
{
    pthread_mutex_lock(&lock);
    poked_again = 1;
    pthread_cond_signal(&kick);
    pthread_mutex_unlock(&lock);
}

int network_init(unsigned wake_event, const char *self)
{
    wake = wake_event;
    snprintf(self_exe, sizeof self_exe, "%s", self);
    snprintf(fuse_root, sizeof fuse_root, "%s/gvfs", g_get_user_runtime_dir());
    load_state();
    pthread_t th;
    if (pthread_create(&th, NULL, watcher, NULL)) return -1;
    pthread_detach(th);
    if (!pthread_create(&th, NULL, prober, NULL)) pthread_detach(th);
    return 0;
}

int network_get(Drive *out, int max)
{
    pthread_mutex_lock(&lock);
    int n = nlist < max ? nlist : max;
    memcpy(out, list, (size_t)n * sizeof *out);
    pthread_mutex_unlock(&lock);
    return n;
}

int network_note(char *out, size_t len)
{
    pthread_mutex_lock(&lock);
    int had = note[0] != 0;
    if (had) { snprintf(out, len, "%s", note); note[0] = 0; }
    pthread_mutex_unlock(&lock);
    return had;
}

int network_path(const char *path)
{
    size_t l = strlen(fuse_root);
    return l && !strncmp(path, fuse_root, l) && (path[l] == '/' || !path[l]) &&
           strncmp(path + l, "/archive:", 9);       /* an archive opened in place: that's on this computer */
}

/* ---- connecting, through the helper ---------------------------------------------------- */

typedef struct { char *argv[8]; char what[640]; int shares, keep; char server[512]; } Job;   /* keep: remember it, once it works */

static void *run_job(void *arg)
{
    Job *j = arg;
    int out[2], err[2];
    /* close-on-exec: other programs Atlas starts meanwhile mustn't hold these open (the read would never end) */
    if (pipe2(out, O_CLOEXEC)) goto done;
    if (pipe2(err, O_CLOEXEC)) { close(out[0]); close(out[1]); goto done; }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    posix_spawn_file_actions_adddup2(&fa, err[1], 2);
    posix_spawn_file_actions_addclose(&fa, out[0]);
    posix_spawn_file_actions_addclose(&fa, err[0]);
    pid_t pid;
    int ok = posix_spawn(&pid, j->argv[0], &fa, NULL, j->argv, environ) == 0;
    posix_spawn_file_actions_destroy(&fa);
    close(out[1]); close(err[1]);
    GString *o = g_string_new(NULL), *e = g_string_new(NULL);
    char buf[4096];
    ssize_t r;
    struct pollfd pf[2] = {{out[0], POLLIN, 0}, {err[0], POLLIN, 0}};   /* both at once: a full one can't stall the other */
    while (pf[0].fd >= 0 || pf[1].fd >= 0) {
        if (poll(pf, 2, -1) < 0) { if (errno == EINTR) continue; break; }
        for (int k = 0; k < 2; k++) {
            if (pf[k].fd < 0 || !pf[k].revents) continue;
            r = read(pf[k].fd, buf, sizeof buf);
            if (r > 0) g_string_append_len(k ? e : o, buf, r);
            else if (r == 0 || errno != EINTR) pf[k].fd = -1;
        }
    }
    close(out[0]); close(err[0]);
    int st = 1;
    if (ok) { waitpid(pid, &st, 0); st = WIFEXITED(st) ? WEXITSTATUS(st) : 1; }
    pthread_mutex_lock(&lock);
    if (st == 0 && j->keep) { Place *p = place_for(j->server); if (p) { p->saved = 1; save_state(); } }
    if (st == 0 && j->shares) {                /* what that computer shares, remembered */
        int w = 0;
        for (int k = 0; k < nshares; k++) if (strcmp(shares[k].server, j->server)) shares[w++] = shares[k];
        nshares = w;
        char **lines = g_strsplit(o->str, "\n", -1);
        for (int i = 0; lines[i] && nshares < MAX_SHARES; i++) {
            char *tab = strchr(lines[i], '\t');
            if (!tab) continue;
            *tab = 0;
            Share *s = &shares[nshares++];
            snprintf(s->server, sizeof s->server, "%s", j->server);
            snprintf(s->uri, sizeof s->uri, "%s", lines[i]);
            snprintf(s->name, sizeof s->name, "%s", tab + 1);
        }
        g_strfreev(lines);
        save_state();
    }
    if (st == 3) snprintf(note, sizeof note, "Not connected to %s", j->what);
    else if (st) {
        g_strstrip(e->str);
        char *last = strrchr(e->str, '\n');
        snprintf(note, sizeof note, "Couldn't connect to %s: %s", j->what, last ? last + 1 : e->str[0] ? e->str : "it didn't answer");
    }
    pthread_mutex_unlock(&lock);
    g_string_free(o, TRUE); g_string_free(e, TRUE);
done:
    for (int k = 0; j->argv[k]; k++) free(j->argv[k]);
    free(j);
    look_again();
    poke();
    return NULL;
}

static void start(Job *j)
{
    pthread_t th;
    if (pthread_create(&th, NULL, run_job, j)) { for (int k = 0; j->argv[k]; k++) free(j->argv[k]); free(j); return; }
    pthread_detach(th);
}

static void connect_job(const char *uri, int keep)
{
    Job *j = calloc(1, sizeof *j);
    j->keep = keep;
    char host[128];
    host_of(uri, host, sizeof host, NULL, 0);
    snprintf(j->what, sizeof j->what, "%s", host);
    j->shares = is_server(uri);
    snprintf(j->server, sizeof j->server, "%s", uri);
    j->argv[0] = strdup(self_exe);
    j->argv[1] = strdup(j->shares ? "--net-shares" : "--net-mount");
    j->argv[2] = strdup(uri);
    start(j);
}

void network_connect(const char *uri) { connect_job(uri, 0); }
void network_add(const char *uri)     { connect_job(uri, 1); }   /* remembered only if it connects: a typo isn't kept */

static void unmount_all(const Drive *d)
{
    for (int k = 0; k < d->nparts; k++) {
        if (!d->parts[k].mounted) continue;
        char *argv[] = { "gio", "mount", "-u", (char *)d->parts[k].dev, NULL };
        pid_t pid;
        if (posix_spawnp(&pid, "gio", NULL, NULL, argv, environ) == 0) waitpid(pid, NULL, 0);
    }
}

typedef struct { Drive d; int forget; } Off;

static void *run_off(void *arg)
{
    Off *o = arg;
    unmount_all(&o->d);
    if (o->forget) {
        char host[128];
        snprintf(host, sizeof host, "%s", o->d.dev + 4);
        pthread_mutex_lock(&lock);
        for (int k = 0; k < nplaces; k++) {
            char h[128];
            host_of(places[k].uri, h, sizeof h, NULL, 0);
            if (!strcmp(h, host)) places[k].saved = 0;
        }
        int w = 0;
        for (int k = 0; k < nshares; k++) {
            char h[128];
            host_of(shares[k].server, h, sizeof h, NULL, 0);
            if (strcmp(h, host)) shares[w++] = shares[k];
        }
        nshares = w;
        save_state();
        pthread_mutex_unlock(&lock);
    }
    free(o);
    look_again();
    return NULL;
}

static void off(const Drive *d, int forget)
{
    Off *o = calloc(1, sizeof *o);
    o->d = *d; o->forget = forget;
    pthread_t th;
    if (pthread_create(&th, NULL, run_off, o)) { free(o); return; }
    pthread_detach(th);
}

void network_disconnect(const Drive *d) { off(d, 0); }
void network_forget(const Drive *d)     { off(d, 1); }

/* ---- the helper: its own process, so a password only ever passes through it ---------- */

typedef struct { GMainLoop *loop; int asked, failed, cancelled; char *err; } Ask;

/* run zenity, its answer back (NULL if cancelled) */
static char *zenity(char **argv)
{
    char *out = NULL;
    int st = 1;
    if (!g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, &st, NULL)) return NULL;
    if (!g_spawn_check_wait_status(st, NULL)) { if (out) { memset(out, 0, strlen(out)); g_free(out); } return NULL; }
    if (out) { size_t l = strlen(out); if (l && out[l - 1] == '\n') out[l - 1] = 0; }
    return out;
}

static void ask_password(GMountOperation *op, const char *message, const char *default_user,
                         const char *default_domain, GAskPasswordFlags flags, gpointer data)
{
    Ask *a = data;
    a->asked++;
    if ((flags & G_ASK_PASSWORD_ANONYMOUS_SUPPORTED) && a->asked == 1) {   /* try as a guest first */
        g_mount_operation_set_anonymous(op, TRUE);
        g_mount_operation_reply(op, G_MOUNT_OPERATION_HANDLED);
        return;
    }
    if (a->asked > 4) { g_mount_operation_reply(op, G_MOUNT_OPERATION_ABORTED); return; }
    char text[1024];
    snprintf(text, sizeof text, "%s%s", a->asked > ((flags & G_ASK_PASSWORD_ANONYMOUS_SUPPORTED) ? 2 : 1) ? "That didn't work: try again.\n\n" : "", message);
    int need_user = (flags & G_ASK_PASSWORD_NEED_USERNAME) != 0, need_pw = (flags & G_ASK_PASSWORD_NEED_PASSWORD) != 0;
    char *argv[24];
    int n = 0;
    argv[n++] = "zenity"; argv[n++] = "--forms"; argv[n++] = "--title=Connect";
    char t[1100];
    snprintf(t, sizeof t, "--text=%s", text);
    argv[n++] = t;
    argv[n++] = "--separator=\x1f";
    if (need_user) argv[n++] = "--add-entry=User name";
    if (need_pw) argv[n++] = "--add-password=Password";
    if (need_pw && (flags & G_ASK_PASSWORD_SAVING_SUPPORTED)) {
        argv[n++] = "--add-combo=Remember the password";
        argv[n++] = "--combo-values=Until you log out|Forever|No";
    }
    argv[n] = NULL;
    char *ans = zenity(argv);
    if (!ans) { a->cancelled = 1; g_mount_operation_reply(op, G_MOUNT_OPERATION_ABORTED); return; }
    char **f = g_strsplit(ans, "\x1f", -1);
    int i = 0, nf = (int)g_strv_length(f);
    const char *user = need_user && i < nf ? f[i++] : NULL;
    const char *pw = need_pw && i < nf ? f[i++] : NULL;
    const char *keep = i < nf ? f[i] : "";
    if (user) g_mount_operation_set_username(op, user[0] ? user : default_user);
    if (flags & G_ASK_PASSWORD_NEED_DOMAIN) g_mount_operation_set_domain(op, default_domain && default_domain[0] ? default_domain : "WORKGROUP");
    if (pw) g_mount_operation_set_password(op, pw);
    g_mount_operation_set_password_save(op, strstr(keep, "Forever") ? G_PASSWORD_SAVE_PERMANENTLY
                                            : !strcmp(keep, "No") ? G_PASSWORD_SAVE_NEVER : G_PASSWORD_SAVE_FOR_SESSION);
    for (int k = 0; f[k]; k++) memset(f[k], 0, strlen(f[k]));
    g_strfreev(f);
    memset(ans, 0, strlen(ans));
    g_free(ans);
    g_mount_operation_reply(op, G_MOUNT_OPERATION_HANDLED);
}

static void ask_question(GMountOperation *op, const char *message, const char **choices, gpointer data)
{
    Ask *a = data;
    char *argv[32];
    int n = 0;
    argv[n++] = "zenity"; argv[n++] = "--list"; argv[n++] = "--title=Connect";
    char t[1100];
    snprintf(t, sizeof t, "--text=%s", message);
    argv[n++] = t;
    argv[n++] = "--column=Answer";
    argv[n++] = "--hide-header";
    for (int k = 0; choices[k] && n < 30; k++) argv[n++] = (char *)choices[k];
    argv[n] = NULL;
    char *ans = zenity(argv);
    if (!ans) { a->cancelled = 1; g_mount_operation_reply(op, G_MOUNT_OPERATION_ABORTED); return; }
    for (int k = 0; choices[k]; k++)
        if (!strcmp(ans, choices[k])) { g_mount_operation_set_choice(op, k); break; }
    g_free(ans);
    g_mount_operation_reply(op, G_MOUNT_OPERATION_HANDLED);
}

static void mounted(GObject *src, GAsyncResult *res, gpointer data)
{
    Ask *a = data;
    GError *e = NULL;
    if (!g_file_mount_enclosing_volume_finish(G_FILE(src), res, &e)) {
        if (!g_error_matches(e, G_IO_ERROR, G_IO_ERROR_ALREADY_MOUNTED)) { a->failed = 1; a->err = g_strdup(e->message); }
        g_error_free(e);
    }
    g_main_loop_quit(a->loop);
}

static void volume_mounted(GObject *src, GAsyncResult *res, gpointer data)
{
    Ask *a = data;
    GError *e = NULL;
    if (!g_volume_mount_finish(G_VOLUME(src), res, &e)) {
        if (!g_error_matches(e, G_IO_ERROR, G_IO_ERROR_ALREADY_MOUNTED)) { a->failed = 1; a->err = g_strdup(e->message); }
        g_error_free(e);
    }
    g_main_loop_quit(a->loop);
}

static int helper_mount(const char *uri)
{
    Ask a = { g_main_loop_new(NULL, FALSE), 0, 0, 0, NULL };
    GMountOperation *op = g_mount_operation_new();
    g_signal_connect(op, "ask-password", G_CALLBACK(ask_password), &a);
    g_signal_connect(op, "ask-question", G_CALLBACK(ask_question), &a);
    GVolume *vol = NULL;
    if (!strncmp(uri, "mtp://", 6) || !strncmp(uri, "gphoto2://", 10)) {   /* a phone: mount its volume */
        GVolumeMonitor *vm = g_volume_monitor_get();
        GList *vols = g_volume_monitor_get_volumes(vm);
        for (GList *l = vols; l && !vol; l = l->next) {
            GFile *ar = g_volume_get_activation_root(l->data);
            char *u = ar ? g_file_get_uri(ar) : NULL;
            if (u && !strcmp(u, uri)) vol = g_object_ref(l->data);
            g_free(u);
            if (ar) g_object_unref(ar);
        }
        g_list_free_full(vols, g_object_unref);
        g_object_unref(vm);
    }
    if (vol) g_volume_mount(vol, 0, op, NULL, volume_mounted, &a);
    else {
        GFile *f = g_file_new_for_uri(uri);
        g_file_mount_enclosing_volume(f, 0, op, NULL, mounted, &a);
        g_object_unref(f);
    }
    g_main_loop_run(a.loop);
    g_object_unref(op);
    g_main_loop_unref(a.loop);
    if (vol) g_object_unref(vol);
    if (a.cancelled) return 3;
    if (a.failed) { fprintf(stderr, "%s\n", a.err); return 1; }
    return 0;
}

static int helper_shares(const char *uri)
{
    int r = helper_mount(uri);
    if (r) return r;
    GFile *f = g_file_new_for_uri(uri);
    GError *e = NULL;
    GFileEnumerator *en = g_file_enumerate_children(f, "standard::name,standard::display-name,standard::target-uri,standard::type", 0, NULL, &e);
    if (!en) { fprintf(stderr, "%s\n", e ? e->message : "it shares nothing"); g_clear_error(&e); g_object_unref(f); return 1; }
    GFileInfo *fi;
    while ((fi = g_file_enumerator_next_file(en, NULL, NULL))) {
        const char *nm = g_file_info_get_name(fi), *dn = g_file_info_get_display_name(fi);
        const char *t = g_file_info_get_attribute_string(fi, G_FILE_ATTRIBUTE_STANDARD_TARGET_URI);
        size_t l = nm ? strlen(nm) : 0;
        if (l && nm[l - 1] != '$') {                       /* IPC$, print$: not for people */
            GFile *c = g_file_get_child(f, nm);
            char *cu = g_file_get_uri(c);
            printf("%s\t%s\n", t ? t : cu, dn ? dn : nm);
            g_free(cu);
            g_object_unref(c);
        }
        g_object_unref(fi);
    }
    g_object_unref(en);
    g_object_unref(f);
    return 0;
}

int network_helper(int argc, char **argv)
{
    if (argc < 3) return 2;
    if (!strcmp(argv[1], "--net-mount")) return helper_mount(argv[2]);
    if (!strcmp(argv[1], "--net-shares")) return helper_shares(argv[2]);
    return 2;
}

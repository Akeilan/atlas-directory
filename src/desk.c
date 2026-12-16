#define _GNU_SOURCE
/* Atlas: the desktop's own parts (see desk.h). */
#include "desk.h"
#include "log.h"
#include <SDL2/SDL_syswm.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xrender.h>
#include <epoxy/glx.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <gio/gio.h>
#include <glib.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

/* ---- the window ------------------------------------------------------------------ */

/* A window you can see the wallpaper through needs a visual with alpha, and one
 * the graphics card can draw into. */
static int smooth = 1;                            /* the visual found does smooth edges */

static unsigned long argb_visual(void)
{
    Display *d = XOpenDisplay(NULL);
    if (!d) return 0;
    unsigned long id = 0;
    for (int ms = 1; ms >= 0 && !id; ms--) {      /* smooth edges if there's a visual for it */
        int attr[] = {GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_DOUBLEBUFFER, True,
                      GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, GLX_ALPHA_SIZE, 8, GLX_DEPTH_SIZE, 24,
                      GLX_SAMPLE_BUFFERS, ms, GLX_SAMPLES, ms ? 4 : 0, None};
        int n = 0;
        GLXFBConfig *c = glXChooseFBConfig(d, DefaultScreen(d), attr, &n);
        for (int i = 0; i < n && !id; i++) {
            XVisualInfo *vi = glXGetVisualFromFBConfig(d, c[i]);
            if (!vi) continue;
            XRenderPictFormat *f = XRenderFindVisualFormat(d, vi->visual);
            if (f && f->type == PictTypeDirect && f->direct.alphaMask) { id = vi->visualid; smooth = ms; }
            XFree(vi);
        }
        if (c) XFree(c);
    }
    XCloseDisplay(d);
    return id;
}

int desk_prepare(void)
{
    setenv("SDL_VIDEO_X11_WMCLASS", "atlas-desktop", 1);
    SDL_SetHint(SDL_HINT_X11_WINDOW_TYPE, "_NET_WM_WINDOW_TYPE_DESKTOP");
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");   /* the compositor must keep drawing the wallpaper under it */
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");              /* the first click on it counts */
    unsigned long v = getenv("ATLAS_DESKTOP_OPAQUE") ? 0 : argb_visual();   /* tests on a screen without a compositor */
    if (v) {
        char s[32];
        snprintf(s, sizeof s, "0x%lx", v);
        SDL_SetHint(SDL_HINT_VIDEO_X11_WINDOW_VISUALID, s);
    } else fprintf(stderr, "atlas: no see-through visual: the desktop will have a plain background\n");
    return smooth;
}

static void set_atoms(Display *d, Window w, const char *prop, const char **names, int n, int append)
{
    Atom a[8];
    for (int k = 0; k < n; k++) a[k] = XInternAtom(d, names[k], False);
    XChangeProperty(d, w, XInternAtom(d, prop, False), XA_ATOM, 32, append ? PropModeAppend : PropModeReplace,
                    (unsigned char *)a, n);
}

void desk_window(SDL_Window *win)
{
    SDL_SysWMinfo wm;
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(win, &wm) || wm.subsystem != SDL_SYSWM_X11) return;
    Display *d = wm.info.x11.display;
    Window w = wm.info.x11.window;
    const char *st[] = {"_NET_WM_STATE_STICKY", "_NET_WM_STATE_BELOW", "_NET_WM_STATE_SKIP_TASKBAR", "_NET_WM_STATE_SKIP_PAGER"};
    set_atoms(d, w, "_NET_WM_STATE", st, 4, 0);
    long all = 0xFFFFFFFF;                       /* every workspace */
    XChangeProperty(d, w, XInternAtom(d, "_NET_WM_DESKTOP", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&all, 1);
    XClassHint ch = {"atlas-desktop", "atlas-desktop"};
    XSetClassHint(d, w, &ch);
    XFlush(d);
}

/* only one desktop at a time */
int desk_single(void)
{
    char *p = g_build_filename(g_get_user_runtime_dir(), "atlas-desktop.lock", NULL);
    int fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    g_free(p);
    if (fd < 0) return 0;
    if (flock(fd, LOCK_EX | LOCK_NB)) { close(fd); return -1; }
    char pid[24];                                /* who draws it: for atlas --desktop-quit */
    int n = snprintf(pid, sizeof pid, "%ld\n", (long)getpid());
    if (ftruncate(fd, 0) == 0 && write(fd, pid, (size_t)n) != n) { /* the lock still holds */ }
    return 0;                                    /* held until we end */
}

int desk_stop(void)
{
    char *p = g_build_filename(g_get_user_runtime_dir(), "atlas-desktop.lock", NULL);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    g_free(p);
    if (fd < 0) return 0;
    if (!flock(fd, LOCK_SH | LOCK_NB)) { close(fd); return 0; }   /* nobody holds it: none running */
    char buf[24] = {0};
    ssize_t r = read(fd, buf, sizeof buf - 1);
    long pid = r > 0 ? strtol(buf, NULL, 10) : 0;
    if (pid <= 1) { close(fd); return -1; }
    char exe[64], self[PATH_MAX], other[PATH_MAX];   /* only an Atlas: never some other program that got the number */
    snprintf(exe, sizeof exe, "/proc/%ld/exe", pid);
    ssize_t a = readlink(exe, other, sizeof other - 1), b = readlink("/proc/self/exe", self, sizeof self - 1);
    if (a <= 0 || b <= 0) { close(fd); return -1; }
    other[a] = self[b] = 0;
    for (char *x = other; x; x = x == other ? self : NULL) {   /* a program replaced since it started: "… (deleted)" */
        size_t l = strlen(x);
        if (l > 10 && !strcmp(x + l - 10, " (deleted)")) x[l - 10] = 0;
    }
    const char *on = strrchr(other, '/'), *sn = strrchr(self, '/');
    if (strcmp(on ? on : other, sn ? sn : self)) { close(fd); return -1; }
    kill((pid_t)pid, SIGTERM);
    for (int k = 0; k < 60; k++) {                /* until it's gone (it lets go of the lock) */
        if (!flock(fd, LOCK_SH | LOCK_NB)) { close(fd); return 1; }
        g_usleep(50000);
    }
    close(fd);
    return -1;
}

/* ---- the screens ------------------------------------------------------------------ */

int desk_mons(DeskMon *out, int max, int *sw, int *sh)
{
    int n = SDL_GetNumVideoDisplays(), k = 0, x1 = 0, y1 = 0;
    for (int i = 0; i < n && k < max; i++) {
        SDL_Rect b, u;
        if (SDL_GetDisplayBounds(i, &b)) continue;
        if (SDL_GetDisplayUsableBounds(i, &u) || u.w < b.w / 2 || u.h < b.h / 2) u = b;
        out[k++] = (DeskMon){u.x, u.y, u.w, u.h, 1};
        if (b.x + b.w > x1) x1 = b.x + b.w;
        if (b.y + b.h > y1) y1 = b.y + b.h;
    }
    if (!k) { out[k++] = (DeskMon){0, 0, 1280, 800, 1}; x1 = 1280; y1 = 800; }
    *sw = x1; *sh = y1;
    return k;                                   /* SDL lists the primary first */
}

/* What's at this point of the screen: one of ours, or another program's window?
 * The window manager's list, top to bottom: the first that's on this workspace,
 * not hidden, not a desktop, and covers the point. */
int desk_over_other(unsigned long our, int gx, int gy)
{
    static Display *d;
    if (!d && !(d = XOpenDisplay(NULL))) return 0;
    Window root = DefaultRootWindow(d);
    Atom stack = XInternAtom(d, "_NET_CLIENT_LIST_STACKING", False), type_a = XInternAtom(d, "_NET_WM_WINDOW_TYPE", False),
         desk_t = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DESKTOP", False), state_a = XInternAtom(d, "_NET_WM_STATE", False),
         hidden = XInternAtom(d, "_NET_WM_STATE_HIDDEN", False), wsp = XInternAtom(d, "_NET_WM_DESKTOP", False),
         cur = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    Atom at; int af; unsigned long n = 0, after; unsigned char *data = NULL;
    if (XGetWindowProperty(d, root, stack, 0, 4096, False, XA_WINDOW, &at, &af, &n, &after, &data) != Success || !data || !n) {
        if (data) XFree(data);
        Window r, child; int rx, ry, wx, wy; unsigned m;          /* no window manager: what X says */
        XQueryPointer(d, root, &r, &child, &rx, &ry, &wx, &wy, &m);
        if (child == None) return 0;
        for (Window w = (Window)our; w; ) {
            if (w == child) return 0;
            Window rr, par, *kids; unsigned nk;
            if (!XQueryTree(d, w, &rr, &par, &kids, &nk)) break;
            if (kids) XFree(kids);
            if (par == rr) break;
            w = par;
        }
        return 1;
    }
    long curws = -1;
    unsigned char *cd = NULL; unsigned long cn;
    if (XGetWindowProperty(d, root, cur, 0, 1, False, XA_CARDINAL, &at, &af, &cn, &after, &cd) == Success && cd && cn)
        curws = *(long *)cd;
    if (cd) XFree(cd);
    Window *w = (Window *)data;
    int over = 0;
    /* a window may close while we look: Atlas's own X error handler ignores that (see main) */
    for (long i = (long)n - 1; i >= 0 && !over; i--) {
        if (w[i] == (Window)our) break;                       /* below this, ours covers everything */
        unsigned char *p = NULL; unsigned long pn;
        int skip = 0;
        if (XGetWindowProperty(d, w[i], type_a, 0, 8, False, XA_ATOM, &at, &af, &pn, &after, &p) == Success && p)
            for (unsigned long k = 0; k < pn; k++) if (((Atom *)p)[k] == desk_t) skip = 1;
        if (p) { XFree(p); p = NULL; }
        if (XGetWindowProperty(d, w[i], state_a, 0, 32, False, XA_ATOM, &at, &af, &pn, &after, &p) == Success && p)
            for (unsigned long k = 0; k < pn; k++) if (((Atom *)p)[k] == hidden) skip = 1;
        if (p) { XFree(p); p = NULL; }
        if (curws >= 0 && XGetWindowProperty(d, w[i], wsp, 0, 1, False, XA_CARDINAL, &at, &af, &pn, &after, &p) == Success && p && pn) {
            long ws = *(long *)p;
            if (ws != curws && ws != (long)0xFFFFFFFF) skip = 1;
        }
        if (p) XFree(p);
        if (skip) continue;
        XWindowAttributes wa;
        Window child;
        int x, y;
        if (!XGetWindowAttributes(d, w[i], &wa) || wa.map_state != IsViewable) continue;
        XTranslateCoordinates(d, w[i], root, 0, 0, &x, &y, &child);
        if (gx >= x && gy >= y && gx < x + wa.width && gy < y + wa.height) over = 1;
    }
    XFree(data);
    return over;
}

/* ---- settings: Nemo's desktop keys, and how full the Trash is ---------------------- */

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static DeskPrefs prefs = {0, 0, 0, 0, 0, 1, 1, 2, 1, 1, 0, 1};
static unsigned wake_ev;
static GSettings *gs;
static GFile *trash_f;

static void wake(void)
{
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = wake_ev;
    SDL_PushEvent(&e);
}

static int has_key(GSettings *s, const char *k)
{
    GSettingsSchema *sc = NULL;
    g_object_get(s, "settings-schema", &sc, NULL);
    int r = sc && g_settings_schema_has_key(sc, k);
    if (sc) g_settings_schema_unref(sc);
    return r;
}

static void read_prefs(void)
{
    DeskPrefs p;
    pthread_mutex_lock(&mu);
    p = prefs;
    pthread_mutex_unlock(&mu);
    if (gs) {
        p.computer = g_settings_get_boolean(gs, "computer-icon-visible");
        p.home = g_settings_get_boolean(gs, "home-icon-visible");
        p.trash = g_settings_get_boolean(gs, "trash-icon-visible");
        p.network = g_settings_get_boolean(gs, "network-icon-visible");
        p.volumes = g_settings_get_boolean(gs, "volumes-visible");
        p.grid = !has_key(gs, "use-desktop-grid") || g_settings_get_boolean(gs, "use-desktop-grid");
        p.orphans = !has_key(gs, "show-orphaned-desktop-icons") || g_settings_get_boolean(gs, "show-orphaned-desktop-icons");
        p.lines = has_key(gs, "text-ellipsis-limit") ? g_settings_get_int(gs, "text-ellipsis-limit") : 3;
        p.hadj = has_key(gs, "horizontal-grid-adjust") ? (float)g_settings_get_double(gs, "horizontal-grid-adjust") : 1;
        p.vadj = has_key(gs, "vertical-grid-adjust") ? (float)g_settings_get_double(gs, "vertical-grid-adjust") : 1;
        if (p.lines < 1) p.lines = 3;               /* the labels have room for 8 lines at most */
        if (p.lines > 8) p.lines = 8;
        if (p.hadj < 0.5f || p.hadj > 3) p.hadj = 1;
        if (p.vadj < 0.5f || p.vadj > 3) p.vadj = 1;
    }
    if (trash_f) {
        GFileInfo *fi = g_file_query_info(trash_f, G_FILE_ATTRIBUTE_TRASH_ITEM_COUNT, 0, NULL, NULL);
        p.trash_full = fi && g_file_info_get_attribute_uint32(fi, G_FILE_ATTRIBUTE_TRASH_ITEM_COUNT) > 0;
        if (fi) g_object_unref(fi);
    }
    pthread_mutex_lock(&mu);
    int same = !memcmp(&p, &prefs, offsetof(DeskPrefs, gen));
    p.gen = prefs.gen + !same;
    prefs = p;
    pthread_mutex_unlock(&mu);
    if (!same) wake();
}

/* which screens get icons: "true::false" is the primary only (Nemo's own key) */
static char layout_s[64] = "true::false";
static void read_layout(void)
{
    if (!gs || !has_key(gs, "desktop-layout")) return;
    char *s = g_settings_get_string(gs, "desktop-layout");
    pthread_mutex_lock(&mu);
    int ch = strcmp(s, layout_s) != 0;
    snprintf(layout_s, sizeof layout_s, "%s", s);
    if (ch) prefs.gen++;
    pthread_mutex_unlock(&mu);
    g_free(s);
    if (ch) wake();
}

/* Nemo's desktop settings Atlas doesn't follow: kept in the record when they've been changed from the usual */
static void ignored_setting(GSettings *s, const char *key)
{
    static const char *ignored[] = {"font", "background-fade"};
    for (size_t k = 0; k < sizeof ignored / sizeof *ignored; k++) {
        if (strcmp(key, ignored[k])) continue;
        GVariant *v = g_settings_get_user_value(s, key);
        if (!v) return;                              /* never changed: nothing's missed */
        char *t = g_variant_print(v, FALSE);
        log_gap("a Nemo desktop setting", "%s is %s; Atlas doesn't follow it", key, t);
        g_free(t);
        g_variant_unref(v);
    }
}

static void on_changed(GSettings *s, const char *key, gpointer u) { (void)u; ignored_setting(s, key); read_prefs(); read_layout(); }

/* Nemo still being opened: what by, and on what. Programs that start Nemo itself,
 * rather than asking for "the file manager", are the gaps left in replacing it. */
static GHashTable *nemo_seen;                        /* pids and windows already noted */
static Display *nemo_dpy;

static char *proc_line(long pid, const char *what)  /* /proc/pid/cmdline as words, or comm */
{
    char p[64];
    snprintf(p, sizeof p, "/proc/%ld/%s", pid, what);
    gchar *s = NULL;
    gsize n = 0;
    if (!g_file_get_contents(p, &s, &n, NULL)) return g_strdup("?");
    for (gsize k = 0; k + 1 < n; k++) if (!s[k]) s[k] = ' ';
    g_strchomp(s);
    return s;
}

static long proc_parent(long pid)
{
    char p[64];
    snprintf(p, sizeof p, "/proc/%ld/stat", pid);
    gchar *s = NULL;
    long pp = 0;
    if (g_file_get_contents(p, &s, NULL, NULL)) {
        char *e = strrchr(s, ')');                   /* after the name, which may hold spaces */
        if (e) sscanf(e + 2, "%*c %ld", &pp);
    }
    g_free(s);
    return pp;
}

static gboolean nemo_look(gpointer u)
{
    (void)u;
    if (!nemo_seen) nemo_seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GDir *d = g_dir_open("/proc", 0, NULL);          /* a nemo program that's new */
    const char *e;
    while (d && (e = g_dir_read_name(d))) {
        if (e[0] < '1' || e[0] > '9') continue;
        long pid = atol(e);
        char *comm = proc_line(pid, "comm");
        if (!strcmp(comm, "nemo")) {
            char *key = g_strdup_printf("pid %ld", pid);
            if (!g_hash_table_contains(nemo_seen, key)) {
                char *cmd = proc_line(pid, "cmdline");
                long pp = proc_parent(pid);
                char *by = pp > 1 ? proc_line(pp, "cmdline") : g_strdup("the system");
                log_gap("Nemo was started", "%.200s  (started by: %.120s%s)", cmd, by, strlen(by) > 120 ? "…" : "");
                g_free(cmd); g_free(by);
                g_hash_table_add(nemo_seen, key);
            } else g_free(key);
        }
        g_free(comm);
    }
    if (d) g_dir_close(d);
    if (!nemo_dpy) nemo_dpy = XOpenDisplay(NULL);    /* a Nemo window that's new: the running one opened it */
    if (nemo_dpy) {
        Atom list = XInternAtom(nemo_dpy, "_NET_CLIENT_LIST", False), name = XInternAtom(nemo_dpy, "_NET_WM_NAME", False);
        Atom utf8 = XInternAtom(nemo_dpy, "UTF8_STRING", False), type;
        int fmt;
        unsigned long n = 0, after;
        unsigned char *data = NULL;
        if (XGetWindowProperty(nemo_dpy, DefaultRootWindow(nemo_dpy), list, 0, 4096, False, XA_WINDOW, &type, &fmt, &n, &after, &data) == Success && data) {
            Window *w = (Window *)data;
            for (unsigned long k = 0; k < n; k++) {
                XClassHint ch = {0};
                if (!XGetClassHint(nemo_dpy, w[k], &ch)) continue;
                int is_nemo = ch.res_class && !strcmp(ch.res_class, "Nemo");
                if (ch.res_name) XFree(ch.res_name);
                if (ch.res_class) XFree(ch.res_class);
                if (!is_nemo) continue;
                char *key = g_strdup_printf("window %lx", (unsigned long)w[k]);
                if (g_hash_table_contains(nemo_seen, key)) { g_free(key); continue; }
                g_hash_table_add(nemo_seen, key);
                unsigned char *t = NULL;
                unsigned long tn = 0;
                Atom tt;
                int tf;
                XGetWindowProperty(nemo_dpy, w[k], name, 0, 1024, False, utf8, &tt, &tf, &tn, &after, &t);
                log_gap("a Nemo window opened", "\"%s\"", t && tn ? (char *)t : "(no title)");
                if (t) XFree(t);
            }
            XFree(data);
        }
    }
    return G_SOURCE_CONTINUE;
}
static void on_trash(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer u) { (void)m; (void)f; (void)o; (void)ev; (void)u; read_prefs(); }

static volatile int first_read;

const char *desk_schema(void)
{
    static const char *id;
    if (id) return id;
    const char *d = getenv("XDG_CURRENT_DESKTOP");
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *sc = d && strstr(d, "Orrery") && src ? g_settings_schema_source_lookup(src, "org.orrery.desktop.icons", TRUE) : NULL;
    id = sc ? "org.orrery.desktop.icons" : "org.nemo.desktop";
    if (sc) g_settings_schema_unref(sc);
    return id;
}

static void *watch_run(void *arg)
{
    (void)arg;
    GMainContext *ctx = g_main_context_new();
    g_main_context_push_thread_default(ctx);
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *sc = src ? g_settings_schema_source_lookup(src, desk_schema(), TRUE) : NULL;
    if (sc) {
        gs = g_settings_new(desk_schema());
        g_signal_connect(gs, "changed", G_CALLBACK(on_changed), NULL);
        g_settings_schema_unref(sc);
    }
    trash_f = g_file_new_for_uri("trash:///");
    GFileMonitor *tm = g_file_monitor_directory(trash_f, G_FILE_MONITOR_NONE, NULL, NULL);
    if (tm) g_signal_connect(tm, "changed", G_CALLBACK(on_trash), NULL);
    read_prefs();
    read_layout();
    first_read = 1;
    if (gs) { ignored_setting(gs, "font"); ignored_setting(gs, "background-fade"); }
    nemo_look(NULL);                                 /* what's open already is noted too */
    GSource *every = g_timeout_source_new(700);      /* on this thread's own loop (g_timeout_add would use the main one's) */
    g_source_set_callback(every, nemo_look, NULL, NULL);
    g_source_attach(every, ctx);
    g_source_unref(every);
    GMainLoop *loop = g_main_loop_new(ctx, FALSE);
    g_main_loop_run(loop);
    return NULL;
}

void desk_watch(unsigned wake_event)
{
    wake_ev = wake_event;
    pthread_t t;
    pthread_create(&t, NULL, watch_run, NULL);
    pthread_detach(t);
    for (int k = 0; k < 200 && !first_read; k++) g_usleep(5000);   /* the first look, before anything's laid out */
}

void desk_prefs(DeskPrefs *out)
{
    pthread_mutex_lock(&mu);
    *out = prefs;
    pthread_mutex_unlock(&mu);
}

/* the screens that get icons, as Nemo's desktop-layout says */
int desk_layout_on(int primary)
{
    char s[64];
    pthread_mutex_lock(&mu);
    snprintf(s, sizeof s, "%s", layout_s);
    pthread_mutex_unlock(&mu);
    char *sep = strstr(s, "::");
    if (!sep) return primary;
    *sep = 0;
    return !strcmp(primary ? s : sep + 2, "true");
}

/* ---- ours: how they're arranged, and where each one stands ------------------------- */

static DeskArrange arr = {DA_FREE, 0, 1.0f, 0};
static GHashTable *pos;                           /* name -> Spot */
static int pos_dirty;

typedef struct { int x, y; unsigned long long ino; } Spot;

static char *state_file(const char *name)
{
    char *dir = g_build_filename(g_get_user_state_dir(), "atlas", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, name, NULL);
    g_free(dir);
    return p;
}

static const char *ARR_NAMES[] = {"free", "name", "size", "type", "date"};

static void load(void)
{
    if (pos) return;
    pos = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    char *p = state_file("desktop"), *text = NULL;
    if (g_file_get_contents(p, &text, NULL, NULL)) {
        char *save = NULL;
        for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            int x, y, off = 0;
            unsigned long long ino;
            char word[32];
            float f;
            if (sscanf(line, "arrange %31s %d", word, &x) == 2) {
                for (int k = 0; k < 5; k++) if (!strcmp(word, ARR_NAMES[k])) arr.arrange = k;
                arr.reverse = x != 0;
            } else if (sscanf(line, "scale %f", &f) == 1 && f >= 0.5f && f <= 2.5f) arr.scale = f;
            else if (sscanf(line, "hidden %d", &x) == 1) arr.hidden = x != 0;
            else if (sscanf(line, "icon %d %d %llu %n", &x, &y, &ino, &off) == 3 && off && line[off]) {
                Spot *v = g_new(Spot, 1);
                v->x = x; v->y = y; v->ino = ino;
                g_hash_table_replace(pos, g_strdup(line + off), v);
            }
        }
        g_free(text);
    }
    g_free(p);
}

DeskArrange *desk_arrange(void) { load(); return &arr; }

void desk_pos_save(void)
{
    load();
    GString *s = g_string_new("# Atlas desktop: how the icons are arranged, and where each one stands (x y inode name)\n");
    g_string_append_printf(s, "arrange %s %d\nscale %.2f\nhidden %d\n", ARR_NAMES[arr.arrange], arr.reverse, arr.scale, arr.hidden);
    GHashTableIter it;
    gpointer k, v;
    g_hash_table_iter_init(&it, pos);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (!strchr(k, '\n'))
            g_string_append_printf(s, "icon %d %d %llu %s\n", ((Spot *)v)->x, ((Spot *)v)->y, ((Spot *)v)->ino, (char *)k);
    char *p = state_file("desktop");
    g_file_set_contents(p, s->str, (gssize)s->len, NULL);
    g_free(p);
    g_string_free(s, TRUE);
    pos_dirty = 0;
}

int desk_pos_dirty(void) { return pos_dirty; }
void desk_arrange_save(void) { desk_pos_save(); }

/* by name; failing that, a spot whose name is gone but whose file is this one
 * (renamed here, in a terminal, or put back by an undo): it moves to the new name */
int desk_pos_get(const char *key, unsigned long long ino, char *const *present, int npresent, int *x, int *y)
{
    load();
    Spot *v = g_hash_table_lookup(pos, key);
    if (v) { *x = v->x; *y = v->y; return 1; }
    if (!ino) return 0;
    GHashTableIter it;
    gpointer k;
    g_hash_table_iter_init(&it, pos);
    while (g_hash_table_iter_next(&it, &k, (gpointer *)&v)) {
        if (v->ino != ino) continue;
        int there = 0;
        for (int i = 0; i < npresent && !there; i++) there = !strcmp(present[i], k);
        if (there) continue;
        *x = v->x; *y = v->y;
        Spot *n = g_new(Spot, 1);
        *n = *v;
        g_hash_table_iter_remove(&it);
        g_hash_table_replace(pos, g_strdup(key), n);
        pos_dirty = 1;
        return 1;
    }
    return 0;
}

void desk_pos_set(const char *key, unsigned long long ino, int x, int y)
{
    load();
    Spot *o = g_hash_table_lookup(pos, key);
    if (o && o->x == x && o->y == y && o->ino == ino) return;
    Spot *v = g_new(Spot, 1);
    v->x = x; v->y = y; v->ino = ino;
    g_hash_table_replace(pos, g_strdup(key), v);
    pos_dirty = 1;
}

void desk_pos_forget(const char *key) { load(); if (g_hash_table_remove(pos, key)) pos_dirty = 1; }

void desk_pos_keep_only(char *const *keys, int n)
{
    load();
    GHashTable *keep = g_hash_table_new(g_str_hash, g_str_equal);
    for (int k = 0; k < n; k++) g_hash_table_add(keep, keys[k]);
    GHashTableIter it;
    gpointer k, v;
    g_hash_table_iter_init(&it, pos);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (!g_hash_table_contains(keep, k)) { g_hash_table_iter_remove(&it); pos_dirty = 1; }
    g_hash_table_destroy(keep);
}

/* nemo-desktop kept each icon's spot in the file's own metadata */
int desk_nemo_pos(const char *path, int *x, int *y)
{
    GFile *f = g_file_new_for_path(path);
    GFileInfo *fi = g_file_query_info(f, "metadata::nemo-icon-position", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    int ok = 0;
    if (fi) {
        const char *s = g_file_info_get_attribute_string(fi, "metadata::nemo-icon-position");
        if (s && sscanf(s, "%d,%d", x, y) == 2 && *x >= 0 && *y >= 0) ok = 1;
        g_object_unref(fi);
    }
    g_object_unref(f);
    return ok;
}

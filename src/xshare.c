#define _GNU_SOURCE
#include "xshare.h"
#include "log.h"
#include <glib.h>
#include <SDL.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xfixes.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static Display *dpy;
static Window win, own;
static int fixes_ev = -1;
static unsigned wake_ev;
static int pipe_fd[2] = {-1, -1};
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

enum { A_CLIPBOARD, A_TARGETS, A_TIMESTAMP, A_UTF8, A_TEXT, A_URIS, A_GNOME, A_INCR, A_PROP,
       A_AWARE, A_PROXY, A_XSEL, A_ENTER, A_POSITION, A_STATUS, A_LEAVE, A_DROP, A_FINISHED, A_COPY, A_MOVE, A_N };
static const char *names[A_N] = {"CLIPBOARD", "TARGETS", "TIMESTAMP", "UTF8_STRING", "text/plain;charset=utf-8",
    "text/uri-list", "x-special/gnome-copied-files", "INCR", "ATLAS_SEL", "XdndAware", "XdndProxy",
    "XdndSelection", "XdndEnter", "XdndPosition", "XdndStatus", "XdndLeave", "XdndDrop", "XdndFinished",
    "XdndActionCopy", "XdndActionMove"};
static Atom A[A_N];

/* shared with the main thread (under mu) */
static char *clip_data;                  /* "file:///a\nfile:///b" */
static int clip_cut, clip_ours, clip_has, want_clip, want_offer, offer_cut;
static char **offer; static int noffer;
static char **got; static int ngot = -1, got_cut;
static char **drag_p; static int ndrag_p, drag_cmd, drag_x, drag_y, drag_ok;   /* cmd: 1 begin 2 move 3 drop 4 cancel */
static Time clip_time;

/* the thread's own */
static char *drag_data;
static Window target, target_to;         /* to: where messages go (a proxy, or the target) */
static int target_ver, status_wait, have_pos, drag_on, accepted;
static int pend_x, pend_y;
static Time drag_time;

static void poke_main(void) { SDL_Event e = {0}; e.type = wake_ev; SDL_PushEvent(&e); }
static void poke_thread(void) { char c = 1; if (write(pipe_fd[1], &c, 1) < 0) { /* full: it'll wake anyway */ } }

static void freev(char **v, int n) { if (!v) return; for (int k = 0; k < n; k++) free(v[k]); free(v); }

/* ---- URIs ---------------------------------------------------------------------- */

static void add_uri(char **buf, size_t *len, size_t *cap, const char *path, const char *sep)
{
    size_t need = strlen(path) * 3 + 16;
    if (*len + need >= *cap) { *cap = (*len + need) * 2; *buf = realloc(*buf, *cap); }
    if (*len) *len += (size_t)sprintf(*buf + *len, "%s", sep);
    *len += (size_t)sprintf(*buf + *len, "file://");
    for (const unsigned char *c = (const unsigned char *)path; *c; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("/-._~", *c))
            (*buf)[(*len)++] = (char)*c;
        else *len += (size_t)sprintf(*buf + *len, "%%%02X", *c);
    }
    (*buf)[*len] = 0;
}

static char *uri_list(char *const *p, int n, const char *sep)
{
    char *b = NULL;
    size_t len = 0, cap = 0;
    for (int k = 0; k < n; k++) add_uri(&b, &len, &cap, p[k], sep);
    return b ? b : strdup("");
}

/* file URIs (one a line) to paths */
static int parse_uris(char *text, char ***out)
{
    int n = 0;
    *out = NULL;
    for (char *line = strtok(text, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        if (line[0] == '#' || strncmp(line, "file://", 7)) continue;
        char *p = line + 7;
        if (*p != '/') { p = strchr(p, '/'); if (!p) continue; }    /* file://host/path */
        char *o = malloc(strlen(p) + 1), *w = o;
        for (; *p; p++) {
            unsigned v;
            if (*p == '%' && p[1] && p[2] && sscanf(p + 1, "%2x", &v) == 1) { *w++ = (char)v; p += 2; }
            else *w++ = *p;
        }
        *w = 0;
        *out = realloc(*out, (size_t)(n + 1) * sizeof **out);
        (*out)[n++] = o;
    }
    return n;
}

/* ---- giving: answering another program that asks for what we hold -------------- */

static int ignore_err(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

static void answer_request(XSelectionRequestEvent *r)
{
    XSelectionEvent ev = {0};
    ev.type = SelectionNotify; ev.requestor = r->requestor; ev.selection = r->selection;
    ev.target = r->target; ev.time = r->time;
    Atom prop = r->property != None ? r->property : r->target;
    ev.property = None;
    int dnd = r->selection == A[A_XSEL];
    pthread_mutex_lock(&mu);
    const char *list = dnd ? drag_data : clip_data;
    int cut = clip_cut;
    if (list) {
        if (r->target == A[A_TARGETS]) {
            Atom t[] = {A[A_TARGETS], A[A_TIMESTAMP], A[A_GNOME], A[A_URIS], A[A_UTF8], A[A_TEXT], XA_STRING};
            XChangeProperty(dpy, r->requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char *)t, 7);
            ev.property = prop;
        } else if (r->target == A[A_TIMESTAMP]) {
            long t = (long)(dnd ? drag_time : clip_time);
            XChangeProperty(dpy, r->requestor, prop, XA_INTEGER, 32, PropModeReplace, (unsigned char *)&t, 1);
            ev.property = prop;
        } else if (r->target == A[A_GNOME] || r->target == A[A_URIS] || r->target == A[A_UTF8] ||
                   r->target == A[A_TEXT] || r->target == XA_STRING) {
            char *s;
            if (r->target == A[A_GNOME]) {
                s = malloc(strlen(list) + 8);
                sprintf(s, "%s\n%s", cut && !dnd ? "cut" : "copy", list);
            } else if (r->target == A[A_URIS]) {          /* lines end in CR LF */
                s = malloc(strlen(list) * 2 + 4);
                char *w = s;
                for (const char *c = list; *c; c++) { if (*c == '\n') *w++ = '\r'; *w++ = *c; }
                strcpy(w, "\r\n");
            } else {                                   /* plain text: the paths themselves */
                s = strdup(list);
                char *w = s;
                for (const char *c = s; *c;) {
                    if (!strncmp(c, "file://", 7)) c += 7;
                    unsigned v;
                    if (*c == '%' && c[1] && c[2] && sscanf(c + 1, "%2x", &v) == 1) { *w++ = (char)v; c += 3; }
                    else *w++ = *c++;
                }
                *w = 0;
            }
            XChangeProperty(dpy, r->requestor, prop, r->target, 8, PropModeReplace, (unsigned char *)s, (int)strlen(s));
            free(s);
            ev.property = prop;
        }
    }
    pthread_mutex_unlock(&mu);
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(ignore_err);
    XSendEvent(dpy, r->requestor, False, 0, (XEvent *)&ev);
    XSync(dpy, False);
    XSetErrorHandler(old);
}

static Time server_time(void)          /* a real timestamp, as the rules want */
{
    XChangeProperty(dpy, win, A[A_PROP], XA_STRING, 8, PropModeAppend, NULL, 0);
    XEvent e;
    for (int k = 0; k < 200; k++) {
        if (XCheckTypedWindowEvent(dpy, win, PropertyNotify, &e) && e.xproperty.atom == A[A_PROP]) return e.xproperty.time;
        struct timespec ts = {0, 5 * 1000 * 1000};
        XFlush(dpy);
        nanosleep(&ts, NULL);
    }
    return CurrentTime;
}

/* ---- taking: what another program put on the clipboard -------------------------- */

/* what n items of a property of this format take in memory: Xlib hands format 32
 * over as longs (8 bytes here), not 4-byte items */
static size_t prop_bytes(int fmt, unsigned long n)
{
    return (size_t)n * (fmt == 32 ? sizeof(long) : fmt == 16 ? sizeof(short) : 1);
}

static int read_prop(Atom prop, Atom *type, char **out, size_t *len)
{
    unsigned long n, after;
    int fmt;
    unsigned char *data = NULL;
    *out = NULL; *len = 0;
    if (XGetWindowProperty(dpy, win, prop, 0, 0x1fffffff, True, AnyPropertyType, type, &fmt, &n, &after, &data) != Success) return -1;
    if (*type == A[A_INCR]) {                  /* in pieces: each a PropertyNotify */
        if (data) XFree(data);
        size_t cap = 0;
        for (int idle = 0; idle < 600;) {
            XEvent e;
            if (!XCheckTypedWindowEvent(dpy, win, PropertyNotify, &e)) {
                struct timespec ts = {0, 5 * 1000 * 1000};
                nanosleep(&ts, NULL); idle++; continue;
            }
            if (e.xproperty.atom != prop || e.xproperty.state != PropertyNewValue) continue;
            idle = 0;
            Atom t;
            if (XGetWindowProperty(dpy, win, prop, 0, 0x1fffffff, True, AnyPropertyType, &t, &fmt, &n, &after, &data) != Success) break;
            if (!n) { if (data) XFree(data); return 0; }
            size_t b = prop_bytes(fmt, n);
            if (*len + b + 1 > cap) { cap = (*len + b + 1) * 2; *out = realloc(*out, cap); }
            memcpy(*out + *len, data, b); *len += b; (*out)[*len] = 0;
            XFree(data);
        }
        return -1;
    }
    if (data) { size_t b = prop_bytes(fmt, n); *out = malloc(b + 1); memcpy(*out, data, b); (*out)[b] = 0; *len = b; XFree(data); }
    return 0;
}

static Atom asked;                       /* what we asked the owner for (None: nothing asked) */
static Atom targets_prop;                /* the "does it hold files?" answer comes here: never mixed with a paste's */
static gint64 asked_at;

static void request(Atom what)
{
    asked = what; asked_at = g_get_monotonic_time();
    XConvertSelection(dpy, A[A_CLIPBOARD], what, A[A_PROP], win, CurrentTime);
    XFlush(dpy);
}

static void deliver(char **p, int n, int cut)
{
    asked = None;
    pthread_mutex_lock(&mu);
    freev(got, ngot > 0 ? ngot : 0);
    got = p; ngot = n; got_cut = cut;
    pthread_mutex_unlock(&mu);
    poke_main();
}

static int checking_targets;

static void on_notify(XSelectionEvent *e)
{
    if (e->selection != A[A_CLIPBOARD]) return;
    char *data = NULL;
    size_t len = 0;
    Atom type = None;
    if (e->target == A[A_TARGETS]) {          /* does it hold files? (for the menu) */
        if (e->property != None) read_prop(e->property, &type, &data, &len);
        checking_targets = 0;
        int has = 0;
        if (data && (type == XA_ATOM || type == A[A_TARGETS]))   /* (some older programs say TARGETS) */
            for (size_t k = 0; k + sizeof(long) <= len; k += sizeof(long)) {
                Atom a = (Atom)*(unsigned long *)(data + k);
                if (a == A[A_GNOME] || a == A[A_URIS]) has = 1;
            }
        pthread_mutex_lock(&mu); clip_has = has; pthread_mutex_unlock(&mu);
        free(data);
        return;
    }
    if (asked == None || e->target != asked) return;   /* an answer to nothing we're waiting for */
    if (e->property != None) read_prop(e->property, &type, &data, &len);
    if (!data || !len) {
        free(data);
        if (asked == A[A_GNOME]) { request(A[A_URIS]); return; }    /* not a file manager: a plain list? */
        deliver(NULL, 0, 0);
        return;
    }
    int cut = 0;
    char *text = data;
    if (asked == A[A_GNOME]) {
        char *nl = strchr(data, '\n');
        cut = !strncmp(data, "cut", 3);
        text = nl ? nl + 1 : data + len;
    }
    char **p;
    int n = parse_uris(text, &p);
    free(data);
    deliver(p, n, cut);
}

/* ---- dragging out (we're the source; XDND version 5) ------------------------------ */

static void send_msg(Window to, Window about, Atom type, long l1, long l2, long l3, long l4)
{
    XEvent e = {0};
    e.xclient.type = ClientMessage;
    e.xclient.window = about;
    e.xclient.message_type = type;
    e.xclient.format = 32;
    e.xclient.data.l[0] = (long)win;
    e.xclient.data.l[1] = l1; e.xclient.data.l[2] = l2; e.xclient.data.l[3] = l3; e.xclient.data.l[4] = l4;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(ignore_err);
    XSendEvent(dpy, to, False, NoEventMask, &e);
    XSync(dpy, False);
    XSetErrorHandler(old);
}

static int aware(Window w, Window *to)
{
    Atom type; int fmt; unsigned long n, after; unsigned char *d = NULL;
    int ver = 0;
    *to = w;
    if (XGetWindowProperty(dpy, w, A[A_AWARE], 0, 1, False, XA_ATOM, &type, &fmt, &n, &after, &d) == Success && d && n) ver = (int)*(Atom *)d;
    if (d) XFree(d);
    if (!ver) return 0;
    d = NULL;
    if (XGetWindowProperty(dpy, w, A[A_PROXY], 0, 1, False, XA_WINDOW, &type, &fmt, &n, &after, &d) == Success && d && n) *to = *(Window *)d;
    if (d) XFree(d);
    return ver;
}

static Window find_target(int x, int y, int *ver, Window *to)
{
    Window root = DefaultRootWindow(dpy), cur = root, child;
    int tx, ty;
    *ver = 0;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(ignore_err);
    for (int depth = 0; depth < 32; depth++) {
        if (!XTranslateCoordinates(dpy, root, cur, x, y, &tx, &ty, &child) || child == None) break;
        cur = child;
        if ((*ver = aware(cur, to))) break;
    }
    XSetErrorHandler(old);
    if (!*ver || cur == own) { *ver = 0; return None; }
    return cur;
}

static void leave(void)
{
    if (target) send_msg(target_to, target, A[A_LEAVE], 0, 0, 0, 0);
    target = target_to = None; accepted = 0; status_wait = 0;
}

static void position(int x, int y)
{
    int ver;
    Window to, t = find_target(x, y, &ver, &to);
    if (t != target) {
        leave();
        if (t) {
            target = t; target_to = to; target_ver = ver > 5 ? 5 : ver;
            send_msg(to, t, A[A_ENTER], (long)target_ver << 24, (long)A[A_URIS], (long)A[A_UTF8], (long)A[A_TEXT]);
        }
    }
    if (!target) { pthread_mutex_lock(&mu); drag_ok = 0; pthread_mutex_unlock(&mu); return; }
    if (status_wait) { have_pos = 1; pend_x = x; pend_y = y; return; }   /* one at a time */
    send_msg(target_to, target, A[A_POSITION], 0, ((long)x << 16) | (y & 0xffff), (long)drag_time, (long)A[A_COPY]);
    status_wait = 1; have_pos = 0;
}

static void on_client(XClientMessageEvent *e)
{
    if (e->message_type == A[A_STATUS] && (Window)e->data.l[0] == target) {
        accepted = e->data.l[1] & 1;
        status_wait = 0;
        pthread_mutex_lock(&mu); drag_ok = accepted; pthread_mutex_unlock(&mu);
        poke_main();
        if (have_pos) position(pend_x, pend_y);
    }
}

static void drop(void)
{
    /* the last position may not have been answered yet: wait a little for it */
    for (int k = 0; k < 50 && status_wait && target; k++) {
        XEvent e;
        while (XPending(dpy)) {
            XNextEvent(dpy, &e);
            if (e.type == ClientMessage) on_client(&e.xclient);
            else if (e.type == SelectionRequest) answer_request(&e.xselectionrequest);
        }
        struct timespec ts = {0, 10 * 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    if (!target || !accepted) { leave(); return; }
    send_msg(target_to, target, A[A_DROP], 0, (long)drag_time, 0, 0);
    /* it'll ask for the files, then say it's finished: serve it for a while */
    for (int k = 0; k < 500; k++) {
        XEvent e;
        int fin = 0;
        while (XPending(dpy)) {
            XNextEvent(dpy, &e);
            if (e.type == SelectionRequest) answer_request(&e.xselectionrequest);
            else if (e.type == ClientMessage && e.xclient.message_type == A[A_FINISHED]) fin = 1;
        }
        if (fin) break;
        struct timespec ts = {0, 10 * 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    target = target_to = None; accepted = 0;
}

/* ---- the thread -------------------------------------------------------------------- */

/* does what another program holds on the clipboard include files? (for Paste in the menus) */
static void check_targets(Time t)
{
    pthread_mutex_lock(&mu); clip_ours = 0; clip_has = 0; pthread_mutex_unlock(&mu);
    checking_targets = 1;
    XConvertSelection(dpy, A[A_CLIPBOARD], A[A_TARGETS], targets_prop, win, t);
    XFlush(dpy);
}

static void *run(void *arg)
{
    (void)arg;
    struct pollfd pf[2] = {{ConnectionNumber(dpy), POLLIN, 0}, {pipe_fd[0], POLLIN, 0}};
    /* XFixes tells of changes only: what was put there before Atlas started is asked for now */
    Window first = XGetSelectionOwner(dpy, A[A_CLIPBOARD]);
    if (first != None && first != win) check_targets(CurrentTime);
    for (;;) {
        while (XPending(dpy)) {
            XEvent e;
            XNextEvent(dpy, &e);
            if (e.type == SelectionRequest) answer_request(&e.xselectionrequest);
            else if (e.type == SelectionClear && e.xselectionclear.selection == A[A_CLIPBOARD]) {
                pthread_mutex_lock(&mu); clip_ours = 0; pthread_mutex_unlock(&mu);
            } else if (e.type == SelectionNotify) on_notify(&e.xselection);
            else if (e.type == ClientMessage) on_client(&e.xclient);
            else if (fixes_ev >= 0 && e.type == fixes_ev + XFixesSelectionNotify) {
                XFixesSelectionNotifyEvent *f = (XFixesSelectionNotifyEvent *)&e;
                if (f->owner != win && f->owner != None) check_targets(f->selection_timestamp);
                else if (f->owner == None) { pthread_mutex_lock(&mu); clip_has = 0; pthread_mutex_unlock(&mu); }
            }
        }
        /* what the main thread wants */
        pthread_mutex_lock(&mu);
        int offer_now = want_offer, ask_now = want_clip, cmd = drag_cmd, x = drag_x, y = drag_y;
        char **dp = NULL; int ndp = 0;
        if (cmd == 1) { dp = drag_p; ndp = ndrag_p; drag_p = NULL; ndrag_p = 0; }
        want_offer = want_clip = 0; drag_cmd = 0;
        char **op = NULL; int nop = 0, cut = 0;
        if (offer_now) { op = offer; nop = noffer; cut = offer_cut; offer = NULL; noffer = 0; }
        pthread_mutex_unlock(&mu);

        if (offer_now) {
            char *list = uri_list(op, nop, "\n");
            freev(op, nop);
            Time t = server_time();
            pthread_mutex_lock(&mu);
            free(clip_data); clip_data = list; clip_cut = cut; clip_time = t;
            pthread_mutex_unlock(&mu);
            XSetSelectionOwner(dpy, A[A_CLIPBOARD], win, t);
            int mine = XGetSelectionOwner(dpy, A[A_CLIPBOARD]) == win;
            pthread_mutex_lock(&mu); clip_ours = mine; pthread_mutex_unlock(&mu);
        }
        if (ask_now) {
            if (XGetSelectionOwner(dpy, A[A_CLIPBOARD]) == None) deliver(NULL, 0, 0);
            else request(A[A_GNOME]);
        }
        if (asked != None && g_get_monotonic_time() - asked_at > 3 * G_USEC_PER_SEC) {   /* the owner never answered */
            log_error("pasting", "the program holding the clipboard didn't answer in 3 seconds");
            deliver(NULL, 0, 0);
        }
        if (cmd == 1) {
            char *list = uri_list(dp, ndp, "\n");
            freev(dp, ndp);
            free(drag_data);
            pthread_mutex_lock(&mu); drag_data = list; drag_ok = 0; pthread_mutex_unlock(&mu);
            drag_time = server_time();
            XSetSelectionOwner(dpy, A[A_XSEL], win, drag_time);
            drag_on = 1; target = None;
            position(x, y);
        } else if (cmd == 2 && drag_on) position(x, y);
        else if (cmd == 3 && drag_on) { drop(); drag_on = 0; }
        else if (cmd == 4 && drag_on) { leave(); drag_on = 0; }
        XFlush(dpy);

        if (poll(pf, 2, 1000) > 0 && (pf[1].revents & POLLIN)) {
            char b[64];
            if (read(pipe_fd[0], b, sizeof b) < 0) { /* nothing */ }
        }
    }
    return NULL;
}

int xshare_init(unsigned wake, unsigned long own_window)
{
    wake_ev = wake;
    own = (Window)own_window;
    XInitThreads();
    if (!(dpy = XOpenDisplay(NULL))) return -1;
    if (pipe2(pipe_fd, O_CLOEXEC | O_NONBLOCK)) return -1;
    XInternAtoms(dpy, (char **)names, A_N, False, A);
    targets_prop = XInternAtom(dpy, "ATLAS_TARGETS", False);
    XSetWindowAttributes at = {0};
    at.event_mask = PropertyChangeMask;
    win = XCreateWindow(dpy, DefaultRootWindow(dpy), -10, -10, 1, 1, 0, CopyFromParent, InputOnly, CopyFromParent, CWEventMask, &at);
    int eb, er;
    if (XFixesQueryExtension(dpy, &eb, &er)) {
        fixes_ev = eb;
        XFixesSelectSelectionInput(dpy, win, A[A_CLIPBOARD], XFixesSetSelectionOwnerNotifyMask);
    }
    XFlush(dpy);
    pthread_t t;
    if (pthread_create(&t, NULL, run, NULL)) return -1;
    pthread_detach(t);
    return 0;
}

static char **dupv(char *const *v, int n)
{
    char **o = calloc((size_t)n + 1, sizeof *o);
    for (int k = 0; k < n; k++) o[k] = strdup(v[k]);
    return o;
}

void xshare_offer(char *const *paths, int n, int cut)
{
    if (!dpy) return;
    pthread_mutex_lock(&mu);
    freev(offer, noffer);
    offer = dupv(paths, n); noffer = n; offer_cut = cut; want_offer = 1;
    clip_ours = 1;                           /* as good as: the thread takes it at once */
    pthread_mutex_unlock(&mu);
    poke_thread();
}

int xshare_ours(void) { if (!dpy) return 1; pthread_mutex_lock(&mu); int o = clip_ours; pthread_mutex_unlock(&mu); return o; }
int xshare_has_files(void) { if (!dpy) return 0; pthread_mutex_lock(&mu); int h = clip_has && !clip_ours; pthread_mutex_unlock(&mu); return h; }

void xshare_ask(void)
{
    if (!dpy) return;
    pthread_mutex_lock(&mu);
    freev(got, ngot > 0 ? ngot : 0); got = NULL; ngot = -1;
    want_clip = 1;
    pthread_mutex_unlock(&mu);
    poke_thread();
}

int xshare_take(char ***paths, int *cut)
{
    pthread_mutex_lock(&mu);
    int n = ngot;
    if (n >= 0) { *paths = got; *cut = got_cut; got = NULL; ngot = -1; }
    pthread_mutex_unlock(&mu);
    return n;
}

void xshare_drag(char *const *paths, int n)
{
    if (!dpy) return;
    int x, y;
    SDL_GetGlobalMouseState(&x, &y);
    pthread_mutex_lock(&mu);
    freev(drag_p, ndrag_p);
    drag_p = dupv(paths, n); ndrag_p = n; drag_cmd = 1; drag_x = x; drag_y = y; drag_ok = 0;
    pthread_mutex_unlock(&mu);
    poke_thread();
}

void xshare_drag_at(int x, int y)
{
    if (!dpy) return;
    pthread_mutex_lock(&mu);
    if (drag_cmd != 1) drag_cmd = 2;
    drag_x = x; drag_y = y;
    pthread_mutex_unlock(&mu);
    poke_thread();
}

int xshare_drag_ok(void) { pthread_mutex_lock(&mu); int o = drag_ok; pthread_mutex_unlock(&mu); return o; }

void xshare_drag_end(int dropped)
{
    if (!dpy) return;
    pthread_mutex_lock(&mu);
    drag_cmd = dropped ? 3 : 4;
    pthread_mutex_unlock(&mu);
    poke_thread();
}

int xshare_shift(void)
{
    if (!dpy) return 0;
    Window r, c;
    int rx, ry, wx, wy;
    unsigned mask = 0;
    XLockDisplay(dpy);
    XQueryPointer(dpy, DefaultRootWindow(dpy), &r, &c, &rx, &ry, &wx, &wy, &mask);
    XUnlockDisplay(dpy);
    return (mask & ShiftMask) != 0;
}

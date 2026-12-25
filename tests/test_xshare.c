/* xshare.c: Paste is offered when another program holds files on the clipboard.
 * Needs an X server of its own: make test runs it under xvfb-run (never on the
 * desktop's own screen); without one it's skipped. A stand-in program here holds
 * the clipboard and answers TARGETS; nothing is pasted, opened or run. */
#define _GNU_SOURCE
#include "../src/xshare.c"
#include "check.h"

/* xshare.c reports to Atlas's own report file: not here */
void log_error(const char *what, const char *fmt, ...) { (void)what; (void)fmt; }
void log_gap(const char *what, const char *fmt, ...) { (void)what; (void)fmt; }

static Display *d2;
static Window holder;
static Atom offer_targets[3];
static int noffer_targets;

/* the stand-in takes the clipboard */
static void hold_clipboard(int files)
{
    Atom clip = XInternAtom(d2, "CLIPBOARD", False);
    offer_targets[0] = XInternAtom(d2, "TARGETS", False);
    offer_targets[1] = files ? XInternAtom(d2, "x-special/gnome-copied-files", False) : XInternAtom(d2, "UTF8_STRING", False);
    offer_targets[2] = files ? XInternAtom(d2, "text/uri-list", False) : XA_STRING;
    noffer_targets = 3;
    XSetSelectionOwner(d2, clip, holder, CurrentTime);
    XFlush(d2);
}

/* the stand-in answers; and how long until xshare says want */
static int wait_for(int want)
{
    for (int t = 0; t < 300; t++) {            /* 3 s */
        while (XPending(d2)) {
            XEvent e;
            XNextEvent(d2, &e);
            if (e.type != SelectionRequest) continue;
            XSelectionRequestEvent *r = &e.xselectionrequest;
            XSelectionEvent ev = {0};
            ev.type = SelectionNotify; ev.requestor = r->requestor; ev.selection = r->selection;
            ev.target = r->target; ev.time = r->time; ev.property = None;
            if (r->target == offer_targets[0]) {
                XChangeProperty(d2, r->requestor, r->property, XA_ATOM, 32, PropModeReplace, (unsigned char *)offer_targets, noffer_targets);
                ev.property = r->property;
            }
            XSendEvent(d2, r->requestor, False, 0, (XEvent *)&ev);
            XFlush(d2);
        }
        if (xshare_has_files() == want) return 1;
        usleep(10000);
    }
    return 0;
}

int main(void)
{
    if (!getenv("ATLAS_TEST_XVFB") || !getenv("DISPLAY")) { printf("xshare       skipped (needs its own Xvfb: make test)\n"); return 0; }
    XInitThreads();
    d2 = XOpenDisplay(NULL);
    CHECK(d2 != NULL);
    if (!d2) return check_done("xshare");
    holder = XCreateSimpleWindow(d2, DefaultRootWindow(d2), 0, 0, 1, 1, 0, 0, 0);

    /* files on the clipboard before Atlas starts: Paste from the first */
    hold_clipboard(1);
    CHECK_EQ(xshare_init(0, 0), 0);
    CHECK(wait_for(1));
    /* text only: no Paste */
    hold_clipboard(0);
    CHECK(wait_for(0));
    /* files again, while it runs (XFixes says so) */
    hold_clipboard(1);
    CHECK(wait_for(1));
    /* the formats: 32 is longs in memory */
    CHECK_EQ(prop_bytes(32, 3), 3 * sizeof(long));
    CHECK_EQ(prop_bytes(16, 3), 3 * sizeof(short));
    CHECK_EQ(prop_bytes(8, 3), 3);
    XCloseDisplay(d2);
    return check_done("xshare");
}

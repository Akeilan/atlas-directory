/* Atlas: the desktop's menu, and its other boxes, in windows of their own.
 *
 * On the desktop (atlas --desktop) Atlas's window is the desktop itself, kept under every
 * other window, so a menu drawn in it would open under them. There the menu gets a small
 * popup window instead (override-redirect, _NET_WM_WINDOW_TYPE_POPUP_MENU), placed at the
 * click and drawn by the same draw_menu() with the same GL context.
 *
 * While it's open it holds the pointer and the keyboard, as menus do, so a click on another
 * program's window closes it and Escape works wherever the focus was. The grab is held on a
 * connection of its own: SDL lets go of any grab on its connection whenever the pointer
 * enters one of its windows. What arrives there is handed on as the SDL events the menu
 * already answers to. The file manager's own window keeps its menu inside it.
 *
 * The desktop's Properties card, its name box (renaming, Go to, Connect) and its question
 * box get the same: each a popup window just round what it draws, drawn by the same code
 * into a viewport set so the desktop's places land in it. Clicks in them are handed on in
 * the desktop's places, so they're answered as before. */
#include "app.h"
#include <X11/keysym.h>

static SDL_Window *pop;
static Uint32 pop_id;
static int shown, grabbed, pw, ph, px, py;
static Display *gd;                               /* the grab's own connection */
static Window desk_w;                             /* the grab's window: the desktop's, the whole screen */
static Uint32 wake_ev = (Uint32)-1;
static SDL_TimerID tick;

typedef struct { SDL_Window *w; Uint32 id; Window xw; int shown, x, y, cw, ch; } PopBox;   /* x, y: in the desktop's window */
enum { B_CARD, B_EDIT, B_ASK, NBOX };
static PopBox box[NBOX];
static Display *xd;                               /* SDL's connection: raising the windows */
static Window menu_xw;
static int restack;

static Uint32 wake_soon(Uint32 interval, void *arg)    /* (SDL's timer thread) look at the grab's events */
{
    (void)arg;
    SDL_Event e = {0};
    e.type = wake_ev;
    SDL_PushEvent(&e);
    return interval;
}

static void pop_place(int w, int h)
{
    int wx = 0, wy = 0;
    SDL_GetWindowPosition(the_win, &wx, &wy);
    int x = wx + menu_x0 - 1, y = wy + menu_y0 - 1;   /* where the menu was asked for, on the screen */
    SDL_Rect b = {wx, wy, win_w, win_h};
    for (int d = 0; d < SDL_GetNumVideoDisplays(); d++) {   /* the monitor with the click on it */
        SDL_Rect r;
        SDL_Point p = {x, y};
        if (!SDL_GetDisplayBounds(d, &r) && SDL_PointInRect(&p, &r)) { b = r; break; }
    }
    if (x + w > b.x + b.w) x = b.x + b.w - w - 4;
    if (y + h > b.y + b.h) y = b.y + b.h - h - 4;
    if (x < b.x) x = b.x;
    if (y < b.y) y = b.y;
    if (w != pw || h != ph) { SDL_SetWindowSize(pop, w, h); pw = w; ph = h; }
    if (!shown || x != px || y != py) { SDL_SetWindowPosition(pop, x, y); px = x; py = y; }
}

static void pop_grab(void)
{
    if (grabbed || !gd) return;
    const unsigned mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask;
    if (XGrabPointer(gd, desk_w, False, mask, GrabModeAsync, GrabModeAsync, None, None, CurrentTime) != GrabSuccess) {
        XFlush(gd);
        return;                                     /* someone else has it a moment: again next tick */
    }
    XGrabKeyboard(gd, desk_w, False, GrabModeAsync, GrabModeAsync, CurrentTime);
    XFlush(gd);
    grabbed = 1;
}

static void pop_hide(void)
{
    if (tick) { SDL_RemoveTimer(tick); tick = 0; }
    if (grabbed && gd) { XUngrabKeyboard(gd, CurrentTime); XUngrabPointer(gd, CurrentTime); XFlush(gd); }
    grabbed = 0;
    if (shown) SDL_HideWindow(pop);
    shown = 0;
}

static void menu_frame(SDL_GLContext gl);

static Window xwin_of(SDL_Window *w)
{
    SDL_SysWMinfo wm;
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(w, &wm) || wm.subsystem != SDL_SYSWM_X11) return 0;
    xd = wm.info.x11.display;
    return wm.info.x11.window;
}

/* one of the desktop's boxes: drawn, then a window put round it */
static void box_frame(int k, SDL_GLContext gl)
{
    PopBox *b = &box[k];
    size_t from = text_queued();                  /* (nothing: the desktop's frame is flushed) */
    if (k == B_CARD) desk_draw_card();
    else if (k == B_EDIT) desk_draw_edit();
    else draw_box();
    float r[4];
    if (!text_bounds(from, r)) {                  /* nothing to show */
        if (b->shown) { SDL_HideWindow(b->w); b->shown = 0; }
        return;
    }
    int x0 = (int)floorf(r[0]) - 1, y0 = (int)floorf(r[1]) - 1, x1 = (int)ceilf(r[2]) + 1, y1 = (int)ceilf(r[3]) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > win_w) x1 = win_w;
    if (y1 > win_h) y1 = win_h;
    int w = x1 - x0, h = y1 - y0;
    if (!b->w) {
        b->w = SDL_CreateWindow("Atlas", x0, y0, w > 0 ? w : 1, h > 0 ? h : 1,
                                SDL_WINDOW_OPENGL | SDL_WINDOW_POPUP_MENU | SDL_WINDOW_BORDERLESS |
                                SDL_WINDOW_SKIP_TASKBAR | SDL_WINDOW_HIDDEN);
        if (!b->w) { fprintf(stderr, "atlas: a box's window: %s\n", SDL_GetError()); text_flush(win_w, win_h); return; }
        b->id = SDL_GetWindowID(b->w);
        b->xw = xwin_of(b->w);
        b->cw = w; b->ch = h; b->x = x0; b->y = y0;
    }
    if (w <= 0 || h <= 0) { text_flush(win_w, win_h); return; }
    int wx = 0, wy = 0;
    SDL_GetWindowPosition(the_win, &wx, &wy);
    if (w != b->cw || h != b->ch) { SDL_SetWindowSize(b->w, w, h); b->cw = w; b->ch = h; }
    if (!b->shown || x0 != b->x || y0 != b->y) { SDL_SetWindowPosition(b->w, wx + x0, wy + y0); b->x = x0; b->y = y0; }
    if (!b->shown) { SDL_ShowWindow(b->w); b->shown = 1; restack = 1; }
    if (xd) XSync(xd, False);                     /* its new size, before drawing into it */
    if (SDL_GL_MakeCurrent(b->w, gl)) { text_flush(win_w, win_h); return; }
    glViewport(-x0, y0 + h - win_h, win_w, win_h);   /* the desktop's places, seen through this window */
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    text_flush(win_w, win_h);
    if (k == B_CARD) desk_draw_picture();
    SDL_GL_SwapWindow(b->w);
}

/* after the desktop's frame: its boxes and menu, each in its own window */
void popmenu_draw(SDL_GLContext gl)
{
    for (int k = 0; k < NBOX; k++) box_frame(k, gl);
    menu_frame(gl);
    if (restack && xd) {                          /* newest at the top by itself: keep the order (the menu last) */
        for (int k = 0; k < NBOX; k++) if (box[k].shown && box[k].xw) XRaiseWindow(xd, box[k].xw);
        if (shown && menu_xw) XRaiseWindow(xd, menu_xw);
        XFlush(xd);
    }
    restack = 0;
    SDL_GL_MakeCurrent(the_win, gl);
    glViewport(0, 0, win_w, win_h);
}

static void menu_frame(SDL_GLContext gl)
{
    if (!menu_open) { if (shown) pop_hide(); return; }
    if (!pop) {
        pop = SDL_CreateWindow("Atlas menu", 0, 0, 64, 64,
                               SDL_WINDOW_OPENGL | SDL_WINDOW_POPUP_MENU | SDL_WINDOW_BORDERLESS |
                               SDL_WINDOW_SKIP_TASKBAR | SDL_WINDOW_HIDDEN);
        if (!pop) { fprintf(stderr, "atlas: the menu's window: %s\n", SDL_GetError()); return; }
        pop_id = SDL_GetWindowID(pop);
        menu_xw = xwin_of(pop);
        pw = ph = 64;
        SDL_SysWMinfo wm;
        SDL_VERSION(&wm.version);
        if (SDL_GetWindowWMInfo(the_win, &wm) && wm.subsystem == SDL_SYSWM_X11) {
            gd = XOpenDisplay(DisplayString(wm.info.x11.display));
            desk_w = wm.info.x11.window;
        }
        if (!gd) fprintf(stderr, "atlas: the menu can't hold the pointer: a click elsewhere won't close it\n");
        wake_ev = SDL_RegisterEvents(1);
    }
    int w, h;
    menu_size(&w, &h);
    pop_place(w, h);
    if (!shown) {
        SDL_ShowWindow(pop);                          /* mapped raised: on top */
        shown = 1;
        restack = 1;
        if (gd && wake_ev != (Uint32)-1) tick = SDL_AddTimer(10, wake_soon, NULL);
    }
    pop_grab();

    if (SDL_GL_MakeCurrent(pop, gl)) { fprintf(stderr, "atlas: the menu's window: %s\n", SDL_GetError()); return; }
    int sw = win_w, sh = win_h, sx = menu_x0, sy = menu_y0;
    win_w = w; win_h = h; menu_x0 = 1; menu_y0 = 1;   /* the menu fills its window: from here on its places are the window's */
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    draw_menu();
    text_flush(w, h);
    SDL_GL_SwapWindow(pop);
    win_w = sw; win_h = sh; menu_x0 = sx; menu_y0 = sy;
}

static void push_key(SDL_Keycode k)
{
    SDL_Event e = {0};
    e.type = SDL_KEYDOWN;
    e.key.windowID = SDL_GetWindowID(the_win);
    e.key.state = SDL_PRESSED;
    e.key.keysym.sym = k;
    e.key.keysym.scancode = SDL_GetScancodeFromKey(k);
    SDL_PushEvent(&e);
}

/* what the grab caught, as the events the menu answers to */
static void pop_drain(void)
{
    while (gd && XPending(gd)) {
        XEvent x;
        XNextEvent(gd, &x);
        if (x.type == MotionNotify || x.type == ButtonPress) {
            int mx = x.type == ButtonPress ? x.xbutton.x_root : x.xmotion.x_root;
            int my = x.type == ButtonPress ? x.xbutton.y_root : x.xmotion.y_root;
            SDL_Event e = {0};
            if (x.type == ButtonPress) {
                e.type = SDL_MOUSEBUTTONDOWN;
                e.button.windowID = pop_id;
                e.button.button = x.xbutton.button == Button1 ? SDL_BUTTON_LEFT : x.xbutton.button == Button2 ? SDL_BUTTON_MIDDLE
                                : x.xbutton.button == Button3 ? SDL_BUTTON_RIGHT : (Uint8)x.xbutton.button;
                e.button.state = SDL_PRESSED;
                e.button.clicks = 1;
                e.button.x = mx - px; e.button.y = my - py;
            } else {
                e.type = SDL_MOUSEMOTION;
                e.motion.windowID = pop_id;
                e.motion.x = mx - px; e.motion.y = my - py;
            }
            SDL_PushEvent(&e);
        } else if (x.type == KeyPress) {
            char s[8] = {0};
            KeySym ks = NoSymbol;
            int n = XLookupString(&x.xkey, s, sizeof s - 1, &ks, NULL);
            SDL_Keycode k = ks == XK_Escape ? SDLK_ESCAPE : ks == XK_Up ? SDLK_UP : ks == XK_Down ? SDLK_DOWN
                          : ks == XK_Return ? SDLK_RETURN : ks == XK_KP_Enter ? SDLK_KP_ENTER : ks == XK_BackSpace ? SDLK_BACKSPACE
                          : SDLK_UNKNOWN;
            if (k != SDLK_UNKNOWN) push_key(k);
            else if (n == 1 && (unsigned char)s[0] >= 32 && s[0] != 127 && ow_mode) {   /* typing finds a program */
                SDL_Event e = {0};
                e.type = SDL_TEXTINPUT;
                e.text.windowID = SDL_GetWindowID(the_win);
                unsigned char c = (unsigned char)s[0];    /* Latin-1, as UTF-8 */
                if (c < 0x80) e.text.text[0] = (char)c;
                else { e.text.text[0] = (char)(0xC0 | c >> 6); e.text.text[1] = (char)(0x80 | (c & 0x3F)); }
                SDL_PushEvent(&e);
            }
        }
    }
}

/* 1: the event was the menu's (the caller redraws) */
int popmenu_event(SDL_Event *ev)
{
    for (int k = 0; k < NBOX; k++) {              /* in one of the boxes: as if on the desktop, where it's drawn */
        PopBox *b = &box[k];
        if (!b->w) continue;
        Uint32 main_id = SDL_GetWindowID(the_win);
        if (ev->type == SDL_WINDOWEVENT && ev->window.windowID == b->id) return ev->window.event == SDL_WINDOWEVENT_EXPOSED;
        if (ev->type == SDL_MOUSEMOTION && ev->motion.windowID == b->id) { ev->motion.windowID = main_id; ev->motion.x += b->x; ev->motion.y += b->y; }
        if ((ev->type == SDL_MOUSEBUTTONDOWN || ev->type == SDL_MOUSEBUTTONUP) && ev->button.windowID == b->id) {
            ev->button.windowID = main_id; ev->button.x += b->x; ev->button.y += b->y;
        }
        if (ev->type == SDL_MOUSEWHEEL && ev->wheel.windowID == b->id) ev->wheel.windowID = main_id;
    }
    if (ev->type == wake_ev) {
        if (shown && menu_open) { pop_grab(); pop_drain(); }
        return 0;                                   /* nothing to draw for it: what it found comes next */
    }
    if (!shown || !menu_open) return 0;
    switch (ev->type) {
    case SDL_WINDOWEVENT:
        return ev->window.windowID == pop_id;
    case SDL_MOUSEMOTION:
        if (ev->motion.windowID != pop_id) return 1;   /* (from before the grab) */
        {
            int in = ev->motion.x >= 0 && ev->motion.y >= 0 && ev->motion.x < pw && ev->motion.y < ph;
            int k = in ? menu_item_at(ev->motion.x, ev->motion.y) : -1;
            if (k == menu_sel) return 0;
            menu_sel = k;
        }
        return 1;
    case SDL_MOUSEBUTTONDOWN: {                 /* a click on the menu picks; anywhere else closes it */
        int in = ev->button.windowID == pop_id && ev->button.x >= 0 && ev->button.y >= 0 && ev->button.x < pw && ev->button.y < ph;
        int k = in ? menu_item_at(ev->button.x, ev->button.y) : -1;
        menu_open = 0;
        if (k >= 0 && ev->button.button == SDL_BUTTON_LEFT) menu_do(k);
        if (!menu_open) pop_hide();
        return 1;
    }
    case SDL_MOUSEBUTTONUP:
    case SDL_MOUSEWHEEL:
        return ev->button.windowID == pop_id;
    }
    return 0;
}

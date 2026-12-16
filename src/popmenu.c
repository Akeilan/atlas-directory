/* Atlas: the desktop's menu in a window of its own.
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
 * already answers to. The file manager's own window keeps its menu inside it. */
#include "app.h"
#include <X11/keysym.h>

static SDL_Window *pop;
static Uint32 pop_id;
static int shown, grabbed, pw, ph, px, py;
static Display *gd;                               /* the grab's own connection */
static Window desk_w;                             /* the grab's window: the desktop's, the whole screen */
static Uint32 wake_ev = (Uint32)-1;
static SDL_TimerID tick;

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

/* after the desktop's frame: the menu, if one is open, in its own window */
void popmenu_draw(SDL_GLContext gl)
{
    if (!menu_open) { if (shown) pop_hide(); return; }
    if (!pop) {
        pop = SDL_CreateWindow("Atlas menu", 0, 0, 64, 64,
                               SDL_WINDOW_OPENGL | SDL_WINDOW_POPUP_MENU | SDL_WINDOW_BORDERLESS |
                               SDL_WINDOW_SKIP_TASKBAR | SDL_WINDOW_HIDDEN);
        if (!pop) { fprintf(stderr, "atlas: the menu's window: %s\n", SDL_GetError()); return; }
        pop_id = SDL_GetWindowID(pop);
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
    SDL_GL_MakeCurrent(the_win, gl);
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

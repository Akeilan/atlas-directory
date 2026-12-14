/* Atlas: fly over your folders.
 *
 *   atlas [FOLDER]        (default: your home folder)
 *
 * Folders are platforms, files are blocks on them (wider = bigger), and the tree
 * of folders runs away from you. Scanning happens in the background; the
 * landscape grows as folders are read. Nothing is drawn unless something moved.
 * A list on the right shows the folder you're at; the folders on screen are
 * watched, so changes on disk show up by themselves. */
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <ctype.h>
#include <dirent.h>
#include <epoxy/gl.h>
#include <errno.h>
#include <limits.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <pwd.h>
#include <grp.h>
#include <ftw.h>
#include <pthread.h>
#include <sys/statvfs.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#include "drives.h"
#include "trash.h"
#include "xfer.h"
#include "xshare.h"
#include "openwith.h"
#include "downloads.h"
#include "layout.h"
#include "math3d.h"
#include "ops.h"
#include "actions.h"
#include "orders.h"
#include "spots.h"
#include "preview.h"
#include "render.h"
#include "scan.h"
#include "text.h"
#include "tree.h"
#include "watch.h"
#include "network.h"
#include "archive.h"
#include "desk.h"
#include "log.h"
#include "slow.h"
#include <signal.h>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib.h>

extern char **environ;

typedef struct { float tx, tz, yaw, pitch, dist, ty; } Cam;   /* ty: how high the point looked at is (up in the sky, for the network) */

static Tree tree;
static Scene scene;
static Scanner *scanner, *netscan;
static Cam cam = {0, 0, 0, 0.873f, 30, 0}, cam_from, cam_to;   /* starts looking down at 50 degrees */
static double anim_t = 1;                 /* 0..1 while flying */
static uint32_t hover = NONE, focus = 0;
static uint32_t drv_hover = NONE;           /* a drive's island, base, gauge or mark under the pointer */

/* the drives: island 0 holds the start folder; the others, one per drive */
static Drive drv[MAX_DRIVES * 2];               /* the drives, then the computers on the network */
static int ndrv;
static Island isl[MAX_DRIVES * 2 + 1];
static int nisl, isl_drive[MAX_DRIVES * 2 + 1], isl_home_part = -1;
static Island trashes;                        /* the Trash folders: home's, and other drives' own (not drawn) */
static int trash_on = 0;                      /* the list on the right shows the Trash */
static char trash_lbl[ISLAND_PARTS][96];      /* "Trash", "Trash on Music" */
/* other programs: dragging out to them, them dragging in, pasting from them */
static int ext_drag = 0, dropping = 0;
static uint32_t paste_to = NONE;
static Atom xa_pos, xa_leave;
static char **drops; static int ndrops;
static SDL_Cursor *cur_yes, *cur_no;
/* the box at the top: a copy going on, a name already taken, or "delete for good?" */
enum { Q_NONE, Q_PURGE, Q_EMPTY, Q_LAUNCH, Q_RUN };   /* LAUNCH: a launcher not marked safe; RUN: a script: run it?
 */
static char confirm_path[PATH_MAX];
static int confirm = Q_NONE, ask_all = 0;
static uint32_t *confirm_ids; static int nconfirm;
typedef struct { float x, y, w, h; int act; } Btn;
enum { B_STOP, B_REPLACE, B_SKIP, B_BOTH, B_ALL, B_YES, B_NO, B_TRASH, B_EMPTY, B_RECENT, B_TERM, B_SHOW };
static Btn btns[8]; static int nbtn;
static float box_x0, box_y0, box_x1 = -1, box_y1;
static float button_w(const char *key, const char *label);
static void button_draw(float x, float y, const char *key, const char *label, int act, int on);
static int button_at(int x, int y);
static char isl_key[MAX_DRIVES * 2 + 1][64];
static int save_mode;
static void inspect(uint32_t i);
static int show_hidden = 0, win_w = 1280, win_h = 800;
static int mouse_x, mouse_y, need_pick = 0, mouse_in = 0;

static const uint8_t WHITE[4] = {255, 255, 255, 255}, DIM[4] = {178, 171, 230, 255},
                     CYAN[4] = {79, 227, 255, 255}, PINK[4] = {255, 79, 216, 255},
                     PANEL[4] = {11, 8, 32, 200}, LABEL_BG[4] = {11, 8, 32, 150};

/* search: results gathered into one neighbourhood in front of the tree */
#define MAX_RESULTS 2000
static uint32_t results[MAX_RESULTS], nresults = 0, total_matches = 0;
#define MAX_SCOPE 64
static uint32_t scope[MAX_SCOPE], nscope = 0;   /* search only inside these folders; none: everywhere */
static uint32_t shown_scope[MAX_SCOPE], nshown_scope = 0;   /* where the results on screen came from */
static Spot spots[MAX_RESULTS], sbase;
static char shown_query[256];
static int recent_on;                        /* the results are the files opened lately */
static uint32_t recent_away;                 /* and how many of those aren't on the map */
static uint32_t marked = NONE;               /* glows after "go to its location" */

/* the text box: searching, renaming */
enum { E_NONE, E_SEARCH, E_RENAME, E_SAVE, E_CONNECT, E_GOTO, E_BATCH, E_COPYTO, E_MOVETO };
static int editing = E_NONE, swallow_key = 0;
static char edit_buf[1024];
static char edit_tail[NAME_MAX + 1];         /* a new thing's extension, kept aside while its name is typed */
static int edit_fresh;                        /* the name is still the made-up one: typing replaces it */
static uint32_t edit_target = NONE;

/* selection (pink) and the clipboard */
static uint32_t *sel;
static uint32_t nsel, capsel;
static uint8_t *selmark;
static uint32_t capmark;
static uint32_t *clip;
static uint32_t nclip, capclip;
static int clip_cut = 0;

/* the list on the right */
#define ROW_H 24
static int panel_scroll = 0;
static uint32_t panel_dir = NONE - 1;        /* what the list showed last (to reset scrolling) */
static uint32_t *rows;
static uint32_t nrows, caprows;
static uint32_t panel_hover = NONE;          /* row under the pointer: a node, or UP_ROW */
#define UP_ROW 0xfffffffdu

/* right-click menu */
enum { A_OPEN, A_GOTO, A_WINDOW, A_CUT, A_COPY, A_PASTE, A_RENAME, A_TRASH, A_NEWDIR, A_PATH, A_SELALL, A_RESTORE, A_PURGE, A_EMPTY,
       A_OPENWITH, A_OWUSUAL, A_NOTHING, A_PAUSE, A_CANCEL, A_PIN, A_UNPIN, A_CONNECT,
       A_XHERE, A_XTO, A_COMPRESS, A_ZIP, A_TXZ, A_7Z, A_NEWFILE, A_EMPTYFILE, A_GOPATH, A_TERM, A_WHO, A_LINK,
       A_COPYTO, A_MOVETO, A_SENDTO, A_SCRIPTS, A_EMAIL, A_DESTPATH, A_PERM = 40, A_PERMIN = 50, A_TMPL = 60, A_APP = 100, A_DESK0 = 4900, A_ACTIONS = 4999, A_ACT = 5000,
       A_DEST = 6000, A_SCRFOLDER = 6999, A_SCRIPT = 7000 };   /* A_DESK0..: the desktop's */
typedef struct { int act; char label[96]; } Item;
#define MENU_MAX 32
static int perm_mode;                          /* the menu is the tick boxes of who may use perm_id */
static uint32_t perm_id = NONE;
static unsigned perm_now;
static char perm_text[10];
static float card_access_y = -1, card_app_y = -1;
static void perm_begin(uint32_t i);
static void perm_toggle(int bit);
static void perm_inside(void);
static int perm_poll(void);   /* the card's rows you can click, where they are */
static Item menu_items[MENU_MAX];
/* "Open with…": the menu turns into the list of programs; typing finds others */
/* a copy or move under way, drawn as an arc */
static int arc_live;                          /* moving: keep the frames coming */
static int arc_phase;                         /* 0 none, 1 under way, 2 the last block is on its way */
static int arc_cancelled;                     /* stopped from its menu: just take it away */
static float arc_top[3];                      /* the top of the arc, for the percentage */
static int arc_pct = -1, arc_paused, arc_top_shown;
/* the browser's downloads, falling from the sky */
static int dl_live;
static int menu_xfer = 0;                     /* the menu is the transfer's: pause, cancel */
static int ow_mode = 0, ow_make_usual = 0, ow_n = 0;
static char ow_query[64];
static char **ow_paths;
static int nmenu = 0, menu_open = 0, menu_x, menu_y, menu_x0, menu_y0, menu_sel = -1;
static uint32_t menu_target = NONE;          /* NONE: the ground (the folder you're at) */
#define MENU_ROW 28

/* moving things: hold the left button on a file or folder and drag it */
static uint32_t pressed_on = NONE, carrying = NONE;
static uint32_t folder_of(uint32_t i);
static uint32_t here(void);
static uint32_t inspected = NONE;            /* what the card on the right is about */
static int press_ctrl = 0, press_shift = 0;  /* held down at the press */
static uint32_t last_plain = NONE;           /* the last plain click: Ctrl+click adds to it */
static char notice[PATH_MAX * 2];
static double notice_at = 0;

static uint32_t pending_fly = NONE;     /* a folder just opened: fly once it is laid out */
static int tree_changed = 0, marks_changed = 0;
static double last_layout = 0;

/* live updates */
static uint32_t changed_dirs[256];
static int nchanged = 0;
static double changed_at = 0;
static int want_previews = 0;                /* the view changed: see which blocks are worth a preview */

static double now(void) { return SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }

/* the desktop (atlas --desktop, in desktop.inc) */
static int desk_mode;
static uint32_t dcard = NONE;                  /* its Properties card: about this */
static void desk_relayout(void);
static void desk_made(uint32_t id);
static int desk_menu_do(int a);
static const char *desk_spec_title(uint32_t id);   /* Computer, Home, Trash...: not in the tree */
static const char *desk_label(uint32_t id);         /* a launcher's own name */
static unsigned long desk_xwin;                /* its window, to tell it from other programs' */
static float ui_x, ui_y, ui_w = 1280, ui_h = 800;   /* where the boxes and notices go: the window, or the desktop's main screen */

static void human(uint64_t b, char *out, size_t n)
{
    const char *u[] = {"bytes", "KB", "MB", "GB", "TB", "PB"};
    double v = (double)b;
    int i = 0;
    while (v >= 1000 && i < 5) { v /= 1000; i++; }
    if (i == 0) snprintf(out, n, "%llu byte%s", (unsigned long long)b, b == 1 ? "" : "s");
    else snprintf(out, n, v < 10 ? "%.1f %s" : "%.0f %s", v, u[i]);
}

static void group(uint64_t v, char *out, size_t n)       /* 1234567 -> 1,234,567 */
{
    char raw[32];
    snprintf(raw, sizeof raw, "%llu", (unsigned long long)v);
    size_t len = strlen(raw), o = 0;
    for (size_t i = 0; i < len && o + 2 < n; i++) {
        out[o++] = raw[i];
        if ((len - i - 1) % 3 == 0 && i + 1 < len) out[o++] = ',';
    }
    out[o] = 0;
}

/* what Atlas says that means something didn't work, or wasn't there to do it with: kept in the record */
static void said_note(const char *msg)
{
    static const char *errs[] = {"Couldn't", "couldn't be", "No terminal", "That launcher can't", "Failed", "failed"};   /* not "Can't ...": those refuse a mistake */
    static const char *gaps[] = {"No program to", "Nothing to paste: the clipboard has no files", "isn't something Atlas"};
    for (size_t k = 0; k < sizeof gaps / sizeof *gaps; k++) if (strstr(msg, gaps[k])) { log_gap("said", "%s", msg); return; }
    for (size_t k = 0; k < sizeof errs / sizeof *errs; k++) if (strstr(msg, errs[k])) { log_error("said", "%s", msg); return; }
}

/* a key that does nothing here: kept in the record, as a sign of something people expect */
static void key_gap(const SDL_Keysym *ks)
{
    SDL_Keycode k = ks->sym;
    if (k == SDLK_LCTRL || k == SDLK_RCTRL || k == SDLK_LSHIFT || k == SDLK_RSHIFT || k == SDLK_LALT || k == SDLK_RALT ||
        k == SDLK_LGUI || k == SDLK_RGUI || k == SDLK_CAPSLOCK || k == SDLK_NUMLOCKCLEAR || k == SDLK_MODE || k == SDLK_UNKNOWN)
        return;
    int ctrl = ks->mod & KMOD_CTRL, alt = ks->mod & KMOD_ALT, shift = ks->mod & KMOD_SHIFT;
    const char *where = desk_mode ? "on the desktop" : "in a window";
    if (!ctrl && !alt && k < 128 && k > ' ') { log_gap("a key", "typing letters %s (only some letters do something)", where); return; }
    log_gap("a key", "%s%s%s%s %s", ctrl ? "Ctrl+" : "", alt ? "Alt+" : "", shift ? "Shift+" : "", SDL_GetKeyName(k), where);
}

static void say(const char *msg)
{
    snprintf(notice, sizeof notice, "%s", msg);
    notice_at = now();
    said_note(notice);
}

static void sayf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void sayf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(notice, sizeof notice, fmt, ap);
    va_end(ap);
    notice_at = now();
    said_note(notice);
}

static int top(uint32_t i) { return i < tree.count && tree.n[i].parent == NONE; }   /* a top folder (start, or a drive) */

static int trash_root(uint32_t i)               /* the top folder of a Trash */
{
    if (i == NONE) return 0;
    for (int p = 0; p < trashes.nparts; p++) if (trashes.root[p] == i) return p + 1;
    return 0;
}

static uint32_t root_of(uint32_t i) { while (tree.n[i].parent != NONE) i = tree.n[i].parent; return i; }
static int in_trash(uint32_t i) { return i < tree.count && !top(i) && trash_root(root_of(i)); }
static int trash_top(uint32_t i) { return i < tree.count && !top(i) && trash_root(tree.n[i].parent); }   /* directly in it */

static const char *short_name(uint32_t i)       /* a top folder shows its last part */
{
    int tp = top(i) ? trash_root(i) : 0;
    if (tp) return trash_lbl[tp - 1];
    if (top(i) && tree.n[i].net)                 /* a network share: the name it goes by, not gvfs's for it */
        for (int k = 0; k < nisl; k++)
            for (int p = 0; p < isl[k].nparts; p++)
                if (isl[k].root[p] == i && isl_drive[k] >= 0 && p < drv[isl_drive[k]].nparts) return drv[isl_drive[k]].parts[p].name;
    const char *nm = tree_name(&tree, i);
    const char *sl = top(i) ? strrchr(nm, '/') : NULL;
    return sl && sl[1] ? sl + 1 : nm;
}

static void relayout_soon(void) { tree_changed = 1; last_layout = 0; }

#define PANEL_W 340
static int panel_on = 1;
static int view_w(void) { return panel_on && !desk_mode && win_w > PANEL_W * 2 ? win_w - PANEL_W : win_w; }   /* the 3D part */

/* ---- camera -------------------------------------------------------------------- */

static void eye_of(const Cam *c, float e[3])
{
    e[0] = c->tx + c->dist * sinf(c->yaw) * cosf(c->pitch);
    e[1] = c->ty + c->dist * sinf(c->pitch);
    e[2] = c->tz + c->dist * cosf(c->yaw) * cosf(c->pitch);
}

static Mat4 view_proj(float eye[3])
{
    eye_of(&cam, eye);
    Mat4 p = mat_perspective(0.9f, (float)view_w() / (float)win_h, 0.3f, 4000);
    Mat4 v = mat_lookat(eye[0], eye[1], eye[2], cam.tx, cam.ty + 0.6f, cam.tz);
    return mat_mul(p, v);
}

static void fly_to(float tx, float tz, float dist)
{
    cam_from = cam;
    cam_to = cam;
    cam_to.tx = tx; cam_to.tz = tz; cam_to.dist = dist; cam_to.ty = 0;
    anim_t = 0;
}

/* on the way, turn to look along arm a, unless you're already looking more or less that way */
static void face_arm(int a)
{
    float want = scene.arm[a & 3].yaw, d = want - cam.yaw;
    d = remainderf(d, 6.2831853f);
    if (fabsf(d) > 0.785f) cam_to.yaw = cam.yaw + d;
}

static uint16_t open_count = 0;

static void open_dir(uint32_t i)            /* unfold a folder; its row goes to the back */
{
    Node *n = &tree.n[i];
    if (!n->collapsed) return;
    n->collapsed = 0;
    if (open_count < 65535) open_count++;
    n->opened = open_count;
    if (n->net && !n->scanned) {                /* on the network: read it now it's wanted */
        static GHashTable *asked;
        if (!asked) asked = g_hash_table_new(NULL, NULL);
        char p[PATH_MAX];
        if (!g_hash_table_contains(asked, GUINT_TO_POINTER(i)) && !tree_path(&tree, i, p, sizeof p)) {
            g_hash_table_add(asked, GUINT_TO_POINTER(i));
            scan_folder(netscan, i, p);
        }
    }
}

/* a transfer's destination: opened, if it isn't already, so what arrives can be
 * seen landing (and the folders it's in, should any be shut) */
static void open_dest(uint32_t to)
{
    if (to == NONE || !tree_alive(&tree, to) || tree.n[to].kind != K_DIR) return;
    uint32_t chain[256];
    int nc = 0;
    for (uint32_t a = to; a != NONE && nc < 256; a = tree.n[a].parent) chain[nc++] = a;
    int opened = 0;
    while (nc--) if (tree.n[chain[nc]].collapsed) { open_dir(chain[nc]); opened = 1; }
    if (opened) relayout_soon();
}

/* fold a folder and everything opened inside it; rows behind move up */
/* pinned folders: a red flag stands in each, for finding your way around.
 * As many as you like; they last as long as the window */
static uint32_t *pins;
static int npins, cappins;
static void say(const char *msg);

/* a pinned folder stays open, and so does any folder its flag stands inside */
static void arch_open(uint32_t i, int act);
static void arch_fold(uint32_t i);
static int is_archive(uint32_t i);
static void go_path(char *typed);
static void dest_go(const char *dst, int move);   /* Copy to, Move to */

static int keeps_open(uint32_t i)
{
    for (int k = 0; k < npins; k++) {
        uint32_t p = pins[k];
        if (!tree_alive(&tree, p)) continue;
        if (p == i) { say("It's pinned: remove the pin to close it"); return 1; }
        if (tree_within(&tree, p, i) && tree_visible(&tree, p, show_hidden)) {
            say("A pinned folder is inside it: remove that pin to close it");
            return 1;
        }
    }
    return 0;
}

static void close_dir(uint32_t i)
{
    if (keeps_open(i)) return;
    if (tree.n[i].arch) { arch_fold(i); return; }   /* an archive: back into a file */
    static uint32_t *stack;
    static uint32_t cap;
    uint32_t sp = 0;
    if (!cap) { cap = 4096; stack = malloc(cap * sizeof *stack); }
    stack[sp++] = i;
    while (sp) {
        uint32_t d = stack[--sp];
        tree.n[d].collapsed = 1;
        for (uint32_t c = tree.n[d].first; c != NONE; c = tree.n[c].next) {
            if (tree.n[c].kind != K_DIR || tree.n[c].collapsed) continue;
            if (sp == cap) { cap *= 2; stack = realloc(stack, cap * sizeof *stack); }
            stack[sp++] = c;
        }
    }
    if (marked != NONE && tree_within(&tree, marked, i) && marked != i) marked = NONE;
}

static void fly_to_node(uint32_t i)
{
    if (i == NONE || i >= tree.count || !tree_alive(&tree, i)) return;
    trash_on = 0;                              /* going somewhere: the list follows */
    Node *n = &tree.n[i];
    if (n->kind == K_DIR && n->collapsed) {
        open_dir(i);
        relayout_soon();
        pending_fly = i;
        return;
    }
    if (n->kind == K_DIR) {
        /* frame the platform together with its row of subfolders, wherever that is */
        /* in its arm's own frame, where it grows straight ahead */
        focus = i;
        int a = n->arm;
        float lx, lz;
        arm_local(&scene, a, n->x, n->z, &lx, &lz);
        float width = n->collapsed ? node_across(n) : n->span;
        float nearz = lz + node_depth(n) / 2, farz = lz - node_depth(n) / 2;
        if (!n->collapsed)
            for (uint32_t c = n->first; c != NONE; c = tree.n[c].next) {
                Node *k = &tree.n[c];
                if (k->kind != K_DIR || !(show_hidden || !k->hidden)) continue;
                float kx, kz;
                arm_local(&scene, a, k->x, k->z, &kx, &kz);
                if (kz - node_depth(k) / 2 < farz) farz = kz - node_depth(k) / 2;
            }
        float depth = nearz - farz;
        float size = width * 0.62f > depth * 1.1f ? width * 0.62f : depth * 1.1f;
        if (size > 3000) size = 3000;
        float wx, wz;
        arm_world(&scene, a, lx, (nearz + farz) / 2, &wx, &wz);
        fly_to(wx, wz, size + 8);
        cam_to.ty = node_y(n);
        face_arm(a);
    } else {
        focus = n->parent;
        fly_to(n->x, n->z, 7 + n->h);
        cam_to.ty = node_y(n);
        face_arm(n->arm);
    }
}

static void fit_all(void)
{
    if (scene.minx > scene.maxx) return;
    float wx = scene.maxx - scene.minx, wz = scene.maxz - scene.minz;
    float size = wx > wz ? wx : wz, dist = size * 0.75f + 10;
    float aspect = (float)view_w() / (float)win_h, half = tanf(0.45f) * aspect;   /* wide: far enough to see both ends */
    if (wx / 2 / half * 1.15f > dist) dist = wx / 2 / half * 1.15f;
    focus = 0;
    float cx = (scene.minx + scene.maxx) / 2, cz = (scene.minz + scene.maxz) / 2, top = 0;
    for (int k = 0; k < nisl; k++) if (isl[k].sky) top = SKY_Y + 2;   /* the network up in the sky: in view too */
    if (top > 0) {                              /* back off till every corner of it all is on screen */
        Cam c = cam;
        c.tx = cx; c.tz = cz; c.ty = top / 2;
        for (int it = 0; it < 40; it++) {
            c.dist = dist;
            float e[3];
            eye_of(&c, e);
            Mat4 vp = mat_mul(mat_perspective(0.9f, aspect, 0.3f, 4000), mat_lookat(e[0], e[1], e[2], c.tx, c.ty + 0.6f, c.tz));
            int in = 1;
            for (int q = 0; q < 8 && in; q++) {
                float sx, sy, d;
                in = project(vp, q & 1 ? scene.maxx : scene.minx, q & 2 ? top : 0, q & 4 ? scene.maxz : scene.minz,
                             view_w(), win_h, &sx, &sy, &d) && sx > 0 && sx < view_w() && sy > 40 && sy < win_h - 40;
            }
            if (in) break;
            dist *= 1.12f;
        }
        fly_to(cx, cz, dist);
        cam_to.ty = top / 2;
        return;
    }
    fly_to(cx, cz, dist);
}

/* ---- Recent: the desktop's own list of files opened lately (what Nemo's Recent
 * and every GTK app read and write), ~/.local/share/recently-used.xbel ---- */
static char *recent_file(void) { return g_build_filename(g_get_user_data_dir(), "recently-used.xbel", NULL); }

static void recent_add(const char *path)          /* a file Atlas opened goes on the list */
{
    char *xb = recent_file(), *uri = g_filename_to_uri(path, NULL, NULL);
    if (uri) {
        GBookmarkFile *bf = g_bookmark_file_new();
        g_bookmark_file_load_from_file(bf, xb, NULL);    /* none yet: a new list */
        char *ct = g_content_type_guess(path, NULL, 0, NULL), *mt = ct ? g_content_type_get_mime_type(ct) : NULL;
        g_bookmark_file_set_mime_type(bf, uri, mt ? mt : "application/octet-stream");
        g_bookmark_file_add_application(bf, uri, "Atlas", "atlas %u");
        GDateTime *t = g_date_time_new_now_utc();
        g_bookmark_file_set_visited_date_time(bf, uri, t);
        g_date_time_unref(t);
        g_bookmark_file_to_file(bf, xb, NULL);
        g_bookmark_file_free(bf);
        g_free(ct); g_free(mt);
    }
    g_free(uri); g_free(xb);
}

static uint32_t find_any(const char *path)       /* a file or a folder, if it's on the map */
{
    uint32_t d = tree_find(&tree, path);
    if (d != NONE) return d;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/');
    if (!sl || !sl[1]) return NONE;
    *sl = 0;
    uint32_t p = tree_find(&tree, dir[0] ? dir : "/");
    if (p == NONE) return NONE;
    for (uint32_t c = tree.n[p].first; c != NONE; c = tree.n[c].next)
        if (!strcmp(tree_name(&tree, c), sl + 1)) return c;
    return NONE;
}

typedef struct { uint32_t id; gint64 when; } RecentHit;
static int cmp_recent(const void *a, const void *b)
{
    gint64 x = ((const RecentHit *)a)->when, y = ((const RecentHit *)b)->when;
    return x < y ? 1 : x > y ? -1 : 0;           /* newest first */
}

static void clear_search(void);
static void show_recent(void)
{
    char *xb = recent_file();
    GBookmarkFile *bf = g_bookmark_file_new();
    gsize n = 0;
    char **uris = g_bookmark_file_load_from_file(bf, xb, NULL) ? g_bookmark_file_get_uris(bf, &n) : NULL;
    RecentHit *hit = calloc(n + 1, sizeof *hit);
    uint32_t nh = 0;
    recent_away = 0;
    for (gsize k = 0; k < n; k++) {
        char *path = g_str_has_prefix(uris[k], "file://") ? g_filename_from_uri(uris[k], NULL, NULL) : NULL;
        uint32_t i = path ? find_any(path) : NONE;
        if (i != NONE && tree_alive(&tree, i) && !top(i)) {
            GDateTime *v = g_bookmark_file_get_visited_date_time(bf, uris[k], NULL),
                      *m = g_bookmark_file_get_modified_date_time(bf, uris[k], NULL);
            gint64 tv = v ? g_date_time_to_unix(v) : 0, tm = m ? g_date_time_to_unix(m) : 0;
            hit[nh].id = i; hit[nh].when = tv > tm ? tv : tm; nh++;
        } else if (path && safe_access(path, F_OK) == 0) recent_away++;   /* still there, outside what's mapped */
        g_free(path);
    }
    g_strfreev(uris);
    g_bookmark_file_free(bf);
    g_free(xb);
    qsort(hit, nh, sizeof *hit, cmp_recent);
    clear_search();
    nresults = 0;
    for (uint32_t k = 0; k < nh && nresults < 200; k++) results[nresults++] = hit[k].id;
    free(hit);
    total_matches = nresults;
    nshown_scope = 0;
    recent_on = 1;
    trash_on = 0;
    relayout_soon();
    if (nresults) pending_fly = SEARCH_BASE;
    else say("Nothing on the Recent list yet (it fills as files are opened)");
}

static void spawn(char *const argv[])
{
    ow_spawn(argv);
}

/* ---- launchers (.desktop files) and programs: run, as Nemo does, after asking when it should ---- */

/* drives where every file looks runnable (FAT, exFAT, NTFS, most USB sticks): there the mark means nothing */
static int marks_all_runnable(const char *path)
{
    struct statfs sf;
    if (!slow_ok(path) || statfs(path, &sf)) return 1;
    unsigned long t = (unsigned long)sf.f_type;
    return t == 0x4d44 || t == 0x2011BAB0 || t == 0x5346544e || t == 0x7366746e || t == 0x65735546;
}

static int launcher_trusted(const char *path)   /* marked runnable (and not marked untrusted by Nemo), as Nemo does */
{
    struct stat st;
    if (safe_stat(path, &st) || !(st.st_mode & S_IXUSR)) return 0;
    GFile *f = g_file_new_for_path(path);
    GFileInfo *fi = g_file_query_info(f, "metadata::trusted", G_FILE_QUERY_INFO_NONE, NULL, NULL);
    int ok = !marks_all_runnable(path);            /* on such a drive only "Allow launching" counts */
    if (fi && g_file_info_has_attribute(fi, "metadata::trusted"))
        ok = !g_strcmp0(g_file_info_get_attribute_string(fi, "metadata::trusted"), "true");
    if (fi) g_object_unref(fi);
    g_object_unref(f);
    return ok;
}

static void launcher_trust(const char *path)
{
    struct stat st;
    if (!safe_stat(path, &st)) chmod(path, st.st_mode | S_IXUSR);
    GFile *f = g_file_new_for_path(path);
    g_file_set_attribute_string(f, "metadata::trusted", "true", G_FILE_QUERY_INFO_NONE, NULL, NULL);
    g_object_unref(f);
}

static int is_launcher_path(const char *path) { const char *d = strrchr(path, '.'); return d && !strcmp(d, ".desktop"); }

static void launch_desktop_file(const char *path)
{
    GDesktopAppInfo *ai = g_desktop_app_info_new_from_filename(path);
    if (!ai) { sayf("%s isn't a launcher that can be read", strrchr(path, '/') + 1); return; }
    GError *err = NULL;
    if (!g_app_info_launch(G_APP_INFO(ai), NULL, NULL, &err)) { sayf("Couldn't start it: %s", err->message); g_error_free(err); }
    else sayf("Starting %s…", g_app_info_get_display_name(G_APP_INFO(ai)));
    g_object_unref(ai);
}

static char *term_exec(char **arg)                 /* the desktop's terminal, and how it's told what to run */
{
    static const char *schemas[] = {"org.cinnamon.desktop.default-applications.terminal", "org.gnome.desktop.default-applications.terminal"};
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    *arg = NULL;
    for (int k = 0; k < 2 && src; k++) {
        GSettingsSchema *sc = g_settings_schema_source_lookup(src, schemas[k], TRUE);
        if (!sc) continue;
        GSettings *gs = g_settings_new(schemas[k]);
        char *t = g_settings_get_string(gs, "exec");
        *arg = g_settings_schema_has_key(sc, "exec-arg") ? g_settings_get_string(gs, "exec-arg") : NULL;
        g_object_unref(gs);
        g_settings_schema_unref(sc);
        char *f = t && *t ? g_find_program_in_path(t) : NULL;
        if (f) { g_free(f); return t; }
        g_free(t); g_free(*arg); *arg = NULL;
    }
    *arg = g_strdup("-e");
    return g_strdup("x-terminal-emulator");
}

static void run_program(const char *path, int in_term)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/');
    if (sl && sl != dir) *sl = 0;
    char *targ = NULL, *term = in_term ? term_exec(&targ) : NULL;
    char *argv[5];
    int n = 0;
    if (term) { argv[n++] = term; if (targ && *targ) argv[n++] = targ; }
    argv[n++] = (char *)path; argv[n] = NULL;
    GError *err = NULL;
    if (!g_spawn_async(dir, argv, NULL, (in_term ? G_SPAWN_SEARCH_PATH : 0) | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, NULL, &err)) {
        sayf("Couldn't run it: %s", err->message);
        g_error_free(err);
    } else sayf("Running %s%s", strrchr(path, '/') + 1, in_term ? " in a terminal" : "");
    g_free(term); g_free(targ);
}

static int is_script(const char *path)            /* runnable text (a script), not a built program */
{
    char head[2] = {0};
    if (!slow_ok(path)) return 0;                 /* a network drive that isn't answering */
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t r = read(fd, head, 2);
    close(fd);
    if (r == 2 && head[0] == '#' && head[1] == '!') return 1;
    char *ct = g_content_type_guess(path, NULL, 0, NULL);
    int text = ct && g_content_type_is_a(ct, "text/plain");
    g_free(ct);
    return text;
}

static char *nemo_pref(const char *key)            /* Nemo's own setting, if it's there */
{
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *sc = src ? g_settings_schema_source_lookup(src, "org.nemo.preferences", TRUE) : NULL;
    if (!sc) return NULL;
    char *v = NULL;
    if (g_settings_schema_has_key(sc, key)) { GSettings *g = g_settings_new("org.nemo.preferences"); v = g_settings_get_string(g, key); g_object_unref(g); }
    g_settings_schema_unref(sc);
    return v;
}

/* 1: it was a launcher or a program, and is taken care of */
static int open_runnable(uint32_t i, const char *path)
{
    if (tree.n[i].kind == K_DIR || tree.n[i].inarch) return 0;
    if (is_launcher_path(path)) {
        if (launcher_trusted(path)) launch_desktop_file(path);
        else { snprintf(confirm_path, sizeof confirm_path, "%s", path); confirm = Q_LAUNCH; }
        return 1;
    }
    struct stat st;
    if (safe_stat(path, &st) || !S_ISREG(st.st_mode) || !(st.st_mode & S_IXUSR)) return 0;
    if (!is_script(path)) {                         /* a built program (or an AppImage): it runs */
        char *ct = g_content_type_guess(path, NULL, 0, NULL);
        int prog = ct && (g_content_type_is_a(ct, "application/x-executable") || g_content_type_is_a(ct, "application/x-sharedlib") ||
                          g_content_type_is_a(ct, "application/vnd.appimage") || g_content_type_is_a(ct, "application/x-iso9660-appimage"));
        g_free(ct);
        if (!prog) return 0;
        run_program(path, 0);
        return 1;
    }
    char *how = nemo_pref("executable-text-activation");
    int r = 1;
    if (how && !strcmp(how, "launch")) run_program(path, 0);
    else if (how && !strcmp(how, "display")) r = 0;
    else { snprintf(confirm_path, sizeof confirm_path, "%s", path); confirm = Q_RUN; }
    g_free(how);
    return r;
}

/* a file opens in its usual app; a folder opens here */
static void open_node(uint32_t i)
{
    char path[PATH_MAX];
    if (i == NONE || i >= tree.count || tree_path(&tree, i, path, sizeof path)) return;
    if (tree.n[i].kind == K_DIR) { fly_to_node(i); return; }
    if (is_archive(i)) { arch_open(i, 0); return; }   /* opens in place, like a folder */
    struct stat st;
    if (tree.n[i].kind == K_LINK && !safe_stat(path, &st) && S_ISDIR(st.st_mode)) {   /* a link to a folder: go there */
        char real[PATH_MAX];
        if (safe_realpath(path, real)) { go_path(real); return; }
    }
    if (open_runnable(i, path)) return;
    char *argv[] = {"xdg-open", path, NULL};
    spawn(argv);
    recent_add(path);
}

static void show_as_text(const char *path)          /* a script: what's in it, in the usual text editor */
{
    GAppInfo *ai = g_app_info_get_default_for_type("text/plain", FALSE);
    GList *l = g_list_prepend(NULL, g_file_new_for_path(path));
    GError *err = NULL;
    if (!ai || !g_app_info_launch(ai, l, NULL, &err)) { sayf("No program to show text with%s%s", err ? ": " : "", err ? err->message : ""); if (err) g_error_free(err); }
    else recent_add(path);
    g_list_free_full(l, g_object_unref);
    if (ai) g_object_unref(ai);
}

static int self_exe(char *out, size_t n)          /* this program, to start another window of it */
{
    ssize_t l = readlink("/proc/self/exe", out, n - 1);
    if (l <= 0) return -1;
    out[l] = 0;
    return 0;
}

/* another Atlas window: on a folder, or on a file's folder with the file picked out */
static void open_in_window(uint32_t i)
{
    char path[PATH_MAX], self[PATH_MAX];
    if (i == NONE || tree_path(&tree, i, path, sizeof path)) return;
    if (self_exe(self, sizeof self)) { say("Couldn't open a new window"); return; }
    char *argv[] = {self, path, NULL};
    spawn(argv);
}

/* the terminal the desktop is set to use (Cinnamon's setting, as Nemo reads it),
 * opened in a folder */
static void open_in_terminal(uint32_t i)
{
    char path[PATH_MAX];
    if (i == NONE || tree_path(&tree, i, path, sizeof path)) return;
    if (tree.n[i].kind != K_DIR) { char *sl = strrchr(path, '/'); if (sl && sl != path) *sl = 0; }   /* a file: its folder */
    char *term = NULL;
    static const char *schemas[] = {"org.cinnamon.desktop.default-applications.terminal",
                                    "org.gnome.desktop.default-applications.terminal"};
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    for (int k = 0; k < 2 && !term && src; k++) {
        GSettingsSchema *sc = g_settings_schema_source_lookup(src, schemas[k], TRUE);
        if (!sc) continue;
        GSettings *gs = g_settings_new(schemas[k]);
        term = g_settings_get_string(gs, "exec");
        g_object_unref(gs);
        g_settings_schema_unref(sc);
        char *found = term && *term ? g_find_program_in_path(term) : NULL;
        if (!found) { g_free(term); term = NULL; }
        g_free(found);
    }
    static const char *usual[] = {"x-terminal-emulator", "gnome-terminal", "mate-terminal", "xfce4-terminal",
                                  "konsole", "tilix", "kitty", "alacritty", "xterm"};
    for (size_t k = 0; !term && k < sizeof usual / sizeof *usual; k++) {
        char *f = g_find_program_in_path(usual[k]);
        if (f) { g_free(f); term = g_strdup(usual[k]); }
    }
    if (!term) { say("No terminal program found"); return; }
    char *argv[] = {term, NULL};                /* it starts where it's started from */
    GError *err = NULL;
    if (!g_spawn_async(path, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, NULL, &err)) {
        sayf("Couldn't open %s: %s", term, err->message);
        g_error_free(err);
    }
    g_free(term);
}

/* ---- selection ----------------------------------------------------------------- */

static int is_sel(uint32_t i) { return i < capmark && selmark[i]; }

static void sel_mark(uint32_t i, int on)
{
    if (i >= capmark) {
        uint32_t c = capmark ? capmark : 1024;
        while (c <= i) c *= 2;
        selmark = realloc(selmark, c);
        memset(selmark + capmark, 0, c - capmark);
        capmark = c;
    }
    selmark[i] = (uint8_t)on;
}

static void sel_clear(void)
{
    for (uint32_t k = 0; k < nsel; k++) sel_mark(sel[k], 0);
    if (nsel) marks_changed = 1;
    nsel = 0;
}

static void sel_add(uint32_t i)
{
    if (i == NONE || i >= tree.count || top(i) || is_sel(i)) return;
    if (nsel == capsel) { capsel = capsel ? capsel * 2 : 64; sel = realloc(sel, capsel * sizeof *sel); }
    sel[nsel++] = i;
    sel_mark(i, 1);
    marks_changed = 1;
}

static void sel_toggle(uint32_t i)
{
    if (i == NONE || i >= tree.count || top(i)) return;
    if (!is_sel(i)) { sel_add(i); return; }
    sel_mark(i, 0);
    for (uint32_t k = 0; k < nsel; k++) if (sel[k] == i) { sel[k] = sel[--nsel]; break; }
    marks_changed = 1;
}

/* add to the selection; the first time, what was just clicked plainly comes along */
static void select_also(uint32_t i)
{
    if (!nsel && last_plain != NONE && last_plain != i && tree_alive(&tree, last_plain) &&
        !tree_within(&tree, i, last_plain) && !tree_within(&tree, last_plain, i)) sel_add(last_plain);
    last_plain = NONE;
    sel_add(i);
}

/* add every file of the same type in the same folder (not in its subfolders) */
static void select_type(uint32_t i)
{
    const char *type = tree_type(&tree, i);
    int count = 0;
    last_plain = NONE;
    for (uint32_t c = tree.n[tree.n[i].parent].first; c != NONE; c = tree.n[c].next) {
        const Node *n = &tree.n[c];
        if (n->kind == K_DIR || (n->hidden && !show_hidden && c != i) || !tree_same_type(&tree, c, i)) continue;
        sel_add(c);
        count++;
    }
    char msg[PATH_MAX];
    snprintf(msg, sizeof msg, "%d %s%s%s in %s", count, *type ? type : "", *type ? " file" : "file", count == 1 ? "" : "s",
             short_name(tree.n[i].parent));
    say(msg);
}

/* Shift+Tab: the next way of arranging a folder: by name, newest first, by type.
 * Acts on the folders selected, or the one clicked, or else the one you're at. */
static uint32_t keep_still = NONE;           /* stays where it is on screen when its size changes */
static float still_x, still_z;

static void next_order(void)
{
    static const char *what[O_COUNT] = {"by name", "newest first", "grouped by type"};
    uint32_t first = NONE, *dirs = malloc((nsel + 1) * sizeof *dirs);
    int n = 0;
    for (uint32_t k = 0; k < nsel; k++) {
        Node *d = &tree.n[sel[k]];
        if (d->kind != K_DIR) continue;
        if (first == NONE) { first = sel[k]; d->order = (uint8_t)((d->order + 1) % O_COUNT); }
        else d->order = tree.n[first].order;
        dirs[n++] = sel[k];
    }
    if (first == NONE) {
        first = inspected != NONE && tree_alive(&tree, inspected) ? folder_of(inspected) : here();
        tree.n[first].order = (uint8_t)((tree.n[first].order + 1) % O_COUNT);
        dirs[0] = first;
        n = 1;
    }
    orders_set(&tree, dirs, (uint32_t)n);
    free(dirs);
    keep_still = first; still_x = tree.n[first].x; still_z = tree.n[first].z;
    char msg[PATH_MAX];
    if (n > 1) snprintf(msg, sizeof msg, "%d folders: %s", n, what[tree.n[first].order]);
    else snprintf(msg, sizeof msg, "%s: %s", short_name(first), what[tree.n[first].order]);
    say(msg);
    relayout_soon();
}

static void sel_prune(void)                  /* drop what's no longer there */
{
    for (uint32_t k = 0; k < nsel;)
        if (!tree_alive(&tree, sel[k])) { sel_mark(sel[k], 0); sel[k] = sel[--nsel]; marks_changed = 1; }
        else k++;
    for (uint32_t k = 0; k < nclip;)
        if (!tree_alive(&tree, clip[k])) clip[k] = clip[--nclip]; else k++;
    if (focus != NONE && !tree_alive(&tree, focus)) focus = 0;
}

/* what an action applies to: the selection if `i` is in it, else just `i` */
static uint32_t *targets_for(uint32_t i, int *n)
{
    static uint32_t one;
    if (i != NONE && is_sel(i)) { *n = (int)nsel; return sel; }
    if (i == NONE && nsel) { *n = (int)nsel; return sel; }
    one = i; *n = i == NONE ? 0 : 1;
    return &one;
}

static int desk_spec_on(uint32_t id);
static void apply_marks(void)                /* selected boxes glow pink */
{
    for (uint32_t k = 0; k < scene.nboxes; k++) {
        Box *b = &scene.boxes[k];
        int file = b->a >= 200, on = b->id < tree.count && is_sel(b->id);
        if (b->a == 253) continue;               /* the file about to be saved keeps its glow */
        if (b->id >= DRV_IDS && b->id < SEARCH_BASE) continue;   /* the drives' own things */
        if (b->id >= DESK_IDS && b->id < DRV_IDS) { b->a = desk_spec_on(b->id) ? 254 : 255; continue; }
        b->a = file ? (on ? 254 : 255) : (on ? 127 : 128);
    }
}

/* ---- search -------------------------------------------------------------------- */

static uint32_t layout_gen = 0;              /* counts layouts */

static void relayout(void)
{
    if (desk_mode) { desk_relayout(); return; }
    layout_gen++;
    orders_apply(&tree);
    layout_build(&tree, &scene, show_hidden, isl, nisl);
    if (nresults) layout_search(&tree, &scene, results, nresults, spots, &sbase);
    apply_marks();
    render_upload(&scene);
    preview_assign(&scene);
    want_previews = 1;
    watch_set(&tree, scene.dirs, scene.ndirs);
    marks_changed = 0;
}

static int cmp_result(const void *a, const void *b)
{
    const Node *x = &tree.n[*(const uint32_t *)a], *y = &tree.n[*(const uint32_t *)b];
    if ((x->kind == K_DIR) != (y->kind == K_DIR)) return x->kind == K_DIR ? -1 : 1;
    return x->size < y->size ? 1 : x->size > y->size ? -1 : 0;     /* biggest first */
}

static void fly_to_results(void)
{
    if (!nresults) return;
    float size = sbase.w * 0.62f > sbase.d * 1.1f ? sbase.w * 0.62f : sbase.d * 1.1f;
    focus = NONE;
    fly_to(sbase.x, sbase.z, size + 8);
}

static int in_scope(const uint32_t *sc, uint32_t n, uint32_t i)
{
    if (!n) return 1;
    for (uint32_t k = 0; k < n; k++) if (tree_within(&tree, i, sc[k]) && i != sc[k]) return 1;
    return 0;
}

/* Where a search will look: the folders Ctrl-selected, or else the folder whose
 * card is showing, or else everywhere. */
static void pick_scope(void)
{
    nscope = 0;
    for (uint32_t k = 0; k < nsel && nscope < MAX_SCOPE; k++)
        if (tree_alive(&tree, sel[k]) && tree.n[sel[k]].kind == K_DIR && !top(sel[k])) scope[nscope++] = sel[k];
    if (!nsel && inspected != NONE && inspected != 0 && tree_alive(&tree, inspected) && tree.n[inspected].kind == K_DIR)
        scope[nscope++] = inspected;
    for (uint32_t a = 0; a < nscope;) {          /* a folder inside another one chosen adds nothing */
        int inside = 0;
        for (uint32_t b = 0; b < nscope; b++) if (a != b && tree_within(&tree, scope[a], scope[b])) inside = 1;
        if (inside) scope[a] = scope[--nscope]; else a++;
    }
}

static void scope_words(const uint32_t *sc, uint32_t n, char *out, size_t cap)   /* "in Documents" */
{
    if (!n) { snprintf(out, cap, "everywhere"); return; }
    if (n == 1) {                                /* long names shortened */
        const char *nm = tree_name(&tree, sc[0]);
        if (strlen(nm) > 32) snprintf(out, cap, "in %.29s…", nm); else snprintf(out, cap, "in %s", nm);
        return;
    }
    snprintf(out, cap, "in %u folders", n);
}

static void run_search(const char *q)
{
    nresults = total_matches = 0;
    recent_on = 0;
    for (uint32_t k = 0; k < nscope; k++) {
        if (!tree_alive(&tree, scope[k])) { scope[k--] = scope[--nscope]; continue; }
    }
    memcpy(shown_scope, scope, nscope * sizeof *scope);
    nshown_scope = nscope;
    snprintf(shown_query, sizeof shown_query, "%s", q);
    if (q[0])
        for (uint32_t i = 1; i < tree.count; i++) {
            Node *n = &tree.n[i];
            if (!show_hidden && n->hidden) continue;
            if (!strcasestr(tree_name(&tree, i), q) || !tree_alive(&tree, i) || !in_scope(scope, nscope, i)) continue;
            total_matches++;
            if (nresults < MAX_RESULTS) results[nresults++] = i;
        }
    qsort(results, nresults, sizeof *results, cmp_result);
    relayout_soon();
    if (nresults) pending_fly = SEARCH_BASE;
}

static void clear_search(void)
{
    if (!nresults && !shown_query[0] && !recent_on) return;
    nresults = total_matches = 0;
    recent_on = 0;
    shown_query[0] = 0;
    if (focus == NONE) focus = 0;
    relayout_soon();
}

static void prune_results(void)
{
    uint32_t k = 0;
    for (uint32_t r = 0; r < nresults; r++) if (tree_alive(&tree, results[r])) results[k++] = results[r];
    nresults = k;
}

/* open every folder on the way down to i, then fly to it there */
static void go_to_location(uint32_t i)
{
    if (i == NONE || i >= tree.count || !tree_alive(&tree, i)) return;
    uint32_t chain[512]; int nc = 0;       /* top down, so each road ends behind the one before */
    for (uint32_t p = tree.n[i].parent; p != NONE && nc < 512; p = tree.n[p].parent) chain[nc++] = p;
    while (nc) open_dir(chain[--nc]);
    if (show_hidden == 0)
        for (uint32_t p = i; p != NONE; p = tree.n[p].parent)
            if (tree.n[p].hidden) { show_hidden = 1; break; }
    marked = i;
    relayout_soon();
    pending_fly = i;
}

/* ---- the drives -------------------------------------------------------------------- */

static const char *drive_name(const Drive *dv, char *out, size_t n)
{
    int named = -1, parts = 0;
    for (int p = 0; p < dv->nparts; p++) { parts++; if (!strncmp(dv->parts[p].name, "partition ", 10)) continue; named = p; }
    if (!strchr(dv->model, ' ') && parts == 1 && named == 0) snprintf(out, n, "%s drive", dv->parts[0].name);
    else snprintf(out, n, "%s", dv->model);
    return out;
}

/* which mount each top folder was read from: one that comes back is the same
 * folder again, read over, not a second copy */
static struct { uint32_t root; long long mid; } root_mid[128];
static int nroot_mid;

static long long *mid_of(uint32_t r)
{
    for (int k = 0; k < nroot_mid; k++) if (root_mid[k].root == r) return &root_mid[k].mid;
    if (nroot_mid == 128) return NULL;
    root_mid[nroot_mid].root = r; root_mid[nroot_mid].mid = -1;
    return &root_mid[nroot_mid++].mid;
}

static uint32_t root_for(const char *mount)     /* a mounted partition's top folder, read the first time */
{
    long long mid = slow_net(mount) ? -1 : drives_mount_id(mount);   /* a network share: never asked (it might not answer) */
    uint32_t r = tree_root_at(&tree, mount);
    if (r != NONE) {                              /* unmounted and back again between two looks: what it holds may differ */
        long long *m = mid_of(r);
        if (m && *m >= 0 && mid >= 0 && *m != mid) {
            ops_refresh(r);
            watch_set(&tree, NULL, 0);            /* its watches ended with the old mount: set afresh at the next layout */
        }
        if (m) *m = mid;
        return r;
    }
    if ((r = tree_revive_root(&tree, mount)) != NONE) ops_refresh(r);   /* back: the copy kept, brought up to date */
    else r = scan_add_root(scanner, &tree, mount);
    long long *m = r != NONE ? mid_of(r) : NULL;
    if (m) *m = mid;
    return r;
}

static float fullness(const Part *q)
{
    return q->mounted && q->used + q->avail ? (float)((double)q->used / (double)(q->used + q->avail)) : -1;
}

/* the Trash: home's, and that of any other drive that has one */
static void refresh_trashes(void)
{
    Island *is = &trashes;
    memset(is, 0, sizeof *is);
    char td[PATH_MAX], f[PATH_MAX];
    trash_home(td, sizeof td);
    snprintf(f, sizeof f, "%s/files", td);
    trash_ready();
    int np = 0;
    is->root[np] = root_for(f);
    snprintf(trash_lbl[np++], sizeof *trash_lbl, "Trash");
    for (int d = 0; d < ndrv; d++)
        for (int p = 0; p < drv[d].nparts && np < ISLAND_PARTS; p++) {
            const Part *q = &drv[d].parts[p];
            if (drv[d].net || !q->mounted || !strcmp(q->mount, "/")) continue;
            for (int form = 0; form < 2; form++) {
                if (form == 0) snprintf(f, sizeof f, "%s/.Trash-%u/files", q->mount, (unsigned)getuid());
                else snprintf(f, sizeof f, "%s/.Trash/%u/files", q->mount, (unsigned)getuid());
                struct stat sb;
                if (safe_stat(f, &sb) || !S_ISDIR(sb.st_mode)) continue;
                is->root[np] = root_for(f);
                snprintf(trash_lbl[np++], sizeof *trash_lbl, "Trash on %s", q->name);
                break;
            }
        }
    is->nparts = np;
}

/* the drive list changed (or arrived): islands to match; what was unmounted
 * leaves the picture */
static void refresh_islands(void)
{
    if (desk_mode) {                          /* the desktop: the drives as icons, no islands (nor reading them all) */
        ndrv = drives_get(drv, MAX_DRIVES);
        refresh_trashes();
        uint32_t gone[64];
        int ngone = 0;
        for (uint32_t k = 0; k < tree.nroots; k++)
            if (tree.roots[k] != 0 && !trash_root(tree.roots[k]) && ngone < 64) gone[ngone++] = tree.roots[k];
        for (int g = 0; g < ngone; g++) tree_drop_root(&tree, gone[g]);
        if (ngone) sel_prune();
        relayout_soon();
        return;
    }
    Island old[MAX_DRIVES * 2 + 1];
    char oldkey[MAX_DRIVES * 2 + 1][64];
    int nold = nisl;
    memcpy(old, isl, sizeof isl);
    memcpy(oldkey, isl_key, sizeof isl_key);
    ndrv = drives_get(drv, MAX_DRIVES);
    ndrv += network_get(drv + ndrv, MAX_DRIVES);

    char start[PATH_MAX] = "";                  /* which drive the start folder is on */
    tree_path(&tree, 0, start, sizeof start);
    int home = -1;
    size_t best = 0;
    isl_home_part = -1;
    for (int d = 0; d < ndrv; d++)
        for (int p = 0; p < drv[d].nparts; p++) {
            const Part *q = &drv[d].parts[p];
            size_t l = strlen(q->mount);
            if (drv[d].net || !q->mounted || strncmp(start, q->mount, l) || (l > 1 && start[l] && start[l] != '/')) continue;
            if (home < 0 || l > best) { home = d; best = l; isl_home_part = p; }
        }
    nisl = 0;
    Island *h = &isl[nisl];
    memset(h, 0, sizeof *h);
    h->nparts = 1; h->root[0] = 0; h->eject = -1;
    h->full[0] = home >= 0 ? fullness(&drv[home].parts[isl_home_part]) : -1;
    isl_drive[nisl] = home;
    snprintf(isl_key[nisl++], sizeof *isl_key, "start");
    for (int pass = 0; pass < 3; pass++)        /* drives inside the computer first, then the ones that come out, then the network */
        for (int d = 0; d < ndrv && nisl <= MAX_DRIVES * 2; d++) {
            Drive *dv = &drv[d];
            if (d == home || !dv->nparts || (dv->net ? 2 : (dv->removable || dv->rom)) != pass) continue;
            Island *is = &isl[nisl];
            memset(is, 0, sizeof *is);
            is->sky = dv->net;
            is->offline = dv->net && dv->offline;
            isl_drive[nisl] = d;
            snprintf(isl_key[nisl], sizeof *isl_key, "%s", dv->dev);
            is->nparts = dv->nparts < ISLAND_PARTS ? dv->nparts : ISLAND_PARTS;
            int eject = -1, spare = -1;          /* the eject button: on a mounted base with no other mark, if any */
            for (int p = 0; p < is->nparts; p++) {
                const Part *q = &dv->parts[p];
                is->root[p] = q->mounted ? root_for(q->mount) : NONE;
                is->full[p] = fullness(q);
                is->mark[p] = q->locked ? DW_LOCK : q->mounted && q->ro ? DW_RO : 0;
                if (!is->mark[p] && q->mounted && eject < 0) eject = p;
                if (!is->mark[p] && spare < 0) spare = p;
            }
            if (eject < 0) eject = spare >= 0 ? spare : 0;
            is->eject = (dv->removable || dv->rom) ? eject : -1;
            if (dv->net) {                       /* the network: disconnect, once something's connected */
                is->eject = -1;
                for (int p = 0; p < is->nparts && is->eject < 0; p++) if (dv->parts[p].mounted) is->eject = p;
            }
            for (int o = 0; o < nold; o++)        /* things only ever move right: keep where they stood */
                if (!strcmp(oldkey[o], isl_key[nisl]) && old[o].nparts == is->nparts)
                    memcpy(is->part_x, old[o].part_x, sizeof is->part_x);
            nisl++;
        }
    refresh_trashes();
    /* drives that went away: out of the picture */
    uint32_t gone[64];
    int ngone = 0;
    for (uint32_t k = 0; k < tree.nroots; k++) {
        uint32_t r = tree.roots[k];
        int kept = r == 0 || trash_root(r);
        for (int i = 1; i < nisl && !kept; i++)
            for (int p = 0; p < isl[i].nparts; p++) if (isl[i].root[p] == r) kept = 1;
        if (!kept && ngone < 64) gone[ngone++] = r;
    }
    for (int g = 0; g < ngone; g++) tree_drop_root(&tree, gone[g]);
    if (ngone) { sel_prune(); prune_results(); }
    relayout_soon();
}

static const Part *part_of(uint32_t id, const Drive **dv)   /* the partition a drive thing belongs to */
{
    uint32_t k = DRV_ISLAND(id), p = DRV_PART(id);
    if (k >= (uint32_t)nisl || isl_drive[k] < 0) return NULL;
    *dv = &drv[isl_drive[k]];
    if (k == 0) return isl_home_part >= 0 ? &(*dv)->parts[isl_home_part] : NULL;
    return p < (uint32_t)(*dv)->nparts ? &(*dv)->parts[p] : NULL;
}

static int trash_count(uint64_t *bytes)          /* everything in the Trash */
{
    int n = 0;
    *bytes = 0;
    for (int p = 0; p < trashes.nparts; p++) {
        uint32_t r = trashes.root[p];
        if (r == NONE || r >= tree.count) continue;
        n += (int)(tree.n[r].nfiles + tree.n[r].ndirs);
        *bytes += tree.n[r].size;
    }
    return n;
}

static void drive_click(uint32_t id, int twice)
{
    const Drive *dv = NULL;
    const Part *q = part_of(id, &dv);
    uint32_t what = DRV_WHAT(id);
    if (!dv) return;
    char sz[32];
    if (dv->net) {                               /* a computer on the network, or a phone */
        if (what == DW_EJECT) {
            if (ops_copying()) { say("Wait for the copying to finish, then disconnect"); return; }
            sayf("Disconnecting from %s…", dv->model);
            network_disconnect(dv);
        } else if (what == DW_BASE && q) {
            if (!twice) sayf("%s isn't connected: double-click to connect", q->name);
            else { sayf("Connecting to %s… (if it asks, type the password in the box that opens)", dv->model); network_connect(q->dev); }
        } else if (what != DW_BASE) inspect(NONE);
        return;
    }
    switch (what) {
    case DW_EJECT:
        if (save_mode) { say("Eject it after saving"); break; }
        if (ops_copying()) { say("Wait for the copying to finish, then eject"); break; }
        { char dn[128]; sayf("Ejecting %s…", drive_name(dv, dn, sizeof dn)); }
        drives_eject(dv);
        break;
    case DW_LOCK:
        if (q) { sayf("Unlocking %s: type its password in the box that opens", q->name); drives_unlock(q->dev, q->name); }
        break;
    case DW_RO:
        if (q) sayf("%s is read-only: you can look and copy from it, not change it", q->name);
        break;
    case DW_BASE:
        if (!q) break;
        if (q->nodisc) say("Put a disc in to see it");
        else if (!twice) sayf("%s isn't mounted: double-click to %s", q->name, q->locked ? "unlock it" : "mount it");
        else if (q->locked) { sayf("Unlocking %s: type its password in the box that opens", q->name); drives_unlock(q->dev, q->name); }
        else { sayf("Mounting %s…", q->name); drives_mount(q->dev); }
        break;
    case DW_GAUGE:
        if (q) { human(q->avail, sz, sizeof sz); sayf("%s free on %s", sz, q->name); }
        break;
    default:
        inspect(NONE);
        break;
    }
}

/* the bottom bar, for a drive thing under the pointer */
static void drive_words(uint32_t id, char *name, size_t nl, char *line, size_t ll)
{
    const Drive *dv = NULL;
    const Part *q = part_of(id, &dv);
    char a[32], b[32], c[32];
    name[0] = line[0] = 0;
    if (!dv) return;
    if (dv->net) {
        int on = 0, n = dv->nparts;
        for (int p = 0; p < n; p++) on += dv->parts[p].mounted;
        int phone = q && (!strcmp(q->fstype, "mtp") || !strcmp(q->fstype, "gphoto2"));
        switch (DRV_WHAT(id)) {
        case DW_SLAB:
            snprintf(name, nl, "%s", dv->model);
            if (dv->offline) snprintf(line, ll, "on the network · offline: didn't answer just now (asked every 30 s)");
            else snprintf(line, ll, "%s · %d of %d connected", phone ? "on USB" : "on the network", on, n);
            break;
        case DW_EJECT:
            snprintf(name, nl, "Disconnect %s", dv->model);
            snprintf(line, ll, "click: disconnect everything on it");
            break;
        default:
            if (!q) break;
            snprintf(name, nl, "%s", q->name);
            snprintf(line, ll, "%s · %s", q->fstype, dv->offline ? "offline: didn't answer just now · double-click to try anyway"
                                                   : q->mounted ? "connected" : "not connected · double-click to connect");
            break;
        }
        return;
    }
    switch (DRV_WHAT(id)) {
    case DW_SLAB: {
        int on = 0, n = dv->nparts;
        for (int p = 0; p < n; p++) on += dv->parts[p].mounted;
        human(dv->size, a, sizeof a);
        drive_name(dv, name, nl);
        if (DRV_ISLAND(id) == 0) snprintf(line, ll, "drive · %s · where %s is", a, short_name(0));
        else snprintf(line, ll, "%s · %s · %d of %d part%s mounted", dv->rom ? "disc drive" : dv->removable ? "removable drive" : "drive",
                      a, on, n, n == 1 ? "" : "s");
        break;
    }
    case DW_EJECT:
        char dn[128];
        snprintf(name, nl, "Eject %s", drive_name(dv, dn, sizeof dn));
        snprintf(line, ll, "click: unmount everything on it, then it's safe to pull out");
        break;
    case DW_LOCK:
        if (q) { snprintf(name, nl, "%s", q->name); snprintf(line, ll, "locked · click to type its password"); }
        break;
    case DW_RO:
        if (q) { snprintf(name, nl, "%s", q->name); snprintf(line, ll, "read-only · you can look and copy from it, not change it"); }
        break;
    case DW_GAUGE:
        if (q) {
            human(q->used, a, sizeof a); human(q->avail, b, sizeof b); human(q->used + q->avail, c, sizeof c);
            snprintf(name, nl, "%s", q->name);
            snprintf(line, ll, "%s used · %s free of %s (%.0f%% full)", a, b, c, 100.0 * fullness(q));
        }
        break;
    default:
        if (!q) break;
        human(q->size, a, sizeof a);
        snprintf(name, nl, "%s", q->name);
        if (q->nodisc) snprintf(line, ll, "no disc in the drive");
        else snprintf(line, ll, "%s · %s · %s", a, q->fstype, q->locked ? "locked · double-click to type its password"
                                                                         : "not mounted · double-click to mount it");
        break;
    }
}

/* ---- the text box ---------------------------------------------------------------- */

static void start_edit(int mode, uint32_t target, const char *initial, int swallow)
{
    editing = mode; edit_target = target; swallow_key = swallow;
    edit_tail[0] = 0; edit_fresh = 0;
    snprintf(edit_buf, sizeof edit_buf, "%s", initial ? initial : "");
    SDL_StartTextInput();
}

static void start_path_edit(int mode)            /* where you are, marked: type over it, or End to add to it */
{
    char p[PATH_MAX] = "";
    uint32_t d = here();
    if (d != NONE) tree_path(&tree, d, p, sizeof p);
    start_edit(mode, NONE, p, 0);
    if (strcmp(edit_buf, "/") && strlen(edit_buf) + 1 < sizeof edit_buf) strcat(edit_buf, "/");
    edit_fresh = 1;
}

static void start_dest_edit(int move) { start_path_edit(move ? E_MOVETO : E_COPYTO); }

static void start_goto(void)
{
    char p[PATH_MAX] = "";
    uint32_t d = here();
    if (d != NONE) tree_path(&tree, d, p, sizeof p);
    start_edit(E_GOTO, NONE, p, 0);
    if (strcmp(edit_buf, "/") && strlen(edit_buf) + 1 < sizeof edit_buf) strcat(edit_buf, "/");
    edit_fresh = 1;
}

/* ---- saving for another program ----------------------------------------------------
 * atlas --save [--folder DIR] [--name NAME] [--title TITLE]
 * The file to be saved shows as a glowing square where it will stand; type its
 * name, click a folder (or a file to replace) to put it there, Enter to save.
 * Prints the chosen path and exits 0; exits 1 if cancelled. Nothing is written:
 * the program that asked saves the file itself. */
static int save_mode = 0, save_confirm = 0, save_status = 1;
static char save_want[PATH_MAX];               /* the folder asked for */
static uint32_t ghost = NONE;                  /* the square; it lives in the tree, flagged */
static int running = 1, first_fit = 1;
static void save_commit(void);
static void inspect(uint32_t i);

/* on screen: its folder's platform is (files show even on a folder not opened) */
static int ghost_shown(void)
{
    return ghost != NONE && tree_alive(&tree, ghost) && tree_visible(&tree, tree.n[ghost].parent, show_hidden);
}

static void ghost_name(void)                    /* the square follows what is typed */
{
    if (ghost == NONE) return;
    const char *nm = edit_buf[0] && !strchr(edit_buf, '/') ? edit_buf : "untitled";
    if (strcmp(nm, tree_name(&tree, ghost))) { tree_rename(&tree, ghost, nm); relayout_soon(); }
    save_confirm = 0;
}

static void ghost_to(uint32_t dir)              /* into another folder */
{
    if (ghost == NONE || dir == NONE || tree.n[dir].kind != K_DIR || tree.n[ghost].parent == dir) return;
    tree_move(&tree, ghost, dir);
    save_confirm = 0;
    relayout_soon();
}

/* started on files ("Show in folder"): once they're read in, pick them out and go to them */
static char **reveal;
static int reveal_open;                      /* atlas --open: the archive revealed opens in place */
static int select_given;                     /* atlas --select: what's given is shown in its folder, a folder too */
static int nreveal;

static uint32_t find_item(const char *path)    /* a file or a folder */
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/');
    if (!sl) return NONE;
    const char *name = path + (sl - dir) + 1;
    if (sl == dir) dir[1] = 0; else *sl = 0;
    uint32_t d = tree_find(&tree, dir);
    if (d == NONE) return NONE;
    for (uint32_t c = tree.n[d].first; c != NONE; c = tree.n[c].next)
        if (!strcmp(tree_name(&tree, c), name)) return c;
    return NONE;
}

static void reveal_place(void)
{
    uint32_t first = NONE;
    int found = 0;
    if (!tree.count || !tree.n[0].scanned) return;   /* their folder isn't read yet */
    for (int k = 0; k < nreveal; k++) if (find_item(reveal[k]) != NONE) found++;
    if (found < nreveal && scan_busy(scanner)) return;   /* not all read yet */
    for (int k = 0; k < nreveal; k++) {
        uint32_t i = find_item(reveal[k]);
        if (i == NONE) continue;
        if (first == NONE) { sel_clear(); first = i; }
        if (tree.n[i].hidden && !show_hidden) show_hidden = 1;   /* e.g. a dot file */
        sel_add(i);
    }
    for (int k = 0; k < nreveal; k++) free(reveal[k]);
    free(reveal); reveal = NULL; nreveal = 0;
    if (first == NONE) return;
    inspect(first);
    if (reveal_open && is_archive(first)) arch_open(first, 0);
    reveal_open = 0;
    first_fit = 0;
    pending_fly = first;                         /* once laid out */
    relayout_soon();
}

/* the flags on pinned folders: a pole from the middle of the platform and a red
 * flag off it, facing you, the same size on screen near or far */
static int pins_shown;                         /* flags on screen: they wave, so keep drawing */

static void draw_pins(Mat4 vp, int w, int h)
{
    pins_shown = 0;
    enum { FILL = 20, CUTS = 4, MAXP = 512 };
    static float poles[6 * MAXP], cloth[6 * MAXP * (FILL + 1) * CUTS];
    int np = 0, nc = 0;
    float rx = cosf(cam.yaw), rz = -sinf(cam.yaw);   /* the screen's right, on the ground */
    float bx = -sinf(cam.yaw), bz = -cosf(cam.yaw);   /* and into the screen */
    float tm = (float)(SDL_GetTicks() % 1000000) / 1000.0f;
    float H = cam.dist * 0.13f;
    if (H < 2.0f) H = 2.0f;
    float fw = H * 0.6f, fh = H * 0.38f;
    for (int k = 0; k < npins && np < MAXP; k++) {
        uint32_t i = pins[k];
        if (!tree_alive(&tree, i) || tree.n[i].kind != K_DIR || !tree_visible(&tree, i, show_hidden)) continue;
        const Node *d = &tree.n[i];
        float x = d->x, y = node_y(d) + PLATFORM_H, z = d->z;
        float *q = poles + 6 * np++;             /* the pole */
        q[0] = x; q[1] = y; q[2] = z; q[3] = x; q[4] = y + H; q[5] = z;
        for (int r = 0; r <= FILL; r++) {        /* a pennant, in close strokes, with a ripple */
            float v = (float)r / FILL, yy = y + H - fh * v;
            float reach = 1 - fabsf(2 * v - 1);  /* full at the middle, nothing at top and bottom: half a rectangle */
            for (int c = 0; c < CUTS; c++) {
                float u0 = reach * c / CUTS, u1 = reach * (c + 1) / CUTS;
                /* a gentle wave running out along it, more the further from the pole */
                float s0 = sinf(u0 * 5.0f - tm * 2.6f + k) * fh * 0.12f * u0;
                float s1 = sinf(u1 * 5.0f - tm * 2.6f + k) * fh * 0.12f * u1;
                float d0 = sinf(u0 * 4.0f - tm * 1.9f + k) * fw * 0.10f * u0;
                float d1 = sinf(u1 * 4.0f - tm * 1.9f + k) * fw * 0.10f * u1;
                q = cloth + 6 * nc++;
                q[0] = x + rx * fw * u0 + bx * d0; q[1] = yy + s0; q[2] = z + rz * fw * u0 + bz * d0;
                q[3] = x + rx * fw * u1 + bx * d1; q[4] = yy + s1; q[5] = z + rz * fw * u1 + bz * d1;
            }
        }
    }
    pins_shown = np;
    if (!np) return;
    const float RED[3] = {1.0f, 0.12f, 0.14f}, POLE[3] = {0.95f, 0.85f, 0.9f};
    render_glow(vp, w, h, poles, np, POLE, 0.9f, 2.2f);
    render_glow(vp, w, h, cloth, nc, RED, 0.08f, 10);   /* strokes overlap: kept low, so it stays red */
    render_glow(vp, w, h, cloth, nc, RED, 0.3f, 5);
}

/* selected files light up the same way as the square of a file being saved */
static int sel_rays_shown;

static void draw_sel_rays(Mat4 vp)
{
    int shown = 0;
    for (uint32_t k = 0; k < nsel && shown < 400; k++) {
        uint32_t i = sel[k];
        if (!tree_alive(&tree, i) || i == ghost) continue;
        const Node *n = &tree.n[i];
        if (n->kind == K_DIR || n->parent == NONE || !tree_visible(&tree, n->parent, show_hidden)) continue;
        if (n->hidden && !show_hidden) continue;
        render_rays(vp, n->x, node_y(n) + PLATFORM_H + n->h, n->z, n->w, n->d);
        shown++;
    }
    sel_rays_shown = shown;
}

/* the asked-for folder has been read: put the square there and go to it */
static void save_place(void)
{
    if (ghost != NONE) return;
    uint32_t dir = tree_find(&tree, save_want);
    if (dir == NONE || !tree.n[dir].scanned) {
        if (scan_busy(scanner)) return;          /* not read yet */
        dir = 0;                                 /* it isn't there: start at the top */
    }
    if (tree.n[dir].hidden) show_hidden = 1;    /* e.g. somewhere in ~/.config */
    for (uint32_t a = dir; a != NONE; a = tree.n[a].parent) open_dir(a);
    ghost = tree_add_sorted(&tree, dir, "untitled", K_FILE, 0, (int64_t)time(NULL), 0);
    if (ghost == NONE) return;
    tree.n[ghost].ghost = 1;
    tree.files--;                                /* not a file yet */
    ghost_name();
    inspect(dir);                                /* the list shows where it goes */
    pending_fly = dir;
    first_fit = 0;
    relayout_soon();
}

/* a click in the landscape or the list: a folder takes the square; a file lends
 * its folder and its name (to replace it) */
static void save_pick(uint32_t i, int twice)
{
    if (ghost == NONE || i == NONE || i == ghost) return;
    if (tree.n[i].kind == K_DIR) { ghost_to(i); inspect(i); return; }
    ghost_to(tree.n[i].parent);
    snprintf(edit_buf, sizeof edit_buf, "%s", tree_name(&tree, i));
    ghost_name();
    inspect(i);
    if (twice) save_commit();
}

static void save_commit(void)
{
    if (ghost == NONE) { say("Still reading the folders…"); return; }
    const char *nm = edit_buf;
    if (!nm[0] || !strcmp(nm, ".") || !strcmp(nm, "..")) { say("Type a name for the file first"); return; }
    if (strchr(nm, '/')) { say("A name can't contain /"); return; }
    uint32_t dir = tree.n[ghost].parent;
    char path[PATH_MAX], full[PATH_MAX];
    if (tree_path(&tree, dir, path, sizeof path) ||
        snprintf(full, sizeof full, "%s/%s", strcmp(path, "/") ? path : "", nm) >= (int)sizeof full) { say("That name is too long"); return; }
    if (safe_access(path, W_OK | X_OK)) { sayf("You can't save in %s: pick another folder", tree_name(&tree, dir)); return; }
    struct stat st;
    if (safe_lstat(full, &st) == 0) {
        if (S_ISDIR(st.st_mode)) { sayf("There's a folder called %s here: choose another name", nm); return; }
        if (!save_confirm) { sayf("%s is already here. Press Enter again to replace it", nm); save_confirm = 1; return; }
    }
    printf("%s\n", full);
    fflush(stdout);
    save_status = 0;
    running = 0;
}

/* ---- typing a path (Ctrl+L) --------------------------------------------------------
 * On the map: fly there (a folder opens, a file is picked out). A folder off the map
 * (the map starts at the start folder, and drives) opens in a new window, as Nemo
 * would; an address (sftp://, smb://, \\server) connects. */
static void connect_to(char *s);

static void expand_path(const char *in, char *out, size_t n)   /* ~, file://, relative to here */
{
    char base[PATH_MAX] = "/";
    while (*in == ' ') in++;
    if (!strncmp(in, "file://", 7)) {
        char *f = g_filename_from_uri(in, NULL, NULL);
        snprintf(out, n, "%s", f ? f : in + 7);
        g_free(f);
    } else if (in[0] == '~' && (in[1] == '/' || !in[1])) snprintf(out, n, "%s%s", g_get_home_dir(), in + 1);
    else if (in[0] == '/') snprintf(out, n, "%s", in);
    else {
        tree_path(&tree, here(), base, sizeof base);
        snprintf(out, n, "%s/%s", base, in);
    }
    size_t l = strlen(out);
    while (l > 1 && out[l - 1] == '/') out[--l] = 0;      /* "Music/" is Music */
}

static void go_path(char *typed)
{
    char *s = g_strstrip(typed), want[PATH_MAX], real[PATH_MAX];
    if (!*s) return;
    if ((strstr(s, "://") && strncmp(s, "file://", 7)) || (s[0] == '\\' && s[1] == '\\')) { connect_to(s); return; }
    expand_path(s, want, sizeof want);
    struct stat st;
    if (safe_stat(want, &st)) {
        if (errno == ETIMEDOUT) sayf("The drive %s is on isn't answering", want);
        else sayf("Nothing is at %s", want);
        return;
    }
    if (!safe_realpath(want, real)) snprintf(real, sizeof real, "%s", want);
    uint32_t i = S_ISDIR(st.st_mode) ? tree_find(&tree, real) : find_item(real);
    if (i == NONE) i = S_ISDIR(st.st_mode) ? tree_find(&tree, want) : find_item(want);   /* as named, through a link */
    if (i != NONE && tree_alive(&tree, i)) {
        go_to_location(i);
        if (tree.n[i].kind == K_DIR) open_dir(i);
        inspect(i);
        return;
    }
    if (save_mode) { say("That's not on this map: choose a folder that is"); return; }
    char self[PATH_MAX];
    ssize_t l = readlink("/proc/self/exe", self, sizeof self - 1);
    if (l <= 0) { say("Couldn't open a new window"); return; }
    self[l] = 0;
    char *argv[] = {self, real, NULL};
    spawn(argv);
    char *nm = strrchr(real, '/');
    sayf("%s isn't on this map: opened it in a new window", nm && nm[1] ? nm + 1 : real);
}

/* Tab: finish the last part of the path, as far as it's certain */
static void path_complete(void)
{
    char full[PATH_MAX], dir[PATH_MAX];
    const char *typed = edit_buf;
    expand_path(typed, full, sizeof full);
    size_t tl = strlen(typed);
    int ends = tl && typed[tl - 1] == '/';
    if (ends) { snprintf(dir, sizeof dir, "%s", full); full[0] = 0; }
    else {
        char *sl = strrchr(full, '/');
        if (!sl) return;
        snprintf(dir, sizeof dir, "%.*s", (int)(sl - full) ? (int)(sl - full) : 1, full);
        memmove(full, sl + 1, strlen(sl + 1) + 1);  /* full: the part being typed */
    }
    GDir *d = g_dir_open(dir, 0, NULL);
    if (!d) return;
    const char *nm;
    char common[NAME_MAX + 1] = "";
    int n = 0, isdir = 0;
    size_t pl = strlen(full);
    while ((nm = g_dir_read_name(d))) {
        if (strncmp(nm, full, pl) || (nm[0] == '.' && full[0] != '.')) continue;
        char p[PATH_MAX];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, nm);
        int dd = !safe_stat(p, &st) && S_ISDIR(st.st_mode);
        if (!n++) { snprintf(common, sizeof common, "%s", nm); isdir = dd; }
        else {                                      /* the part they all share */
            size_t k = 0;
            while (common[k] && common[k] == nm[k]) k++;
            common[k] = 0;
        }
    }
    g_dir_close(d);
    if (!n) { say("Nothing here starts with that"); return; }
    size_t add = strlen(common) - pl;
    if (strlen(edit_buf) + add + 1 >= sizeof edit_buf) return;
    strcat(edit_buf, common + pl);
    if (n == 1 && isdir) strcat(edit_buf, "/");
    if (n > 1) sayf("%d match that: type more, then Tab again", n);
}

static void end_edit(int accept)
{
    int mode = editing;
    editing = E_NONE;
    SDL_StopTextInput();
    if (!accept) return;
    if (mode == E_RENAME && edit_tail[0]) {     /* the extension back on; nothing typed before it: as it was */
        if (!edit_buf[0]) return;
        if (strlen(edit_buf) + strlen(edit_tail) <= NAME_MAX) strcat(edit_buf, edit_tail);
    }
    if (mode == E_SEARCH) run_search(edit_buf);
    else if (mode == E_RENAME && ops_rename(edit_target, edit_buf)) relayout_soon();
    else if (mode == E_GOTO) go_path(edit_buf);
    else if (mode == E_COPYTO || mode == E_MOVETO) {
        char want[PATH_MAX], *s = g_strstrip(edit_buf);
        if (!*s) return;
        expand_path(s, want, sizeof want);
        dest_go(want, mode == E_MOVETO);
    }
    else if (mode == E_CONNECT) connect_to(edit_buf);
}

static void connect_to(char *typed)
{
    {
        char a[600], *s = g_strstrip(typed);
        if (!*s) return;
        if (s[0] == '\\' && s[1] == '\\') {             /* \\server\share */
            snprintf(a, sizeof a, "smb://%s", s + 2);
            for (char *c = a; *c; c++) if (*c == '\\') *c = '/';
        } else if (strstr(s, "://")) snprintf(a, sizeof a, "%s", s);
        else snprintf(a, sizeof a, "smb://%s", s);     /* a bare name or number: Windows-style sharing, as most boxes speak it */
        if (!strncmp(a, "smb://", 6) && !strchr(a + 6, '/')) strcat(a, "/");
        sayf("Connecting to %s… (if it asks, type the password in the box that opens)", a);
        network_add(a);
    }
}

/* ---- file actions ------------------------------------------------------------------ */

/* the folder something dropped or pasted at would land in */
static uint32_t folder_of(uint32_t i)
{
    if (i == NONE || i >= tree.count) return NONE;
    return tree.n[i].kind == K_DIR ? i : tree.n[i].parent;
}

static uint32_t drop_target(void) { return folder_of(hover); }

static uint32_t here(void)                    /* the folder you're at */
{
    return focus != NONE && !desk_mode ? focus : 0;   /* the desktop is always at its own folder */
}

static int arch_locked(const uint32_t *ids, int n, const char *doing);

static void clip_set(const uint32_t *t, int n, int cut, const char *what);

static void do_copy(uint32_t i, int cut)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    if (!n) { say("Nothing to copy: point at something or select it first"); return; }
    if (cut && arch_locked(t, n, "cut")) return;
    clip_set(t, n, cut, NULL);
}

static void clip_set(const uint32_t *t, int n, int cut, const char *what)
{
    if ((uint32_t)n > capclip) { capclip = (uint32_t)n * 2; clip = realloc(clip, capclip * sizeof *clip); }
    memcpy(clip, t, (size_t)n * sizeof *clip);
    nclip = (uint32_t)n; clip_cut = cut;
    char **paths = calloc((size_t)n, sizeof *paths), p[PATH_MAX];   /* and for other programs too */
    int np = 0;
    for (int k = 0; k < n; k++) if (!tree_path(&tree, t[k], p, sizeof p)) paths[np++] = strdup(p);
    xshare_offer(paths, np, cut);
    for (int k = 0; k < np; k++) free(paths[k]);
    free(paths);
    char msg[PATH_MAX + 64];
    if (what) snprintf(msg, sizeof msg, "Copied what's in %s: point at a folder and press Ctrl+V", what);
    else if (n == 1) snprintf(msg, sizeof msg, "%s %s: point at a folder and press Ctrl+V", cut ? "Cut" : "Copied", tree_name(&tree, t[0]));
    else snprintf(msg, sizeof msg, "%s %d items: point at a folder and press Ctrl+V", cut ? "Cut" : "Copied", n);
    say(msg);
}

static void paste_ours(uint32_t to)
{
    if (!nclip) { say("Nothing to paste: copy (Ctrl+C) or cut (Ctrl+X) something first"); return; }
    if (arch_locked(&to, 1, "paste into")) return;
    open_dest(to);
    if (clip_cut) {
        if (ops_move(clip, (int)nclip, to)) { nclip = 0; relayout_soon(); }
    } else {
        ops_copy(clip, (int)nclip, to);
        say(nclip == 1 ? "Copying…" : "Copying them…");
    }
}

static void do_paste(uint32_t to)
{
    if (to == NONE) to = here();
    if (save_mode) return;
    if (arch_locked(&to, 1, "paste into")) return;
    if (!xshare_ours()) { paste_to = to; xshare_ask(); return; }   /* another program's: ask it what */
    paste_ours(to);
}

/* ---- archives: opened in place (read-only), extracted, made --------------------------- */

enum { AX_LOOK, AX_HERE, AX_TO };
static struct { uint32_t id; int act, mounted; } awaits[32];   /* opening, and what to do once it's read */
static int nawait;
static uint32_t arch_ids[64];                   /* the archives open now */
static char *arch_file[64];                     /* and where each is, to close it should it vanish */
static int narch;

static int is_archive(uint32_t i)
{
    return i < tree.count && tree.n[i].kind == K_FILE && archive_can_open(tree_name(&tree, i));
}

/* inside an archive you can look and copy, nothing else; an open one stays as it is till it's closed */
static int arch_locked(const uint32_t *ids, int n, const char *doing)
{
    for (int k = 0; k < n; k++) {
        if (ids[k] == NONE || ids[k] >= tree.count) continue;
        const Node *a = &tree.n[ids[k]];
        if (a->inarch) {
            (void)doing; say("What's in an archive can't be changed: copy it out, or extract the archive");
            return 1;
        }
        if (a->arch && strcmp(doing, "paste into")) {
            sayf("Close %s first (double-click it), then you can %s it", tree_name(&tree, ids[k]), doing);
            return 1;
        }
        if (a->arch) { say("An archive is read-only: paste somewhere else, or extract it first"); return 1; }
    }
    return 0;
}

static void arch_await(uint32_t i, int act)
{
    for (int k = 0; k < nawait; k++) if (awaits[k].id == i) { if (act) awaits[k].act = act; return; }
    if (nawait < 32) { awaits[nawait].id = i; awaits[nawait].act = act; awaits[nawait++].mounted = tree.n[i].arch; }
}

static void arch_open(uint32_t i, int act)
{
    if (i == NONE || !tree_alive(&tree, i)) return;
    Node *n = &tree.n[i];
    if (n->arch) {                              /* open already */
        if (act) arch_await(i, act); else fly_to_node(i);
        return;
    }
    for (int k = 0; k < nawait; k++) if (awaits[k].id == i) { if (act) awaits[k].act = act; return; }   /* on its way */
    char p[PATH_MAX];
    if (tree_path(&tree, i, p, sizeof p)) return;
    arch_await(i, act);
    sayf("Opening %s…", tree_name(&tree, i));
    archive_mount(i, p);
}

static void arch_fold(uint32_t i)
{
    for (int k = 0; k < narch; k++)              /* archives opened inside it go first */
        if (arch_ids[k] != i && tree_within(&tree, arch_ids[k], i)) { arch_fold(arch_ids[k]); k = -1; }
    char p[PATH_MAX];
    int have = !tree_path(&tree, i, p, sizeof p);   /* its own path: the file itself */
    Node *n = &tree.n[i];
    while (n->first != NONE) tree_remove(&tree, n->first);
    n->arch = 0;
    tree_set_kind(&tree, i, K_FILE);
    tree_set_alias(i, NULL);
    for (int k = 0; k < narch; k++)
        if (arch_ids[k] == i) { free(arch_file[k]); narch--; arch_ids[k] = arch_ids[narch]; arch_file[k] = arch_file[narch]; break; }
    for (int k = 0; k < nawait; k++) if (awaits[k].id == i) { awaits[k] = awaits[--nawait]; break; }
    uint32_t m = 0;                              /* the clipboard: nothing that's gone */
    for (uint32_t k = 0; k < nclip; k++) if (tree_alive(&tree, clip[k])) clip[m++] = clip[k];
    nclip = m;
    for (int k = 0; k < npins;) if (!tree_alive(&tree, pins[k])) pins[k] = pins[--npins]; else k++;
    if (have) archive_unmount(p);
    sel_prune(); prune_results();
    relayout_soon();
}

static int arch_inside(uint32_t i, uint32_t *ids, int max)   /* what's directly in it */
{
    int n = 0;
    for (uint32_t c = tree.n[i].first; c != NONE && n < max; c = tree.n[c].next) ids[n++] = c;
    return n;
}

static void extract_here(uint32_t i)
{
    uint32_t par = tree.n[i].parent;
    if (par == NONE || tree.n[par].inarch || tree.n[par].arch) { say("Extract it somewhere outside the archive: use Extract to…"); return; }
    char stem[NAME_MAX + 1];
    archive_stem(tree_name(&tree, i), stem, sizeof stem);
    uint32_t ids[4096];
    int n = arch_inside(i, ids, 4096);
    if (!n) { sayf("%s is empty", tree_name(&tree, i)); return; }
    uint32_t to = ops_make_folder(par, stem);  /* a folder of its own: nothing spills out loose */
    if (to == NONE) return;
    open_dest(to);
    relayout_soon();
    ops_copy(ids, n, to);
    sayf("Extracting %s into %s…", tree_name(&tree, i), tree_name(&tree, to));
}

static void extract_to(uint32_t i)
{
    uint32_t ids[4096];
    int n = arch_inside(i, ids, 4096);
    if (!n) { sayf("%s is empty", tree_name(&tree, i)); return; }
    clip_set(ids, n, 0, tree_name(&tree, i));
}

/* opened (or not), and what was waiting on it done once it's read */
static int arch_poll(void)                      /* 1: something happened (redraw) */
{
    ArchiveJob j;
    int did = 0;
    while (archive_poll(&j)) {
        did = 1;
        if (j.kind == AJ_MADE) {
            const char *nm = strrchr(j.path, '/');
            nm = nm ? nm + 1 : j.path;
            if (!j.ok) { sayf("Couldn't make %s: %s", nm, j.err); continue; }
            char dir[PATH_MAX];
            snprintf(dir, sizeof dir, "%.*s", (int)(nm - 1 - j.path), j.path);
            uint32_t d = tree_find(&tree, dir);
            if (d != NONE) { ops_resync(d); relayout_soon(); }
            sayf("Made %s", nm);
            continue;
        }
        int w = -1;
        for (int k = 0; k < nawait; k++) if (awaits[k].id == j.id) w = k;
        if (w < 0 || !tree_alive(&tree, j.id) || tree.n[j.id].kind != K_FILE) {   /* gone meanwhile */
            if (j.ok && tree_alive(&tree, j.id) && !tree.n[j.id].arch) { char p[PATH_MAX]; if (!tree_path(&tree, j.id, p, sizeof p)) archive_unmount(p); }
            if (w >= 0) awaits[w] = awaits[--nawait];
            continue;
        }
        if (!j.ok) {
            sayf("Couldn't open %s: %s", tree_name(&tree, j.id), j.err);
            awaits[w] = awaits[--nawait];
            continue;
        }
        Node *n = &tree.n[j.id];
        n->arch = 1;                             /* first: what's read into it is inside it */
        tree_set_alias(j.id, j.path);
        tree_set_kind(&tree, j.id, K_DIR);
        n->collapsed = 0; n->scanned = 0;
        if (open_count < 65535) open_count++;
        n->opened = open_count;
        if (narch < 64) { char p[PATH_MAX]; arch_file[narch] = strdup(tree_path(&tree, j.id, p, sizeof p) ? "" : p); arch_ids[narch++] = j.id; }
        awaits[w].mounted = 1;
        scan_folder(scanner, j.id, j.path);
        relayout_soon();
        if (awaits[w].act == AX_LOOK) { pending_fly = j.id; awaits[w] = awaits[--nawait]; }
    }
    for (int k = 0; k < narch; k++) {           /* gone some other way (its folder to the Trash, say): let go of it */
        uint32_t i = arch_ids[k];
        if (tree_alive(&tree, i) && tree.n[i].arch) continue;
        tree_set_alias(i, NULL);
        if (tree.n[i].arch) { tree.n[i].arch = 0; tree_set_kind(&tree, i, K_FILE); }   /* should it ever come back: a file */
        if (arch_file[k][0]) archive_unmount(arch_file[k]);
        free(arch_file[k]); narch--; arch_ids[k] = arch_ids[narch]; arch_file[k] = arch_file[narch]; k--;
    }
    for (int k = 0; k < nawait; k++) {          /* read now: do what was asked */
        uint32_t i = awaits[k].id;
        if (!awaits[k].mounted || !tree_alive(&tree, i) || !tree.n[i].arch || !tree.n[i].scanned) continue;
        int act = awaits[k].act;
        awaits[k] = awaits[--nawait]; k--;
        if (act == AX_HERE) extract_here(i);
        else if (act == AX_TO) extract_to(i);
        did = 1;
    }
    return did;
}

static void do_compress(uint32_t i, int fmt)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    if (!n) return;
    uint32_t par = tree.n[t[0]].parent;
    for (int k = 0; k < n; k++) {
        if (tree.n[t[k]].parent != par) { say("Select things in one folder to put them in one archive"); return; }
        if (tree.n[t[k]].arch) { sayf("Close %s first (double-click it)", tree_name(&tree, t[k])); return; }
    }
    if (par == NONE || tree.n[par].inarch || tree.n[par].arch) { say("An archive is read-only: a new one can't go in it"); return; }
    char dir[PATH_MAX], base[NAME_MAX + 1], out[NAME_MAX + 1], test[PATH_MAX];
    if (tree_path(&tree, par, dir, sizeof dir)) return;
    if (n == 1) {                               /* named after it (a file without its extension) */
        const char *nm = tree_name(&tree, t[0]), *dot = strrchr(nm, '.');
        if (tree.n[t[0]].kind == K_DIR || !dot || dot == nm) snprintf(base, sizeof base, "%s", nm);
        else snprintf(base, sizeof base, "%.*s", (int)(dot - nm), nm);
    } else {                                    /* named after the folder they're in */
        const char *sl = strrchr(dir, '/');
        snprintf(base, sizeof base, "%s", sl && sl[1] ? sl + 1 : "Archive");
    }
    const char *ext = archive_ext(fmt);
    struct stat sb;
    for (int k = 1; k < 1000; k++) {
        if (k == 1) snprintf(out, sizeof out, "%.200s%s", base, ext);
        else snprintf(out, sizeof out, "%.200s (%d)%s", base, k, ext);
        snprintf(test, sizeof test, "%s/%s", dir, out);
        if (safe_lstat(test, &sb)) break;
    }
    char **names = calloc((size_t)n, sizeof *names);
    for (int k = 0; k < n; k++) names[k] = (char *)tree_name(&tree, t[k]);
    archive_compress(names, n, dir, out, fmt);
    free(names);
    sayf("Compressing into %s…", out);
}

/* ---- the Trash: putting back, deleting for good ------------------------------------- */

static void do_restore(uint32_t i)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    uint32_t tmp[n > 0 ? n : 1];
    int m = 0;
    for (int k = 0; k < n; k++) if (trash_top(t[k])) tmp[m++] = t[k];
    if (!m) { say("Only what's directly in the Trash can be put back"); return; }
    if (ops_restore(tmp, m)) { sel_prune(); prune_results(); relayout_soon(); }
}

static int confirm_net;                         /* what's to go is on the network, where there's no Trash */

static void ask_purge(uint32_t i)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    free(confirm_ids);
    confirm_ids = malloc(((size_t)n + 1) * sizeof *confirm_ids);
    nconfirm = 0;
    confirm_net = 0;
    for (int k = 0; k < n; k++)
        if (in_trash(t[k]) || tree.n[t[k]].net) { confirm_ids[nconfirm++] = t[k]; confirm_net |= tree.n[t[k]].net; }
    if (nconfirm) confirm = Q_PURGE;
}

/* Shift+Delete: anything, for good, after asking */
static void ask_purge_any(uint32_t i)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    free(confirm_ids);
    confirm_ids = malloc(((size_t)n + 1) * sizeof *confirm_ids);
    nconfirm = 0;
    confirm_net = 0;
    for (int k = 0; k < n; k++)
        if (!top(t[k]) && !trash_root(t[k]) && !tree.n[t[k]].inarch) { confirm_ids[nconfirm++] = t[k]; confirm_net |= tree.n[t[k]].net; }
    if (nconfirm) confirm = Q_PURGE;
    else say("Point at what to delete (or select it), then press Shift+Delete");
}

static void ask_empty(void)
{
    uint64_t b;
    if (!trash_count(&b)) { say("The Trash is empty"); return; }
    confirm = Q_EMPTY;
}

static void do_confirm(int yes)
{
    int q = confirm;
    confirm = Q_NONE;
    if (q == Q_LAUNCH || q == Q_RUN) {
        if (!yes) return;
        if (q == Q_LAUNCH) { launcher_trust(confirm_path); launch_desktop_file(confirm_path); }
        else run_program(confirm_path, 0);
        recent_add(confirm_path);
        return;
    }
    if (!yes) { say(q == Q_EMPTY ? "Left the Trash as it was" : "Kept them"); return; }
    if (q == Q_PURGE) {
        for (int k = 0; k < nconfirm;) if (!tree_alive(&tree, confirm_ids[k])) confirm_ids[k] = confirm_ids[--nconfirm]; else k++;
        ops_purge(confirm_ids, nconfirm);
    } else if (q == Q_EMPTY) {                 /* everything in every Trash, as it is on disk */
        char **src = NULL, dir[PATH_MAX], p[PATH_MAX];
        int n = 0;
        for (int k = 0; k < trashes.nparts; k++) {
            uint32_t r = trashes.root[k];
            if (r == NONE || tree_path(&tree, r, dir, sizeof dir)) continue;
            DIR *d = opendir(dir);
            struct dirent *e;
            while (d && (e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p) continue;
                src = realloc(src, (size_t)(n + 1) * sizeof *src);
                src[n++] = strdup(p);
            }
            if (d) closedir(d);
        }
        ops_purge_paths(src, n);
        for (int k = 0; k < n; k++) free(src[k]);
        free(src);
    }
}

static void do_trash(uint32_t i)
{
    {
        int n, all = 1;
        uint32_t *t = targets_for(i, &n);
        int net = 0;
        for (int k = 0; k < n; k++) { if (!in_trash(t[k])) all = 0; net |= tree.n[t[k]].net; }
        if (n && (all || net)) { ask_purge(i); return; }   /* already in the Trash, or on the network (no Trash there): delete for good? */
    }
    int n;
    uint32_t *t = targets_for(i, &n);
    if (!n) return;
    if (arch_locked(t, n, "delete")) return;
    uint32_t tmp[n];                          /* the selection changes as they go */
    memcpy(tmp, t, (size_t)n * sizeof *tmp);
    if (ops_trash(tmp, n)) { sel_prune(); prune_results(); refresh_islands(); }
}

/* ---- renaming several at once ---------------------------------------------------------
 * One line, two ways:  a name with # for a number and * for each one's own name
 * ("Trip ##" → Trip 01.jpg, Trip 02.jpg; "* small" → IMG_4 small.jpg), the extension
 * kept;  or  old/new  to replace text in every name (a name can't hold a /). */
static uint32_t *batch_ids;
static int nbatch;

static int batch_cmp(const void *a, const void *b)   /* the map's own order: folder, then place in it */
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    if (tree.n[x].parent != tree.n[y].parent) return tree.n[x].parent < tree.n[y].parent ? -1 : 1;
    for (uint32_t c = tree.n[tree.n[x].parent].first; c != NONE; c = tree.n[c].next) {
        if (c == x) return -1;
        if (c == y) return 1;
    }
    return 0;
}

/* the new names for what's typed; NULL and why, if it can't be done */
static char **batch_names(const char *pat, char *why, size_t wl)
{
    why[0] = 0;
    if (!pat[0]) { snprintf(why, wl, "type a name with # for a number, or old/new to replace"); return NULL; }
    const char *slash = strchr(pat, '/');
    int count = 0, star = strchr(pat, '*') != NULL;
    for (const char *c = pat; *c; c++) if (*c == '#') count = 1;
    if (!slash && !count && !star) { snprintf(why, wl, "they can't all have one name: add # to number them, or * for their own"); return NULL; }
    char **out = calloc((size_t)nbatch, sizeof *out);
    int digits = 1;
    for (int m = nbatch; m >= 10; m /= 10) digits++;
    for (int k = 0; k < nbatch; k++) {
        const char *nm = tree_name(&tree, batch_ids[k]);
        GString *g = g_string_new(NULL);
        if (slash) {                                  /* old/new: everywhere in the name */
            size_t fl = (size_t)(slash - pat);
            const char *rep = slash + 1;
            if (!fl) { g_string_free(g, TRUE); snprintf(why, wl, "type what to replace before the /"); goto bad; }
            for (const char *c = nm; *c;) {
                if (!strncmp(c, pat, fl)) { g_string_append(g, rep); c += fl; }
                else g_string_append_c(g, *c++);
            }
        } else {
            const char *dot = tree.n[batch_ids[k]].kind == K_DIR ? NULL : strrchr(nm, '.');
            if (dot == nm) dot = NULL;
            size_t stem = dot ? (size_t)(dot - nm) : strlen(nm);
            for (const char *c = pat; *c;) {
                if (*c == '*') { g_string_append_len(g, nm, (gssize)stem); c++; }
                else if (*c == '#') {
                    int run = 0;
                    while (*c == '#') { run++; c++; }
                    g_string_append_printf(g, "%0*d", run > digits ? run : (run == 1 ? 1 : digits), k + 1);
                } else g_string_append_c(g, *c++);
            }
            if (dot) g_string_append(g, dot);         /* the extension stays */
        }
        out[k] = g_string_free(g, FALSE);
        if (!out[k][0] || strlen(out[k]) > NAME_MAX) { snprintf(why, wl, "\"%s\" can't be a name", out[k]); k++; for (int q = 0; q < k; q++) g_free(out[q]); free(out); return NULL; }
        continue;
    bad:
        for (int q = 0; q < k; q++) g_free(out[q]);
        free(out);
        return NULL;
    }
    for (int k = 0; k < nbatch; k++)                  /* two the same in one folder: say so before trying */
        for (int q = 0; q < k; q++)
            if (tree.n[batch_ids[q]].parent == tree.n[batch_ids[k]].parent && !strcmp(out[q], out[k])) {
                snprintf(why, wl, "two would both be called %s", out[k]);
                for (int z = 0; z < nbatch; z++) g_free(out[z]);
                free(out);
                return NULL;
            }
    return out;
}

static void batch_free(char **names) { if (!names) return; for (int k = 0; k < nbatch; k++) g_free(names[k]); free(names); }

static int batch_go(void)                         /* Enter: 1 if done (the box closes) */
{
    char why[200];
    char **names = batch_names(edit_buf, why, sizeof why);
    if (!names) { say(why); return 0; }
    int same = 1;
    for (int k = 0; k < nbatch; k++) if (strcmp(names[k], tree_name(&tree, batch_ids[k]))) same = 0;
    if (same) { say("That leaves every name as it is"); batch_free(names); return 1; }
    if (ops_rename_many(batch_ids, names, nbatch)) relayout_soon();
    batch_free(names);
    return 1;
}

static void batch_start(uint32_t *ids, int n)
{
    free(batch_ids);
    batch_ids = malloc((size_t)n * sizeof *batch_ids);
    memcpy(batch_ids, ids, (size_t)n * sizeof *ids);
    nbatch = n;
    qsort(batch_ids, (size_t)n, sizeof *batch_ids, batch_cmp);
    start_edit(E_BATCH, NONE, "", 0);
}

static void do_rename(uint32_t i)
{
    {
        int n;
        uint32_t *ids = targets_for(i, &n);
        if (n > 1) {                                  /* several: one pattern for them all */
            uint32_t tmp[n];
            memcpy(tmp, ids, (size_t)n * sizeof *tmp);
            for (int k = 0; k < n; k++)
                if (top(tmp[k]) || trash_top(tmp[k])) { say("Some of these can't be renamed here (a top folder, or in the Trash)"); return; }
            if (arch_locked(tmp, n, "rename")) return;
            batch_start(tmp, n);
            return;
        }
    }
    if (i == NONE && nsel == 1) i = sel[0];
    if (i == NONE || top(i)) { say("Point at what to rename (or select one thing), then press F2"); return; }
    if (arch_locked(&i, 1, "rename")) return;
    start_edit(E_RENAME, i, tree_name(&tree, i), 0);
}

/* naming something just made: its made-up name is marked, the first key replaces it,
 * and a file's extension stays put */
static void name_new(uint32_t f)
{
    start_edit(E_RENAME, f, tree_name(&tree, f), 0);
    edit_fresh = 1;
    char *dot = strrchr(edit_buf, '.');
    if (tree.n[f].kind != K_DIR && dot && dot != edit_buf) {
        snprintf(edit_tail, sizeof edit_tail, "%s", dot);
        *dot = 0;
    }
}

static void do_new_folder(uint32_t in)
{
    if (in == NONE) in = here();
    if (arch_locked(&in, 1, "paste into")) return;
    if (tree.n[in].collapsed) open_dir(in);
    uint32_t f = ops_new_folder(in);
    if (f == NONE) return;
    desk_made(f);
    relayout_soon();
    name_new(f);
}

/* ---- new files: empty, or from ~/Templates ---------------------------------------- */

#define TMPL_MAX 20
static char tmpl_path[TMPL_MAX][PATH_MAX];
static int ntmpl;

static int tmpl_cmp(const void *a, const void *b) { return g_utf8_collate(a, b); }

static void tmpl_scan(void)                     /* the templates, by name: plain files, not hidden */
{
    ntmpl = 0;
    const char *d = g_get_user_special_dir(G_USER_DIRECTORY_TEMPLATES);
    char *fallback = NULL;
    if (!d || !strcmp(d, g_get_home_dir())) d = fallback = g_build_filename(g_get_home_dir(), "Templates", NULL);
    GDir *dir = g_dir_open(d, 0, NULL);
    const char *nm;
    char names[TMPL_MAX][PATH_MAX];
    while (dir && ntmpl < TMPL_MAX && (nm = g_dir_read_name(dir))) {
        if (nm[0] == '.') continue;
        char p[PATH_MAX];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", d, nm);
        if (safe_stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        snprintf(names[ntmpl++], PATH_MAX, "%s", p);
    }
    if (dir) g_dir_close(dir);
    qsort(names, (size_t)ntmpl, PATH_MAX, tmpl_cmp);
    memcpy(tmpl_path, names, sizeof names[0] * (size_t)ntmpl);
    g_free(fallback);
}

static void do_new_file(uint32_t in, const char *tmpl)
{
    if (in == NONE) in = here();
    if (arch_locked(&in, 1, "paste into")) return;
    if (tree.n[in].collapsed) open_dir(in);
    const char *base = tmpl ? strrchr(tmpl, '/') + 1 : "New file";
    uint32_t f = ops_new_file(in, tmpl, base);
    if (f == NONE) return;
    desk_made(f);
    relayout_soon();
    name_new(f);
}

static void do_link(uint32_t t)                 /* links beside them, "Link to X" */
{
    int n;
    uint32_t *ids = targets_for(t, &n);
    if (!n || tree.n[t].parent == NONE) return;
    uint32_t tmp[n], dir = tree.n[t].parent;
    memcpy(tmp, ids, (size_t)n * sizeof *tmp);
    if (arch_locked(&dir, 1, "paste into")) return;
    if (ops_make_links(tmp, n, dir)) relayout_soon();
}

static void select_all_here(void)
{
    uint32_t d = here();
    sel_clear();
    for (uint32_t c = tree.n[d].first; c != NONE; c = tree.n[c].next)
        if (show_hidden || !tree.n[c].hidden) sel_add(c);
}

/* ---- right-click menu ---------------------------------------------------------- */

static void add_item(int act, const char *label)
{
    if (nmenu >= MENU_MAX) return;
    menu_items[nmenu].act = act;
    snprintf(menu_items[nmenu].label, sizeof menu_items[nmenu].label, "%s", label);
    nmenu++;
}

static int pinned(uint32_t i)
{
    for (int k = 0; k < npins; k++) if (pins[k] == i) return 1;
    return 0;
}

static void pin(uint32_t i, int on)
{
    if (on && !pinned(i)) {
        if (npins == cappins) { cappins = cappins ? cappins * 2 : 16; pins = realloc(pins, (size_t)cappins * sizeof *pins); }
        pins[npins++] = i;
    }
    if (!on) for (int k = 0; k < npins; k++) if (pins[k] == i) { pins[k] = pins[--npins]; break; }
}

/* Nemo actions for what the menu is about: gathered as it opens */
#define MAX_ACT 32
static char *act_paths[256], act_parent[PATH_MAX];
static int act_isdir[256], act_n, act_idx[MAX_ACT], nact;

static void act_gather(uint32_t target)
{
    for (int k = 0; k < act_n; k++) free(act_paths[k]);
    act_n = nact = 0;
    char p[PATH_MAX];
    if (target == NONE) {
        if (tree_path(&tree, here(), act_parent, sizeof act_parent)) return;
    } else {
        int n;
        uint32_t *ids = targets_for(target, &n);
        for (int k = 0; k < n && act_n < 256; k++) {
            if (tree_path(&tree, ids[k], p, sizeof p)) continue;
            act_paths[act_n] = strdup(p);
            act_isdir[act_n++] = tree.n[ids[k]].kind == K_DIR;
        }
        if (!act_n || tree.n[ids[0]].parent == NONE || tree_path(&tree, tree.n[ids[0]].parent, act_parent, sizeof act_parent)) return;
    }
    actions_refresh();
    nact = actions_match(act_paths, act_isdir, act_n, act_parent, act_idx, MAX_ACT);
}

/* ---- what Copy to, Move to, Send to and Scripts act on: gathered as their menu opens ---- */
static char **pick_paths, pick_folder[PATH_MAX];
static int pick_n, pick_ndirs;
static char menu_head[96];                    /* a submenu's own heading ("Move 3 to"); "" for the usual */

static void pick_head(const char *verb)
{
    const char *nm = pick_n == 1 ? strrchr(pick_paths[0], '/') + 1 : NULL;
    if (nm) snprintf(menu_head, sizeof menu_head, "%s %.60s to", verb, nm);
    else snprintf(menu_head, sizeof menu_head, "%s %d to", verb, pick_n);
}

static int pick_gather(uint32_t target)
{
    for (int k = 0; k < pick_n; k++) free(pick_paths[k]);
    free(pick_paths);
    pick_paths = NULL; pick_n = pick_ndirs = 0; pick_folder[0] = 0;
    if (target == NONE) return tree_path(&tree, here(), pick_folder, sizeof pick_folder) == 0;
    int n;
    uint32_t *ids = targets_for(target, &n);
    char p[PATH_MAX];
    pick_paths = calloc((size_t)n + 1, sizeof *pick_paths);
    for (int k = 0; k < n; k++) {
        if (tree_path(&tree, ids[k], p, sizeof p)) continue;
        pick_paths[pick_n++] = strdup(p);
        if (tree.n[ids[k]].kind == K_DIR) pick_ndirs++;
    }
    if (pick_n && tree.n[ids[0]].parent != NONE) tree_path(&tree, tree.n[ids[0]].parent, pick_folder, sizeof pick_folder);
    return pick_n > 0;
}

/* where Copy to / Move to / Send to can put them */
static char dest_path[MENU_MAX][PATH_MAX];
static int ndest, dest_move;

static void dest_add(const char *label, const char *path)
{
    if (nmenu >= MENU_MAX || ndest >= MENU_MAX) return;
    for (int k = 0; k < ndest; k++) if (!strcmp(dest_path[k], path)) return;   /* once each */
    snprintf(dest_path[ndest], PATH_MAX, "%s", path);
    add_item(A_DEST + ndest++, label);
}

static void dest_drives(int removable_only)
{
    for (int d = 0; d < ndrv; d++) {
        if (drv[d].net || (removable_only && !drv[d].removable)) continue;
        for (int p = 0; p < drv[d].nparts; p++) {
            const Part *q = &drv[d].parts[p];
            if (!q->mounted || q->ro || !q->mount[0]) continue;
            if (!drv[d].removable && strncmp(q->mount, "/media/", 7) && strncmp(q->mount, "/run/media/", 11) && strncmp(q->mount, "/mnt/", 5)) continue;
            char l[96];
            snprintf(l, sizeof l, "Drive: %.40s   %.40s", q->name, q->mount);
            dest_add(l, q->mount);
        }
    }
}

static void dest_fill(int move)
{
    nmenu = 0; menu_sel = -1; ndest = 0; dest_move = move;
    pick_head(move ? "Move" : "Copy");
    add_item(A_DESTPATH, "Type a folder…   (Tab finishes it)");
    const char *home = g_get_home_dir(), *desk = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP);
    dest_add("Home", home);
    if (desk && strcmp(desk, home) && safe_is_dir(desk)) dest_add("Desktop", desk);
    char p[PATH_MAX], l[96];
    for (int k = 0; k < npins; k++)
        if (tree_alive(&tree, pins[k]) && !tree_path(&tree, pins[k], p, sizeof p)) {
            snprintf(l, sizeof l, "Pinned: %.80s", tree_name(&tree, pins[k]));
            dest_add(l, p);
        }
    dest_drives(0);
    menu_open = 1;
}

static void send_fill(void)
{
    nmenu = 0; menu_sel = -1; ndest = 0; dest_move = 0;
    pick_head("Send");
    char *mail = g_find_program_in_path("xdg-email");
    if (mail) add_item(A_EMAIL, pick_n > 1 ? "Email them…" : "Email it…");
    g_free(mail);
    dest_drives(1);
    if (!ndest) add_item(A_NOTHING, "(no removable drive is plugged in and mounted)");
    menu_open = 1;
}

/* copy or move what was picked into the folder dst */
static void dest_go(const char *dst, int move)
{
    char real[PATH_MAX];
    struct stat st;
    if (safe_stat(dst, &st) || !S_ISDIR(st.st_mode)) { sayf("There's no folder at %s", dst); return; }
    if (!safe_realpath(dst, real)) snprintf(real, sizeof real, "%s", dst);
    for (int k = 0; k < pick_n; k++) {
        char r[PATH_MAX];
        const char *s = safe_realpath(pick_paths[k], r) ? r : pick_paths[k];
        size_t l = strlen(s);
        if (!strncmp(real, s, l) && (real[l] == '/' || !real[l])) { sayf("Can't %s a folder into itself", move ? "move" : "copy"); return; }
    }
    if (pick_n) ops_to_path(pick_paths, pick_n, real, move);
}

static void send_email(void)
{
    int nf = 0;
    char **argv = calloc((size_t)pick_n * 2 + 2, sizeof *argv);
    argv[nf++] = "xdg-email";
    for (int k = 0; k < pick_n; k++) {
        struct stat st;
        if (safe_stat(pick_paths[k], &st) || !S_ISREG(st.st_mode)) continue;
        argv[nf++] = "--attach";
        argv[nf++] = pick_paths[k];
    }
    if (nf == 1) say("Folders can't go by email: compress them first (Compress…), then send that");
    else {
        spawn(argv);
        if (pick_ndirs) say("Opening a new email with the files (folders left out: compress them to send them)");
        else say("Opening a new email with them attached");
    }
    free(argv);
}

/* ---- Scripts: as Nemo's, the runnable files in ~/.local/share/nemo/scripts
 * (folders there are submenus), run with the picked files ---- */
static char scr_path[MENU_MAX][PATH_MAX], scr_dir[PATH_MAX];
static int nscr;

static void scripts_root(char *out, size_t n) { snprintf(out, n, "%s/nemo/scripts", g_get_user_data_dir()); }

static int scr_cmp(const void *a, const void *b) { return g_utf8_collate(*(char *const *)a, *(char *const *)b); }

/* the scripts and non-empty folders in dir, sorted; how many */
static int scripts_list(const char *dir, char ***out)
{
    GDir *d = g_dir_open(dir, 0, NULL);
    const char *nm;
    char **v = NULL;
    int n = 0;
    while (d && (nm = g_dir_read_name(d))) {
        if (nm[0] == '.') continue;
        char p[PATH_MAX];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, nm);
        if (safe_stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { char **sub = NULL; int m = scripts_list(p, &sub); for (int k = 0; k < m; k++) free(sub[k]); free(sub); if (!m) continue; }
        else if (!S_ISREG(st.st_mode) || safe_access(p, X_OK)) continue;
        v = realloc(v, (size_t)(n + 1) * sizeof *v);
        v[n++] = strdup(nm);
    }
    if (d) g_dir_close(d);
    if (n) qsort(v, (size_t)n, sizeof *v, scr_cmp);
    *out = v;
    return n;
}

static int scripts_any(const char *dir)
{
    char root[PATH_MAX], **v = NULL;
    if (!dir) { scripts_root(root, sizeof root); dir = root; }
    int n = scripts_list(dir, &v);
    for (int k = 0; k < n; k++) free(v[k]);
    free(v);
    return n > 0;
}

static void scripts_fill(const char *dir)
{
    char **v = NULL;
    int n = scripts_list(dir, &v);
    snprintf(scr_dir, sizeof scr_dir, "%s", dir);
    nmenu = 0; menu_sel = -1; nscr = 0;
    char root[PATH_MAX];
    scripts_root(root, sizeof root);
    snprintf(menu_head, sizeof menu_head, "Scripts%s%.80s", strcmp(dir, root) ? " › " : "", strcmp(dir, root) ? strrchr(dir, '/') + 1 : "");
    for (int k = 0; k < n; k++) {
        if (nscr < MENU_MAX - 1) {
            char l[96];
            snprintf(scr_path[nscr], PATH_MAX, "%s/%s", dir, v[k]);
            int sub = safe_is_dir(scr_path[nscr]);
            snprintf(l, sizeof l, "%.80s%s", v[k], sub ? "   ›" : "");
            add_item(A_SCRIPT + nscr++, l);
        }
        free(v[k]);
    }
    free(v);
    add_item(A_SCRFOLDER, "      Open the scripts folder");
    menu_open = 1;
}

static void run_script(const char *script)
{
    GString *paths = g_string_new(""), *uris = g_string_new("");
    for (int k = 0; k < pick_n; k++) {
        char *u = g_filename_to_uri(pick_paths[k], NULL, NULL);
        g_string_append_printf(paths, "%s\n", pick_paths[k]);
        if (u) g_string_append_printf(uris, "%s\n", u);
        g_free(u);
    }
    char *cur = g_filename_to_uri(pick_folder[0] ? pick_folder : "/", NULL, NULL);
    char **env = g_get_environ();
    env = g_environ_setenv(env, "NEMO_SCRIPT_SELECTED_FILE_PATHS", paths->str, TRUE);
    env = g_environ_setenv(env, "NEMO_SCRIPT_SELECTED_URIS", uris->str, TRUE);
    env = g_environ_setenv(env, "NEMO_SCRIPT_CURRENT_URI", cur ? cur : "file:///", TRUE);
    char **argv = calloc((size_t)pick_n + 2, sizeof *argv);
    argv[0] = (char *)script;
    for (int k = 0; k < pick_n; k++) argv[k + 1] = strrchr(pick_paths[k], '/') && pick_folder[0] && !strncmp(pick_paths[k], pick_folder, strlen(pick_folder))
                                                  ? pick_paths[k] + strlen(pick_folder) + (pick_folder[1] ? 1 : 0) : pick_paths[k];   /* as Nemo: names, from the folder */
    GError *err = NULL;
    if (!g_spawn_async(pick_folder[0] ? pick_folder : NULL, argv, env, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, &err)) {
        sayf("Couldn't run %s: %s", strrchr(script, '/') + 1, err->message);
        g_error_free(err);
    } else sayf("Ran %s", strrchr(script, '/') + 1);
    free(argv);
    g_strfreev(env);
    g_free(cur);
    g_string_free(paths, TRUE); g_string_free(uris, TRUE);
}

static void open_menu(uint32_t target, int x, int y)
{
    nmenu = 0; menu_target = target; menu_sel = -1; menu_head[0] = 0;
    menu_x = menu_x0 = x + 2; menu_y = menu_y0 = y + 2;
    if (target == NONE) {                    /* the ground: the folder you're at */
        int tr = trash_root(here());
        if (tr) add_item(A_EMPTY, "Empty the Trash…");
        int ro = tree.n[here()].inarch || tree.n[here()].arch;   /* in an archive: look and copy only */
        if (!tr && !ro) add_item(A_NEWDIR, "New folder here");
        if (!tr && !ro) add_item(A_NEWFILE, "New file here…");
        if (!tr && !ro && (nclip || xshare_has_files())) add_item(A_PASTE, clip_cut && xshare_ours() ? "Move here (paste)" : "Paste here");
        add_item(A_SELALL, "Select everything here");
        if (!tr) add_item(A_TERM, "Open a terminal here");
        add_item(A_WINDOW, "Open this folder in a new window");
        add_item(A_GOPATH, "Go to a path…   Ctrl+L");
        if (!save_mode) add_item(A_CONNECT, "Connect to a server…");
        act_gather(NONE);
        if (nact && !tr && !save_mode) add_item(A_ACTIONS, "Actions…");
        if (!tr && !save_mode && scripts_any(NULL)) add_item(A_SCRIPTS, "Scripts…");
    } else {
        int n;
        targets_for(target, &n);
        int dir = tree.n[target].kind == K_DIR;
        int ro = tree.n[target].inarch, shut = ro || tree.n[target].arch;   /* inside an archive / an archive, open */
        int ar = n == 1 && !in_trash(target) && (is_archive(target) || tree.n[target].arch);
        if (n == 1 && !(dir && in_trash(target))) add_item(A_OPEN, "Open");
        if (!in_trash(target) && !trash_root(target)) add_item(A_OPENWITH, "Open with…");
        if (trash_top(target)) add_item(A_RESTORE, n > 1 ? "Put them back" : "Put back");
        if (trash_root(target)) add_item(A_EMPTY, "Empty the Trash…");
        if (nresults && n == 1) add_item(A_GOTO, "Go to its location");
        if (ar && !ro) add_item(A_XHERE, "Extract here");
        if (ar) add_item(A_XTO, "Extract to…");
        if (!trash_root(target)) { if (!shut) add_item(A_CUT, "Cut"); add_item(A_COPY, "Copy"); }
        if (dir && !shut && !trash_root(target) && (nclip || xshare_has_files())) add_item(A_PASTE, clip_cut && xshare_ours() ? "Move into this folder" : "Paste into this folder");
        if (!shut && !top(target) && !trash_top(target)) add_item(A_RENAME, n > 1 ? "Rename them…" : "Rename…");   /* in the Trash its name is its record */
        if (in_trash(target)) add_item(A_PURGE, n > 1 ? "Delete them for good…" : "Delete for good…");
        else if (shut) ;                                      /* an archive can't be changed from inside */
        else if (!top(target) && tree.n[target].net) add_item(A_TRASH, n > 1 ? "Delete them for good…" : "Delete for good…");   /* no Trash on the network */
        else if (!top(target)) add_item(A_TRASH, n > 1 ? "Move them to the Trash" : "Move to the Trash");
        if (!ro && !in_trash(target) && !trash_root(target) && !top(target)) add_item(A_COMPRESS, "Compress…");
        if (!ro && !in_trash(target) && !trash_root(target) && !save_mode) {
            add_item(A_COPYTO, "Copy to…");
            if (!shut && !top(target)) add_item(A_MOVETO, "Move to…");
            add_item(A_SENDTO, "Send to…");
        }
        if (dir && !shut && !trash_root(target)) add_item(A_NEWDIR, "New folder inside");
        if (dir && !shut && !in_trash(target) && !trash_root(target)) add_item(A_NEWFILE, "New file inside…");
        if (n == 1 && dir && !in_trash(target) && !trash_root(target))
            add_item(pinned(target) ? A_UNPIN : A_PIN, pinned(target) ? "Remove the pin" : "Pin location");
        if (!shut && !in_trash(target) && !trash_root(target) && !top(target)) add_item(A_LINK, n > 1 ? "Make links" : "Make link");
        if (n == 1) add_item(A_PATH, "Copy its path");
        if (n == 1 && !shut && !in_trash(target) && !trash_root(target) && tree.n[target].kind != K_LINK)
            add_item(A_WHO, "Who may use it…");
        if (n == 1 && dir && !in_trash(target) && !trash_root(target)) add_item(A_TERM, "Open in Terminal");
        if (n == 1) add_item(A_WINDOW, dir ? "Open in a new window" : "Show in a new window");
        nact = 0;
        if (!in_trash(target) && !trash_root(target) && !save_mode) act_gather(target);
        if (nact) add_item(A_ACTIONS, "Actions…");
        if (!ro && !in_trash(target) && !trash_root(target) && !save_mode && scripts_any(NULL)) add_item(A_SCRIPTS, "Scripts…");
    }
    menu_open = 1; ow_mode = 0; menu_xfer = 0; perm_mode = 0;
}

/* the menu as a list of programs */
static void ow_fill(void)
{
    nmenu = 0; menu_sel = -1;
    int n = ow_count(), most = MENU_MAX - 2;
    for (int k = 0; k < n && k < most; k++) {
        char l[96];
        snprintf(l, sizeof l, "%s%s", ow_name(k), ow_usual(k) && !ow_query[0] ? "   · usual" : "");
        add_item(A_APP + k, l);
    }
    if (!n) add_item(A_NOTHING, ow_query[0] ? "No program by that name" : "No program says it can open this");
    if (ow_kind()) {
        char l[96];
        snprintf(l, sizeof l, "      Always use it for this kind: %s", ow_kind());
        add_item(A_OWUSUAL, l);
    }
}

static void ow_refill(void)
{
    if (ow_query[0]) ow_find(ow_query); else ow_load(ow_paths, ow_n);
    ow_fill();
}

static void ow_begin(uint32_t t)
{
    for (int k = 0; k < ow_n; k++) free(ow_paths[k]);
    free(ow_paths);
    int n;
    uint32_t *ids = targets_for(t, &n);
    ow_paths = calloc((size_t)n + 1, sizeof *ow_paths);
    ow_n = 0;
    char p[PATH_MAX];
    for (int k = 0; k < n; k++) if (!tree_path(&tree, ids[k], p, sizeof p)) ow_paths[ow_n++] = strdup(p);
    if (!ow_n) { menu_open = 0; return; }
    ow_mode = 1; ow_make_usual = 0; ow_query[0] = 0; perm_mode = 0; menu_head[0] = 0;
    ow_load(ow_paths, ow_n);
    ow_fill();
    menu_open = 1;
    SDL_StartTextInput();                     /* typing finds another program */
}

static float menu_width(void)
{
    float w = 120;
    if (ow_mode) w = 300;
    for (int k = 0; k < nmenu; k++) { float t = text_width(14, menu_items[k].label); if (t > w) w = t; }
    return w + 32;
}

static int menu_item_at(int x, int y)
{
    if (!menu_open || x < menu_x || x > menu_x + menu_width()) return -1;
    int k = (y - menu_y - 30) / MENU_ROW;
    return y >= menu_y + 30 && k < nmenu ? k : -1;
}

static void menu_do(int k)
{
    uint32_t t = menu_target;
    if (k >= 0 && k < nmenu) {                /* these keep the menu open */
        int a = menu_items[k].act;
        if (desk_mode && desk_menu_do(a)) return;
        if (a == A_OPENWITH) { ow_begin(t); return; }
        if (a == A_OWUSUAL) { ow_make_usual = !ow_make_usual; menu_open = 1; return; }
        if (a == A_NOTHING) { menu_open = 1; return; }
        if (a >= A_PERM && a < A_PERM + 9) { perm_toggle(a - A_PERM); return; }
        if (a == A_WHO) { perm_begin(t); return; }
        if (a == A_COMPRESS) {                  /* the menu turns into the kinds to choose from */
            nmenu = 0; menu_sel = -1;
            add_item(A_ZIP, ".zip   opens anywhere");
            add_item(A_TXZ, ".tar.xz   smallest; for Linux");
            add_item(A_7Z, ".7z   small; Windows needs 7-Zip");
            menu_open = 1;
            return;
        }
        if (a == A_ACTIONS) {                   /* the menu turns into Nemo's actions for these */
            nmenu = 0; menu_sel = -1;
            for (int j = 0; j < nact && nmenu < MENU_MAX; j++) {
                char lab[96];
                actions_label(act_idx[j], act_paths, act_n, act_parent, lab, sizeof lab);
                add_item(A_ACT + j, lab);
            }
            menu_open = 1;
            return;
        }
        if (a >= A_ACT && a < A_ACT + nact) {
            char msg[600];
            menu_open = 0;
            actions_run(act_idx[a - A_ACT], act_paths, act_n, act_parent, msg, sizeof msg);
            say(msg);
            return;
        }
        if (a == A_COPYTO || a == A_MOVETO) { if (pick_gather(t)) dest_fill(a == A_MOVETO); return; }
        if (a == A_SENDTO) { if (pick_gather(t)) send_fill(); return; }
        if (a == A_SCRIPTS) { char r[PATH_MAX]; pick_gather(t); scripts_root(r, sizeof r); scripts_fill(r); return; }
        if (a >= A_SCRIPT && a < A_SCRIPT + nscr && safe_is_dir(scr_path[a - A_SCRIPT])) {
            char sub[PATH_MAX];
            snprintf(sub, sizeof sub, "%s", scr_path[a - A_SCRIPT]);
            scripts_fill(sub);
            return;
        }
        if (a == A_NEWFILE) {                   /* the menu turns into the kinds of file */
            tmpl_scan();
            nmenu = 0; menu_sel = -1;
            add_item(A_EMPTYFILE, "Empty file");
            for (int j = 0; j < ntmpl && nmenu < MENU_MAX - 1; j++) {
                char lab[96];
                const char *nm = strrchr(tmpl_path[j], '/') + 1, *dot = strrchr(nm, '.');
                if (dot && dot != nm) snprintf(lab, sizeof lab, "%.*s   %s", (int)(dot - nm) > 60 ? 60 : (int)(dot - nm), nm, dot);
                else snprintf(lab, sizeof lab, "%.60s", nm);
                add_item(A_TMPL + j, lab);
            }
            if (!ntmpl) add_item(A_NOTHING, "(put files in Templates to make more kinds)");
            menu_open = 1;
            return;
        }
        if (a >= A_APP && a < A_DESK0) {
            char msg[512];
            if (ow_launch(a - A_APP, ow_paths, ow_n, ow_make_usual, msg, sizeof msg) == 0)
                for (int q = 0; q < ow_n; q++) recent_add(ow_paths[q]);
            menu_open = 0;
            say(msg);
            return;
        }
    }
    menu_open = 0;
    if (k < 0 || k >= nmenu) return;
    char path[PATH_MAX];
    if (menu_items[k].act >= A_TMPL && menu_items[k].act < A_TMPL + ntmpl) {
        do_new_file(t == NONE ? here() : t, tmpl_path[menu_items[k].act - A_TMPL]);
        return;
    }
    int a = menu_items[k].act;
    if (a >= A_DEST && a < A_DEST + ndest) { dest_go(dest_path[a - A_DEST], dest_move); return; }
    if (a >= A_SCRIPT && a < A_SCRIPT + nscr) { run_script(scr_path[a - A_SCRIPT]); return; }
    switch (a) {
    case A_DESTPATH: start_dest_edit(dest_move); break;
    case A_EMAIL:  send_email(); break;
    case A_SCRFOLDER: {
        char self[PATH_MAX];
        g_mkdir_with_parents(scr_dir, 0755);
        if (self_exe(self, sizeof self)) break;
        char *argv[] = {self, scr_dir, NULL};
        spawn(argv);
        break;
    }
    case A_OPEN:   open_node(t); break;
    case A_GOTO:   go_to_location(t); break;
    case A_WINDOW: open_in_window(t == NONE ? here() : t); break;
    case A_TERM:   open_in_terminal(t == NONE ? here() : t); break;
    case A_PERMIN: perm_inside(); break;
    case A_LINK:   do_link(t); break;
    case A_CONNECT: start_edit(E_CONNECT, NONE, "", 0); break;
    case A_GOPATH: start_goto(); break;
    case A_XHERE:  arch_open(t, AX_HERE); break;
    case A_XTO:    arch_open(t, AX_TO); break;
    case A_ZIP:    do_compress(t, AR_ZIP); break;
    case A_TXZ:    do_compress(t, AR_TXZ); break;
    case A_7Z:     do_compress(t, AR_7Z); break;
    case A_CUT:    do_copy(t, 1); break;
    case A_COPY:   do_copy(t, 0); break;
    case A_PASTE:  do_paste(t == NONE ? here() : t); break;
    case A_RENAME: do_rename(t); break;
    case A_TRASH:  do_trash(t); break;
    case A_NEWDIR: do_new_folder(t == NONE ? here() : t); break;
    case A_EMPTYFILE: do_new_file(t == NONE ? here() : t, NULL); break;
    case A_SELALL: select_all_here(); break;
    case A_PIN:    pin(t, 1); break;
    case A_UNPIN:  pin(t, 0); break;
    case A_RESTORE: do_restore(t); break;
    case A_PURGE:  ask_purge(t); break;
    case A_EMPTY:  ask_empty(); break;
    case A_PAUSE:  { XferState xs; xfer_state(&xs); xfer_pause(!xs.paused); } break;
    case A_CANCEL: arc_cancelled = 1; xfer_cancel(); break;
    case A_PATH:   if (!tree_path(&tree, t, path, sizeof path)) { SDL_SetClipboardText(path); say("Path copied"); } break;
    }
}

/* ---- who may use it: the permissions, as tick boxes that apply at once ------------ */

static void perm_fill(void)
{
    char path[PATH_MAX];
    struct stat st;
    nmenu = 0; menu_sel = -1;
    if (perm_id == NONE || tree_path(&tree, perm_id, path, sizeof path) || safe_lstat(path, &st)) { menu_open = 0; return; }
    perm_now = st.st_mode & 0777;
    for (int k = 0; k < 9; k++) perm_text[k] = (st.st_mode & (0400 >> k)) ? "rwxrwxrwx"[k] : '-';
    perm_text[9] = 0;
    int dir = S_ISDIR(st.st_mode);
    static const char *fw[3] = {"read it", "change it", "run it as a program"};
    static const char *dw[3] = {"see what's in it", "add, rename and remove things in it", "go into it"};
    struct passwd *pw = getpwuid(st.st_uid);
    struct group *gr = getgrgid(st.st_gid);
    char h[3][96];
    snprintf(h[0], sizeof h[0], "Its owner (%s%s) can", pw ? pw->pw_name : "?", st.st_uid == getuid() ? ", you" : "");
    snprintf(h[1], sizeof h[1], "Group %s can", gr ? gr->gr_name : "?");
    snprintf(h[2], sizeof h[2], "Everyone else can");
    for (int c = 0; c < 3; c++) {
        add_item(A_NOTHING, h[c]);
        for (int b = 0; b < 3; b++) {
            char l[96];
            snprintf(l, sizeof l, "          %s", dir ? dw[b] : fw[b]);
            add_item(A_PERM + c * 3 + b, l);
        }
    }
    if (dir) add_item(A_PERMIN, "Give everything inside the same");
}

static void perm_begin(uint32_t i)
{
    char path[PATH_MAX];
    struct stat st;
    if (i == NONE || tree_path(&tree, i, path, sizeof path) || safe_lstat(path, &st)) return;
    perm_id = i; perm_mode = 1; ow_mode = 0; menu_xfer = 0; menu_head[0] = 0;
    perm_fill();
    menu_open = 1;
    if (st.st_uid != getuid() && getuid() != 0) {
        struct passwd *pw = getpwuid(st.st_uid);
        sayf("Only its owner (%s) can change these: you can look", pw ? pw->pw_name : "someone else");
    }
}

static void perm_toggle(int bit)
{
    char path[PATH_MAX];
    struct stat st;
    menu_open = 1;
    if (perm_id == NONE || tree_path(&tree, perm_id, path, sizeof path) || safe_lstat(path, &st)) { menu_open = 0; return; }
    if (st.st_uid != getuid() && getuid() != 0) { say("Only its owner can change who may use it"); return; }
    mode_t m = (st.st_mode & 07777) ^ (0400 >> bit);
    if (chmod(path, m)) sayf("Couldn't change it: %s", strerror(errno));
    perm_fill();
}

/* everything inside a folder: folders get the folder's own permissions; files get
 * its read and change ones, keeping whether each could be run (and only where
 * the folder lets that class in at all) */
static mode_t pin_mode;
static int pin_done, pin_bad;
static volatile int pin_state;                 /* 0 idle, 1 working, 2 finished */
static char pin_root[PATH_MAX];

static int pin_one(const char *p, const struct stat *st, int flag, struct FTW *f)
{
    (void)f;
    if (flag == FTW_SL || flag == FTW_SLN || !strcmp(p, pin_root)) return 0;
    mode_t m;
    if (S_ISDIR(st->st_mode)) m = pin_mode;
    else if (S_ISREG(st->st_mode)) m = (pin_mode & 0666) | (st->st_mode & 0111 & ((pin_mode & 0444) >> 2));
    else return 0;
    if ((st->st_mode & 0777) == m) return 0;
    if (chmod(p, m)) pin_bad++; else pin_done++;
    return 0;
}

static void *pin_run(void *arg)
{
    (void)arg;
    nftw(pin_root, pin_one, 32, FTW_PHYS);
    pin_state = 2;
    SDL_Event e = {0};
    e.type = SDL_USEREVENT;
    SDL_PushEvent(&e);
    return NULL;
}

static void perm_inside(void)
{
    struct stat st;
    if (pin_state == 1) { say("Still busy with the last folder"); return; }
    if (perm_id == NONE || tree_path(&tree, perm_id, pin_root, sizeof pin_root) || safe_lstat(pin_root, &st)) return;
    if (st.st_uid != getuid() && getuid() != 0) { say("Only its owner can change who may use it"); return; }
    pin_mode = st.st_mode & 0777; pin_done = pin_bad = 0; pin_state = 1;
    pthread_t th;
    if (pthread_create(&th, NULL, pin_run, NULL)) { pin_state = 0; say("Couldn't start that"); return; }
    pthread_detach(th);
    say("Setting what's inside…");
}

static int perm_poll(void)
{
    if (pin_state != 2) return 0;
    pin_state = 0;
    if (pin_bad) sayf("Changed %d thing%s inside; %d couldn't be changed (not yours?)", pin_done, pin_done == 1 ? "" : "s", pin_bad);
    else sayf("Changed %d thing%s inside%s", pin_done, pin_done == 1 ? "" : "s", pin_done ? "" : " (they were already so)");
    return 1;
}

static void draw_menu(void)
{
    if (!menu_open) return;
    float w = menu_width(), h = 30 + MENU_ROW * nmenu + 6;
    menu_x = menu_x0; menu_y = menu_y0;       /* where it was asked for, as far as it fits */
    if (menu_x + w > win_w) menu_x = win_w - (int)w - 4;
    if (menu_y + h > win_h) menu_y = win_h - (int)h - 4;
    if (menu_y < 0) menu_y = 0;                 /* taller than the window: from the top */
    if (menu_x < 0) menu_x = 0;
    const uint8_t BG[4] = {18, 14, 44, 240}, EDGE[4] = {79, 227, 255, 255}, SEL[4] = {255, 79, 216, 110};
    text_rect(menu_x - 1, menu_y - 1, w + 2, h + 2, EDGE);
    text_rect(menu_x, menu_y, w, h, BG);
    char name[80];
    int n = 0;
    int spec = menu_target != NONE && menu_target >= DESK_IDS && menu_target < DRV_IDS;
    if (menu_target != NONE && !spec) targets_for(menu_target, &n);
    if (spec) snprintf(name, sizeof name, "%s", desk_spec_title(menu_target));
    else if (menu_xfer) { XferState xs; xfer_state(&xs); snprintf(name, sizeof name, "%s %d%%", xs.kind == X_MOVE ? "Moving" : "Copying", arc_pct); }
    else if (ow_mode && ow_query[0]) snprintf(name, sizeof name, "Find a program: %s_", ow_query);
    else if (ow_mode) snprintf(name, sizeof name, "Open %s with  (type to find another)", ow_n > 1 ? "them" : short_name(menu_target));
    else if (perm_mode) snprintf(name, sizeof name, "Who may use %s  ·  %s", short_name(perm_id), perm_text);
    else if (menu_head[0]) snprintf(name, sizeof name, "%s", menu_head);
    else if (menu_target == NONE) snprintf(name, sizeof name, "%s", short_name(here()));
    else if (n > 1) snprintf(name, sizeof name, "%d selected", n);
    else snprintf(name, sizeof name, "%s", desk_mode ? desk_label(menu_target) : short_name(menu_target));
    text_draw(menu_x + 14, menu_y + 20, 12, name, DIM);
    for (int k = 0; k < nmenu; k++) {
        float y = menu_y + 30 + k * MENU_ROW;
        if (k == menu_sel) text_rect(menu_x + 3, y, w - 6, MENU_ROW, SEL);
        int a = menu_items[k].act;
        if (a == A_OWUSUAL) {                 /* a tick box, under a line */
            text_rect(menu_x + 8, y, w - 16, 1, (const uint8_t[4]){79, 227, 255, 90});
            text_rect(menu_x + 15, y + 8, 13, 13, EDGE);
            text_rect(menu_x + 16, y + 9, 11, 11, BG);
            if (ow_make_usual) text_rect(menu_x + 18, y + 11, 7, 7, PINK);
        }
        if (a >= A_PERM && a < A_PERM + 9) {      /* a tick box */
            text_rect(menu_x + 31, y + 8, 13, 13, EDGE);
            text_rect(menu_x + 32, y + 9, 11, 11, BG);
            if (perm_now & (0400 >> (a - A_PERM))) text_rect(menu_x + 34, y + 11, 7, 7, PINK);
        }
        text_draw(menu_x + 14, y + 19, 14, menu_items[k].label,
                  a == A_TRASH ? PINK : a == A_NOTHING || a == A_OWUSUAL ? DIM : WHITE);
    }
}

/* ---- the list on the right -------------------------------------------------------- */

static int panel_x(void) { return win_w - PANEL_W; }
static int over_panel(int x, int y) { return panel_on && x >= panel_x() && y >= 34 && y < win_h - 66; }

/* ---- the card about what you clicked --------------------------------------------- */

#define CARD_H 286
static int pic_state = PV_NONE, pic_w, pic_h;       /* the preview on the card */

static int pic_space(void)                    /* room kept for it, so nothing jumps when it arrives */
{
    int h = win_h / 4;
    return h < 110 ? 110 : h > 320 ? 320 : h;
}

/* asked once per frame, before anything is placed */
static void card_update(void)
{
    if (inspected != NONE && !tree_alive(&tree, inspected)) inspected = NONE;
    pic_state = inspected != NONE && (panel_on || dcard != NONE)
              ? preview_pane(inspected, PANEL_W - 36, pic_space(), &pic_w, &pic_h) : PV_NONE;
}

static int card_h(void)
{
    return inspected == NONE ? 0 : CARD_H + (pic_state != PV_NONE ? pic_space() + 14 : 0);
}

static void inspect(uint32_t i)               /* NONE clears it */
{
    if (marked == inspected) marked = NONE;
    inspected = i;
    if (i != NONE) marked = i;                /* it glows in the landscape */
    card_update();
}

static const char *kind_word(const Node *n)
{
    if (n->kind == K_DIR) return "Folder";
    if (n->kind == K_LINK) return "Link";
    if (n->kind == K_OTHER) return "Special file";
    switch (n->cat) {
    case C_IMAGE:   return "Picture";
    case C_VIDEO:   return "Video";
    case C_AUDIO:   return "Music or sound";
    case C_DOC:     return "Document";
    case C_CODE:    return "Code or text";
    case C_ARCHIVE: return "Archive or disk image";
    case C_EXEC:    return "Program";
    default:        return "File";
    }
}

static void fit_name(const char *name, int px, float w, char *out, size_t len);

/* long paths keep their end: "…/Documents/taxes" */
static void fit_path(const char *path, int px, float w, char *out, size_t len)
{
    snprintf(out, len, "%s", path);
    if (text_width(px, out) <= w) return;
    for (const char *c = path + 1; *c; c++) {
        if (((unsigned char)*c & 0xC0) == 0x80) continue;
        snprintf(out, len, "…%s", c);
        if (text_width(px, out) <= w) return;
    }
}

static void date_text(int64_t t, char *out, size_t len)
{
    time_t tt = (time_t)t;
    struct tm *tm = localtime(&tt);
    if (!t || !tm || !strftime(out, len, "%-d %b %Y, %H:%M", tm)) snprintf(out, len, "unknown");
}

/* everything about the clicked thing, read fresh from disk */
static void draw_card(float x0, float top)
{
    if (!card_h()) return;
    uint32_t i = inspected;
    Node *n = &tree.n[i];
    const uint8_t BG[4] = {24, 18, 58, 255};
    uint8_t rgb[3];
    layout_colour(n, rgb);
    uint8_t chip[4] = {rgb[0], rgb[1], rgb[2], 255};
    text_rect(x0 + 1, top, PANEL_W - 1, (float)card_h(), BG);
    text_rect(x0 + 1, top, 4, (float)card_h(), chip);
    if (pic_state == PV_WAIT)
        text_draw(x0 + 18, top + 14 + pic_space() / 2, 12, "making a preview…", DIM);
    if (pic_state != PV_NONE) top += pic_space() + 14;

    char path[PATH_MAX], parent[PATH_MAX], buf[PATH_MAX], fitted[PATH_MAX], a[40], b[40], sz[32];
    if (tree_path(&tree, i, path, sizeof path)) return;
    fit_name(short_name(i), 17, PANEL_W - 34, fitted, sizeof fitted);
    text_draw(x0 + 18, top + 28, 17, fitted, WHITE);

    const char *dot = n->kind == K_FILE ? strrchr(tree_name(&tree, i), '.') : NULL;
    if (dot && dot != tree_name(&tree, i) && strlen(dot) < 12) {
        snprintf(buf, sizeof buf, "%s · %s", kind_word(n), dot + 1);
        for (char *c = strstr(buf, " · ") + 4; *c; c++) *c = (char)toupper((unsigned char)*c);
    } else snprintf(buf, sizeof buf, "%s", kind_word(n));
    text_draw(x0 + 18, top + 48, 13, buf, chip);

    struct statx sx;
    int ok = statx(AT_FDCWD, path, AT_SYMLINK_NOFOLLOW, STATX_BASIC_STATS | STATX_BTIME, &sx) == 0;
    card_access_y = card_app_y = -1;
    float y = top + 72;
    const float vx = x0 + 96, vw = PANEL_W - 96 - 14;
    #define ROW(name, text) do { text_draw(x0 + 18, y, 12, name, DIM);         fit_name(text, 12, vw, fitted, sizeof fitted); text_draw(vx, y, 12, fitted, WHITE); y += 20; } while (0)

    if (n->kind == K_DIR) {
        human(n->size, sz, sizeof sz);
        snprintf(buf, sizeof buf, "%s inside", sz);
        ROW("Size", buf);
        group(n->nfiles, a, sizeof a); group(n->ndirs, b, sizeof b);
        snprintf(buf, sizeof buf, "%s file%s, %s folder%s%s", a, n->nfiles == 1 ? "" : "s", b, n->ndirs == 1 ? "" : "s",
                 n->other_fs ? " (other drive)" : "");
        ROW("Contents", buf);
    } else {
        uint64_t bytes = ok ? sx.stx_size : n->size;
        human(bytes, sz, sizeof sz);
        group(bytes, a, sizeof a);
        if (bytes >= 1000) snprintf(buf, sizeof buf, "%s (%s bytes)", sz, a); else snprintf(buf, sizeof buf, "%s", sz);
        ROW("Size", buf);
        if (n->kind == K_LINK) {
            char target[PATH_MAX];
            ssize_t l = readlink(path, target, sizeof target - 1);
            target[l > 0 ? l : 0] = 0;
            ROW("Points to", l > 0 ? target : "unknown");
        }
    }
    if (ok) {
        date_text(sx.stx_mtime.tv_sec, buf, sizeof buf);
        ROW("Modified", buf);
        if (sx.stx_mask & STATX_BTIME) { date_text(sx.stx_btime.tv_sec, buf, sizeof buf); ROW("Created", buf); }
        date_text(sx.stx_atime.tv_sec, buf, sizeof buf);
        ROW("Opened", buf);
        struct passwd *pw = getpwuid(sx.stx_uid);
        char perm[10];
        for (int k = 0; k < 9; k++) perm[k] = (sx.stx_mode & (0400 >> k)) ? "rwxrwxrwx"[k] : '-';
        perm[9] = 0;
        if (pw) snprintf(buf, sizeof buf, "%s", pw->pw_name); else snprintf(buf, sizeof buf, "user %u", sx.stx_uid);
        ROW("Owner", buf);
        if (n->kind == K_LINK) snprintf(buf, sizeof buf, "decided by what it points to");
        else snprintf(buf, sizeof buf, "%s · you %s change it", perm, safe_access(path, W_OK) == 0 ? "can" : "can't");
        if (n->kind != K_LINK && !n->inarch && !in_trash(i)) {   /* click it: who may use it */
            card_access_y = y;
            text_draw(x0 + 18, y, 12, "Access", DIM);
            fit_name(buf, 12, vw, fitted, sizeof fitted);
            float e = text_draw(vx, y, 12, fitted, CYAN);
            int over = mouse_x >= x0 && mouse_y >= y - 14 && mouse_y < y + 6;
            if (over) text_rect(vx, y + 3, e - vx, 1, CYAN);
            y += 20;
        } else ROW("Access", buf);
        if (n->kind == K_FILE) {                 /* the program its kind opens in; click it to choose */
            static uint32_t app_for = NONE;
            static char app[128];
            static double app_at;
            if (app_for != i || now() - app_at > 2) {
                app_for = i; app_at = now(); app[0] = 0;
                char *ct = g_content_type_guess(path, NULL, 0, NULL);
                GAppInfo *ai = ct ? g_app_info_get_default_for_type(ct, FALSE) : NULL;
                snprintf(app, sizeof app, "%s", ai ? g_app_info_get_display_name(ai) : "nothing set");
                if (ai) g_object_unref(ai);
                g_free(ct);
            }
            if (!n->inarch && !in_trash(i)) {
                card_app_y = y;
                text_draw(x0 + 18, y, 12, "Opens with", DIM);
                fit_name(app, 12, vw, fitted, sizeof fitted);
                float e = text_draw(vx, y, 12, fitted, CYAN);
                if (mouse_x >= x0 && mouse_y >= y - 14 && mouse_y < y + 6) text_rect(vx, y + 3, e - vx, 1, CYAN);
                y += 20;
            } else ROW("Opens with", app);
        }
        struct statvfs vf;
        if (slow_ok(path) && !statvfs(path, &vf) && vf.f_blocks && !n->inarch) {
            char fr[32], all[32];
            human((uint64_t)vf.f_bavail * vf.f_frsize, fr, sizeof fr);
            human((uint64_t)vf.f_blocks * vf.f_frsize, all, sizeof all);
            snprintf(buf, sizeof buf, "%s free of %s on its drive", fr, all);
            ROW("Free space", buf);
        }
    } else ROW("Details", strerror(errno));
    if (n->parent != NONE && !tree_path(&tree, n->parent, parent, sizeof parent)) {
        text_draw(x0 + 18, y, 12, "In", DIM);
        fit_path(parent, 12, vw, fitted, sizeof fitted);
        text_draw(vx, y, 12, fitted, WHITE);
    }
    #undef ROW
}

static int list_top(void) { return 34 + card_h() + 52; }
static int list_rows_fit(void) { return (win_h - 66 - list_top()) / ROW_H; }

/* The folder the list shows: a clicked folder's own contents, or the folder
 * holding a clicked file (so the list and the card above it agree), or else the
 * one you're at. Search results stay a list of results. */
static uint32_t list_dir(void)
{
    if (focus == NONE) return NONE;
    if (inspected == NONE || !tree_alive(&tree, inspected)) return focus;
    if (tree.n[inspected].kind == K_DIR) return inspected;
    return tree.n[inspected].parent != NONE ? tree.n[inspected].parent : focus;
}

static void build_rows(void)
{
    nrows = 0;
    if (trash_on) {                            /* everything in every Trash */
        uint32_t want = 1;
        for (int p = 0; p < trashes.nparts; p++)
            if (trashes.root[p] < tree.count) want += tree.n[trashes.root[p]].nfiles + tree.n[trashes.root[p]].ndirs + 1;
        if (want > caprows) { caprows = want + 64; rows = realloc(rows, caprows * sizeof *rows); }
        for (int p = 0; p < trashes.nparts; p++) {
            uint32_t r = trashes.root[p];
            if (r >= tree.count || !tree_alive(&tree, r)) continue;
            for (uint32_t c = tree.n[r].first; c != NONE && nrows < caprows; c = tree.n[c].next) rows[nrows++] = c;
        }
        panel_dir = NONE;
        int maxs = (int)nrows - list_rows_fit();
        if (panel_scroll > maxs) panel_scroll = maxs;
        if (panel_scroll < 0) panel_scroll = 0;
        return;
    }
    uint32_t focus = list_dir();               /* here: the list's folder */
    uint32_t want = focus == NONE ? (nresults ? nresults : 0) : 0;
    if (focus != NONE && tree_alive(&tree, focus)) {
        for (uint32_t c = tree.n[focus].first; c != NONE; c = tree.n[c].next) want++;
    }
    if (want + 1 > caprows) { caprows = want + 64; rows = realloc(rows, caprows * sizeof *rows); }
    if (focus == NONE) {
        for (uint32_t k = 0; k < nresults; k++) rows[nrows++] = results[k];
    } else if (tree_alive(&tree, focus)) {
        if (tree.n[focus].parent != NONE) rows[nrows++] = UP_ROW;
        for (uint32_t c = tree.n[focus].first; c != NONE; c = tree.n[c].next)   /* folders first here */
            if (tree.n[c].kind == K_DIR && (show_hidden || !tree.n[c].hidden)) rows[nrows++] = c;
        /* files in the platform's order; sorted again only after something changed */
        static uint32_t *files, nfiles, capfiles, files_of = NONE, files_gen;
        if (files_of != focus || files_gen != layout_gen) {
            uint32_t *f = layout_files(&tree, focus, show_hidden, &nfiles);
            if (nfiles > capfiles) { capfiles = nfiles + 64; files = realloc(files, capfiles * sizeof *files); }
            if (nfiles) memcpy(files, f, nfiles * sizeof *files);
            files_of = focus; files_gen = layout_gen;
        }
        for (uint32_t k = 0; k < nfiles && nrows < caprows; k++)
            if (tree.n[files[k]].parent == focus) rows[nrows++] = files[k];
    }
    static int last_card = 0;
    int grew = (card_h() - last_card) / ROW_H;
    last_card = card_h();
    static uint32_t shown_inspected = NONE;
    int moved_to = panel_dir != focus || shown_inspected != inspected;
    if (panel_dir != focus) { panel_dir = focus; panel_scroll = 0; }
    else if (grew) {                          /* the card opened or closed: keep the rows still if possible */
        panel_scroll += grew;
        for (uint32_t k = 0; k < nrows; k++)
            if (rows[k] == inspected && (int)k < panel_scroll) panel_scroll = (int)k;
    }
    if (moved_to && inspected != NONE)        /* bring what was clicked into view */
        for (uint32_t k = 0; k < nrows; k++)
            if (rows[k] == inspected) {
                int fit = list_rows_fit();
                if ((int)k < panel_scroll || (int)k >= panel_scroll + fit) panel_scroll = (int)k - fit / 3;
                break;
            }
    shown_inspected = inspected;
    int maxs = (int)nrows - list_rows_fit();
    if (panel_scroll > maxs) panel_scroll = maxs;
    if (panel_scroll < 0) panel_scroll = 0;
}

/* where the last click in the list landed: the card it opens moves the rows, so
 * a double-click is judged by where they were */
static uint32_t click_id = NONE;
static int click_top, click_scroll;

static int same_row_again(int y)
{
    if (click_id != NONE && tree_alive(&tree, click_id) && tree.n[click_id].kind == K_DIR && list_dir() == click_id)
        return 1;                              /* the first click opened it in the list */
    return click_id != NONE && tree_alive(&tree, click_id) && y >= click_top &&
           (uint32_t)((y - click_top) / ROW_H + click_scroll) < nrows &&
           rows[(y - click_top) / ROW_H + click_scroll] == click_id;
}

static uint32_t row_at(int x, int y)
{
    if (!over_panel(x, y) || y < list_top()) return NONE;
    int k = (y - list_top()) / ROW_H + panel_scroll;
    return k >= 0 && (uint32_t)k < nrows ? rows[k] : NONE;
}

/* "a very long name.txt" -> "a very lo….txt", to fit in w pixels */
static void fit_name(const char *name, int px, float w, char *out, size_t len)
{
    snprintf(out, len, "%s", name);
    if (text_width(px, out) <= w) return;
    const char *dot = strrchr(name, '.');
    char tail[32] = "";
    if (dot && dot != name && strlen(dot) < 10) snprintf(tail, sizeof tail, "%s", dot);
    size_t keep = strlen(name) - strlen(tail);
    while (keep > 1) {
        keep--;
        while (keep > 0 && ((unsigned char)name[keep] & 0xC0) == 0x80) keep--;
        snprintf(out, len, "%.*s…%s", (int)keep, name, tail);
        if (text_width(px, out) <= w) return;
    }
}

static void draw_panel(void)
{
    if (!panel_on) return;
    float x0 = (float)panel_x(), bottom = (float)win_h - 66;
    draw_card(x0, 34);
    float top = 34 + (float)card_h();
    const uint8_t BG[4] = {11, 8, 32, 232}, EDGE[4] = {79, 227, 255, 120}, HOV[4] = {79, 227, 255, 45},
                  SELB[4] = {255, 79, 216, 90}, HEAD[4] = {18, 14, 44, 255};
    text_rect(x0, top, PANEL_W, bottom - top, BG);
    text_rect(x0, 34, 1, bottom - 34, EDGE);
    text_rect(x0 + 1, top, PANEL_W - 1, 52, HEAD);
    char title[PATH_MAX], sub[128], a[32], b[32], fitted[PATH_MAX];
    uint32_t focus = list_dir();               /* here: the list's folder */
    if (trash_on) {
        uint64_t tb;
        int tn = trash_count(&tb);
        human(tb, a, sizeof a);
        snprintf(title, sizeof title, "Trash");
        if (tn) snprintf(sub, sizeof sub, "%d item%s · %s", tn, tn == 1 ? "" : "s", a);
        else snprintf(sub, sizeof sub, "empty");
        text_draw(x0 + 14, top + 22, 15, title, PINK);
        text_draw(x0 + 14, top + 42, 12, sub, DIM);
        if (tn) button_draw(x0 + PANEL_W - 14 - button_w("", "Empty"), top + 6, "", "Empty", B_EMPTY, 0);
    } else if (focus == NONE) {
        group(nresults, a, sizeof a);
        if (recent_on) {
            snprintf(title, sizeof title, "Recent");
            snprintf(sub, sizeof sub, "%s opened lately · newest first", a);
        } else {
            snprintf(title, sizeof title, "Search: %s", shown_query);
            snprintf(sub, sizeof sub, "%s result%s", a, nresults == 1 ? "" : "s");
        }
    } else {
        snprintf(title, sizeof title, "%s", short_name(focus));
        Node *f = &tree.n[focus];
        group(f->ndirs, a, sizeof a); group(f->nfiles, b, sizeof b);
        char sz[32];
        human(f->size, sz, sizeof sz);
        snprintf(sub, sizeof sub, "%s folder%s · %s file%s · %s%s", a, f->ndirs == 1 ? "" : "s", b, f->nfiles == 1 ? "" : "s", sz,
                 f->order == O_NEWEST ? " · newest first" : f->order == O_TYPE ? " · by type" : "");
    }
    if (!trash_on) {
        fit_name(title, 15, PANEL_W - 28, fitted, sizeof fitted);
        text_draw(x0 + 14, top + 22, 15, fitted, focus == NONE ? PINK : WHITE);
        text_draw(x0 + 14, top + 42, 12, sub, DIM);
    }

    int fit = list_rows_fit();
    for (int r = 0; r < fit && (uint32_t)(r + panel_scroll) < nrows; r++) {
        uint32_t id = rows[r + panel_scroll];
        float y = (float)list_top() + r * ROW_H;
        if (id == UP_ROW) {
            if (panel_hover == UP_ROW) text_rect(x0 + 2, y, PANEL_W - 4, ROW_H, HOV);
            text_draw(x0 + 14, y + 17, 13, "..   up to the folder above", DIM);
            continue;
        }
        Node *n = &tree.n[id];
        if (is_sel(id)) text_rect(x0 + 2, y, PANEL_W - 4, ROW_H, SELB);
        else if (panel_hover == id || hover == id || inspected == id) text_rect(x0 + 2, y, PANEL_W - 4, ROW_H, HOV);
        uint8_t rgb[3];
        layout_colour(n, rgb);
        uint8_t chip[4] = {rgb[0], rgb[1], rgb[2], 255};
        if (n->kind == K_DIR) { text_rect(x0 + 12, y + 7, 12, 10, chip); }
        else text_rect(x0 + 14, y + 6, 8, 12, chip);
        char right[48];
        if (n->kind == K_DIR) {
            uint32_t items = n->nfiles + n->ndirs;
            group(items, a, sizeof a);
            snprintf(right, sizeof right, "%s item%s", a, items == 1 ? "" : "s");
        } else if (n->ghost) snprintf(right, sizeof right, "new");
        else if (n->kind == K_LINK) {            /* what it is, not its few bytes */
            char lp[PATH_MAX];
            struct stat ls;
            snprintf(right, sizeof right, "%s", tree_path(&tree, id, lp, sizeof lp) || safe_stat(lp, &ls) ? "broken link"
                                                : S_ISDIR(ls.st_mode) ? "link to a folder" : "link");
        } else human(n->size, right, sizeof right);
        float rw = text_width(12, right);
        fit_name(tree_name(&tree, id), 13, PANEL_W - 52 - rw - 14, fitted, sizeof fitted);
        float ne = text_draw(x0 + 32, y + 17, 13, fitted, n->kind == K_DIR ? WHITE : n->ghost ? (const uint8_t[4]){120, 255, 210, 255}
                                                                  : (const uint8_t[4]){216, 212, 240, 255});
        if (recent_on && focus == NONE && n->parent != NONE && !trash_on) {   /* which one: its folder after it */
            char in[300], fin[300];
            snprintf(in, sizeof in, "in %s", tree_name(&tree, n->parent));
            float room = x0 + PANEL_W - 14 - rw - 10 - (ne + 8);
            if (room > 40) { fit_name(in, 12, room, fin, sizeof fin); text_draw(ne + 8, y + 17, 12, fin, DIM); }
        }
        text_draw(x0 + PANEL_W - 14 - rw, y + 17, 12, right, DIM);
    }
    if ((int)nrows > fit) {                    /* scroll bar */
        float track = bottom - list_top() - 4, h = track * fit / nrows;
        if (h < 20) h = 20;
        float y = list_top() + 2 + (track - h) * panel_scroll / (float)(nrows - fit);
        text_rect(x0 + PANEL_W - 5, y, 3, h, EDGE);
    }
    if (!trash_on && (!nrows || (nrows == 1 && rows[0] == UP_ROW)))
        text_draw(x0 + 14, list_top() + (nrows ? ROW_H : 0) + 20, 13, "empty", DIM);
}

/* ---- labels and the information bar ------------------------------------------ */

typedef struct { float x, y, depth; uint32_t id; } Cand;

static int cmp_cand(const void *a, const void *b)
{
    float d = ((const Cand *)a)->depth - ((const Cand *)b)->depth;
    return d < 0 ? -1 : d > 0;
}

#define OCC_CELL 8
static uint8_t *occ;
static int occ_w, occ_h;

static int occupy(float x0, float y0, float x1, float y1)
{
    int a = (int)(x0 / OCC_CELL), b = (int)(y0 / OCC_CELL), c = (int)(x1 / OCC_CELL), d = (int)(y1 / OCC_CELL);
    if (a < 0 || b < 0 || c >= occ_w || d >= occ_h) return 0;
    for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) if (occ[y * occ_w + x]) return 0;
    for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) occ[y * occ_w + x] = 1;
    return 1;
}

static void label(Mat4 vp, uint32_t id, float wx, float wy, float wz, int px, float maxd)
{
    float sx, sy, depth;
    if (!project(vp, wx, wy, wz, view_w(), win_h, &sx, &sy, &depth) || depth > maxd) return;
    char buf[96];
    snprintf(buf, sizeof buf, "%s", short_name(id));
    float w = text_width(px, buf);
    float x0 = sx - w / 2 - 4, y0 = sy + 4, x1 = sx + w / 2 + 4, y1 = sy + px + 10;
    if (!occupy(x0, y0, x1, y1)) return;
    float fade = depth < maxd * 0.6f ? 1 : 1 - (depth - maxd * 0.6f) / (maxd * 0.4f);
    uint8_t bg[4] = {LABEL_BG[0], LABEL_BG[1], LABEL_BG[2], (uint8_t)(LABEL_BG[3] * fade)};
    uint8_t fg[4] = {255, 255, 255, (uint8_t)(255 * fade)};
    if (tree.n[id].kind != K_DIR) { fg[0] = 216; fg[1] = 212; fg[2] = 240; }
    if (is_sel(id)) { fg[0] = 255; fg[1] = 150; fg[2] = 235; }
    text_rect(x0, y0, x1 - x0, y1 - y0, bg);
    text_draw(sx - w / 2, y0 + px + 1, px, buf, fg);
}

/* each island's drive on its front edge, and the bases not mounted. Far away
 * they go first; close up, after the folders (whose names matter more then) */
static void drive_labels(Mat4 vp, int far)
{
    for (int k = 0; k < nisl; k++) {
        const Island *is = &isl[k];
        const Drive *dv = isl_drive[k] >= 0 ? &drv[isl_drive[k]] : NULL;
        float sx, sy, depth;
        float lx, lz, ly = is->sky ? SKY_Y : 0;
        if (is->sky) { lx = (is->x0 + is->x1) / 2; lz = is->z1; }   /* the sky's are laid out where they float */
        else arm_world(&scene, is->arm, (is->x0 + is->x1) / 2, is->z1, &lx, &lz);
        if (dv && project(vp, lx, ly, lz, view_w(), win_h, &sx, &sy, &depth) && (far ? depth >= 140 : depth < 140) && depth < 400) {
            char h[160], sz[32], dn[128];
            human(dv->size, sz, sizeof sz);
            if (dv->net) snprintf(h, sizeof h, "%s%s", dv->model, dv->offline ? " · offline" : "");
            else snprintf(h, sizeof h, "%s · %s", drive_name(dv, dn, sizeof dn), sz);
            float w = text_width(13, h);
            for (int tries = 0; tries < 3; tries++, sy += 21)     /* just below the island's front edge, or lower */
                if (occupy(sx - w / 2 - 6, sy + 2, sx + w / 2 + 6, sy + 22)) {
                    text_rect(sx - w / 2 - 6, sy + 2, w + 12, 20, LABEL_BG);
                    text_draw(sx - w / 2, sy + 17, 13, h, dv->net && dv->offline ? DIM : CYAN);
                    break;
                }
        }
        for (int p = 0; p < is->nparts && dv && k > 0 && far; p++) {
            if (is->root[p] != NONE || p >= dv->nparts) continue;
            if (is->sky) { lx = is->base_x[p]; lz = is->base_d[p] / 2 + is->sky_dz; }
            else arm_world(&scene, is->arm, is->base_x[p], is->base_d[p] / 2, &lx, &lz);
            if (!project(vp, lx, ly + PLATFORM_H, lz, view_w(), win_h, &sx, &sy, &depth) || depth > 320) continue;
            const char *nm = dv->parts[p].name;
            float w = text_width(13, nm);
            if (!occupy(sx - w / 2 - 4, sy + 4, sx + w / 2 + 4, sy + 23)) continue;
            text_rect(sx - w / 2 - 4, sy + 4, w + 8, 19, LABEL_BG);
            text_draw(sx - w / 2, sy + 18, 13, nm, DIM);
        }
    }

}

static void draw_labels(Mat4 vp)
{
    int need_w = win_w / OCC_CELL + 1, need_h = win_h / OCC_CELL + 1;
    if (need_w != occ_w || need_h != occ_h) { occ_w = need_w; occ_h = need_h; occ = realloc(occ, (size_t)occ_w * occ_h); }
    memset(occ, 0, (size_t)occ_w * occ_h);
    /* keep the bars and the list clear */
    for (int y = 0; y < 5; y++) memset(occ + y * occ_w, 1, (size_t)occ_w);
    for (int y = occ_h - 9; y < occ_h; y++) if (y >= 0) memset(occ + y * occ_w, 1, (size_t)occ_w);
    if (panel_on)
        for (int y = 0; y < occ_h; y++)
            for (int x = panel_x() / OCC_CELL - 1; x < occ_w; x++) if (x >= 0) occ[y * occ_w + x] = 1;

    /* the file about to be saved: its name always shows, first */
    if (ghost_shown()) {
        const Node *g = &tree.n[ghost];
        float sx, sy, depth;
        float gx, gz;
        node_front(&scene, g, &gx, &gz);
        if (project(vp, gx, node_y(g) + PLATFORM_H + g->h, gz, view_w(), win_h, &sx, &sy, &depth)) {
            char h[PATH_MAX];
            fit_name(tree_name(&tree, ghost), 14, 420, h, sizeof h);
            float w = text_width(14, h);
            occupy(sx - w / 2 - 6, sy + 4, sx + w / 2 + 6, sy + 27);
            text_rect(sx - w / 2 - 6, sy + 4, w + 12, 23, (const uint8_t[4]){12, 40, 34, 235});
            text_draw(sx - w / 2, sy + 21, 14, h, (const uint8_t[4]){120, 255, 210, 255});
        }
    }

    /* the search neighbourhood: its heading, then every result's name */
    if (nresults) {
        float sx, sy, depth;
        if (project(vp, sbase.x, PLATFORM_H, sbase.z + sbase.d / 2, view_w(), win_h, &sx, &sy, &depth)) {
            char h[320];
            if (recent_on) snprintf(h, sizeof h, "Recent");
            else snprintf(h, sizeof h, "Search: “%s”", shown_query);
            float w = text_width(15, h);
            if (occupy(sx - w / 2 - 6, sy + 6, sx + w / 2 + 6, sy + 30)) {
                text_rect(sx - w / 2 - 6, sy + 6, w + 12, 24, LABEL_BG);
                text_draw(sx - w / 2, sy + 24, 15, h, PINK);
            }
        }
        for (uint32_t k = 0; k < nresults; k++)
            label(vp, results[k], spots[k].x, PLATFORM_H + spots[k].h, spots[k].z + spots[k].d / 2, 12, 140);
    }

    drive_labels(vp, 1);

    /* folders nearest first; close up, the files on them too (judged by each
     * platform's middle, so big platforms get their names when you're over them) */
    static Cand *cand;
    static uint32_t cap;
    uint32_t n = 0;
    if (scene.ndirs > cap) { cap = scene.ndirs; cand = realloc(cand, cap * sizeof *cand); }
    for (uint32_t k = 0; k < scene.ndirs; k++) {
        uint32_t id = scene.dirs[k];
        Node *d = &tree.n[id];
        float sx, sy, depth;
        if (!project(vp, d->x, node_y(d) + PLATFORM_H, d->z, view_w(), win_h, &sx, &sy, &depth)) continue;
        float reach = (d->w > d->d ? d->w : d->d) / 2;
        if (depth - reach > 320 || sx < -win_w || sx > 2 * win_w || sy < -win_h || sy > 2 * win_h) continue;
        cand[n++] = (Cand){sx, sy, depth - reach, id};
    }
    qsort(cand, n, sizeof *cand, cmp_cand);
    for (uint32_t k = 0; k < scene.ngroups; k++) {        /* headings of the type groups */
        const Group *g = &scene.groups[k];
        float sx, sy, depth;
        if (g->count < 2 || g->first >= tree.count ||
            !project(vp, g->x, node_y(&tree.n[g->first]) + PLATFORM_H, g->z, view_w(), win_h, &sx, &sy, &depth) || depth > 45 + g->w * 5) continue;
        const char *type = tree_type(&tree, g->first);
        const Node *f = &tree.n[g->first];
        char h[64];
        snprintf(h, sizeof h, "%s", f->kind == K_LINK ? "links" : *type ? type + 1 : f->cat == C_EXEC ? "programs" : "no extension");
        if (f->kind != K_LINK && *type) for (char *c = h; *c; c++) *c = (char)toupper((unsigned char)*c);
        size_t l = strlen(h);
        snprintf(h + l, sizeof h - l, " · %u", g->count);
        float w = text_width(13, h);
        if (!occupy(sx - w / 2 - 5, sy + 3, sx + w / 2 + 5, sy + 21)) continue;
        uint8_t rgb[3];
        layout_colour(f, rgb);
        text_rect(sx - w / 2 - 5, sy + 3, w + 10, 18, LABEL_BG);
        text_draw(sx - w / 2, sy + 17, 13, h, (const uint8_t[4]){rgb[0], rgb[1], rgb[2], 255});
    }
    int shown = 0;
    for (uint32_t k = 0; k < n && shown < 400; k++) {
        Node *d = &tree.n[cand[k].id];
        float fx, fz;
        node_front(&scene, d, &fx, &fz);
        label(vp, cand[k].id, fx, node_y(d) + PLATFORM_H, fz, cand[k].depth < 70 ? 14 : 12, 320);
        shown++;
        if (cand[k].depth < 26)
            for (uint32_t c = d->first; c != NONE; c = tree.n[c].next) {
                Node *f = &tree.n[c];
                if (f->kind == K_DIR || (!show_hidden && f->hidden)) continue;
                node_front(&scene, f, &fx, &fz);
                label(vp, c, fx, node_y(f) + PLATFORM_H + f->h, fz, 11, 30);
            }
    }
    drive_labels(vp, 0);
}

/* the text box: searching, renaming, going to a path; bx: its left edge, oy: lower than the top by this much */
static void draw_edit(float bx, float oy)
{
    char a[PATH_MAX];
    (void)a;
    float bw = 560;
    const uint8_t EDGE[4] = {255, 79, 216, 255}, BG[4] = {18, 14, 44, 240};
    char where[300];
    scope_words(scope, nscope, where, sizeof where);
    char what[320];
    if (editing == E_SEARCH) snprintf(what, sizeof what, "Search %s ", where);
    else if (editing == E_SAVE) {
        uint32_t d = ghost != NONE ? tree.n[ghost].parent : NONE;
        char nm[PATH_MAX];
        if (d != NONE) fit_name(short_name(d), 16, 200, nm, sizeof nm);
        snprintf(what, sizeof what, d != NONE ? "Save in %s as " : "Save as ", d != NONE ? nm : "");
    } else if (editing == E_CONNECT) snprintf(what, sizeof what, "Connect to ");
    else if (editing == E_GOTO) snprintf(what, sizeof what, "Go to ");
    else if (editing == E_COPYTO || editing == E_MOVETO) snprintf(what, sizeof what, "%s %s to ", editing == E_COPYTO ? "Copy" : "Move", pick_n == 1 ? "it" : "them");
    else if (editing == E_BATCH) snprintf(what, sizeof what, "Rename %d as ", nbatch);
    else snprintf(what, sizeof what, "Name ");
    const char *hint = editing == E_SEARCH ? "Enter: find   Esc: cancel" : editing == E_SAVE ? "Enter: save   Esc: cancel"
                     : editing == E_CONNECT ? "e.g. 192.168.1.20, sftp://me@host   Enter: connect"
                     : editing == E_GOTO ? "Tab: finish it   End: add to it   Enter: go"
                     : editing == E_COPYTO || editing == E_MOVETO ? "Tab: finish it   Enter: there"
                     : editing == E_BATCH ? "#: number  *: its name  a/b: replace"
                     : "Enter: rename   Esc: cancel";
    text_rect(bx - 1, oy + 45, bw + 2, 46, EDGE);
    text_rect(bx, oy + 46, bw, 44, BG);
    float qx = text_draw(bx + 14, oy + 74, 16, what, PINK);
    float room = bx + bw - text_width(11, hint) - 24 - (qx + 4);
    const char *shown = edit_buf;            /* too long: its end, where you're typing */
    while (*shown && text_width(16, shown) > room - text_width(16, "…")) {
        shown++;
        while (((unsigned char)*shown & 0xC0) == 0x80) shown++;
    }
    if (shown != edit_buf) qx = text_draw(qx + 4, oy + 74, 16, "…", WHITE) - 4;
    if (edit_fresh) {                        /* marked: the first key replaces it */
        const uint8_t MARK[4] = {120, 60, 170, 255};
        text_rect(qx + 2, oy + 57, text_width(16, shown) + 4, 24, MARK);
    }
    qx = text_draw(qx + 4, oy + 74, 16, shown, WHITE);
    if ((SDL_GetTicks() / 500) % 2 == 0) text_rect(qx + 2, oy + 58, 2, 22, WHITE);
    if (edit_tail[0]) text_draw(qx + 5, oy + 74, 16, edit_tail, DIM);
    if (editing == E_BATCH) {                /* what they'd be called: the first few */
        char why[200];
        char **names = batch_names(edit_buf, why, sizeof why);
        int show = nbatch < 6 ? nbatch : 5, rows = names ? show + (nbatch > show) : 1;
        text_rect(bx - 1, oy + 90, bw + 2, 10 + rows * 20.0f + 1, EDGE);
        text_rect(bx, oy + 90, bw, 10 + rows * 20.0f, BG);
        if (!names) text_draw(bx + 14, oy + 112, 13, why, DIM);
        for (int k = 0; names && k < show; k++) {
            char a[200], b[200];
            fit_name(tree_name(&tree, batch_ids[k]), 13, bw / 2 - 40, a, sizeof a);
            fit_name(names[k], 13, bw / 2 - 20, b, sizeof b);
            text_draw(bx + 14, oy + 112 + k * 20, 13, a, DIM);
            text_draw(bx + bw / 2 - 18, oy + 112 + k * 20, 13, "->", DIM);
            text_draw(bx + bw / 2 + 4, oy + 112 + k * 20, 13, b, strcmp(names[k], tree_name(&tree, batch_ids[k])) ? WHITE : DIM);
        }
        if (names && nbatch > show) {
            char more[48];
            snprintf(more, sizeof more, "and %d more", nbatch - show);
            text_draw(bx + 14, oy + 112 + show * 20, 13, more, DIM);
        }
        batch_free(names);
    }
    text_draw(bx + bw - text_width(11, hint) - 12, oy + 74, 11, hint, DIM);
}

static void draw_hud(void)
{
    char a[PATH_MAX], b[64], c[64], line[PATH_MAX + 128];
    nbtn = 0;
    /* top: where we are, and the scan */
    text_rect(0, 0, (float)win_w, 34, PANEL);
    float x = text_draw(14, 23, 15, "ATLAS", CYAN);
    if (focus != NONE && !tree_path(&tree, focus, a, sizeof a)) text_draw(x + 16, 23, 14, a, WHITE);
    else if (recent_on) {
        char r[200], t1[32];
        group(nresults, t1, sizeof t1);
        int o = snprintf(r, sizeof r, "Recent: %s file%s opened lately", t1, nresults == 1 ? "" : "s");
        if (recent_away) snprintf(r + o, sizeof r - o, " (and %u not on this map)", recent_away);
        snprintf(r + strlen(r), sizeof r - strlen(r), "   Esc: clear");
        text_draw(x + 16, 23, 14, r, PINK);
    }
    else if (nresults || shown_query[0]) {
        char r[400], t1[32], t2[32];
        group(nresults, t1, sizeof t1); group(total_matches, t2, sizeof t2);
        char w[300] = "";
        if (nshown_scope) { w[0] = ' '; scope_words(shown_scope, nshown_scope, w + 1, sizeof w - 1); }
        if (!total_matches) snprintf(r, sizeof r, "Nothing found for “%s”%s   Esc: clear", shown_query, w);
        else if (total_matches > nresults)
            snprintf(r, sizeof r, "Biggest %s of %s results for “%s”%s   Esc: clear", t1, t2, shown_query, w);
        else snprintf(r, sizeof r, "%s result%s for “%s”%s   Esc: clear", t1, nresults == 1 ? "" : "s", shown_query, w);
        text_draw(x + 16, 23, 14, r, PINK);
    }
    group(tree.files, b, sizeof b);
    group(tree.dirs, c, sizeof c);
    char sz[32];
    human(tree.bytes, sz, sizeof sz);
    snprintf(line, sizeof line, "%s%s%s files · %s folders · %s", ops_copying() ? "Copying… " : "",
             scan_busy(scanner) ? "Scanning… " : "", b, c, sz);
    float sx = win_w - text_width(13, line) - 14;
    text_draw(sx, 22, 13, line, scan_busy(scanner) || ops_copying() ? PINK : DIM);
    if (!save_mode) {                    /* the Trash: a button, its contents in the list */
        uint64_t tb;
        int tn = trash_count(&tb);
        char tl[32];
        if (tn) snprintf(tl, sizeof tl, "Trash · %d", tn); else snprintf(tl, sizeof tl, "Trash");
        int drop = carrying != NONE && !ext_drag && mouse_y < 34 && mouse_x >= sx - button_w("", tl) - 16 && mouse_x < sx - 16;
        button_draw(sx - button_w("", tl) - 16, 3, "", tl, B_TRASH, trash_on || drop);
        float rx = sx - button_w("", tl) - 16 - button_w("", "Recent") - 8;
        button_draw(rx, 3, "", "Recent", B_RECENT, recent_on);
    }

    if (editing) draw_edit((win_w - (panel_on ? PANEL_W : 0) - 560) / 2.0f, 0);

    /* bottom: what's under the mouse, and the controls */
    text_rect(0, (float)win_h - 66, (float)win_w, 66, PANEL);
    if (hover == NONE && drv_hover != NONE) {
        char nm[256];
        drive_words(drv_hover, nm, sizeof nm, line, sizeof line);
        float x2 = text_draw(14, (float)win_h - 42, 15, nm, WHITE);
        text_draw(x2 + 14, (float)win_h - 42, 13, line, DIM);
    }
    if (hover != NONE && hover < tree.count) {
        Node *n = &tree.n[hover];
        human(n->size, sz, sizeof sz);
        char when[64] = "";
        time_t t = (time_t)n->mtime;
        strftime(when, sizeof when, "%-d %b %Y, %H:%M", localtime(&t));
        if (n->arch) {                          /* an archive, open */
            group(n->nfiles, b, sizeof b);
            group(n->ndirs, c, sizeof c);
            snprintf(line, sizeof line, "archive, open (read-only) · %s file%s · %s folder%s at the top · %s · double-click to close",
                     b, n->nfiles == 1 ? "" : "s", c, n->ndirs == 1 ? "" : "s", sz);
        } else if (n->kind == K_DIR) {
            group(n->nfiles, b, sizeof b);
            group(n->ndirs, c, sizeof c);
            snprintf(line, sizeof line, "folder · %s file%s · %s subfolder%s · %s inside%s%s",
                     b, n->nfiles == 1 ? "" : "s", c, n->ndirs == 1 ? "" : "s", sz,
                     n->collapsed && n->ndirs ? " · double-click to open" : "",
                     n->other_fs ? " · on another drive (not scanned)" : "");
        } else if (n->ghost) {
            snprintf(line, sizeof line, "will be saved here");
        } else {
            snprintf(line, sizeof line, "%s · modified %s%s", sz, when, save_mode ? " · click to replace it"
                     : is_archive(hover) && !in_trash(hover) ? " · double-click to open it here" : "");
        }
        if (trash_top(hover) && !tree_path(&tree, hover, a, sizeof a)) {   /* where it came from */
            char from[PATH_MAX];
            time_t w;
            if (!trash_origin(a, from, sizeof from, &w)) {
                char *sl = strrchr(from, '/');
                if (sl && sl != from) *sl = 0;
                strftime(when, sizeof when, "%-d %b %Y, %H:%M", localtime(&w));
                snprintf(line, sizeof line, "%s · was in %s · put in the Trash %s · right-click: Put back",
                         n->kind == K_DIR ? "folder" : sz, from, when);
            }
        }
        if (nresults && n->parent != NONE && !tree_path(&tree, n->parent, a, sizeof a)) {
            size_t l = strlen(line);
            snprintf(line + l, sizeof line - l, " · in %s", a);
        }
        float x2 = text_draw(14, (float)win_h - 42, 15, tree_name(&tree, hover), WHITE);
        text_draw(x2 + 14, (float)win_h - 42, 13, line, DIM);
    }
    if (nsel) {
        snprintf(line, sizeof line, "%u selected   Drag one to move them all · Right-click one for the menu · Ctrl+C copy · Ctrl+X cut · Delete: Trash · Esc: clear", nsel);
        text_rect(0, (float)win_h - 96, text_width(14, line) + 28, 30, PANEL);
        text_draw(14, (float)win_h - 76, 14, line, PINK);
    }
    if (save_mode)
        text_draw(14, (float)win_h - 16, 12,
                  "Type the name   Click a folder: save there   Double-click a folder: go in   Click a file: replace it   "
                  "Drag: look around   Wheel: zoom   Enter: save   Esc: cancel", DIM);
    else text_draw(14, (float)win_h - 16, 12,
              "Click: details   Double-click: open / close   Ctrl+click: select   Drag: move it   Right-click: menu   /: search   "
              "Ctrl+C/X/V: copy, cut, paste   F2: rename   Del: Trash   Ctrl+Z/Y: undo, redo   F9: list   Q: quit", DIM);
}

/* ---- the box at the top: a copy going on, a name taken, delete for good? ---------- */

static void span(double secs, char *out, size_t len)
{
    if (secs < 60) snprintf(out, len, "%d s", (int)secs + 1);
    else if (secs < 3600) snprintf(out, len, "%d min", (int)(secs / 60 + 0.5));
    else snprintf(out, len, "%d h %d min", (int)(secs / 3600), (int)(secs / 60) % 60);
}

static float button_w(const char *key, const char *label)
{
    return text_width(13, label) + (key[0] ? text_width(11, key) + 8 : 0) + 24;
}

static void button_draw(float x, float y, const char *key, const char *label, int act, int on)
{
    float w = button_w(key, label);
    int hot = mouse_x >= x && mouse_x <= x + w && mouse_y >= y && mouse_y <= y + 28;
    const uint8_t EDGE[4] = {255, 79, 216, 255}, BG[4] = {24, 16, 54, 255}, HOT[4] = {70, 22, 92, 255}, ON[4] = {150, 40, 130, 255};
    text_rect(x, y, w, 28, EDGE);
    text_rect(x + 1, y + 1, w - 2, 26, on ? ON : hot ? HOT : BG);
    float tx = x + 12;
    if (key[0]) tx = text_draw(tx, y + 19, 11, key, DIM) + 8;
    text_draw(tx, y + 19, 13, label, WHITE);
    if (nbtn < 8) btns[nbtn++] = (Btn){x, y, w, 28, act};
}

static int button_at(int x, int y)
{
    for (int k = 0; k < nbtn; k++)
        if (x >= btns[k].x && x <= btns[k].x + btns[k].w && y >= btns[k].y && y <= btns[k].y + btns[k].h) return btns[k].act;
    return -1;
}

static void answer(int ans) { xfer_answer(ans, ask_all); ask_all = 0; }

static void button_press(int act)
{
    switch (act) {
    case B_STOP:    xfer_cancel(); say("Stopping…"); break;
    case B_REPLACE: answer(ANS_REPLACE); break;
    case B_SKIP:    answer(ANS_SKIP); break;
    case B_BOTH:    answer(ANS_BOTH); break;
    case B_ALL:     ask_all = !ask_all; break;
    case B_YES:     do_confirm(1); break;
    case B_NO:      do_confirm(0); break;
    case B_TERM:    confirm = Q_NONE; run_program(confirm_path, 1); break;
    case B_SHOW:    confirm = Q_NONE; show_as_text(confirm_path); break;
    case B_TRASH:   trash_on = !trash_on; if (trash_on) { panel_on = 1; inspect(NONE); panel_scroll = 0; } need_pick = 1; break;
    case B_EMPTY:   ask_empty(); break;
    case B_RECENT:  if (recent_on) clear_search(); else show_recent(); need_pick = 1; break;
    }
}

static void when_words(const struct stat *st, char *out, size_t len)
{
    char sz[32], w[48];
    time_t t = st->st_mtime;
    strftime(w, sizeof w, "%-d %b %Y, %H:%M", localtime(&t));
    if (S_ISDIR(st->st_mode)) snprintf(out, len, "a folder, %s", w);
    else { human((uint64_t)st->st_size, sz, sizeof sz); snprintf(out, len, "%s, %s", sz, w); }
}

static void draw_box(void)
{
    box_x1 = -1;
    XferState xs;
    memset(&xs, 0, sizeof xs);
    if (ops_copying()) xfer_state(&xs);
    if (!confirm && !xs.busy && !xs.asking) return;
    if (!confirm && !xs.asking && arc_phase) return;     /* the arc shows it */
    int question = confirm || xs.asking;
    float bw = 760, bx = ui_x + (ui_w - bw) / 2, by = ui_y + (editing ? 100 : 45), bh = question ? 104 : 70;
    if (bx < ui_x + 8) bx = ui_x + 8;
    const uint8_t EDGE[4] = {255, 79, 216, 255}, BG[4] = {18, 14, 44, 245}, TRACK[4] = {40, 36, 90, 255};
    text_rect(bx - 1, by - 1, bw + 2, bh + 2, EDGE);
    text_rect(bx, by, bw, bh, BG);
    box_x0 = bx; box_y0 = by; box_x1 = bx + bw; box_y1 = by + bh;
    char l1[PATH_MAX + 128], l2[PATH_MAX + 256], a[48], b[48];
    float bx2 = bx + 14, row = by + bh - 40;
    if (confirm == Q_LAUNCH || confirm == Q_RUN) {      /* run something? */
        const char *nm = strrchr(confirm_path, '/') ? strrchr(confirm_path, '/') + 1 : confirm_path;
        if (confirm == Q_LAUNCH) {
            GKeyFile *kf = g_key_file_new();
            char *ln = g_key_file_load_from_file(kf, confirm_path, G_KEY_FILE_NONE, NULL)
                     ? g_key_file_get_locale_string(kf, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, NULL, NULL) : NULL;
            g_key_file_free(kf);
            snprintf(l1, sizeof l1, "“%s” is a launcher that isn't marked safe to start", ln && *ln ? ln : nm);
            g_free(ln);
            snprintf(l2, sizeof l2, "It runs: start it only if you trust where it came from. Starting it marks it trusted, as Nemo's Allow launching does.");
            text_draw(bx2, by + 26, 16, l1, PINK);
            text_draw(bx2, by + 48, 12, l2, DIM);
            button_draw(bx2, row, "Enter", "Trust it and start it", B_YES, 0);
            button_draw(bx2 + button_w("Enter", "Trust it and start it") + 10, row, "Esc", "Cancel", B_NO, 0);
        } else {
            snprintf(l1, sizeof l1, "“%s” is a program you can run (a script)", nm);
            snprintf(l2, sizeof l2, "Run it, or show what's in it? Run it only if you know what it does.");
            text_draw(bx2, by + 26, 16, l1, PINK);
            text_draw(bx2, by + 48, 12, l2, DIM);
            float x = bx2;
            button_draw(x, row, "Enter", "Run", B_YES, 0); x += button_w("Enter", "Run") + 8;
            button_draw(x, row, "T", "Run in a terminal", B_TERM, 0); x += button_w("T", "Run in a terminal") + 8;
            button_draw(x, row, "D", "Show it", B_SHOW, 0);
            button_draw(bx + bw - 14 - button_w("Esc", "Cancel"), row, "Esc", "Cancel", B_NO, 0);
        }
        return;
    }
    if (confirm) {
        if (confirm == Q_EMPTY) {
            uint64_t bytes;
            int n = trash_count(&bytes);
            human(bytes, a, sizeof a);
            snprintf(l1, sizeof l1, "Empty the Trash? %d item%s, %s", n, n == 1 ? "" : "s", a);
        } else if (nconfirm == 1) snprintf(l1, sizeof l1, "Delete “%s” for good?", tree_name(&tree, confirm_ids[0]));
        else snprintf(l1, sizeof l1, "Delete %d items for good?", nconfirm);
        snprintf(l2, sizeof l2, confirm == Q_PURGE && confirm_net ? "On the network there's no Trash: they can't be brought back, not even with Ctrl+Z."
                                                                   : "They can't be brought back after this, not even with Ctrl+Z.");
        text_draw(bx2, by + 26, 16, l1, PINK);
        text_draw(bx2, by + 48, 12, l2, DIM);
        button_draw(bx2, row, "Enter", confirm == Q_EMPTY ? "Empty it" : "Delete for good", B_YES, 0);
        button_draw(bx2 + button_w("Enter", confirm == Q_EMPTY ? "Empty it" : "Delete for good") + 10, row, "Esc", "Keep them", B_NO, 0);
        return;
    }
    if (xs.asking) {
        const char *in = strrchr(xs.ask_dir, '/');
        in = in && in[1] ? in + 1 : xs.ask_dir;
        snprintf(l1, sizeof l1, "There's already a “%s” in %s", xs.ask_name, in);
        if (xs.ask_folders)
            snprintf(l2, sizeof l2, "Both are folders. Merge puts what's in yours into it, and asks again about anything in both.");
        else {
            when_words(&xs.ask_new, a, sizeof a);
            when_words(&xs.ask_old, b, sizeof b);
            snprintf(l2, sizeof l2, "Yours: %s%s   ·   There: %s   ·   Replace puts the old one in the Trash", a,
                     xs.ask_new.st_mtime > xs.ask_old.st_mtime ? " (newer)" : xs.ask_new.st_mtime < xs.ask_old.st_mtime ? " (older)" : "", b);
        }
        text_draw(bx2, by + 26, 16, l1, PINK);
        text_draw(bx2, by + 48, 12, l2, DIM);
        float x = bx2;
        const char *rep = xs.ask_folders ? "Merge" : "Replace";
        button_draw(x, row, xs.ask_folders ? "M" : "R", rep, B_REPLACE, 0); x += button_w("R", rep) + 8;
        button_draw(x, row, "S", "Skip", B_SKIP, 0); x += button_w("S", "Skip") + 8;
        button_draw(x, row, "K", "Keep both", B_BOTH, 0); x += button_w("K", "Keep both") + 8;
        button_draw(x, row, "A", "Same for the rest", B_ALL, ask_all); x += button_w("A", "Same for the rest") + 8;
        button_draw(bx + bw - 14 - button_w("Esc", "Stop"), row, "Esc", "Stop", B_STOP, 0);
        return;
    }
    const char *verb = xs.kind == X_COPY ? "Copying" : xs.kind == X_MOVE ? "Moving" : "Deleting";
    const char *in = strrchr(xs.into, '/');
    in = in && in[1] ? in + 1 : xs.into;
    if (xs.measuring) {
        snprintf(l1, sizeof l1, "%s: seeing how much there is…", verb);
        l2[0] = 0;
    } else {
        if (xs.kind == X_PURGE) snprintf(l1, sizeof l1, "Deleting %u of %u for good", xs.files_done, xs.files_total);
        else snprintf(l1, sizeof l1, "%s %u of %u into %s", verb, xs.files_done < xs.files_total ? xs.files_done + 1 : xs.files_total, xs.files_total, in);
        size_t l = 0;
        l2[0] = 0;
        if (xs.now[0]) l += (size_t)snprintf(l2 + l, sizeof l2 - l, "%s", xs.now);
        if (xs.bytes_total) {
            human(xs.bytes_done, a, sizeof a); human(xs.bytes_total, b, sizeof b);
            l += (size_t)snprintf(l2 + l, sizeof l2 - l, "%s%s of %s", l ? "   ·   " : "", a, b);
            if (xs.rate > 1) {
                char r[32], left[32];
                human((uint64_t)xs.rate, r, sizeof r);
                span((double)(xs.bytes_total - xs.bytes_done) / xs.rate, left, sizeof left);
                l += (size_t)snprintf(l2 + l, sizeof l2 - l, "   ·   %s/s   ·   about %s left", r, left);
            }
        }
        if (xs.queued > 1) snprintf(l2 + l, sizeof l2 - l, "   ·   %d more waiting", xs.queued - 1);
    }
    text_draw(bx2, by + 24, 15, l1, PINK);
    text_draw(bx2, by + 44, 12, l2, DIM);
    float tw = bw - 28, f = 0;
    if (xs.bytes_total) f = (float)((double)xs.bytes_done / (double)xs.bytes_total);
    else if (xs.files_total) f = (float)xs.files_done / (float)xs.files_total;
    if (f > 1) f = 1;
    text_rect(bx2, by + 54, tw, 6, TRACK);
    if (f > 0) text_rect(bx2, by + 54, tw * f, 6, xs.kind == X_PURGE ? PINK : CYAN);
    button_draw(bx + bw - 14 - button_w("", "Stop"), by + 8, "", "Stop", B_STOP, 0);
}

/* carrying something: has the pointer left the window, onto another program?
 * (SDL keeps its own idea of the pointer inside the window: ask X where it is) */
static SDL_Window *the_win;
static void carry_check(void)
{
    if (carrying == NONE || save_mode || !the_win) return;
    int gx, gy, wx, wy, ww, wh;
    SDL_GetGlobalMouseState(&gx, &gy);
    SDL_GetWindowPosition(the_win, &wx, &wy);
    SDL_GetWindowSize(the_win, &ww, &wh);
    int out = desk_mode ? desk_over_other(desk_xwin, gx, gy)   /* the desktop is under everything: over another window is out */
                        : gx < wx || gy < wy || gx >= wx + ww || gy >= wy + wh;
    static int lx = -1, ly = -1;
    if (out && !ext_drag) {
        int n;
        uint32_t *t = targets_for(carrying, &n);
        char **paths = calloc((size_t)n + 1, sizeof *paths), p[PATH_MAX];
        int np = 0;
        for (int k = 0; k < n; k++) if (!tree_path(&tree, t[k], p, sizeof p)) paths[np++] = strdup(p);
        xshare_drag(paths, np);
        for (int k = 0; k < np; k++) free(paths[k]);
        free(paths);
        ext_drag = 1;
    } else if (out && (gx != lx || gy != ly)) xshare_drag_at(gx, gy);
    else if (!out && ext_drag) { xshare_drag_end(0); ext_drag = 0; }      /* back in */
    lx = gx; ly = gy;
    if (cur_yes) SDL_SetCursor(!ext_drag ? SDL_GetDefaultCursor() : xshare_drag_ok() ? cur_yes : cur_no);
}

/* ---- a copy or move under way: an arc from where it comes from to where it goes,
 * wire-frame blocks flying along it, and how far along it is at the top ---------- */

static float pct_x0, pct_y0, pct_x1 = -1, pct_y1;   /* where the percentage is, for right-clicks */

#define ARC_TRAVEL 2.4f                       /* seconds for a block to fly the arc */
#define ARC_GAP    (ARC_TRAVEL / 6)           /* one sets off this often */

/* the folder as it stands on screen: itself, or the closed (or shown) folder it's inside */
static uint32_t shown_folder(const char *path)
{
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", path);
    uint32_t i = NONE;
    while (p[0] && (i = tree_find(&tree, p)) == NONE) {   /* not read in: the nearest folder above it that is */
        char *sl = strrchr(p, '/');
        if (!sl) break;
        if (sl == p) { p[1] = 0; i = tree_find(&tree, p); break; }
        *sl = 0;
    }
    if (i == NONE) return NONE;
    uint32_t best = i;
    for (uint32_t a = i; a != NONE; a = tree.n[a].parent) {
        const Node *n = &tree.n[a];
        if (a != i && n->collapsed) best = a;
        if (!show_hidden && n->hidden && n->parent != NONE) best = n->parent;
    }
    return best;
}

/* the arc between u0 and u1, as segments */
/* on from the landing: the way along the streets from folder b down to folder g
 * inside it, as points: off the back of each platform, along the crossbar, up
 * the spur to the next one, to its middle */
static int street_path(uint32_t b, uint32_t g, float *P, int max)
{
    uint32_t chain[64];
    int nc = 0, n = 0;
    if (b == NONE || g == NONE || !tree_alive(&tree, b) || !tree_alive(&tree, g)) return 0;
    for (uint32_t a = g; a != b; a = tree.n[a].parent) {
        if (a == NONE || nc == 64) return 0;   /* not inside it */
        chain[nc++] = a;
    }
    if (!nc || max < 2 + 3 * nc) return 0;
    const Node *p = &tree.n[b];
    int a = p->arm;                                 /* worked out in its arm's frame */
    float y = node_y(p) + PLATFORM_H;               /* up in the sky, for the network */
    P[n * 3] = p->x; P[n * 3 + 1] = y; P[n * 3 + 2] = p->z; n++;
    for (int k = nc - 1; k >= 0; k--) {
        const Node *c = &tree.n[chain[k]];
        float px, pz, cx, cz;
        arm_local(&scene, a, p->x, p->z, &px, &pz);
        arm_local(&scene, a, c->x, c->z, &cx, &cz);
        float mid = cz + node_depth(c) / 2 + LEVEL_GAP / 2;   /* the crossbar of p's road */
        float pts[3][2] = {{px, mid}, {cx, mid}, {cx, cz}};
        for (int j = 0; j < 3; j++) {
            arm_world(&scene, a, pts[j][0], pts[j][1], &P[n * 3], &P[n * 3 + 2]);
            P[n * 3 + 1] = y; n++;
        }
        p = c;
    }
    return n;
}

/* from a drive's top folder out along its road to the hub */
static int road_to_hub(uint32_t r, float *P, int max)
{
    int n = 0;
    if (max < 4) return 0;
    const Node *nr = &tree.n[r];
    P[0] = nr->x; P[1] = node_y(nr) + PLATFORM_H; P[2] = nr->z; n = 1;
    for (int k = 0; k < nisl; k++)
        for (int p = 0; p < isl[k].nparts; p++) {
            if (isl[k].root[p] != r) continue;
            const Island *is = &isl[k];
            if (is->sky) {                          /* along its road to the beam, and down it to the computer */
                if (max < 6) return 0;
                float pts[4][3] = {{is->base_x[p], SKY_Y + PLATFORM_H, is->road_z}, {is->sky_bx, SKY_Y + PLATFORM_H, is->road_z},
                                   {scene.hubx + 3.0f, 4.0f, scene.hubz - 0.6f}, {scene.hubx, PLATFORM_H, scene.hubz}};
                for (int j = 0; j < 4; j++, n++) memcpy(P + n * 3, pts[j], sizeof pts[j]);
                return n;
            }
            float pts[2][2] = {{is->base_x[p], is->road_z}, {0, is->road_z}};
            for (int j = 0; j < 2; j++) {
                arm_world(&scene, is->arm, pts[j][0], pts[j][1], &P[n * 3], &P[n * 3 + 2]);
                P[n * 3 + 1] = PLATFORM_H; n++;
            }
            k = nisl; break;
        }
    P[n * 3] = scene.hubx; P[n * 3 + 1] = PLATFORM_H; P[n * 3 + 2] = scene.hubz; n++;
    return n;
}

static uint32_t top_of(uint32_t i)
{
    while (tree.n[i].parent != NONE) i = tree.n[i].parent;
    return i;
}

/* the way by road from folder a to folder b: back down to where their roads
 * meet (or out to the hub and in again, for another drive), then up to b */
static int road_path(uint32_t a, uint32_t b, float *P, int max)
{
    static float T[3 * 200];
    int n = 0, m;
    #define ADD(Q, from, to, step) for (int j = (from); j != (to); j += (step)) { if (n >= max) return 0; memcpy(P + 3 * n, (Q) + 3 * j, 3 * sizeof *P); n++; }
    uint32_t c = NONE;                              /* their nearest common folder */
    for (uint32_t x = b; x != NONE && c == NONE; x = tree.n[x].parent)
        for (uint32_t y = a; y != NONE; y = tree.n[y].parent) if (y == x) { c = x; break; }
    uint32_t ra = top_of(a), rb = top_of(b);
    uint32_t down = c != NONE ? c : ra, up = c != NONE ? c : rb;
    if ((m = street_path(down, a, T, 200)) > 1) { ADD(T, m - 1, -1, -1) }        /* a back down to there */
    else { if (n >= max) return 0; P[0] = tree.n[a].x; P[1] = node_y(&tree.n[a]) + PLATFORM_H; P[2] = tree.n[a].z; n = 1; }
    if (c == NONE) {
        if ((m = road_to_hub(ra, T, 200)) > 1) { ADD(T, 1, m, 1) }
        if ((m = road_to_hub(rb, T, 200)) > 1) { ADD(T, m - 2, -1, -1) }
    }
    if ((m = street_path(up, b, T, 200)) > 1) { ADD(T, 1, m, 1) }
    #undef ADD
    return n;
}

static float seg_len(const float *a, const float *b)   /* up and down count too: the beams to the sky */
{
    float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static float poly_len(const float *P, int n)
{
    float L = 0;
    for (int i = 1; i < n; i++) L += seg_len(P + i * 3 - 3, P + i * 3);
    return L;
}

static void poly_at(const float *P, int n, float s, float out[3])
{
    memcpy(out, P, 3 * sizeof *P);
    for (int i = 1; i < n; i++) {
        const float *a = P + (i - 1) * 3, *b = P + i * 3;
        float l = seg_len(a, b);
        if (s <= l || i == n - 1) {
            float f = l > 0 ? s / l : 1;
            if (f > 1) f = 1;
            if (f < 0) f = 0;
            for (int c = 0; c < 3; c++) out[c] = a[c] + (b[c] - a[c]) * f;
            return;
        }
        s -= l;
    }
}

/* the stretch between s0 and s1, as segments */
static int poly_piece(const float *P, int n, float s0, float s1, float *seg)
{
    int m = 0;
    float at = 0;
    for (int i = 1; i < n; i++) {
        const float *a = P + (i - 1) * 3, *b = P + i * 3;
        float l = seg_len(a, b), lo = s0 > at ? s0 : at, hi = s1 < at + l ? s1 : at + l;
        if (hi > lo && l > 0)
            for (int c = 0; c < 3; c++) {
                seg[m * 6 + c] = a[c] + (b[c] - a[c]) * (lo - at) / l;
                seg[m * 6 + 3 + c] = a[c] + (b[c] - a[c]) * (hi - at) / l;
            }
        if (hi > lo && l > 0) m++;
        at += l;
    }
    return m;
}

#define STREET_MAX 3.0f                        /* the longest a block spends on the streets, seconds */

static void wire_cube(const float P[3], float half, float ang, float tilt, float *edges, int *ne)
{
    static const int E[12][2] = {{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7}};
    float ca = cosf(ang), sa = sinf(ang), ct = cosf(tilt), st = sinf(tilt), v[8][3];
    for (int q = 0; q < 8; q++) {
        float x = q & 1 ? half : -half, y = q & 2 ? half : -half, z = q & 4 ? half : -half;
        float y2 = y * ct - z * st, z2 = y * st + z * ct;             /* tipping forward over the top */
        v[q][0] = P[0] + x * ca - z2 * sa;
        v[q][1] = P[1] + y2;
        v[q][2] = P[2] + x * sa + z2 * ca;
    }
    for (int e = 0; e < 12; e++, (*ne)++) {
        memcpy(edges + *ne * 6, v[E[e][0]], 3 * sizeof(float));
        memcpy(edges + *ne * 6 + 3, v[E[e][1]], 3 * sizeof(float));
    }
}

/* a copy or move under way: the first block draws an arc from where it comes from
 * to where it goes, more follow it, and the last one wipes the arc away behind it */
static void draw_transfer(Mat4 vp, int w, int h)
{
    static uint32_t since, last_tick;
    static double clock, t_end;                /* seconds, standing still while paused */
    static float A[3], B[3], D, M[3 * 400], LM;   /* M: the way by road, LM long */
    static int nm;
    static uint32_t bnode = NONE, rk[32], rg[32], lit_g = NONE;   /* rk/rg: where each block heads on to */
    static char at_path[PATH_MAX];             /* the folder being filled, however deep */
    static float lit;                          /* how far along its street is lit */
    uint32_t t = SDL_GetTicks();
    double dt = last_tick ? (t - last_tick) / 1000.0 : 0;
    if (dt > 0.25) dt = 0.25;                 /* a stall: don't jump */
    last_tick = t;
    arc_live = 0; arc_pct = -1; arc_top_shown = 0; pct_x1 = -1;

    XferState xs;
    memset(&xs, 0, sizeof xs);
    if (ops_copying()) xfer_state(&xs);
    int busy = xs.busy && xs.kind != X_PURGE;
    arc_paused = busy && xs.paused;

    if (busy && arc_phase != 1) {              /* under way: worth a picture once it lasts */
        if (!since) since = t;
        if (t - since >= 250) {
            arc_phase = 1; clock = 0; arc_cancelled = 0;
            at_path[0] = 0; lit_g = NONE; lit = 0;
            memset(rk, 0xff, sizeof rk);
        }
        else { arc_live = 1; return; }
    }
    if (!busy) since = 0;
    if (arc_phase == 1 && !busy) {             /* done: the last block sets off */
        arc_phase = 2; t_end = clock;
        if (arc_cancelled) arc_phase = 0;
    }
    ops_hush = arc_phase != 0;
    if (!arc_phase) return;
    if (busy && xs.from[0] && xs.into[0]) {    /* where from, where to (kept for the last block) */
        uint32_t a = shown_folder(xs.from), b = shown_folder(xs.into);
        if (a != NONE && b != NONE) {
            const Node *na = &tree.n[a], *nb = &tree.n[b];
            A[0] = na->x; A[1] = node_y(na) + PLATFORM_H; A[2] = na->z;
            B[0] = nb->x; B[1] = node_y(nb) + PLATFORM_H; B[2] = nb->z;
            D = hypotf(B[0] - A[0], B[2] - A[2]);
            nm = a != b ? road_path(a, b, M, 400) : 0;
            if (nm < 2) {                      /* into the same place: a little hop across it */
                float r = na->w / 3 > 2 ? na->w / 3 : 2;
                memcpy(M, A, sizeof A); memcpy(M + 3, B, sizeof B);
                M[0] -= r; M[3] += r; D = 2 * r; nm = 2;
            }
            LM = poly_len(M, nm);
            bnode = b;
        }
        if (xs.at[0]) snprintf(at_path, sizeof at_path, "%s", xs.at);
    }
    if (nm < 2 || LM <= 0) return;
    if (!arc_paused) clock += dt;
    arc_live = 1;

    float head = (float)(clock / ARC_TRAVEL), tail = arc_phase == 2 ? (float)((clock - t_end) / ARC_TRAVEL) : 0;
    if (head > 1) head = 1;

    /* the street on from the landing to the folder being filled now */
    float vs = LM / ARC_TRAVEL > 6 ? LM / ARC_TRAVEL : 6;   /* street speed: about the road's */
    static float route[3 * 200], way[3 * 200];
    uint32_t gnow = at_path[0] ? shown_folder(at_path) : NONE;
    int nnow = street_path(bnode, gnow, route, 200);
    float Lnow = nnow > 1 ? poly_len(route, nnow) : 0, vnow = Lnow / vs > STREET_MAX ? Lnow / STREET_MAX : vs;
    if (gnow != lit_g) { lit_g = gnow; lit = 0; }      /* a new street: drawn afresh */
    float last_s = tail >= 1 ? (tail - 1) * ARC_TRAVEL * vnow : 0;   /* the last block, on it */

    if (tail >= 1 && last_s >= Lnow) {         /* the last block has landed */
        arc_phase = 0; arc_live = 0; ops_hush = 0;
        if (ops_hushed) say("Transfer complete");
        ops_hushed = 0;
        return;
    }
    float frac = arc_phase == 2 ? 1 : xs.measuring ? 0 : xs.bytes_total ? (float)xs.bytes_done / xs.bytes_total
               : xs.files_total ? (float)xs.files_done / xs.files_total : 0;
    if (frac > 1) frac = 1;
    arc_pct = (int)(frac * 100);
    poly_at(M, nm, LM / 2, arc_top);
    arc_top[1] += 1.5f;
    arc_top_shown = head >= 0.5f && tail <= 0.5f;

    /* the road lit as far as the first block has got; pink as far as the copy has */
    static float seg[512 * 6];
    const float CYAN[3] = {0.31f, 0.89f, 1.0f}, PINKF[3] = {1.0f, 0.31f, 0.85f};
    int n = poly_piece(M, nm, tail * LM, head * LM, seg);
    render_glow(vp, w, h, seg, n, CYAN, 0.35f, 6);
    render_glow(vp, w, h, seg, n, CYAN, 0.8f, 1.5f);
    n = poly_piece(M, nm, tail * LM, (frac < head ? frac : head) * LM, seg);
    render_glow(vp, w, h, seg, n, PINKF, 0.35f, 10);
    render_glow(vp, w, h, seg, n, PINKF, 1.0f, 2.5f);

    /* the blocks: one sets off every ARC_GAP while it's under way, and one more at the end */
    float sz = (D * 0.03f + 0.7f) / 2;      /* half what it was: the user's choice */
    if (sz > 2) sz = 2;                     /* on the roads, not up in the sky */
    static float edges[16 * 12 * 6];
    int ne = 0;
    double stop_at = arc_phase == 2 ? t_end : clock;
    int k0 = (int)((clock - ARC_TRAVEL - STREET_MAX - 0.5) / ARC_GAP);   /* those long since in: skipped */
    for (int k = k0 > 0 ? k0 : 0; ; k++) {
        double s0 = k * ARC_GAP;
        int last = 0;
        if (s0 > stop_at) {
            if (arc_phase != 2) break;
            s0 = t_end; last = 1;
        }
        double age = clock - s0;
        float u = (float)(age / ARC_TRAVEL);
        if (u < 0 || ne >= 15 * 12) { if (last) break; continue; }
        uint32_t g = gnow;                     /* where it goes on to: fixed when it sets off */
        if (!last) {
            if (rk[k % 32] != (uint32_t)k) { rk[k % 32] = (uint32_t)k; rg[k % 32] = gnow; }
            g = rg[k % 32];
        }
        int np = g == gnow ? nnow : street_path(bnode, g, way, 200);
        const float *R = g == gnow ? route : way;
        float P[3];
        if (u < 1) {
            float life = np < 2 && u > 0.92f ? (1 - u) / 0.08f : 1;   /* landing: shrinks into the folder */
            poly_at(M, nm, u * LM, P);
            wire_cube(P, sz / 2 * life, u * 3.3f + k * 1.1f, -0.6f, edges, &ne);
        } else if (np > 1) {                   /* on along the streets */
            float L = poly_len(R, np), v = L / vs > STREET_MAX ? L / STREET_MAX : vs;
            float s = (float)(age - ARC_TRAVEL) * v;
            if (g == gnow && (s < L ? s : L) > lit) lit = s < L ? s : L;
            if (s < L) {
                float fin = sz * 1.5f, life = L - s < fin ? (L - s) / fin : 1;
                poly_at(R, np, s, P);
                wire_cube(P, sz / 2 * life, 3.3f + k * 1.1f + s * 0.3f, -0.6f, edges, &ne);
            }
        }
        if (last) break;
    }
    render_glow(vp, w, h, edges, ne, CYAN, 0.3f, 7);
    render_glow(vp, w, h, edges, ne, CYAN, 1.0f, 1.6f);

    /* the street lit as far as the blocks have got; the last one wipes it */
    if (nnow > 1) {
        n = poly_piece(route, nnow, last_s, lit, seg);
        render_glow(vp, w, h, seg, n, CYAN, 0.35f, 6);
        render_glow(vp, w, h, seg, n, CYAN, 0.8f, 1.5f);
    }
}

/* ---- downloads: blocks fall out of the sky onto the folder they're saved in, the
 * way a satellite comes down: flat and high at first, then steeper and steeper.
 * The first one draws the trail, the last one wipes it; how far along, by the base */

typedef struct {
    char    target[PATH_MAX];
    int     phase;                            /* 1 arriving, 2 the last block is on its way */
    double  clock, t_end;
    int64_t total, have;
    int     seen, ok;
} Flight;
#define MAX_FLIGHTS 8
static Flight flights[MAX_FLIGHTS];
static int nflights;
static Download dls[16];
static int ndls;

static void fall_point(const float B[3], float R, float H, float u, float out[3])
{
    const float dx = -0.94f, dz = -0.34f;     /* in from the left, a little from beyond */
    out[0] = B[0] + dx * R * (1 - u);
    out[2] = B[2] + dz * R * (1 - u);
    out[1] = B[1] + H * (1 - u * u * u);      /* level at first, falling ever faster */
}

static int fall_piece(const float B[3], float R, float Hh, float u0, float u1, float *seg)
{
    enum { SEGS = 64 };
    int n = 0;
    for (int k = 0; k < SEGS; k++) {
        float a = (float)k / SEGS, b = (float)(k + 1) / SEGS;
        if (b <= u0 || a >= u1) continue;
        fall_point(B, R, Hh, a < u0 ? u0 : a, seg + n * 6);
        fall_point(B, R, Hh, b > u1 ? u1 : b, seg + n * 6 + 3);
        n++;
    }
    return n;
}

static void dl_update(double dt)
{
    static double last;
    double t = now();
    if (t - last >= 0.5) { ndls = dl_scan(dls, 16); last = t; }
    for (int f = 0; f < nflights; f++) flights[f].seen = 0;
    for (int d = 0; d < ndls; d++) {
        Flight *fl = NULL;
        for (int f = 0; f < nflights && !fl; f++) if (!strcmp(flights[f].target, dls[d].target)) fl = &flights[f];
        if (!fl && nflights < MAX_FLIGHTS) {
            fl = &flights[nflights++];
            memset(fl, 0, sizeof *fl);
            snprintf(fl->target, sizeof fl->target, "%s", dls[d].target);
            fl->phase = 1;
        }
        if (!fl) continue;
        fl->seen = 1; fl->total = dls[d].total; fl->have = dls[d].have;
        if (fl->phase == 2) { fl->phase = 1; }    /* going again */
    }
    for (int f = 0; f < nflights; f++) {
        Flight *fl = &flights[f];
        if (fl->phase == 1 && !fl->seen) {      /* no longer downloading: arrived, or given up */
            struct stat st;
            fl->ok = safe_stat(fl->target, &st) == 0 && st.st_size > 0;
            if (fl->ok) { fl->phase = 2; fl->t_end = fl->clock; fl->have = fl->total > 0 ? fl->total : st.st_size; }
            else fl->phase = 0;
        }
        if (fl->phase) fl->clock += dt;
        if (fl->phase == 2 && fl->clock - fl->t_end >= ARC_TRAVEL) {
            fl->phase = 0;
            say("Download complete");
        }
        if (!fl->phase) { flights[f] = flights[--nflights]; f--; }
    }
    dl_live = nflights > 0;
}

static void draw_downloads(Mat4 vp, int w, int h)
{
    static uint32_t last_tick;
    uint32_t tk = SDL_GetTicks();
    double dt = last_tick ? (tk - last_tick) / 1000.0 : 0;
    if (dt > 0.25) dt = 0.25;
    last_tick = tk;
    dl_update(dt);
    const float CYAN[3] = {0.31f, 0.89f, 1.0f}, PINKF[3] = {1.0f, 0.31f, 0.85f};
    float R = cam.dist * 0.6f, H = cam.dist * 0.3f;
    for (int f = 0; f < nflights; f++) {
        Flight *fl = &flights[f];
        char dir[PATH_MAX];
        snprintf(dir, sizeof dir, "%s", fl->target);
        char *sl = strrchr(dir, '/');
        if (sl) *(sl == dir ? sl + 1 : sl) = 0;
        uint32_t b = shown_folder(dir);
        if (b == NONE) continue;
        float B[3] = {tree.n[b].x, node_y(&tree.n[b]) + PLATFORM_H, tree.n[b].z};
        float head = (float)(fl->clock / ARC_TRAVEL), tail = fl->phase == 2 ? (float)((fl->clock - fl->t_end) / ARC_TRAVEL) : 0;
        if (head > 1) head = 1;
        if (tail > 1) tail = 1;
        float frac = fl->total > 0 ? (float)fl->have / fl->total : 0;
        if (fl->phase == 2) frac = 1;
        if (frac > 1) frac = 1;
        static float seg[64 * 6];
        int n = fall_piece(B, R, H, tail, head, seg);
        render_glow(vp, w, h, seg, n, CYAN, 0.35f, 6);
        render_glow(vp, w, h, seg, n, CYAN, 0.8f, 1.5f);
        if (fl->total > 0) {                    /* pink as far as it's got */
            n = fall_piece(B, R, H, tail, frac < head ? frac : head, seg);
            render_glow(vp, w, h, seg, n, PINKF, 0.35f, 10);
            render_glow(vp, w, h, seg, n, PINKF, 1.0f, 2.5f);
        }
        float sz = tree.n[b].w * 0.09f;
        if (sz < 0.4f) sz = 0.4f;
        if (sz > 5) sz = 5;
        static float edges[16 * 12 * 6];
        int ne = 0;
        double stop_at = fl->phase == 2 ? fl->t_end : fl->clock;
        for (int k = 0; ; k++) {
            double s0 = k * ARC_GAP;
            int last = 0;
            if (s0 > stop_at) { if (fl->phase != 2) break; s0 = fl->t_end; last = 1; }
            float u = (float)((fl->clock - s0) / ARC_TRAVEL);
            if (u >= 0 && u < 1 && ne < 15 * 12) {
                float life = u > 0.92f ? (1 - u) / 0.08f : 1;
                float P[3];
                fall_point(B, R, H, u, P);
                wire_cube(P, sz / 2 * life, u * 4.0f + k * 1.3f, u * 1.6f, edges, &ne);
            }
            if (last) break;
        }
        render_glow(vp, w, h, edges, ne, CYAN, 0.3f, 7);
        render_glow(vp, w, h, edges, ne, CYAN, 1.0f, 1.6f);
    }
}

static void draw_downloads_pct(Mat4 vp)
{
    for (int f = 0; f < nflights; f++) {
        Flight *fl = &flights[f];
        char dir[PATH_MAX];
        snprintf(dir, sizeof dir, "%s", fl->target);
        char *sl = strrchr(dir, '/');
        if (sl) *(sl == dir ? sl + 1 : sl) = 0;
        uint32_t b = shown_folder(dir);
        float sx, sy, depth;
        if (b == NONE || !project(vp, tree.n[b].x + tree.n[b].w / 2, node_y(&tree.n[b]) + PLATFORM_H, tree.n[b].z, view_w(), win_h, &sx, &sy, &depth)) continue;
        char l[48];
        if (fl->total > 0) snprintf(l, sizeof l, "%d%%", (int)(100.0 * (fl->phase == 2 ? 1 : (double)fl->have / fl->total)));
        else human((uint64_t)fl->have, l, sizeof l);
        float tw = text_width(22, l), x = sx + 16, y = sy + 8 + f * 32;   /* beside the folder it lands on */
        text_rect(x - 8, y - 22, tw + 16, 30, (const uint8_t[4]){11, 8, 32, 200});
        text_rect(x - 8, y + 7, tw + 16, 1, PINK);
        text_draw(x, y, 22, l, WHITE);
    }
}

static void draw_transfer_pct(Mat4 vp)
{
    float sx, sy, depth;
    if (!arc_top_shown || !project(vp, arc_top[0], arc_top[1], arc_top[2], view_w(), win_h, &sx, &sy, &depth)) return;
    char l[32];
    if (arc_paused) snprintf(l, sizeof l, "%d%%  paused", arc_pct); else snprintf(l, sizeof l, "%d%%", arc_pct);
    float tw = text_width(22, l);
    sy -= 14;                                 /* sitting on the top of the arc */
    pct_x0 = sx - tw / 2 - 8; pct_y0 = sy - 22; pct_x1 = sx + tw / 2 + 8; pct_y1 = sy + 8;
    text_rect(pct_x0, pct_y0, pct_x1 - pct_x0, 30, (const uint8_t[4]){11, 8, 32, 200});
    text_rect(pct_x0, sy + 7, pct_x1 - pct_x0, 1, PINK);
    text_draw(sx - tw / 2, sy, 22, l, arc_paused ? PINK : WHITE);
}

static int over_pct(int x, int y) { return pct_x1 > 0 && x >= pct_x0 && x < pct_x1 && y >= pct_y0 && y < pct_y1; }

/* what's being carried, next to the pointer */
static void draw_carry(void)
{
    if (dropping && mouse_in) {
        uint32_t to = drop_target();
        if (to == NONE) to = here();
        char line[PATH_MAX + 64];
        snprintf(line, sizeof line, "Into %s   (Shift: move instead of copy)", short_name(to));
        float w = text_width(14, line), x = mouse_x + 18, y = mouse_y + 10;
        if (x + w + 16 > win_w) x = win_w - w - 16;
        text_rect(x - 8, y, w + 16, 26, PANEL);
        text_draw(x, y + 18, 14, line, PINK);
        return;
    }
    if (carrying == NONE || ext_drag) return;
    uint32_t to = drop_target();
    int n;
    targets_for(carrying, &n);
    char what[PATH_MAX], line[PATH_MAX + 64];
    if (n > 1) snprintf(what, sizeof what, "%d items", n); else snprintf(what, sizeof what, "%s", tree_name(&tree, carrying));
    const uint8_t *col = PINK;
    if (button_at(mouse_x, mouse_y) == B_TRASH) snprintf(line, sizeof line, "Move %s to the Trash", what);
    else if (to == NONE) snprintf(line, sizeof line, "%s   (drop on a folder; Esc: cancel)", what);
    else if (n == 1 && to == tree.n[carrying].parent) { snprintf(line, sizeof line, "%s   (already here)", what); col = DIM; }
    else if (tree_within(&tree, to, carrying)) { snprintf(line, sizeof line, "%s   (can't go inside itself)", what); col = DIM; }
    else snprintf(line, sizeof line, "Move %s into %s", what, short_name(to));
    float w = text_width(14, line), x = mouse_x + 18, y = mouse_y + 10;
    if (x + w + 16 > win_w) x = win_w - w - 16;
    text_rect(x - 8, y, w + 16, 26, PANEL);
    text_draw(x, y + 18, 14, line, col);
}

static void draw_notice(void)
{
    if (!notice[0]) return;
    float w = text_width(14, notice), x = ui_x + (ui_w - w) / 2, y = ui_y + ui_h - (desk_mode ? 60 : nsel ? 140 : 108);
    const uint8_t EDGE[4] = {255, 79, 216, 255}, BG[4] = {18, 14, 44, 235};
    text_rect(x - 15, y - 1, w + 30, 34, EDGE);
    text_rect(x - 14, y, w + 28, 32, BG);
    text_draw(x, y + 21, 14, notice, WHITE);
}

/* ---- main --------------------------------------------------------------------- */

static int ignore_x_error(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

static int spot_of(uint32_t id, float *ox, float *oz) { return spots_get(&tree, id, ox, oz); }

static int dirty = 1, dragging = 0, button = 0, down_x = 0, down_y = 0;   /* the main loop's: the desktop reads them too */

#include "desktop.inc"

/* atlas --network: once the map's up, go up to the network's places, or ask where to connect */
static void go_network(void)
{
    for (int k = 0; k < nisl; k++)
        if (isl[k].sky) { fly_to((isl[k].x0 + isl[k].x1) / 2, (isl[k].z0 + isl[k].z1) / 2, 60); cam_to.ty = SKY_Y; return; }
    start_edit(E_CONNECT, NONE, "", 0);
}

int main(int argc, char **argv)
{
    {                                           /* once: what was kept under the old name (Filescape) */
        char *was = g_build_filename(g_get_user_state_dir(), "filescape", NULL);
        char *is = g_build_filename(g_get_user_state_dir(), "atlas", NULL);
        if (!safe_exists(is) && safe_is_dir(was)) rename(was, is);
        g_free(was); g_free(is);
    }
    log_init(argc > 1 && !strcmp(argv[1], "--desktop") ? "desktop" : argc > 1 && !strcmp(argv[1], "--save") ? "save"
             : argc > 1 && !strncmp(argv[1], "--net-", 6) ? "network" : "window");
    if (argc > 1 && !strcmp(argv[1], "--report")) return log_report(stdout, argc > 2 && !strcmp(argv[2], "all"));
    for (int a = 1; a < argc; a++)              /* file:///a%20b as other programs pass them */
        if (!strncmp(argv[a], "file://", 7)) { char *p = g_filename_from_uri(argv[a], NULL, NULL); if (p) argv[a] = p; }
    if (argc > 2 && !strncmp(argv[1], "--net-", 6)) return network_helper(argc, argv);   /* connecting, for the window */
    /* the desktop's icons open these: the Computer (the whole map), the Trash, the network,
     * connecting to a server, an archive opened in place */
    int want_trash = 0, want_network = 0, want_connect = 0;
    if (argc > 1 && !strcmp(argv[1], "--desktop-quit")) {
        int r = desk_stop();
        if (r < 0) fprintf(stderr, "atlas: couldn't stop the desktop\n");
        return r < 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--desktop")) desk_mode = 1;
    else if (argc > 1 && !strcmp(argv[1], "--computer")) argv[1] = "";
    else if (argc > 1 && !strcmp(argv[1], "--trash")) { want_trash = 1; argv[1] = ""; }
    else if (argc > 1 && !strcmp(argv[1], "--network")) { want_network = 1; argv[1] = ""; }
    else if (argc > 1 && !strcmp(argv[1], "--connect")) { want_connect = 1; argv[1] = ""; }
    else if (argc > 2 && !strcmp(argv[1], "--open")) { reveal_open = 1; argv++; argc--; }
    else if (argc > 2 && !strcmp(argv[1], "--select")) { select_given = 1; argv++; argc--; }   /* folders too: picked out in their parent */
    else if (argc > 1 && !strncmp(argv[1], "--", 2) && strcmp(argv[1], "--save")) {   /* asked for something it doesn't know */
        log_gap("a command option", "atlas %s", argv[1]);
        fprintf(stderr, "atlas: %s isn't something Atlas knows; opening as usual\n", argv[1]);
        argv[1] = "";
    }
    static char desk_dir[PATH_MAX];
    if (desk_mode) {
        if (desk_single()) { fprintf(stderr, "atlas: the desktop is already being drawn\n"); return 0; }
        const char *dd = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP);
        if (dd && *dd) snprintf(desk_dir, sizeof desk_dir, "%s", dd);
        else snprintf(desk_dir, sizeof desk_dir, "%s/Desktop", getenv("HOME") ? getenv("HOME") : "/");
        g_mkdir_with_parents(desk_dir, 0755);
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");   /* closing it is asked for by signal only, not Alt+F4 */
        signal(SIGTERM, desk_quit);
        signal(SIGINT, desk_quit);
        signal(SIGHUP, desk_quit);
    }
    spots_load();                               /* where every folder stood: before anything is laid out */
    layout_spot_get = spot_of;
    /* start at home unless given a folder that exists; given a file, its folder */
    char root[PATH_MAX];
    const char *home = getenv("HOME");
    if (!home || !*home) home = "/";
    const char *start = desk_mode ? desk_dir : argc > 1 && argv[1][0] ? argv[1] : home;
    const char *save_name = "", *save_title = "Save";
    unsigned long save_parent = 0;              /* the asking program's window: stay above it */
    if (argc > 1 && !strcmp(argv[1], "--save")) {
        save_mode = 1;
        start = home;
        snprintf(save_want, sizeof save_want, "%s", home);
        for (int a = 2; a + 1 < argc; a += 2) {
            if (!strcmp(argv[a], "--folder") && argv[a + 1][0]) snprintf(save_want, sizeof save_want, "%s", argv[a + 1]);
            else if (!strcmp(argv[a], "--name")) save_name = argv[a + 1];
            else if (!strcmp(argv[a], "--title") && argv[a + 1][0]) save_title = argv[a + 1];
            else if (!strcmp(argv[a], "--parent") && !strncmp(argv[a + 1], "x11:", 4)) save_parent = strtoul(argv[a + 1] + 4, NULL, 16);
        }
        char real[PATH_MAX], h[PATH_MAX];
        if (safe_realpath(save_want, real)) snprintf(save_want, sizeof save_want, "%s", real);
        /* show the whole home folder if it's in there, otherwise just that folder */
        if (safe_realpath(home, h) && strncmp(save_want, h, strlen(h)) == 0 &&
            (save_want[strlen(h)] == '/' || !save_want[strlen(h)]))
            start = home;
        else start = save_want;
    }
    if (!strncmp(start, "file://", 7)) start += 7;
    if (!safe_realpath(start, root)) {
        fprintf(stderr, "atlas: can't open %s, showing your home folder\n", start);
        log_error("a folder to open", "%s: %s", start, g_strerror(errno));
        if (!safe_realpath(home, root)) snprintf(root, sizeof root, "/");
    }
    struct stat st;
    if (safe_stat(root, &st) == 0 && (!S_ISDIR(st.st_mode) || (select_given && strcmp(root, "/")))) {
        char *slash = strrchr(root, '/');
        if (!save_mode) {                        /* given files: open their folder, on them */
            reveal = calloc((size_t)argc, sizeof *reveal);
            reveal[nreveal++] = strdup(root);
            for (int a = 2; a < argc; a++) {     /* more of the same folder's files */
                char r[PATH_MAX], *q = argv[a];
                if (!strncmp(q, "file://", 7)) q += 7;
                char *sl = safe_realpath(q, r) ? strrchr(r, '/') : NULL;
                if (sl && (size_t)(sl - r) == (size_t)(slash - root) && !strncmp(r, root, (size_t)(slash - root)))
                    reveal[nreveal++] = strdup(r);
            }
        }
        if (slash && slash != root) *slash = 0; else snprintf(root, sizeof root, "/");
    }

    int smooth = 1;
    if (desk_mode) smooth = desk_prepare();     /* before SDL starts: the window's kind and a see-through look */
    if (SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, smooth);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, smooth ? 4 : 0);
    if (desk_mode) SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    char title[PATH_MAX + 16];
    if (save_mode) snprintf(title, sizeof title, "%s - Atlas", save_title);
    else if (desk_mode) snprintf(title, sizeof title, "Desktop");
    else snprintf(title, sizeof title, "Atlas - %s", root);
    int wflags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI, wx = SDL_WINDOWPOS_CENTERED, wy = SDL_WINDOWPOS_CENTERED;
    if (desk_mode) {                            /* the whole screen, every monitor */
        ndmon = desk_mons(dmon, DESK_MONS, &dscreen_w, &dscreen_h);
        win_w = dscreen_w; win_h = dscreen_h; wx = 0; wy = 0;
        wflags = SDL_WINDOW_OPENGL | SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_HIDDEN;   /* shown once it's marked */
    }
    SDL_Window *win = SDL_CreateWindow(title, wx, wy, win_w, win_h, (Uint32)wflags);
    if (!win && smooth) {                       /* no smoothed edges to be had (a virtual screen, a VM, a remote desktop): without */
        fprintf(stderr, "atlas: %s: going on without smoothed edges\n", SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
        smooth = 0;
        win = SDL_CreateWindow(title, wx, wy, win_w, win_h, (Uint32)wflags);
    }
    if (!win) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    if (save_mode) {
        SDL_SysWMinfo wm;
        SDL_VERSION(&wm.version);
        if (save_parent && SDL_GetWindowWMInfo(win, &wm) && wm.subsystem == SDL_SYSWM_X11) {
            /* a window that isn't there (or on another screen) must not end us */
            XSync(wm.info.x11.display, False);
            int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(ignore_x_error);
            XSetTransientForHint(wm.info.x11.display, wm.info.x11.window, (Window)save_parent);
            XSync(wm.info.x11.display, False);
            XSetErrorHandler(old);
        }
        SDL_RaiseWindow(win);
    }
    the_win = win;
    /* other programs' windows come and go while Atlas looks at them (drags, the desktop): an X error
     * about one that just closed is no reason to end. One handler for good, so the threads that set
     * their own for a moment can't leave Xlib's (which exits) behind. */
    XSetErrorHandler(ignore_x_error);
    if (desk_mode) {
        desk_window(win);                        /* every workspace, below everything: set before it shows, as window managers want */
        SDL_ShowWindow(win);
        SDL_SysWMinfo wmi;
        SDL_VERSION(&wmi.version);
        if (SDL_GetWindowWMInfo(win, &wmi) && wmi.subsystem == SDL_SYSWM_X11) desk_xwin = (unsigned long)wmi.info.x11.window;
        ssize_t sl = readlink("/proc/self/exe", desk_self, sizeof desk_self - 1);
        desk_self[sl > 0 ? sl : 0] = 0;
        if (!desk_self[0]) snprintf(desk_self, sizeof desk_self, "atlas");
        render_desktop(1);
        actions_desktop(1);
        preview_desk_mark = desk_mark;
        preview_alias = desk_icon;
        panel_on = 0; first_fit = 0;
        show_hidden = desk_arrange()->hidden;
    }
    dl_init();
    SDL_GLContext gl = SDL_GL_CreateContext(win);
    if (!gl) { fprintf(stderr, "OpenGL 3.3: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetSwapInterval(1);
    SDL_StopTextInput();                    /* typed text only in the text box */
    glEnable(GL_MULTISAMPLE);
    render_init();
    if (text_init()) return 1;

    unsigned wake = SDL_RegisterEvents(7), wake_watch = wake + 1, wake_thumb = wake + 2, wake_drives = wake + 3,
             wake_xfer = wake + 4, wake_share = wake + 5, wake_desk = wake + 6;
    if (desk_mode) desk_watch(wake_desk);
    tree_init(&tree);
    orders_load();
    netscan = scan_start_net(wake, network_path);
    archive_init(wake);
    scanner = scan_start(&tree, root, wake);
    ops_init(&tree, scanner, say, wake_xfer);
    if (!save_mode) {                       /* other programs: the clipboard, dragging in and out */
        SDL_SysWMinfo wm;
        SDL_VERSION(&wm.version);
        if (SDL_GetWindowWMInfo(win, &wm) && wm.subsystem == SDL_SYSWM_X11) {
            xshare_init(wake_share, (unsigned long)wm.info.x11.window);
            actions_init((unsigned long)wm.info.x11.window);
            xa_pos = XInternAtom(wm.info.x11.display, "XdndPosition", False);
            xa_leave = XInternAtom(wm.info.x11.display, "XdndLeave", False);
            SDL_EventState(SDL_SYSWMEVENT, SDL_ENABLE);
        }
        cur_yes = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
        cur_no = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NO);
    }
    preview_init(&tree, wake_thumb);
    if (watch_init(wake_watch)) fprintf(stderr, "atlas: can't watch for changes on disk\n");
    slow_init(wake_drives);                     /* network drives that stop answering: noticed, not waited on */
    if (drives_init(wake_drives)) fprintf(stderr, "atlas: can't watch for drives coming and going\n");
    if (!save_mode && !desk_mode) {
        char self[PATH_MAX];
        ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
        self[sl > 0 ? sl : 0] = 0;
        if (network_init(wake_drives, self)) fprintf(stderr, "atlas: can't look round the network\n");
    }
    refresh_islands();

    if (save_mode) start_edit(E_SAVE, NONE, save_name, 0);
    if (want_connect) start_edit(E_CONNECT, NONE, "", 0);
    if (!save_mode) {                           /* something new in the record: say so, once */
        int crashes = 0, fresh = log_unseen(&crashes);
        if (crashes) sayf("Atlas stopped unexpectedly last time. What happened: atlas --report%s", desk_mode ? " (or right-click the desktop)" : "");
        else if (fresh) sayf("Atlas noted %d new thing%s it couldn't do: atlas --report%s", fresh, fresh == 1 ? "" : "s",
                             desk_mode ? " (or right-click the desktop)" : "");
        if (fresh) log_mark_told();
    }
    double started = now();
    double prev = now();
    double spots_saved = 0;
    while (running) {
        if (dsig_quit) break;
        if (desk_mode && !editing && !ow_mode && !SDL_IsTextInputActive()) SDL_StartTextInput();   /* typing picks an icon by name */
        if (layout_spots_moved && now() - spots_saved > 3) {   /* where folders stand: kept for next time */
            layout_spots_moved = 0; spots_saved = now();
            spots_save(&tree);
        }
        SDL_Event ev;
        int animating = anim_t < 1 || arc_live || dl_live;
        int busy = tree_changed || editing || ops_copying() || nchanged || want_previews;
        int have = animating || dirty ? SDL_PollEvent(&ev)
                 : SDL_WaitEventTimeout(&ev, carrying != NONE ? 20 : busy ? 100 : notice[0] ? 250 : 1000);
        if (carrying != NONE) carry_check();
        if (ow_mode && !menu_open) { ow_mode = 0; if (!editing) SDL_StopTextInput(); }        /* the pointer may be over another program */
        if (notice[0] && now() - notice_at > 6) { notice[0] = 0; dirty = 1; }
        if (editing) dirty = 1;
        for (; have; have = SDL_PollEvent(&ev)) {
            if (desk_mode && desk_event(&ev)) continue;
            switch (ev.type) {
            case SDL_QUIT: running = 0; break;   /* in save mode: cancelled */
            case SDL_WINDOWEVENT:
                if (ev.window.event == SDL_WINDOWEVENT_LEAVE) { mouse_in = 0; need_pick = 1; }
                if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
                    SDL_GL_GetDrawableSize(win, &win_w, &win_h);
                dirty = 1;
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (menu_open) {            /* a click on the menu picks; anywhere else closes it */
                    int k = menu_item_at(ev.button.x, ev.button.y);
                    menu_open = 0;
                    if (k >= 0 && ev.button.button == SDL_BUTTON_LEFT) menu_do(k);
                    dirty = 1; button = 0;
                    break;
                }
                {
                    int b = button_at(ev.button.x, ev.button.y);   /* the box's buttons */
                    if (b >= 0 && ev.button.button == SDL_BUTTON_LEFT) { button_press(b); button = 0; dirty = 1; break; }
                }
                if (editing == E_RENAME) end_edit(1);   /* clicking away keeps the new name */
                else if (editing == E_CONNECT || editing == E_GOTO || editing == E_BATCH || editing == E_COPYTO || editing == E_MOVETO) end_edit(0);
                if (ev.button.button == SDL_BUTTON_LEFT && panel_on && ev.button.x >= panel_x() && inspected != NONE) {
                    float cy = (float)ev.button.y;          /* the card's rows that can be changed */
                    int on_acc = card_access_y >= 0 && cy >= card_access_y - 14 && cy < card_access_y + 6;
                    int on_app = card_app_y >= 0 && cy >= card_app_y - 14 && cy < card_app_y + 6;
                    if (on_acc || on_app) {
                        menu_target = inspected; menu_x0 = ev.button.x - 300; menu_y0 = ev.button.y + 8;
                        if (menu_x0 < 0) menu_x0 = 0;
                        if (on_acc) perm_begin(inspected); else ow_begin(inspected);
                        button = 0; dirty = 1;
                        break;
                    }
                }
                button = ev.button.button; dragging = 0;
                down_x = ev.button.x; down_y = ev.button.y;
                press_ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
                press_shift = (SDL_GetModState() & KMOD_SHIFT) != 0;
                pressed_on = button == SDL_BUTTON_LEFT && hover != NONE && !top(hover) ? hover : NONE;
                first_fit = 0;                      /* you've taken over: the view stays where you put it */
                break;
            case SDL_MOUSEBUTTONUP: {
                if (!button) break;     /* the press closed the menu */
                if (ext_drag) {                     /* let go over another program: it takes them */
                    xshare_drag_end(1);
                    ext_drag = 0; carrying = NONE; pressed_on = NONE;
                    SDL_SetCursor(SDL_GetDefaultCursor());
                    button = 0; dragging = 0; dirty = 1;
                    break;
                }
                int ctrl = press_ctrl;
                int in_list = over_panel(ev.button.x, ev.button.y);
                uint32_t row = in_list ? row_at(ev.button.x, ev.button.y) : NONE;
                if (carrying != NONE && button_at(ev.button.x, ev.button.y) == B_TRASH) {   /* onto the Trash button */
                    do_trash(carrying);
                    carrying = NONE;
                } else if (carrying != NONE) {             /* dropped: move it (or the selection) there */
                    int n;
                    uint32_t *t = targets_for(carrying, &n);
                    uint32_t to = drop_target();
                    if (to != NONE && n && !arch_locked(&to, 1, "paste into")) {
                        uint32_t tmp[n];
                        memcpy(tmp, t, (size_t)n * sizeof *tmp);
                        int out = 0;                     /* out of an archive: a copy (it can't let go of them) */
                        for (int k = 0; k < n; k++) out |= tree.n[tmp[k]].inarch;
                        open_dest(to);
                        SDL_Keymod km = SDL_GetModState();
                        if ((km & KMOD_CTRL) && (km & KMOD_SHIFT)) { if (ops_make_links(tmp, n, to)) relayout_soon(); }   /* Ctrl+Shift: links there */
                        else if (out) { ops_copy(tmp, n, to); say("Copying out of the archive…"); }
                        else if (!arch_locked(tmp, n, "move")) { if (ops_move(tmp, n, to)) relayout_soon(); }
                    }
                    carrying = NONE;
                } else if (!dragging && ev.button.button == SDL_BUTTON_LEFT) {
                    int twice = ev.button.clicks == 2;
                    if (pressed_on != NONE) { hover = pressed_on; if (in_list) row = hover; }   /* where it began counts */
                    if (in_list) {
                        if (twice && !ctrl && same_row_again(ev.button.y)) row = hover = click_id;
                        else twice = 0;
                        click_id = row == UP_ROW ? NONE : row;
                        click_top = list_top(); click_scroll = panel_scroll;
                    }
                    if (!in_list && drv_hover != NONE) drive_click(drv_hover, twice);   /* a drive: mount, eject, unlock */
                    else if (save_mode && row != UP_ROW) {      /* choosing where to save; nothing is moved or opened */
                        if (hover == NONE && !in_list) inspect(NONE);
                        else if (twice && hover != NONE && tree.n[hover].kind == K_DIR) { save_pick(hover, 0); fly_to_node(hover); }
                        else save_pick(hover, twice);
                    } else if (row == UP_ROW) {
                        uint32_t ld = list_dir();
                        if (ld != NONE && tree.n[ld].parent != NONE) { inspect(NONE); fly_to_node(tree.n[ld].parent); }
                    } else if (twice && hover != NONE && !ctrl) {
                        /* double-click: a file opens in its app; a folder opens (or closes) */
                        last_plain = NONE;
                        Node *hn = &tree.n[hover];
                        if (hn->kind != K_DIR) open_node(hover);
                        else if (in_trash(hover)) say("Put it back to look inside it");
                        else if (in_list) { sel_clear(); fly_to_node(hover); }
                        else if (hn->collapsed) fly_to_node(hover);
                        else if (!top(hover)) { close_dir(hover); relayout_soon(); focus = hover; }
                        else fly_to_node(hover);           /* a drive's base: go there */
                    } else if (ctrl && press_shift && hover != NONE && tree.n[hover].kind != K_DIR) select_type(hover);
                    else if (ctrl && hover != NONE) {
                        if (is_sel(hover)) sel_toggle(hover); else select_also(hover);
                    } else if (hover != NONE) { last_plain = hover; inspect(hover); }   /* its details, on the right */
                    else if (!in_list && hover == NONE) { sel_clear(); last_plain = NONE; inspect(NONE); }   /* empty ground */
                }
                if (!dragging && ev.button.button == SDL_BUTTON_RIGHT && !save_mode &&
                    (!in_list || row != UP_ROW)) {
                    if (over_pct(ev.button.x, ev.button.y)) {            /* the transfer's percentage */
                        open_menu(NONE, ev.button.x, ev.button.y);
                        nmenu = 0; menu_xfer = 1;
                        add_item(A_PAUSE, arc_paused ? "Continue" : "Pause");
                        add_item(A_CANCEL, "Cancel");
                    } else {
                        if (ctrl && hover != NONE) select_also(hover);   /* Ctrl+right-click: this one too */
                        open_menu(hover, ev.button.x, ev.button.y);
                    }
                }
                pressed_on = NONE;
                dirty = 1; need_pick = 1;
                button = 0; dragging = 0;
                break;
            }
            case SDL_MOUSEMOTION: {
                mouse_x = ev.motion.x; mouse_y = ev.motion.y; mouse_in = 1;
                if (menu_open) { menu_sel = menu_item_at(mouse_x, mouse_y); dirty = 1; break; }
                /* a hand is never quite still: a click on a block may wander a little, a Ctrl+click more */
                int slack = press_ctrl ? 14 : pressed_on != NONE || button == SDL_BUTTON_RIGHT ? 7 : 3;
                if (button && (abs(mouse_x - down_x) > slack || abs(mouse_y - down_y) > slack)) dragging = 1;
                if (dragging && button == SDL_BUTTON_RIGHT && !over_panel(down_x, down_y)) {
                    cam.yaw -= ev.motion.xrel * 0.006f;
                    cam.pitch += ev.motion.yrel * 0.005f;
                    if (cam.pitch < 0.08f) cam.pitch = 0.08f;
                    if (cam.pitch > 1.5f) cam.pitch = 1.5f;
                    anim_t = 1;
                } else if (dragging && button == SDL_BUTTON_LEFT && pressed_on != NONE && !save_mode) {
                    if (press_ctrl && carrying == NONE) select_also(pressed_on);
                    carrying = pressed_on;          /* carrying it (or the selection) to a new folder */
                    carry_check();
                } else if (dragging && button == SDL_BUTTON_LEFT && (!over_panel(down_x, down_y) || save_mode)) {
                    float k = cam.dist * 0.0016f;
                    float rx = cosf(cam.yaw), rz = -sinf(cam.yaw), fx = -sinf(cam.yaw), fz = -cosf(cam.yaw);
                    cam.tx -= (rx * ev.motion.xrel - fx * ev.motion.yrel) * k;
                    cam.tz -= (rz * ev.motion.xrel - fz * ev.motion.yrel) * k;
                    anim_t = 1;
                }
                need_pick = 1; dirty = 1;
                break;
            }
            case SDL_SYSWMEVENT: {                  /* another program dragging files over us */
                XEvent *xe = &ev.syswm.msg->msg.x11.event;
                if (xe->type != ClientMessage) break;
                if (xe->xclient.message_type == xa_pos) {
                    int rx = (int)((unsigned long)xe->xclient.data.l[2] >> 16), ry = (int)(xe->xclient.data.l[2] & 0xffff), wx, wy;
                    SDL_GetWindowPosition(win, &wx, &wy);
                    mouse_x = rx - wx; mouse_y = ry - wy; mouse_in = 1;
                    dropping = 1; need_pick = 1; dirty = 1;
                } else if (xe->xclient.message_type == xa_leave) { dropping = 0; dirty = 1; }
                break;
            }
            case SDL_DROPBEGIN:
                for (int k = 0; k < ndrops; k++) free(drops[k]);
                ndrops = 0;
                break;
            case SDL_DROPFILE:
                drops = realloc(drops, (size_t)(ndrops + 1) * sizeof *drops);
                drops[ndrops++] = strdup(ev.drop.file);
                SDL_free(ev.drop.file);
                break;
            case SDL_DROPTEXT:                       /* not files: Nemo would make a file (or a web link) of it */
                log_gap("a drop", "%s was dropped %s (Atlas takes only files)",
                        ev.drop.file && (!strncmp(ev.drop.file, "http://", 7) || !strncmp(ev.drop.file, "https://", 8)) ? "a web link" : "some text",
                        desk_mode ? "on the desktop" : "in a window");
                SDL_free(ev.drop.file);
                break;
            case SDL_DROPCOMPLETE: {                 /* dropped: into the folder under the pointer */
                dropping = 0; dirty = 1;
                if (!ndrops || save_mode) break;
                uint32_t to = drop_target();
                if (to == NONE) to = here();
                int move = xshare_shift();
                if (arch_locked(&to, 1, "paste into")) break;
                open_dest(to);
                ops_paths(drops, ndrops, to, move);
                sayf("%s %d item%s into %s…", move ? "Moving" : "Copying", ndrops, ndrops == 1 ? "" : "s", short_name(to));
                for (int k = 0; k < ndrops; k++) free(drops[k]);
                ndrops = 0;
                break;
            }
            case SDL_MOUSEWHEEL:
                first_fit = 0;
                if (over_panel(mouse_x, mouse_y)) {
                    panel_scroll -= ev.wheel.y * 3;
                    build_rows();
                } else {
                    cam.dist *= powf(0.87f, (float)ev.wheel.y);
                    if (cam.dist < 2) cam.dist = 2;
                    if (cam.dist > 6000) cam.dist = 6000;
                    anim_t = 1;
                }
                need_pick = 1; dirty = 1;
                break;
            case SDL_TEXTINPUT:
                if (menu_open && ow_mode) {
                    if (strlen(ow_query) + strlen(ev.text.text) < sizeof ow_query) strcat(ow_query, ev.text.text);
                    ow_refill();
                    dirty = 1;
                    break;
                }
                if (editing) {
                    if (swallow_key && !strcmp(ev.text.text, "/")) { swallow_key = 0; break; }
                    swallow_key = 0;
                    if (edit_fresh) { edit_buf[0] = 0; edit_fresh = 0; }
                    size_t l = strlen(edit_buf) + strlen(edit_tail);
                    size_t most = editing == E_SAVE || editing == E_RENAME ? NAME_MAX : sizeof edit_buf - 1;
                    if (most > sizeof edit_buf - 1) most = sizeof edit_buf - 1;
                    if (l + strlen(ev.text.text) <= most) strcat(edit_buf, ev.text.text);
                    if (editing == E_SAVE) ghost_name();
                    dirty = 1;
                }
                break;
            case SDL_KEYDOWN: {
                SDL_Keycode k = ev.key.keysym.sym;
                int ctrl = (ev.key.keysym.mod & KMOD_CTRL) != 0, shift = (ev.key.keysym.mod & KMOD_SHIFT) != 0;
                dirty = 1;
                if (ext_drag && k == SDLK_ESCAPE) {
                    xshare_drag_end(0); ext_drag = 0; carrying = NONE; pressed_on = NONE; dragging = 0;
                    SDL_SetCursor(SDL_GetDefaultCursor());
                    break;
                }
                if (confirm && !menu_open) {        /* delete for good? run it? */
                    if (k == SDLK_RETURN || k == SDLK_KP_ENTER) do_confirm(1);
                    else if (k == SDLK_ESCAPE) do_confirm(0);
                    else if (confirm == Q_RUN && k == SDLK_t) button_press(B_TERM);
                    else if (confirm == Q_RUN && k == SDLK_d) button_press(B_SHOW);
                    break;
                }
                if (!menu_open && ops_copying()) {   /* a name's taken: the box's keys */
                    XferState xs;
                    xfer_state(&xs);
                    if (xs.asking && !editing) {
                        if (k == SDLK_r || k == SDLK_m) answer(ANS_REPLACE);
                        else if (k == SDLK_s) answer(ANS_SKIP);
                        else if (k == SDLK_k) answer(ANS_BOTH);
                        else if (k == SDLK_a) ask_all = !ask_all;
                        else if (k == SDLK_ESCAPE) { xfer_cancel(); say("Stopping…"); }
                        break;
                    }
                }
                if (menu_open) {
                    if (k == SDLK_ESCAPE && ow_mode && ow_query[0]) { ow_query[0] = 0; ow_refill(); }
                    else if (k == SDLK_ESCAPE) menu_open = 0;
                    else if (k == SDLK_BACKSPACE && ow_mode) {
                        size_t l = strlen(ow_query);
                        if (!l) break;
                        do l--; while (l > 0 && ((unsigned char)ow_query[l] & 0xC0) == 0x80);
                        ow_query[l] = 0;
                        ow_refill();
                    }
                    else if (k == SDLK_DOWN) menu_sel = (menu_sel + 1) % nmenu;
                    else if (k == SDLK_UP) menu_sel = (menu_sel + nmenu - 1) % nmenu;
                    else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && menu_sel >= 0) menu_do(menu_sel);
                    break;
                }
                if (editing == E_SAVE && (k == SDLK_ESCAPE || k == SDLK_RETURN || k == SDLK_KP_ENTER)) {
                    if (k == SDLK_ESCAPE) running = 0; else save_commit();
                    break;
                }
                if (editing) {
                    if (k == SDLK_ESCAPE) end_edit(0);
                    else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && editing == E_BATCH) { if (batch_go()) end_edit(0); }
                    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) end_edit(1);
                    else if (k == SDLK_BACKSPACE && edit_fresh) { edit_buf[0] = 0; edit_fresh = 0; }
                    else if (k == SDLK_BACKSPACE && !edit_buf[0] && edit_tail[0]) {   /* into the extension */
                        snprintf(edit_buf, sizeof edit_buf, "%s", edit_tail);
                        edit_tail[0] = 0;
                        size_t l = strlen(edit_buf);
                        do l--; while (l > 0 && ((unsigned char)edit_buf[l] & 0xC0) == 0x80);
                        edit_buf[l] = 0;
                    }
                    else if (k == SDLK_BACKSPACE && edit_buf[0]) {
                        size_t l = strlen(edit_buf);
                        do l--; while (l > 0 && ((unsigned char)edit_buf[l] & 0xC0) == 0x80);   /* whole UTF-8 letter */
                        edit_buf[l] = 0;
                    } else if (k == SDLK_u && ctrl) { edit_buf[0] = 0; edit_fresh = 0; }
                    else if ((editing == E_GOTO || editing == E_COPYTO || editing == E_MOVETO) && k == SDLK_TAB) { edit_fresh = 0; path_complete(); }
                    else if (k == SDLK_RIGHT || k == SDLK_END) edit_fresh = 0;
                    if (editing == E_SAVE) ghost_name();
                    break;
                }
                uint32_t at = hover != NONE ? hover : NONE;   /* what the keys act on */
                if (ctrl && ((shift && k == SDLK_z) || k == SDLK_y)) { if (ops_redo()) { sel_prune(); prune_results(); relayout_soon(); } break; }
                if (ctrl && k == SDLK_z) { if (ops_undo()) { sel_prune(); prune_results(); relayout_soon(); } break; }
                if (ctrl && k == SDLK_c) { do_copy(at, 0); break; }
                if (ctrl && k == SDLK_x) { do_copy(at, 1); break; }
                if (ctrl && k == SDLK_v) { do_paste(at != NONE ? folder_of(at) : here()); break; }
                if (ctrl && k == SDLK_a) { select_all_here(); break; }
                if (ctrl && k == SDLK_l) { start_goto(); break; }
                if (ctrl && shift && k == SDLK_n) { do_new_folder(at != NONE ? folder_of(at) : here()); break; }
                if (k == SDLK_DELETE && shift) { ask_purge_any(at); break; }
                if (k == SDLK_DELETE) { do_trash(at); break; }
                if (k == SDLK_F2) { do_rename(at); break; }
                if (k == SDLK_F9) { panel_on = !panel_on; need_pick = 1; break; }
                if (k == SDLK_F5) {                    /* re-read the folders on screen */
                    int ch = 0;
                    for (uint32_t d = 0; d < scene.ndirs; d++) ch |= ops_resync(scene.dirs[d]);
                    if (ch) { sel_prune(); relayout_soon(); }
                    say("Refreshed");
                    break;
                }
                if (k == SDLK_ESCAPE && carrying != NONE) { carrying = NONE; pressed_on = NONE; dragging = 0; break; }
                if (k == SDLK_SLASH || (k == SDLK_f && ctrl)) { pick_scope(); start_edit(E_SEARCH, NONE, "", k == SDLK_SLASH); break; }
                if (ctrl) { key_gap(&ev.key.keysym); break; }
                float step = cam.dist * 0.08f;
                float fx = -sinf(cam.yaw), fz = -cosf(cam.yaw), rx = cosf(cam.yaw), rz = -sinf(cam.yaw);
                if (k == SDLK_q) running = 0;
                else if (k == SDLK_ESCAPE) {
                    last_plain = NONE;
                    if (trash_on) { trash_on = 0; inspect(NONE); }
                    else if (nsel) sel_clear();
                    else if (inspected != NONE) inspect(NONE);
                    else { clear_search(); marked = NONE; }
                }
                else if (k == SDLK_TAB && shift) next_order();
                else if (k == SDLK_TAB) fly_to_results();
                else if (k == SDLK_BACKSPACE && focus != NONE && tree.n[focus].parent != NONE) fly_to_node(tree.n[focus].parent);
                else if (k == SDLK_HOME) fly_to_node(0);
                else if (k == SDLK_f) fit_all();
                else if (k == SDLK_h) { show_hidden = !show_hidden; relayout_soon(); }
                else if (k == SDLK_c) {
                    uint32_t t = hover != NONE && tree.n[hover].kind == K_DIR ? hover : focus;
                    if (t != NONE) { if (tree.n[t].collapsed) open_dir(t); else if (!top(t)) close_dir(t); relayout_soon(); }
                }
                else if (k == SDLK_e && focus != NONE) {
                    /* open every folder inside the focused one */
                    uint32_t stack[4096]; int sp = 0;
                    stack[sp++] = focus;
                    while (sp) {
                        uint32_t d = stack[--sp];
                        open_dir(d);
                        for (uint32_t c = tree.n[d].first; c != NONE; c = tree.n[c].next)
                            if (tree.n[c].kind == K_DIR && sp < 4096) stack[sp++] = c;
                    }
                    relayout_soon(); pending_fly = focus;
                }
                else if (k == SDLK_RETURN) {
                    if (hover != NONE) open_node(hover);
                    else if (nsel == 1) open_node(sel[0]);
                }
                else if (k == SDLK_UP || k == SDLK_w) { cam.tx += fx * step; cam.tz += fz * step; }
                else if (k == SDLK_DOWN || k == SDLK_s) { cam.tx -= fx * step; cam.tz -= fz * step; }
                else if (k == SDLK_LEFT || k == SDLK_a) { cam.tx -= rx * step; cam.tz -= rz * step; }
                else if (k == SDLK_RIGHT || k == SDLK_d) { cam.tx += rx * step; cam.tz += rz * step; }
                else if (k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_KP_PLUS) cam.dist *= 0.8f;
                else if (k == SDLK_MINUS || k == SDLK_KP_MINUS) cam.dist *= 1.25f;
                else key_gap(&ev.key.keysym);
                need_pick = 1;
                break;
            }
            default:
                if (ev.type == wake) { if (scan_merge(scanner, &tree) + scan_merge(netscan, &tree)) tree_changed = 1; }
                else if (ev.type == wake_thumb) { if (preview_take(&scene)) dirty = 1; }
                else if (ev.type == wake_xfer) dirty = 1;
                else if (ev.type == wake_desk) { relayout_soon(); dirty = 1; }
                else if (ev.type == wake_share) {
                    char **p = NULL;
                    int cut = 0, n = xshare_take(&p, &cut);
                    if (n >= 0 && paste_to != NONE && tree_alive(&tree, paste_to)) {
                        if (n > 0) { open_dest(paste_to); ops_paths(p, n, paste_to, cut); say(cut ? "Moving…" : "Copying…"); }
                        else if (nclip) paste_ours(paste_to);
                        else say("Nothing to paste: the clipboard has no files in it");
                    }
                    if (n >= 0) { for (int k = 0; k < n; k++) free(p[k]); free(p); paste_to = NONE; }
                    if (ext_drag && cur_yes) SDL_SetCursor(xshare_drag_ok() ? cur_yes : cur_no);
                    dirty = 1;
                }
                else if (ev.type == wake_drives) {
                    char sm[600];
                    if (slow_note(sm, sizeof sm)) { say(sm); dirty = 1; }
                    char m[512];
                    refresh_islands();
                    if (drives_note(m, sizeof m)) say(m);
                    if (network_note(m, sizeof m)) say(m);
                    dirty = 1;
                }
                else if (ev.type == wake_watch) {
                    uint32_t got[256];
                    int n = watch_take(got, 256 - nchanged);   /* what doesn't fit waits in the watcher, not lost */
                    for (int g = 0; g < n; g++) {
                        int dup = 0;
                        for (int c = 0; c < nchanged; c++) if (changed_dirs[c] == got[g]) dup = 1;
                        if (!dup && nchanged < 256) changed_dirs[nchanged++] = got[g];
                    }
                    if (n) changed_at = now();
                }
                break;
            }
        }
        double t = now();
        /* copies finishing */
        if (ops_copying() && ops_poll()) relayout_soon();
        if (ops_resyncing() && ops_resync_poll()) { sel_prune(); prune_results(); relayout_soon(); }
        /* things changed on disk: re-read those folders once it settles a moment */
        if (nchanged && t - changed_at > 0.3) {
            int ch = 0;
            for (int c = 0; c < nchanged; c++) ch |= ops_resync(changed_dirs[c]);
            nchanged = 0;
            if (watch_waiting()) { SDL_Event we = {.type = wake_watch}; SDL_PushEvent(&we); }   /* more were waiting */
            if (ch) { sel_prune(); prune_results(); relayout_soon(); }
        }
        /* new folders found: lay out again, at most a few times a second while scanning */
        if (scan_busy(scanner) && scan_merge(scanner, &tree)) tree_changed = 1;
        if (scan_busy(netscan) && scan_merge(netscan, &tree)) tree_changed = 1;
        if (save_mode) { save_place(); dirty = 1; }   /* and the square keeps pulsing */
        if (arch_poll()) dirty = 1;
        if (perm_poll()) dirty = 1;
        if (nreveal) reveal_place();
        if (tree_changed && (t - last_layout > 0.4 || !scan_busy(scanner))) {
            relayout();
            last_layout = t;
            if (keep_still != NONE) {
                float dx = tree.n[keep_still].x - still_x, dz = tree.n[keep_still].z - still_z;
                cam.tx += dx; cam.tz += dz;
                keep_still = NONE;
            }
            tree_changed = 0;
            dirty = 1; need_pick = 1;
            if (pending_fly == SEARCH_BASE) { pending_fly = NONE; fly_to_results(); }
            else if (pending_fly != NONE) {
                static uint32_t held = NONE;   /* a network folder still being read: wait for what's in it (5 s at most) */
                static double held_since;
                uint32_t f = pending_fly;
                int reading = tree_alive(&tree, f) && (tree.n[f].net || tree.n[f].arch) && !tree.n[f].scanned && !tree.n[f].collapsed;
                if (reading && held != f) { held = f; held_since = t; }
                if (!reading || t - held_since > 5) { pending_fly = NONE; held = NONE; fly_to_node(f); }
            }
            else if (first_fit) fly_to_node(0);
            if (first_fit && !scan_busy(scanner)) first_fit = 0;
        }
        if (want_trash && t - started > 0.5) {     /* atlas --trash: once it's in, the Trash's list, as its button does */
            want_trash = 0; trash_on = 1; panel_on = 1; inspect(NONE); panel_scroll = 0; need_pick = 1; dirty = 1;
        }
        if (want_network && t - started > 1.5) { want_network = 0; first_fit = 0; go_network(); }   /* the places it knows are in by now */
        if (marks_changed) { apply_marks(); render_upload(&scene); marks_changed = 0; dirty = 1; }
        if (anim_t < 1) {
            anim_t += (t - prev) / 0.7;
            if (anim_t > 1) anim_t = 1;
            float e = (float)(anim_t < 0.5 ? 4 * anim_t * anim_t * anim_t : 1 - pow(-2 * anim_t + 2, 3) / 2);
            cam.tx = cam_from.tx + (cam_to.tx - cam_from.tx) * e;
            cam.tz = cam_from.tz + (cam_to.tz - cam_from.tz) * e;
            cam.ty = cam_from.ty + (cam_to.ty - cam_from.ty) * e;
            cam.dist = cam_from.dist * powf(cam_to.dist / cam_from.dist, e);
            cam.yaw = cam_from.yaw + (cam_to.yaw - cam_from.yaw) * e;
            dirty = 1; need_pick = 1;
        }
        prev = t;
        /* standing still, or now and then while moving: previews for what's in view */
        static double last_want;
        if (want_previews && anim_t >= 1 && t - last_want > 0.2) {
            float e[3];
            preview_update(&scene, desk_mode ? desk_vp(e) : view_proj(e), view_w(), win_h);
            want_previews = 0; last_want = t;
        }
        {                                         /* downloads: look now and then, even when nothing moves */
            static double dl_look;
            if (!save_mode && !desk_mode && t - dl_look > 0.5) { dl_look = t; if (dl_live || dl_scan(dls, 16)) dirty = 1; }
        }
        if (arc_live || dl_live || sel_rays_shown || pins_shown) dirty = 1;   /* things moving: keep drawing */
        if (!dirty) continue;

        float eye[3];
        Mat4 vp = desk_mode ? desk_vp(eye) : view_proj(eye);
        if (desk_mode) { ui_x = (float)dmon[0].x; ui_y = (float)dmon[0].y; ui_w = (float)dmon[0].w; ui_h = (float)dmon[0].h; }
        else { ui_x = 0; ui_y = 0; ui_w = (float)view_w(); ui_h = (float)win_h; }
        static Mat4 last_vp;
        if (memcmp(&vp, &last_vp, sizeof vp)) { last_vp = vp; want_previews = 1; }
        card_update();
        build_rows();
        if (need_pick && desk_mode) { desk_pick(vp); need_pick = 0; }
        if (need_pick) {          /* the list, or the landscape (not over the bars) */
            int over_bar = mouse_y < 34 || mouse_y > win_h - 66 ||
                           (box_x1 > 0 && mouse_x >= box_x0 && mouse_x <= box_x1 && mouse_y >= box_y0 && mouse_y <= box_y1);
            panel_hover = NONE; drv_hover = NONE;
            if (mouse_in && !menu_open && over_panel(mouse_x, mouse_y)) {
                panel_hover = row_at(mouse_x, mouse_y);
                hover = panel_hover == UP_ROW ? NONE : panel_hover;
            } else
                hover = mouse_in && !over_bar && !menu_open ? render_pick(vp, view_w(), win_h, mouse_x, mouse_y) : NONE;
            drv_hover = NONE;
            if (hover == HUB_ID) hover = NONE;
            if (hover != NONE && hover >= DRV_IDS && hover < SEARCH_BASE) { drv_hover = hover; hover = NONE; }
            if (hover == SEARCH_BASE || (hover != NONE && hover >= tree.count)) hover = NONE;
            need_pick = 0;
        }
        uint32_t lit = carrying != NONE || dropping ? drop_target() : hover != NONE ? hover : drv_hover != NONE ? drv_hover : save_mode ? NONE : marked;
        if (desk_mode) lit = carrying != NONE || dropping ? desk_drop_on() : hover != NONE ? hover : dspec_hover;
        render_scene(vp, eye, desk_mode ? 1e6f : cam.dist, lit, desk_mode ? NONE : focus, view_w(), win_h);
        draw_transfer(vp, view_w(), win_h);
        if (!save_mode && !desk_mode) draw_downloads(vp, view_w(), win_h);
        if (ghost_shown()) {
            const Node *g = &tree.n[ghost];
            render_rays(vp, g->x, node_y(g) + PLATFORM_H + g->h, g->z, g->w, g->d);
        }
        draw_sel_rays(vp);
        if (!save_mode && !desk_mode) draw_pins(vp, view_w(), win_h);
        glViewport(0, 0, win_w, win_h);
        if (desk_mode) desk_labels(); else draw_labels(vp);
        draw_transfer_pct(vp);
        if (!desk_mode) draw_downloads_pct(vp);
        if (!desk_mode) draw_panel();
        else if (dcard != NONE && tree_alive(&tree, dcard)) {   /* Properties, on the desktop: the card by itself */
            text_rect(dcard_x - 1, dcard_y - 1, PANEL_W + 2, (float)card_h() + 2, (const uint8_t[4]){79, 227, 255, 160});
            draw_card(dcard_x, dcard_y);
        }
        if (pic_state == PV_READY) {            /* over the card, under any menu */
            text_flush(win_w, win_h);
            if (desk_mode) render_picture(dcard_x + 4 + (PANEL_W - 4 - pic_w) / 2.0f, dcard_y + 12 + (pic_space() - pic_h) / 2.0f, win_w, win_h);
            else render_picture((float)(panel_x() + 4 + (PANEL_W - 4 - pic_w) / 2), (float)(34 + 12 + (pic_space() - pic_h) / 2), win_w, win_h);
        }
        if (!desk_mode) draw_hud();
        else if (editing) {                     /* renaming: the box at the icon; anything else: on the main screen */
            DItem *it = editing == E_RENAME ? desk_item(edit_target) : NULL;
            float bx = it ? it->cx - 280 : ui_x + (ui_w - 560) / 2, oy = it ? it->ly - 51 : ui_y;
            int m = it ? dmon_at(it->cx, it->cy, 0) : 0;
            if (m < 0) m = 0;
            if (bx < dmon[m].x + 8) bx = (float)dmon[m].x + 8;
            if (bx + 568 > dmon[m].x + dmon[m].w) bx = (float)(dmon[m].x + dmon[m].w) - 568;
            draw_edit(bx, oy);
        }
        draw_box();
        draw_menu();
        if (desk_mode) { desk_carry_ghost(); desk_carry_words(); } else draw_carry();
        draw_notice();
        text_flush(win_w, win_h);
        SDL_GL_SwapWindow(win);
        dirty = 0;
    }
    if (layout_spots_moved) spots_save(&tree);
    if (desk_mode) desk_pos_save();
    for (int k = 0; k < narch; k++) if (arch_file[k][0]) archive_unmount(arch_file[k]);   /* open archives: let go of them */
    preview_stop();
    scan_stop(scanner);
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return save_mode ? save_status : 0;
}

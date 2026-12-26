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
#include "app.h"

static int select_given;                     /* atlas --select: what's given is shown in its folder, a folder too */

extern char **environ;

Tree tree;
Scene scene;
Scanner *scanner;
static Scanner *netscan;
Cam cam = {0, 0, 0, 0.873f, 30, 0};
static Cam cam_from, cam_to;   /* starts looking down at 50 degrees */
static double anim_t = 1;                 /* 0..1 while flying */
uint32_t hover = NONE, focus = 0;
uint32_t drv_hover = NONE;           /* a drive's island, base, gauge or mark under the pointer */

/* the drives: island 0 holds the start folder; the others, one per drive */
Drive drv[MAX_DRIVES * 2];               /* the drives, then the computers on the network */
int ndrv;
Island isl[MAX_DRIVES * 2 + 1];
int nisl, isl_drive[MAX_DRIVES * 2 + 1];
Island trashes;                        /* the Trash folders: home's, and other drives' own (not drawn) */
int trash_on = 0;                      /* the list on the right shows the Trash */
char trash_lbl[ISLAND_PARTS][96];      /* "Trash", "Trash on Music" */
/* other programs: dragging out to them, them dragging in, pasting from them */
int ext_drag = 0, dropping = 0;
uint32_t paste_to = NONE;
static Atom xa_pos, xa_leave;
static char **drops;
static int ndrops;
SDL_Cursor *cur_yes, *cur_no;
char confirm_path[PATH_MAX];
int confirm = Q_NONE, ask_all = 0;
uint32_t *confirm_ids;
int nconfirm;
float box_x0, box_y0, box_x1 = -1, box_y1;
int show_hidden = 0, win_w = 1280, win_h = 800;
/* Hidden files and folders never show on the map: right-click the list on the
 * right for Show hidden files, and there they are, in the list alone. Going
 * into one there (or up out of it) moves only the list. */
int list_hidden = 0, menu_in_list = 0;
int on_map(uint32_t i) { return tree_visible(&tree, i, show_hidden); }
int mouse_x, mouse_y, need_pick = 0, mouse_in = 0;

uint8_t WHITE[4], DIM[4], CYAN[4], PINK[4], PANEL[4], LABEL_BG[4];

/* the colours most of the panels use, from the look */
void ui_colours(void)
{
    const struct { uint8_t *to; int k, alpha; } c[] = {
        {WHITE, LK_TEXT, 255}, {DIM, LK_TEXT_DIM, 255}, {CYAN, LK_ACCENT, 255}, {PINK, LK_ACCENT2, 255},
        {PANEL, LK_PANEL, 200}, {LABEL_BG, LK_PANEL, 150},
    };
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        memcpy(c[i].to, LB(c[i].k), 3);
        c[i].to[3] = (uint8_t)c[i].alpha;
    }
}

uint32_t results[MAX_RESULTS], nresults = 0, total_matches = 0;
uint32_t scope[MAX_SCOPE], nscope = 0;   /* search only inside these folders; none: everywhere */
uint32_t shown_scope[MAX_SCOPE], nshown_scope = 0;   /* where the results on screen came from */
Spot spots[MAX_RESULTS], sbase;
char shown_query[256];
int recent_on;                        /* the results are the files opened lately */
uint32_t recent_away;                 /* and how many of those aren't on the map */
uint32_t marked = NONE;               /* glows after "go to its location" */

int editing = E_NONE, swallow_key = 0;
char edit_buf[1024];
char edit_tail[NAME_MAX + 1];         /* a new thing's extension, kept aside while its name is typed */
int edit_fresh;                        /* the name is still the made-up one: typing replaces it */
int edit_cursor;                       /* byte offset of the caret inside edit_buf */
uint32_t edit_blink_at;                /* last cursor move/edit, so caret stays visible right after input */
uint32_t edit_target = NONE;

/* selection (pink) and the clipboard */
uint32_t *sel;
uint32_t nsel;
uint32_t *clip;
uint32_t nclip;
int clip_cut = 0;

int panel_scroll = 0;
uint32_t panel_hover = NONE;          /* row under the pointer: a node, or UP_ROW */

float card_access_y = -1, card_app_y = -1;
Item menu_items[MENU_MAX];
/* "Open with…": the menu turns into the list of programs; typing finds others */
/* a copy or move under way, drawn as an arc */
int arc_live;                          /* moving: keep the frames coming */
int arc_phase;                         /* 0 none, 1 under way, 2 the last block is on its way */
int arc_cancelled;                     /* stopped from its menu: just take it away */
int arc_pct = -1, arc_paused;
/* the browser's downloads, falling from the sky */
int dl_live;
int menu_xfer = 0;                     /* the menu is the transfer's: pause, cancel */
int ow_mode = 0;
char ow_query[64];
int nmenu = 0, menu_open = 0, menu_x0, menu_y0, menu_sel = -1;
uint32_t menu_target = NONE;          /* NONE: the ground (the folder you're at) */

/* moving things: hold the left button on a file or folder and drag it */
static uint32_t pressed_on = NONE;
uint32_t carrying = NONE;
uint32_t inspected = NONE;            /* what the card on the right is about */
static int press_ctrl = 0, press_shift = 0;  /* held down at the press */
uint32_t last_plain = NONE;           /* the last plain click: Ctrl+click adds to it */
char notice[PATH_MAX * 2];
static double notice_at = 0;

uint32_t pending_fly = NONE;     /* a folder just opened: fly once it is laid out */
static int tree_changed = 0;
int marks_changed = 0;
static double last_layout = 0;

/* live updates */
static uint32_t changed_dirs[256];
static int nchanged = 0;
static double changed_at = 0;
int want_previews = 0;                /* the view changed: see which blocks are worth a preview */

double now(void) { return SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }

/* the desktop (atlas --desktop, in desktop.inc) */
int desk_mode;
uint32_t dcard = NONE;                  /* its Properties card: about this */
unsigned long desk_xwin;                /* its window, to tell it from other programs' */
float ui_x, ui_y, ui_w = 1280, ui_h = 800;   /* where the boxes and notices go: the window, or the desktop's main screen */

void human(uint64_t b, char *out, size_t n)
{
    const char *u[] = {"bytes", "KB", "MB", "GB", "TB", "PB"};
    double v = (double)b;
    int i = 0;
    while (v >= 1000 && i < 5) { v /= 1000; i++; }
    if (i == 0) snprintf(out, n, "%llu byte%s", (unsigned long long)b, b == 1 ? "" : "s");
    else snprintf(out, n, v < 10 ? "%.1f %s" : "%.0f %s", v, u[i]);
}

void group(uint64_t v, char *out, size_t n)       /* 1234567 -> 1,234,567 */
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

void say(const char *msg)
{
    snprintf(notice, sizeof notice, "%s", msg);
    notice_at = now();
    said_note(notice);
}

void sayf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(notice, sizeof notice, fmt, ap);
    va_end(ap);
    notice_at = now();
    said_note(notice);
}

int top(uint32_t i) { return i < tree.count && tree.n[i].parent == NONE; }   /* a top folder (start, or a drive) */

int trash_root(uint32_t i)               /* the top folder of a Trash */
{
    if (i == NONE) return 0;
    for (int p = 0; p < trashes.nparts; p++) if (trashes.root[p] == i) return p + 1;
    return 0;
}

static uint32_t root_of(uint32_t i) { while (tree.n[i].parent != NONE) i = tree.n[i].parent; return i; }
int in_trash(uint32_t i) { return i < tree.count && !top(i) && trash_root(root_of(i)); }
int trash_top(uint32_t i) { return i < tree.count && !top(i) && trash_root(tree.n[i].parent); }   /* directly in it */

const char *short_name(uint32_t i)       /* a top folder shows its last part */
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

void relayout_soon(void) { tree_changed = 1; last_layout = 0; }

int panel_on = 1;
int view_w(void) { return panel_on && !desk_mode && win_w > PANEL_W * 2 ? win_w - PANEL_W : win_w; }   /* the 3D part */

/* ---- camera -------------------------------------------------------------------- */

static void eye_of(const Cam *c, float e[3])
{
    e[0] = c->tx + c->dist * sinf(c->yaw) * cosf(c->pitch);
    e[1] = c->ty + c->dist * sinf(c->pitch);
    e[2] = c->tz + c->dist * cosf(c->yaw) * cosf(c->pitch);
}

/* how near and far the view sees: further, the further out it is (a whole
 * map with every folder open can be miles across) */
static float near_of(float dist) { return fmaxf(0.3f, dist / 4000); }
static float far_of(float dist) { return fmaxf(4000, dist * 3); }

static Mat4 view_proj(float eye[3])
{
    eye_of(&cam, eye);
    Mat4 p = mat_perspective(0.9f, (float)view_w() / (float)win_h, near_of(cam.dist), far_of(cam.dist));
    Mat4 v = mat_lookat(eye[0], eye[1], eye[2], cam.tx, cam.ty + 0.6f, cam.tz);
    return mat_mul(p, v);
}

void fly_to(float tx, float tz, float dist)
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

uint16_t open_count = 0;

void open_dir(uint32_t i)            /* unfold a folder; its row goes to the back */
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
void open_dest(uint32_t to)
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
uint32_t *pins;
int npins;

/* a pinned folder stays open, and so does any folder its flag stands inside */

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

void fly_to_node(uint32_t i)
{
    if (i == NONE || i >= tree.count || !tree_alive(&tree, i)) return;
    trash_on = 0;                              /* going somewhere: the list follows */
    outside_leave();
    list_keep(NONE);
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
        cam_to.ty = place_y(n);
        face_arm(a);
    } else {
        focus = n->parent;
        fly_to(n->x, n->z, 7 + n->h);
        cam_to.ty = place_y(n);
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
    for (int k = 0; k < nisl; k++) if (isl[k].sky && !bury_on()) top = fmaxf(top, net_y() + 2);   /* the network up in the sky: in view too */
    {                                           /* back off till every corner of it all is on screen (a round map's near edge too) */
        Cam c = cam;
        c.tx = cx; c.tz = cz; c.ty = top / 2;
        for (int it = 0; it < 40; it++) {
            c.dist = dist;
            float e[3];
            eye_of(&c, e);
            Mat4 vp = mat_mul(mat_perspective(0.9f, aspect, near_of(c.dist), far_of(c.dist)), mat_lookat(e[0], e[1], e[2], c.tx, c.ty + 0.6f, c.tz));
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
    }
}

static int ignore_x_error(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

static int spot_of(uint32_t id, float *ox, float *oz) { return spots_get(&tree, id, ox, oz); }

static int dirty = 1, dragging = 0, button = 0, down_x = 0, down_y = 0;   /* the main loop's: the desktop reads them too */

#include "desktop.inc"

/* atlas --network: once the map's up, go up to the network's places, or ask where to connect */
static void go_network(void)
{
    net_show(1);
    for (int k = 0; k < nisl; k++)
        if (isl[k].sky) { fly_to((isl[k].x0 + isl[k].x1) / 2, (isl[k].z0 + isl[k].z1) / 2, 60); cam_to.ty = net_y(); return; }
    start_edit(E_CONNECT, NONE, "", 0);
}

int main(int argc, char **argv)
{
    look_init();                                /* the look: colours first, shaders and fonts once there's a window */
    layout_init();                              /* the layout: City, or a library */
    ui_colours();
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
    int want_trash = 0, want_network = 0, want_connect = 0, want_open_all = 0;
    if (argc > 1 && !strcmp(argv[1], "--desktop-quit")) {
        int r = desk_stop();
        if (r < 0) fprintf(stderr, "atlas: couldn't stop the desktop\n");
        return r < 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--desktop")) desk_mode = 1;
    else if (argc > 1 && !strcmp(argv[1], "--computer")) argv[1] = "";
    else if (argc > 1 && !strcmp(argv[1], "--trash")) { want_trash = 1; argv[1] = ""; }
    else if (argc > 1 && !strcmp(argv[1], "--network")) { want_network = 1; argv[1] = ""; }
    else if (argc > 1 && !strcmp(argv[1], "--open-all")) {   /* the whole map, this once: of home, or of the folder given */
        want_open_all = 1;
        if (argc > 2) { argv++; argc--; } else argv[1] = "";
    }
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
    /* SDL keeps the screensaver away while it has a window (it resets X's idle timer every 30 s);
       a file manager and the desktop's icons mustn't */
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    /* couldn't start: in save mode not 1 (that is "cancelled"), so the portal hands the save to another dialog */
    const int start_failed = save_mode ? SAVE_START_FAILED : 1;
    if (SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return start_failed; }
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
    if (!win) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return start_failed; }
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
    if (!gl) { fprintf(stderr, "OpenGL 3.3: %s\n", SDL_GetError()); return start_failed; }
    SDL_GL_SetSwapInterval(1);
    SDL_StopTextInput();                    /* typed text only in the text box */
    glEnable(GL_MULTISAMPLE);
    render_init();
    if (text_init()) return start_failed;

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

    if (save_mode) { start_edit(E_SAVE, NONE, "", 0); edit_set_save_name(save_name); }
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
        { char lk[256]; if (look_elsewhere(lk, sizeof lk)) { look_apply(lk, 0); dirty = 1; } }   /* chosen in another Atlas */
        if (editing) dirty = 1;
        for (; have; have = SDL_PollEvent(&ev)) {
            if (desk_mode && popmenu_event(&ev)) { dirty = 1; continue; }   /* its menu's own window */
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
                if (!dragging && ev.button.button == SDL_BUTTON_LEFT && carrying == NONE && !desk_mode && !editing &&
                    ev.button.y < 34 && ev.button.x >= addr_x0 && ev.button.x < addr_x1 && focus != NONE) {   /* the address: type one */
                    start_goto();
                    pressed_on = NONE; dirty = 1; button = 0; dragging = 0;
                    break;
                }
                if (in_list && list_outside() && carrying == NONE) {   /* off the map: the list alone */
                    if (!dragging && ev.button.button == SDL_BUTTON_LEFT) outside_click(ev.button.y, ev.button.clicks == 2, ctrl, press_shift);
                    else if (!dragging && ev.button.button == SDL_BUTTON_RIGHT) { menu_in_list = 1; open_menu(NONE, ev.button.x, ev.button.y); }
                    pressed_on = NONE;
                    dirty = 1; need_pick = 1;
                    button = 0; dragging = 0;
                    break;
                }
                if (!in_list && ev.button.button == SDL_BUTTON_LEFT && !dragging) outside_leave();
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
                        if (ld != NONE && tree.n[ld].parent != NONE) {
                            if (!on_map(ld)) inspect(tree.n[ld].parent);   /* up out of a hidden one: the list alone */
                            else { inspect(NONE); fly_to_node(tree.n[ld].parent); }
                        } else if (ld != NONE && !save_mode) {   /* up from your home (or a drive): the system, in the list alone */
                            char p[PATH_MAX];
                            if (!tree_path(&tree, ld, p, sizeof p)) {
                                char *sl = strrchr(p, '/');
                                if (sl == p) p[1] = 0; else if (sl) *sl = 0;
                                if (sl) outside_enter(p);
                            }
                        }
                    } else if (twice && hover != NONE && !ctrl) {
                        /* double-click: a file opens in its app; a folder opens (or closes) */
                        last_plain = NONE;
                        Node *hn = &tree.n[hover];
                        if (hn->kind != K_DIR) open_node(hover);
                        else if (in_trash(hover)) say("Put it back to look inside it");
                        else if (in_list && !on_map(hover)) inspect(hover);   /* hidden: into it in the list, the map stays */
                        else if (in_list) { sel_clear(); fly_to_node(hover); }
                        else if (hn->collapsed) fly_to_node(hover);
                        else if (!top(hover)) { close_dir(hover); relayout_soon(); focus = hover; }
                        else fly_to_node(hover);           /* a drive's base: go there */
                    } else if (ctrl && press_shift && hover != NONE && tree.n[hover].kind != K_DIR) select_type(hover);
                    else if (in_list && press_shift && hover != NONE) list_range(hover);   /* the rows from the last clicked to here */
                    else if (ctrl && hover != NONE) {
                        if (is_sel(hover)) sel_toggle(hover); else select_also(hover);
                        if (in_list) list_anchor_at(hover);
                    } else if (hover != NONE && in_list) {   /* in the list: its details; the list stays (twice goes into it) */
                        uint32_t ld = list_dir();
                        sel_clear();
                        last_plain = hover; inspect(hover); list_keep(ld); list_anchor_at(hover);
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
                        menu_in_list = in_list;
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
                    float most = fmaxf(6000, 1.5f * fmaxf(scene.maxx - scene.minx, scene.maxz - scene.minz));   /* out to see it all, however big */
                    if (cam.dist > most) cam.dist = most;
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
                    if (edit_fresh) { edit_buf[0] = 0; edit_cursor = 0; edit_fresh = 0; }
                    size_t bl = strlen(edit_buf), tl = strlen(ev.text.text);
                    size_t l = bl + strlen(edit_tail);
                    size_t most = editing == E_SAVE || editing == E_RENAME ? NAME_MAX : sizeof edit_buf - 1;
                    if (most > sizeof edit_buf - 1) most = sizeof edit_buf - 1;
                    if (edit_cursor < 0) edit_cursor = 0;
                    if (edit_cursor > (int)bl) edit_cursor = (int)bl;
                    if (l + tl <= most) {
                        memmove(edit_buf + edit_cursor + tl, edit_buf + edit_cursor, bl - (size_t)edit_cursor + 1);
                        memcpy(edit_buf + edit_cursor, ev.text.text, tl);
                        edit_cursor += (int)tl;
                    }
                    if (editing == E_SAVE) ghost_name();
                    edit_blink_at = SDL_GetTicks();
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
                    int bl = (int)strlen(edit_buf);
                    if (edit_cursor < 0) edit_cursor = 0;
                    if (edit_cursor > bl) edit_cursor = bl;
                    if (k == SDLK_ESCAPE) end_edit(0);
                    else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && editing == E_BATCH) { if (batch_go()) end_edit(0); }
                    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) end_edit(1);
                    else if (k == SDLK_BACKSPACE && edit_fresh) { edit_buf[0] = 0; edit_cursor = 0; edit_fresh = 0; }
                    else if (k == SDLK_BACKSPACE && edit_cursor > 0) {
                        int prev = utf8_prev(edit_buf, edit_cursor);
                        memmove(edit_buf + prev, edit_buf + edit_cursor, (size_t)(bl - edit_cursor + 1));
                        edit_cursor = prev;
                    }
                    else if (k == SDLK_BACKSPACE && editing != E_SAVE && !edit_buf[0] && edit_tail[0]) {   /* into the extension (rename only) */
                        snprintf(edit_buf, sizeof edit_buf, "%s", edit_tail);
                        edit_tail[0] = 0;
                        int nl = (int)strlen(edit_buf);
                        edit_buf[utf8_prev(edit_buf, nl)] = 0;
                        edit_cursor = (int)strlen(edit_buf);
                    }
                    else if (k == SDLK_DELETE && edit_fresh) { edit_buf[0] = 0; edit_cursor = 0; edit_fresh = 0; }
                    else if (k == SDLK_DELETE && edit_cursor < bl) {
                        int next = utf8_next(edit_buf, edit_cursor);
                        memmove(edit_buf + edit_cursor, edit_buf + next, (size_t)(bl - next + 1));
                    }
                    else if (k == SDLK_LEFT) {
                        if (edit_fresh) { edit_fresh = 0; edit_cursor = 0; }
                        else edit_cursor = ctrl ? utf8_word_prev(edit_buf, edit_cursor) : utf8_prev(edit_buf, edit_cursor);
                    }
                    else if (k == SDLK_RIGHT) {
                        if (edit_fresh) { edit_fresh = 0; edit_cursor = bl; }
                        else edit_cursor = ctrl ? utf8_word_next(edit_buf, edit_cursor) : utf8_next(edit_buf, edit_cursor);
                    }
                    else if (k == SDLK_HOME) { edit_fresh = 0; edit_cursor = 0; }
                    else if (k == SDLK_END) { edit_fresh = 0; edit_cursor = bl; }
                    else if (k == SDLK_a && ctrl) { edit_fresh = 1; edit_cursor = bl; }
                    else if (k == SDLK_u && ctrl) { edit_buf[0] = 0; edit_cursor = 0; edit_fresh = 0; }
                    else if ((editing == E_GOTO || editing == E_COPYTO || editing == E_MOVETO) && k == SDLK_TAB) { edit_fresh = 0; path_complete(); }
                    edit_blink_at = SDL_GetTicks();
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
                else if (k == SDLK_h) list_hidden = !list_hidden;   /* in the list, never on the map */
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
            first_fit = 0; landfill_fly();                 /* over to the Landfill */
        }
        if (want_open_all && t - started > 0.5 && !scan_busy(scanner)) {   /* atlas --open-all: every folder here open (not the network's, nor archives) */
            want_open_all = 0; first_fit = 0;
            for (uint32_t i = 0; i < tree.count; i++)
                if (tree_alive(&tree, i) && tree.n[i].kind == K_DIR && tree.n[i].collapsed && !tree.n[i].net && !tree.n[i].arch && !tree.n[i].inarch)
                    open_dir(i);
            relayout(); tree_changed = 0; last_layout = t; fit_all(); dirty = 1; need_pick = 1;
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
            render_rays(vp, g->x, deck_y(g) + g->h, g->z, g->w, g->d);
        }
        draw_sel_rays(vp);
        if (!save_mode && !desk_mode) draw_pins(vp, view_w(), win_h);
        glViewport(0, 0, win_w, win_h);
        if (desk_mode) desk_labels(); else draw_labels(vp);
        draw_transfer_pct(vp);
        if (!desk_mode) draw_downloads_pct(vp);
        if (!desk_mode) draw_panel();         /* on the desktop the card, the name box, the question and the menu */
        if (pic_state == PV_READY && !desk_mode) {   /* are in windows of their own, over the others (popmenu.c) */
            text_flush(win_w, win_h);           /* over the card, under any menu */
            render_picture((float)(panel_x() + 4 + (PANEL_W - 4 - pic_w) / 2), (float)(34 + 12 + (pic_space() - pic_h) / 2), win_w, win_h);
        }
        if (!desk_mode) { draw_hud(); draw_box(); draw_menu(); }
        if (desk_mode) { desk_carry_ghost(); desk_carry_words(); } else draw_carry();
        draw_notice();
        text_flush(win_w, win_h);
        SDL_GL_SwapWindow(win);
        if (desk_mode) popmenu_draw(gl);          /* over the other windows, not under them with the desktop */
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

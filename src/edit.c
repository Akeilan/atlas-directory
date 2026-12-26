/* Atlas: the text box (search, rename, paths), saving for another program,
 * what's revealed and pinned, typing a path. Split from main.c. */
#define _GNU_SOURCE
#include "look.h"
#include "app.h"

int utf8_prev(const char *s, int pos)
{
    int len = (int)strlen(s);
    if (pos > len) pos = len;
    if (pos <= 0) return 0;
    do pos--; while (pos > 0 && ((unsigned char)s[pos] & 0xC0) == 0x80);
    return pos;
}

int utf8_next(const char *s, int pos)
{
    int len = (int)strlen(s);
    if (pos < 0) pos = 0;
    if (pos >= len) return len;
    do pos++; while (pos < len && ((unsigned char)s[pos] & 0xC0) == 0x80);
    return pos;
}

static int is_word_sep(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '/' || c == '\\' || c == '-' || c == '_' || c == '.' || c == ',';
}

int utf8_word_prev(const char *s, int pos)
{
    int len = (int)strlen(s);
    if (pos > len) pos = len;
    while (pos > 0 && is_word_sep((unsigned char)s[utf8_prev(s, pos)])) pos = utf8_prev(s, pos);
    while (pos > 0 && !is_word_sep((unsigned char)s[utf8_prev(s, pos)])) pos = utf8_prev(s, pos);
    return pos;
}

int utf8_word_next(const char *s, int pos)
{
    int len = (int)strlen(s);
    if (pos < 0) pos = 0;
    while (pos < len && is_word_sep((unsigned char)s[pos])) pos = utf8_next(s, pos);
    while (pos < len && !is_word_sep((unsigned char)s[pos])) pos = utf8_next(s, pos);
    return pos;
}

void edit_split_ext(void)
{
    edit_tail[0] = 0;
    char *dot = strrchr(edit_buf, '.');
    if (!dot || dot == edit_buf || !dot[1]) return;
    static const char *const tar_ext[] = {".gz", ".xz", ".bz2", ".zst", ".lz", ".lzma"};
    for (size_t k = 0; k < sizeof tar_ext / sizeof *tar_ext; k++) {
        if (!strcasecmp(dot, tar_ext[k]) && dot - edit_buf > 4 &&
            !strncasecmp(dot - 4, ".tar", 4) && dot - 4 != edit_buf) {
            dot -= 4;
            break;
        }
    }
    snprintf(edit_tail, sizeof edit_tail, "%s", dot);
    *dot = 0;
}

void edit_set_save_name(const char *name)
{
    edit_tail[0] = 0;
    snprintf(edit_buf, sizeof edit_buf, "%s", name ? name : "");
    edit_split_ext();
    edit_cursor = (int)strlen(edit_buf);
    edit_fresh = edit_buf[0] != 0;
}

void start_edit(int mode, uint32_t target, const char *initial, int swallow)
{
    editing = mode; edit_target = target; swallow_key = swallow;
    edit_tail[0] = 0; edit_fresh = 0;
    snprintf(edit_buf, sizeof edit_buf, "%s", initial ? initial : "");
    edit_cursor = (int)strlen(edit_buf);
    SDL_StartTextInput();
}

static void start_path_edit(int mode)            /* where you are, marked: type over it, or End to add to it */
{
    char p[PATH_MAX] = "";
    uint32_t d = here();
    if (d != NONE) tree_path(&tree, d, p, sizeof p);
    start_edit(mode, NONE, p, 0);
    if (strcmp(edit_buf, "/") && strlen(edit_buf) + 1 < sizeof edit_buf) strcat(edit_buf, "/");
    edit_cursor = (int)strlen(edit_buf);
    edit_fresh = 1;
}

void start_dest_edit(int move) { start_path_edit(move ? E_MOVETO : E_COPYTO); }

void start_goto(void)
{
    char p[PATH_MAX] = "";
    uint32_t d = here();
    if (d != NONE) tree_path(&tree, d, p, sizeof p);
    start_edit(E_GOTO, NONE, p, 0);
    if (strcmp(edit_buf, "/") && strlen(edit_buf) + 1 < sizeof edit_buf) strcat(edit_buf, "/");
    edit_cursor = (int)strlen(edit_buf);
    edit_fresh = 1;
}

/* ---- saving for another program ----------------------------------------------------
 * atlas --save [--folder DIR] [--name NAME] [--title TITLE]
 * The file to be saved shows as a glowing square where it will stand; type its
 * name, click a folder (or a file to replace) to put it there, Enter to save.
 * Prints the chosen path and exits 0; exits 1 if cancelled. Nothing is written:
 * the program that asked saves the file itself. */
int save_mode = 0, save_status = 1;
static int save_confirm = 0;
char save_want[PATH_MAX];               /* the folder asked for */
uint32_t ghost = NONE;                  /* the square; it lives in the tree, flagged */
int running = 1, first_fit = 1;

/* on screen: its folder's platform is (files show even on a folder not opened) */
int ghost_shown(void)
{
    return ghost != NONE && tree_alive(&tree, ghost) && tree_visible(&tree, tree.n[ghost].parent, show_hidden);
}

void ghost_name(void)                    /* the square follows what is typed */
{
    if (ghost == NONE) return;
    char nm[NAME_MAX + 1];
    if (edit_buf[0] && !strchr(edit_buf, '/'))
        snprintf(nm, sizeof nm, "%s%s", edit_buf, edit_tail);
    else
        snprintf(nm, sizeof nm, "untitled%s", edit_tail);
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
char **reveal;
int reveal_open;                      /* atlas --open: the archive revealed opens in place */
int nreveal;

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

void reveal_place(void)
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
        if (!on_map(i)) list_hidden = 1;          /* e.g. a dot file: it's in the list */
        sel_add(i);
    }
    for (int k = 0; k < nreveal; k++) free(reveal[k]);
    free(reveal); reveal = NULL; nreveal = 0;
    if (first == NONE) return;
    inspect(first);
    if (reveal_open && is_archive(first)) arch_open(first, 0);
    reveal_open = 0;
    first_fit = 0;
    if (on_map(first)) pending_fly = first;      /* once laid out (a hidden one: the list alone) */
    relayout_soon();
}

/* the flags on pinned folders: a pole from the middle of the platform and a red
 * flag off it, facing you, the same size on screen near or far. Or, in a look
 * with pin = spotlight, a round spotlight shining down on the folder from high
 * above. */
int pins_shown;                         /* flags on screen: they wave, so keep drawing */

static int draw_spots(Mat4 vp)
{
    int n = 0;
    for (int k = 0; k < npins; k++) {
        uint32_t i = pins[k];
        if (!tree_alive(&tree, i) || tree.n[i].kind != K_DIR || !tree_visible(&tree, i, show_hidden)) continue;
        const Node *d = &tree.n[i];
        float R = 0.5f * (d->w > d->d ? d->w : d->d);
        float H = R * 5.0f;
        if (H < 8.0f) H = 8.0f;
        render_spot(vp, d->x, deck_y(d), d->z, R, H, LF(LK_PIN_LIGHT));
        n++;
    }
    return n;
}

void draw_pins(Mat4 vp, int w, int h)
{
    pins_shown = 0;
    if (look_pin_spotlight()) { pins_shown = draw_spots(vp); return; }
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
        float x = d->x, y = deck_y(d), z = d->z;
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
    const float *RED = LF(LK_PIN_FLAG), *POLE = LF(LK_PIN_POLE);
    render_glow(vp, w, h, poles, np, POLE, 0.9f, 2.2f);
    render_glow(vp, w, h, cloth, nc, RED, 0.08f, 10);   /* strokes overlap: kept low, so it stays red */
    render_glow(vp, w, h, cloth, nc, RED, 0.3f, 5);
}

/* selected files light up the same way as the square of a file being saved */
int sel_rays_shown;

void draw_sel_rays(Mat4 vp)
{
    int shown = 0;
    for (uint32_t k = 0; k < nsel && shown < 400; k++) {
        uint32_t i = sel[k];
        if (!tree_alive(&tree, i) || i == ghost) continue;
        const Node *n = &tree.n[i];
        if (n->kind == K_DIR || n->parent == NONE || !tree_visible(&tree, n->parent, show_hidden)) continue;
        if (n->hidden && !show_hidden) continue;
        render_rays(vp, n->x, deck_y(n) + n->h, n->z, n->w, n->d);
        shown++;
    }
    sel_rays_shown = shown;
}

/* the asked-for folder has been read: put the square there and go to it */
void save_place(void)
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
void save_pick(uint32_t i, int twice)
{
    if (ghost == NONE || i == NONE || i == ghost) return;
    if (tree.n[i].kind == K_DIR) { ghost_to(i); inspect(i); return; }
    ghost_to(tree.n[i].parent);
    edit_set_save_name(tree_name(&tree, i));
    ghost_name();
    inspect(i);
    if (twice) save_commit();
}

void save_commit(void)
{
    if (ghost == NONE) { say("Still reading the folders…"); return; }
    if (!edit_buf[0]) { say("Type a name for the file first"); return; }
    char nm[NAME_MAX + 1];
    if (strlen(edit_buf) + strlen(edit_tail) >= sizeof nm) { say("That name is too long"); return; }
    snprintf(nm, sizeof nm, "%s%s", edit_buf, edit_tail);
    if (!strcmp(nm, ".") || !strcmp(nm, "..")) { say("Type a name for the file first"); return; }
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

void go_path(char *typed)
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
    /* not on the map (the system's folders): in the list on the right, the map as it is */
    if (!S_ISDIR(st.st_mode)) { char *sl = strrchr(real, '/'); if (sl == real) real[1] = 0; else if (sl) *sl = 0; }
    panel_on = 1;
    outside_enter(real);
}

/* Tab: finish the last part of the path, as far as it's certain */
void path_complete(void)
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
    edit_cursor = (int)strlen(edit_buf);
    if (n > 1) sayf("%d match that: type more, then Tab again", n);
}

void end_edit(int accept)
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
        net_show(1);                                    /* connecting: the network's places back on the map, to see it arrive */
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

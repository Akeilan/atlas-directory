/* Atlas: the pane on the right: the card about what you clicked, and the
 * list of the folder you're at. Split from main.c. */
#define _GNU_SOURCE
#include "look.h"
#include "app.h"

/* the list on the right */
#define ROW_H 24
static uint32_t panel_dir = NONE - 1;        /* what the list showed last (to reset scrolling) */
static uint32_t *rows;
static uint32_t nrows, caprows;

int panel_x(void) { return win_w - PANEL_W; }
int over_panel(int x, int y) { return panel_on && x >= panel_x() && y >= 34 && y < win_h - 66; }

/* ---- the card about what you clicked --------------------------------------------- */

#define CARD_H 286
int pic_state = PV_NONE, pic_w, pic_h;       /* the preview on the card */

int pic_space(void)                    /* room kept for it, so nothing jumps when it arrives */
{
    int h = win_h / 4;
    return h < 110 ? 110 : h > 320 ? 320 : h;
}

/* asked once per frame, before anything is placed */
void card_update(void)
{
    if (inspected != NONE && !tree_alive(&tree, inspected)) inspected = NONE;
    pic_state = inspected != NONE && (panel_on || dcard != NONE)
              ? preview_pane(inspected, PANEL_W - 36, pic_space(), &pic_w, &pic_h) : PV_NONE;
}

int card_h(void)
{
    return inspected == NONE ? 0 : CARD_H + (pic_state != PV_NONE ? pic_space() + 14 : 0);
}

/* ---- outside: the list on a folder that isn't on the map ---------------------------
 * Up past your home folder (or a drive's top) the list goes on into the rest
 * of the system, /home, /, /usr..., read straight from the disk and shown in
 * the list alone: the map stays as it is. Coming back down into your home
 * folder or a drive, the list is on the map's folders again. */
typedef struct { char *name; uint8_t dir, hidden, sel; int64_t size; } OutEnt;
static int out_on, out_err, out_hid = -1, out_sel = -1;   /* out_sel: where Shift+click runs from */
static char out_path[PATH_MAX], out_read_at[PATH_MAX];
static OutEnt *oe;
static int noe, capoe;
#define OUT_ROW 0xfffffffcu                  /* a row of the outside list (which: by its place) */

int list_outside(void) { return out_on; }
void outside_leave(void) { out_on = 0; }

static int oe_cmp(const void *pa, const void *pb)
{
    const OutEnt *a = pa, *b = pb;
    if (a->dir != b->dir) return a->dir ? -1 : 1;     /* folders first, as in the list */
    return strcasecmp(a->name, b->name);
}

static void out_read(void)
{
    if (out_hid == list_hidden && !strcmp(out_read_at, out_path)) return;
    for (int k = 0; k < noe; k++) free(oe[k].name);
    noe = 0; out_err = 0;
    out_hid = list_hidden;
    snprintf(out_read_at, sizeof out_read_at, "%s", out_path);
    DIR *d = opendir(out_path);
    if (!d) { out_err = 1; return; }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        int hid = e->d_name[0] == '.';
        if (hid && !list_hidden) continue;
        struct stat st;
        int ok = fstatat(dirfd(d), e->d_name, &st, 0) == 0;   /* (through links: /bin is a folder) */
        if (noe == capoe) { capoe = capoe ? capoe * 2 : 256; oe = realloc(oe, (size_t)capoe * sizeof *oe); }
        oe[noe++] = (OutEnt){strdup(e->d_name), ok ? S_ISDIR(st.st_mode) : e->d_type == DT_DIR, (uint8_t)hid, 0, ok ? st.st_size : 0};
    }
    closedir(d);
    qsort(oe, (size_t)noe, sizeof *oe, oe_cmp);
}

/* the list on a folder by its path: one of the map's (your home, a drive) as
 * usual, anything else read from the disk */
void outside_enter(const char *path)
{
    uint32_t r = tree_root_at(&tree, path);
    if (r != NONE) { out_on = 0; inspect(r); return; }
    inspect(NONE);
    snprintf(out_path, sizeof out_path, "%s", path);
    out_on = 1; out_sel = -1; out_read_at[0] = 0; panel_scroll = 0;
}

static void out_up(void)
{
    char up[PATH_MAX];
    snprintf(up, sizeof up, "%s", out_path);
    char *sl = strrchr(up, '/');
    if (!sl) return;
    if (sl == up) sl[1] = 0; else *sl = 0;
    outside_enter(up);
}

static void out_full(int k, char *p, size_t n)
{
    snprintf(p, n, "%s%s%s", out_path, strcmp(out_path, "/") ? "/" : "", oe[k].name);
}

/* a click in the outside list, as in the list on the map's folders: once picks
 * it (Ctrl: this one too; Shift: all from the last one picked to here); twice,
 * a folder goes into it and a file opens in its app; the row at the top, up */
void outside_click(int y, int twice, int ctrl, int shift)
{
    int k = (y - list_top()) / ROW_H + panel_scroll;
    if (y < list_top() || k < 0 || (uint32_t)k >= nrows) return;
    if (rows[k] == UP_ROW) { out_up(); return; }
    k -= strcmp(out_path, "/") != 0;            /* (the up row first) */
    if (k < 0 || k >= noe) return;
    char p[PATH_MAX];
    out_full(k, p, sizeof p);
    if (twice && !ctrl && !shift) {
        if (oe[k].dir) { outside_enter(p); return; }
        char *argv[] = {"xdg-open", p, NULL};
        spawn(argv);
        recent_add(p);
        return;
    }
    if (ctrl) oe[k].sel = !oe[k].sel;
    else {
        for (int j = 0; j < noe; j++) oe[j].sel = 0;
        int a = shift && out_sel >= 0 && out_sel < noe ? out_sel : k;
        for (int j = a < k ? a : k; j <= (a < k ? k : a); j++) oe[j].sel = 1;
    }
    if (!shift) out_sel = k;
}

/* Shift+click in the list: everything from the last row clicked to this one */
static uint32_t list_anchor = NONE;
void list_anchor_at(uint32_t i) { list_anchor = i; }
void list_range(uint32_t to)
{
    uint32_t a = list_anchor;
    int ia = -1, ib = -1;
    for (uint32_t k = 0; k < nrows; k++) { if (rows[k] == a) ia = (int)k; if (rows[k] == to) ib = (int)k; }
    if (ib < 0) return;
    if (ia < 0) ia = ib;
    sel_clear();
    for (int k = ia < ib ? ia : ib; k <= (ia < ib ? ib : ia); k++)
        if (rows[k] != UP_ROW && rows[k] != OUT_ROW) sel_add(rows[k]);
    last_plain = NONE;
}

/* the list stays on its folder while you click about in it: only a
 * double-click goes into a folder */
static uint32_t list_hold = NONE;
void list_keep(uint32_t dir) { list_hold = dir; }

void inspect(uint32_t i)               /* NONE clears it */
{
    if (i != NONE) out_on = 0;                /* (the list follows it) */
    list_hold = NONE;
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
void draw_card(float x0, float top)
{
    if (!card_h()) return;
    uint32_t i = inspected;
    Node *n = &tree.n[i];
    const uint8_t BG[4] = {LC(LK_CARD), 255};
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

int list_top(void) { return 34 + card_h() + 52; }
static int list_rows_fit(void) { return (win_h - 66 - list_top()) / ROW_H; }

/* The folder the list shows: a clicked folder's own contents, or the folder
 * holding a clicked file (so the list and the card above it agree), or else the
 * one you're at. Search results stay a list of results. */
uint32_t list_dir(void)
{
    if (focus == NONE) return NONE;
    if (list_hold != NONE && tree_alive(&tree, list_hold)) return list_hold;
    if (inspected == NONE || !tree_alive(&tree, inspected)) return focus;
    if (tree.n[inspected].kind == K_DIR) return inspected;
    return tree.n[inspected].parent != NONE ? tree.n[inspected].parent : focus;
}

void build_rows(void)
{
    nrows = 0;
    if (trash_on) out_on = 0;
    if (out_on) {                              /* a folder off the map, from the disk */
        out_read();
        uint32_t want = (uint32_t)noe + 1;
        if (want > caprows) { caprows = want + 64; rows = realloc(rows, caprows * sizeof *rows); }
        if (strcmp(out_path, "/")) rows[nrows++] = UP_ROW;
        for (int k = 0; k < noe; k++) rows[nrows++] = OUT_ROW;
        panel_dir = NONE - 2;
        int maxs = (int)nrows - list_rows_fit();
        if (panel_scroll > maxs) panel_scroll = maxs;
        if (panel_scroll < 0) panel_scroll = 0;
        return;
    }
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
        if (tree.n[focus].parent != NONE || (!tree.n[focus].net && strcmp(tree_name(&tree, focus), "/")))
            rows[nrows++] = UP_ROW;               /* (at the top of the map: on up, off it, into the system) */
        for (uint32_t c = tree.n[focus].first; c != NONE; c = tree.n[c].next)   /* folders first here */
            if (tree.n[c].kind == K_DIR && (list_hidden || !tree.n[c].hidden)) rows[nrows++] = c;
        /* files in the platform's order; sorted again only after something changed */
        static uint32_t *files, nfiles, capfiles, files_of = NONE, files_gen;
        static int files_hid;
        if (files_of != focus || files_gen != layout_gen || files_hid != list_hidden) {
            files_hid = list_hidden;
            uint32_t *f = layout_files(&tree, focus, list_hidden, &nfiles);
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
uint32_t click_id = NONE;
int click_top, click_scroll;

int same_row_again(int y)
{
    if (click_id != NONE && tree_alive(&tree, click_id) && tree.n[click_id].kind == K_DIR && list_dir() == click_id)
        return 1;                              /* the first click opened it in the list */
    return click_id != NONE && tree_alive(&tree, click_id) && y >= click_top &&
           (uint32_t)((y - click_top) / ROW_H + click_scroll) < nrows &&
           rows[(y - click_top) / ROW_H + click_scroll] == click_id;
}

uint32_t row_at(int x, int y)
{
    if (!over_panel(x, y) || y < list_top()) return NONE;
    int k = (y - list_top()) / ROW_H + panel_scroll;
    return k >= 0 && (uint32_t)k < nrows && rows[k] != OUT_ROW ? rows[k] : NONE;
}

/* "a very long name.txt" -> "a very lo….txt", to fit in w pixels */
void fit_name(const char *name, int px, float w, char *out, size_t len)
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

void draw_panel(void)
{
    if (!panel_on) return;
    float x0 = (float)panel_x(), bottom = (float)win_h - 66;
    draw_card(x0, 34);
    float top = 34 + (float)card_h();
    const uint8_t BG[4] = {LC(LK_PANEL), 232}, EDGE[4] = {LC(LK_ACCENT), 120}, HOV[4] = {LC(LK_ACCENT), 45},
                  SELB[4] = {LC(LK_ACCENT2), 90}, HEAD[4] = {LC(LK_SURFACE), 255};
    text_rect(x0, top, PANEL_W, bottom - top, BG);
    text_rect(x0, 34, 1, bottom - 34, EDGE);
    text_rect(x0 + 1, top, PANEL_W - 1, 52, HEAD);
    char title[PATH_MAX], sub[128], a[32], b[32], fitted[PATH_MAX];
    uint32_t focus = list_dir();               /* here: the list's folder */
    if (out_on) {
        int nd = 0;
        for (int k = 0; k < noe; k++) nd += oe[k].dir;
        const char *base = strrchr(out_path, '/');
        snprintf(title, sizeof title, "%s", base && base[1] ? base + 1 : "/");
        group(nd, a, sizeof a); group(noe - nd, b, sizeof b);
        if (out_err) snprintf(sub, sizeof sub, "%s · can't be read", out_path);
        else snprintf(sub, sizeof sub, "%s folder%s · %s file%s · not on the map", a, nd == 1 ? "" : "s", b, noe - nd == 1 ? "" : "s");
    } else if (trash_on) {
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
        text_draw(x0 + 14, top + 22, 15, fitted, focus == NONE && !out_on ? PINK : WHITE);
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
        if (id == OUT_ROW) {                     /* off the map: a name, and what it is */
            int k = r + panel_scroll - (strcmp(out_path, "/") != 0);
            if (k < 0 || k >= noe) continue;
            int over = mouse_in && !menu_open && over_panel(mouse_x, mouse_y) && mouse_y >= y && mouse_y < y + ROW_H;
            if (oe[k].sel) text_rect(x0 + 2, y, PANEL_W - 4, ROW_H, SELB);
            else if (over) text_rect(x0 + 2, y, PANEL_W - 4, ROW_H, HOV);
            const uint8_t CHIP[4] = {LC(oe[k].dir ? LK_FOLDER : LK_OTHER), 255};
            if (oe[k].dir) text_rect(x0 + 12, y + 7, 12, 10, CHIP);
            else text_rect(x0 + 14, y + 6, 8, 12, CHIP);
            char right[48] = "";
            if (!oe[k].dir) human((uint64_t)oe[k].size, right, sizeof right);
            float rw = text_width(12, right);
            fit_name(oe[k].name, 13, PANEL_W - 52 - rw - 14, fitted, sizeof fitted);
            text_draw(x0 + 32, y + 17, 13, fitted, oe[k].hidden ? DIM : oe[k].dir ? WHITE : (const uint8_t[4]){LC(LK_FILE_TEXT), 255});
            if (right[0]) text_draw(x0 + PANEL_W - 14 - rw, y + 17, 12, right, DIM);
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
        float ne = text_draw(x0 + 32, y + 17, 13, fitted, n->hidden ? DIM : n->kind == K_DIR ? WHITE   /* hidden: dimmed */
                                                                  : n->ghost ? (const uint8_t[4]){LC(LK_NEW_TEXT), 255}
                                                                  : (const uint8_t[4]){LC(LK_FILE_TEXT), 255});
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

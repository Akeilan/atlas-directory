/* Atlas: the desktop (atlas --desktop). Included into main.c: it is the same
 * program, with the same menus, clipboard, undo, transfers and dialogs; what's
 * different is only where things stand and what the mouse and keys do.
 *
 * What's in the Desktop folder stands on the wallpaper as Atlas draws any
 * folder's contents: files are blocks in their type's colour with its symbol
 * (or a preview) on the roof, folders are platforms with a few of their own
 * things standing on them. They're looked at from the same angle as the map,
 * but without perspective, so they stay the same size all over the screen.
 * Icons stand on a grid (or where they're put), each remembers its spot, and
 * Nemo's desktop settings (which icons, which screens, spacing) still apply. */

#define DESK_PITCH 0.873f                         /* the map's own 50 degrees */
#define DESK_IH    88.0f                          /* room for a block, before scaling */

enum { DS_COMPUTER, DS_HOME, DS_TRASH, DS_NETWORK, DS_VOLUME };
typedef struct { int kind; char label[128]; char path[PATH_MAX]; char key[96]; int drive; int rom; } DSpecial;

typedef struct {
    uint32_t id;               /* a node in the Desktop folder, or DESK_IDS + special */
    float cx, cy;              /* the middle of its spot */
    float x0, y0, x1, y1;      /* what you can click: the block and its name */
    float ly;                  /* where its name begins */
    int   moved;               /* just put here: it takes the spot, others make way */
} DItem;

static DeskMon dmon[DESK_MONS];
static int ndmon, dscreen_w, dscreen_h;
static DeskPrefs dprefs;
static DSpecial dspec[MAX_DRIVES * 2 + 8];
const char *desk_spec_title(uint32_t id)
{
    uint32_t k = id - DESK_IDS;
    return k < sizeof dspec / sizeof *dspec && dspec[k].label[0] ? dspec[k].label : "Desktop";
}
static int ndspec;
static DItem *ditem;
static int nditem, capditem;
static int dspec_sel = -1;                         /* a special icon picked (they're not files, so not in the selection) */
static uint32_t dspec_hover = NONE;
static int dpress_spec = -1;                       /* the press began on a special icon */
static int band_on, band_x0, band_y0;              /* dragging out a box on empty ground: what it touches is selected */
static uint32_t *band_keep;
static uint32_t nband_keep;   /* Ctrl: what was selected before */
static float dcw, dch;                             /* a grid cell */
static GHashTable *dmoved;                         /* keys of icons just put somewhere: they take that spot first */
static void desk_mark_moved(const char *key)
{
    if (!dmoved) dmoved = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    g_hash_table_add(dmoved, g_strdup(key));
}
static float dcard_x, dcard_y;
static char dtype[16];
static double dtype_at;      /* typing a name's beginning picks it */
static int dmenu_x, dmenu_y;                       /* where the menu was asked for: new things go there */
static int dsig_quit;
unsigned long desk_xwin;
static int desk_moved_since_save;

static float desk_u(void) { return 48.0f * desk_arrange()->scale; }

static Mat4 desk_vp(float eye[3])
{
    float U = desk_u(), sp = sinf(DESK_PITCH), cp = cosf(DESK_PITCH), W = (float)win_w, H = (float)win_h;
    float D = H / (U * sp) * cp + 60;
    Mat4 m = {{2 * U / W, 0, 0, 0,
               0, 2 * cp * U / H, -2 * sp / D, 0,
               0, -2 * sp * U / H, -2 * cp / D, 0,
               -1, 1, 1, 1}};
    eye[0] = W / U / 2; eye[1] = 1e4f; eye[2] = 1e4f;
    return m;
}

static void desk_quit(int sig) { (void)sig; dsig_quit = 1; }

/* ---- the special icons: Computer, Home, Trash, Network, the drives --------------------- */

static int desk_mark(uint32_t id)
{
    int k = (int)(id - DESK_IDS);
    if (k < 0 || k >= ndspec) return 0;
    switch (dspec[k].kind) {
    case DS_COMPUTER: return 4;
    case DS_HOME:     return 5;
    case DS_TRASH:    return dprefs.trash_full ? 8 : 3;
    case DS_NETWORK:  return 6;
    default:          return dspec[k].rom ? 9 : 7;
    }
}

static void desk_specials(void)
{
    ndspec = 0;
    const char *home = g_get_home_dir();
    if (dprefs.computer) dspec[ndspec++] = (DSpecial){DS_COMPUTER, "Computer", "/", "\x01" "computer", -1, 0};
    if (dprefs.home) { dspec[ndspec] = (DSpecial){DS_HOME, "Home", "", "\x01" "home", -1, 0}; snprintf(dspec[ndspec++].path, PATH_MAX, "%s", home); }
    if (dprefs.trash) dspec[ndspec++] = (DSpecial){DS_TRASH, "Trash", "", "\x01" "trash", -1, 0};
    if (dprefs.network) dspec[ndspec++] = (DSpecial){DS_NETWORK, "Network", "", "\x01" "network", -1, 0};
    if (dprefs.volumes)                            /* what's plugged in and mounted, as Nemo shows it */
        for (int d = 0; d < ndrv && ndspec < (int)(sizeof dspec / sizeof *dspec); d++) {
            const Drive *dv = &drv[d];
            for (int p = 0; p < dv->nparts && ndspec < (int)(sizeof dspec / sizeof *dspec); p++) {
                const Part *q = &dv->parts[p];
                int user = !strncmp(q->mount, "/media/", 7) || !strncmp(q->mount, "/run/media/", 11);
                if (dv->net || !q->mounted || !(dv->removable || dv->rom || user)) continue;
                DSpecial *s = &dspec[ndspec++];
                memset(s, 0, sizeof *s);
                s->kind = DS_VOLUME; s->drive = d; s->rom = dv->rom;
                snprintf(s->path, sizeof s->path, "%s", q->mount);
                if (strncmp(q->name, "partition ", 10)) snprintf(s->label, sizeof s->label, "%s", q->name);
                else { char dn[128]; snprintf(s->label, sizeof s->label, "%s", drive_name(dv, dn, sizeof dn)); }
                snprintf(s->key, sizeof s->key, "\x01vol:%.80s", q->dev);
            }
        }
}

/* ---- where everything stands --------------------------------------------------------- */

static int dcmp_mode, dcmp_rev;
static int desk_is_launcher(uint32_t i);
const char *desk_label(uint32_t id);
static uint32_t desk_drop_on(void);

static int dcmp(const void *a, const void *b)
{
    uint32_t x = ((const DItem *)a)->id, y = ((const DItem *)b)->id;
    int sx = x >= DESK_IDS, sy = y >= DESK_IDS;
    if (sx || sy) return sx && sy ? (x < y ? -1 : x > y) : sx ? -1 : 1;   /* the special ones first, as they come */
    const Node *p = &tree.n[x], *q = &tree.n[y];
    int r = 0;
    if ((p->kind == K_DIR) != (q->kind == K_DIR)) return p->kind == K_DIR ? -1 : 1;
    if (dcmp_mode == DA_SIZE) r = p->size < q->size ? 1 : p->size > q->size ? -1 : 0;
    else if (dcmp_mode == DA_DATE) r = p->mtime < q->mtime ? 1 : p->mtime > q->mtime ? -1 : 0;
    else if (dcmp_mode == DA_TYPE) r = strcasecmp(tree_type(&tree, x), tree_type(&tree, y));
    if (!r) {                                       /* names: capitals or not, as people read them */
        char *a = g_utf8_casefold(desk_label(x), -1), *b = g_utf8_casefold(desk_label(y), -1);
        r = g_utf8_collate(a, b);
        if (!r) r = strcmp(a, b);
        g_free(a); g_free(b);
    }
    return dcmp_rev ? -r : r;
}

/* the grid of one screen */
static int dcols(int m) { int c = (int)((dmon[m].w - 12) / dcw); return c < 1 ? 1 : c; }
static int drows(int m) { int r = (int)((dmon[m].h - 12) / dch); return r < 1 ? 1 : r; }
static float dcell_x(int m, int c) { return dmon[m].x + 6 + c * dcw + dcw / 2; }
static float dcell_y(int m, int r) { return dmon[m].y + 6 + r * dch + dch / 2; }

static int dmon_at(float x, float y, int need_icons)
{
    for (int m = 0; m < ndmon; m++)
        if ((!need_icons || dmon[m].icons) && x >= dmon[m].x && y >= dmon[m].y && x < dmon[m].x + dmon[m].w && y < dmon[m].y + dmon[m].h) return m;
    return -1;
}

static uint8_t *dtaken;                            /* per screen, per cell: someone stands there */
static int doff[DESK_MONS + 1];

static int dfree_near(int m, float x, float y, int *oc, int *orow)   /* the free cell nearest the point */
{
    float best = 1e30f;
    int found = 0;
    for (int c = 0; c < dcols(m); c++)
        for (int r = 0; r < drows(m); r++) {
            if (dtaken[doff[m] + c * drows(m) + r]) continue;
            float dx = dcell_x(m, c) - x, dy = dcell_y(m, r) - y, d = dx * dx + dy * dy;
            if (d < best) { best = d; *oc = c; *orow = r; found = 1; }
        }
    return found;
}

static int dfirst_free(int *om, int *oc, int *orow)    /* down the first column, then the next: Nemo's order */
{
    for (int m = 0; m < ndmon; m++) {
        if (!dmon[m].icons) continue;
        for (int c = 0; c < dcols(m); c++)
            for (int r = 0; r < drows(m); r++)
                if (!dtaken[doff[m] + c * drows(m) + r]) { *om = m; *oc = c; *orow = r; return 1; }
    }
    return 0;
}

static void dtake(int m, int c, int r) { dtaken[doff[m] + c * drows(m) + r] = 1; }

static const char *desk_key(uint32_t id) { return id >= DESK_IDS ? dspec[id - DESK_IDS].key : tree_name(&tree, id); }

static unsigned long long desk_ino(uint32_t id)
{
    char p[PATH_MAX];
    struct stat st;
    if (id >= DESK_IDS || tree_path(&tree, id, p, sizeof p) || safe_lstat(p, &st)) return 0;
    return (unsigned long long)st.st_ino;
}

static void desk_box(float x, float y, float z, float w, float h, float d, const uint8_t rgb[3], uint8_t a, uint32_t id)
{
    if (scene.nboxes == scene.cap_boxes) {
        scene.cap_boxes = scene.cap_boxes ? scene.cap_boxes * 2 : 1024;
        scene.boxes = realloc(scene.boxes, scene.cap_boxes * sizeof *scene.boxes);
    }
    scene.boxes[scene.nboxes++] = (Box){x, y, z, w, h, d, rgb[0], rgb[1], rgb[2], a, id, 0, 0};
}

static void desk_dir(uint32_t id)
{
    if (scene.ndirs == scene.cap_dirs) {
        scene.cap_dirs = scene.cap_dirs ? scene.cap_dirs * 2 : 256;
        scene.dirs = realloc(scene.dirs, scene.cap_dirs * sizeof *scene.dirs);
    }
    scene.dirs[scene.ndirs++] = id;
}

/* one icon's block (or platform, and what stands on it), its front edge at screen y = by */
static void desk_build(DItem *it)
{
    float U = desk_u(), sp = sinf(DESK_PITCH), s = desk_arrange()->scale;
    float x = it->cx / U, front = (it->ly - 3 * s) / (U * sp);
    uint8_t rgb[3];
    if (it->id >= DESK_IDS) {
        int k = dspec[it->id - DESK_IDS].kind;
        uint8_t c[3] = {LC(LK_DESK_COMPUTER + k)};
        if (k == DS_TRASH && dprefs.trash_full) memcpy(c, LB(LK_ACCENT2), 3);
        float w = 1.3f;
        desk_box(x, 0, front - w / 2, w, 0.55f, w, c, 255, it->id);
        return;
    }
    Node *n = &tree.n[it->id];
    layout_colour(n, rgb);
    if (n->kind == K_DIR) {                       /* a platform, with a few of its own things on it */
        float w = 1.6f, d = 1.15f;
        n->x = x; n->z = front - d / 2; n->w = w; n->d = d; n->h = PLATFORM_H;
        desk_box(n->x, 0, n->z, w, PLATFORM_H, d, rgb, 128, it->id);
        desk_dir(it->id);
        int k = 0;
        for (uint32_t c = n->first; c != NONE && k < 6; c = tree.n[c].next) {
            Node *f = &tree.n[c];
            if (f->hidden && !show_hidden) continue;
            float cw = w / 3, cd = d / 2, mx = n->x - w / 2 + cw * (k % 3) + cw / 2, mz = n->z - d / 2 + cd * (k / 3) + cd / 2;
            uint8_t fc[3];
            layout_colour(f, fc);
            float fw = f->kind == K_DIR ? cw * 0.78f : cw * 0.6f;
            float fh = f->kind == K_DIR ? 0.06f : 0.1f + 0.03f * log10f(1.0f + (float)f->size);
            f->x = mx; f->z = mz; f->w = fw; f->d = fw; f->h = fh;
            desk_box(mx, PLATFORM_H, mz, fw, fh, fw, fc, f->kind == K_DIR ? 128 : 255, c);
            k++;
        }
        return;
    }
    float lg = log10f(1.0f + (float)n->size / 1000.0f);
    float w = 0.8f + 0.2f * lg;
    if (w > 1.5f) w = 1.5f;
    float h = 0.3f + 0.07f * log10f(1.0f + (float)n->size);
    if (h > 1.0f) h = 1.0f;
    n->x = x; n->z = front - w / 2; n->w = w; n->d = w; n->h = h - PLATFORM_H;   /* rays and arcs read the top as PLATFORM_H + h */
    desk_box(n->x, 0, n->z, w, h, w, rgb, 255, it->id);
}

void desk_relayout(void)
{
    layout_gen++;
    DeskArrange *A = desk_arrange();
    desk_prefs(&dprefs);
    ndmon = desk_mons(dmon, DESK_MONS, &dscreen_w, &dscreen_h);
    if (the_win && (dscreen_w != win_w || dscreen_h != win_h)) {   /* a screen came or went */
        SDL_SetWindowSize(the_win, dscreen_w, dscreen_h);
        SDL_SetWindowPosition(the_win, 0, 0);
        SDL_GL_GetDrawableSize(the_win, &win_w, &win_h);
    }
    int any = 0;
    for (int m = 0; m < ndmon; m++) { dmon[m].icons = desk_layout_on(m == 0); any |= dmon[m].icons; }
    if (!any) dmon[0].icons = 1;                   /* icons must go somewhere */
    float s = A->scale;
    int lines = dprefs.lines > 0 ? dprefs.lines : 3;
    dcw = 104 * s * dprefs.hadj;
    dch = (DESK_IH * s + 10 + lines * 16) * dprefs.vadj;
    desk_specials();

    /* what's there: the special icons, then the Desktop folder's own things */
    nditem = 0;
    uint32_t want = (uint32_t)ndspec + tree.n[0].nfiles + tree.n[0].ndirs + 8;
    if (want > (uint32_t)capditem) { capditem = (int)want * 2; ditem = realloc(ditem, (size_t)capditem * sizeof *ditem); }
    /* every spot worth keeping: hidden files' too, while they're not shown */
    char **keys = malloc(((size_t)want + 1) * sizeof *keys);
    int nkeys = 0;
    for (int k = 0; k < ndspec; k++) {
        ditem[nditem++] = (DItem){.id = DESK_IDS + (uint32_t)k};
        keys[nkeys++] = (char *)desk_key(DESK_IDS + (uint32_t)k);
    }
    for (uint32_t c = tree.n[0].first; c != NONE && nditem < capditem && nkeys < (int)want; c = tree.n[c].next) {
        if (tree.n[c].ghost) continue;
        keys[nkeys++] = (char *)desk_key(c);
        if (tree.n[c].hidden && !show_hidden) continue;
        ditem[nditem++] = (DItem){.id = c};
    }
    for (int k = 0; k < nditem; k++) ditem[k].moved = dmoved && g_hash_table_contains(dmoved, desk_key(ditem[k].id));
    if (dmoved) g_hash_table_remove_all(dmoved);

    /* the grid's cells, screen by screen */
    doff[0] = 0;
    for (int m = 0; m < ndmon; m++) doff[m + 1] = doff[m] + dcols(m) * drows(m);
    free(dtaken);
    dtaken = calloc((size_t)doff[ndmon] + 1, 1);

    static uint8_t *placed;
    placed = realloc(placed, (size_t)nditem + 1);
    memset(placed, 0, (size_t)nditem + 1);
    if (A->arrange != DA_FREE) {                   /* kept in order: by name, size, type or date */
        dcmp_mode = A->arrange; dcmp_rev = A->reverse;
        qsort(ditem, (size_t)nditem, sizeof *ditem, dcmp);
    } else {
        /* where each one stood (the ones just moved go last, so they get the spot they were
         * dropped on or the nearest free one); then the rest, in the first free cells */
        for (int pass = 0; pass < 2; pass++)
            for (int k = 0; k < nditem; k++) {
                DItem *it = &ditem[k];
                if (it->moved != pass) continue;
                int x, y;
                unsigned long long ino = desk_ino(it->id);
                if (!desk_pos_get(desk_key(it->id), ino, keys, nkeys, &x, &y)) {
                    char p[PATH_MAX];               /* where nemo-desktop had it */
                    if (it->id >= DESK_IDS || tree_path(&tree, it->id, p, sizeof p) || !desk_nemo_pos(p, &x, &y)) continue;
                    x += (int)(dcw / 2); y += (int)(dch / 2);
                }
                int m = dmon_at((float)x, (float)y, 1);
                if (m < 0) {                         /* its screen is gone, or shows no icons */
                    placed[k] = dprefs.orphans ? 3 : 2;   /* shown elsewhere for now, or not at all; its own spot kept for when it's back */
                    continue;
                }
                int c, r;
                if (!dfree_near(m, (float)x, (float)y, &c, &r)) { placed[k] = 3; continue; }   /* no room: for now elsewhere, its spot kept */
                dtake(m, c, r);                      /* off the grid: it stands where it was put, and keeps that cell */
                it->cx = dprefs.grid ? dcell_x(m, c) : (float)x;
                it->cy = dprefs.grid ? dcell_y(m, r) : (float)y;
                placed[k] = 1;
                if (dprefs.grid && (fabsf(it->cx - x) > 0.5f || fabsf(it->cy - y) > 0.5f) && it->moved)
                    desk_pos_set(desk_key(it->id), ino, (int)it->cx, (int)it->cy);
            }
    }
    int fresh = 0;
    {                                              /* the new ones in order: the special ones, folders, then by name */
        int nf = 0;
        for (int k = 0; k < nditem; k++) if (!placed[k]) nf++;
        if (nf > 1 && A->arrange == DA_FREE) {
            DItem *tmp = malloc((size_t)nf * sizeof *tmp);
            int j = 0;
            for (int k = 0; k < nditem; k++) if (!placed[k]) tmp[j++] = ditem[k];
            dcmp_mode = DA_NAME; dcmp_rev = 0;
            qsort(tmp, (size_t)nf, sizeof *tmp, dcmp);
            j = 0;
            for (int k = 0; k < nditem; k++) if (!placed[k]) ditem[k] = tmp[j++];
            free(tmp);
        }
    }
    int settled = tree.n[0].scanned && !scan_busy(scanner);   /* still reading the Desktop: nothing's kept yet */
    for (int k = 0; k < nditem; k++) {
        if (placed[k] == 1 || placed[k] == 2) continue;
        int m, c, r;
        if (!dfirst_free(&m, &c, &r)) { m = 0; c = dcols(0) - 1; r = drows(0) - 1; }   /* full: they pile up in the last cell */
        dtake(m, c, r);
        ditem[k].cx = dcell_x(m, c); ditem[k].cy = dcell_y(m, r);
        if (A->arrange == DA_FREE && settled && placed[k] == 0) {   /* a new one: this is its spot now */
            desk_pos_set(desk_key(ditem[k].id), desk_ino(ditem[k].id), (int)ditem[k].cx, (int)ditem[k].cy);
            fresh = 1;
        }
    }
    int shown = 0;
    for (int k = 0; k < nditem; k++) if (placed[k] != 2) ditem[shown++] = ditem[k];
    nditem = shown;
    if (A->arrange == DA_FREE && settled) desk_pos_keep_only(keys, nkeys);
    free(keys);
    if (fresh || desk_pos_dirty()) desk_pos_save();

    /* the blocks */
    scene.nboxes = scene.nlines = scene.ndirs = scene.ngroups = scene.nbeams = scene.ndbeams = 0;
    desk_dir(0);
    for (int k = 0; k < nditem; k++) {
        DItem *it = &ditem[k];
        it->moved = 0;
        it->ly = it->cy - dch / 2 + 4 + DESK_IH * s + 4;
        it->x0 = it->cx - dcw / 2 + 6; it->x1 = it->cx + dcw / 2 - 6;
        it->y0 = it->cy - dch / 2 + 8 * s; it->y1 = it->ly + 16 * lines + 2;
        desk_build(it);
    }
    tree.n[0].x = (float)(dmon[0].x + dmon[0].w / 2) / desk_u();   /* the Desktop itself: for arcs, its first screen's middle */
    tree.n[0].z = (float)(dmon[0].y + dmon[0].h / 2) / (desk_u() * sinf(DESK_PITCH));
    tree.n[0].w = tree.n[0].d = 1; tree.n[0].h = 0;
    apply_marks();
    render_upload(&scene);
    preview_assign(&scene);
    want_previews = 1;
    watch_set(&tree, scene.dirs, scene.ndirs);
    marks_changed = 0;
}

static DItem *desk_item(uint32_t id)
{
    for (int k = 0; k < nditem; k++) if (ditem[k].id == id) return &ditem[k];
    return NULL;
}

/* the Desktop's own thing that this block belongs to (a block on a folder: the folder) */
static uint32_t desk_top(uint32_t i)
{
    if (i == NONE || i >= tree.count || i == 0) return NONE;
    while (tree.n[i].parent != NONE && tree.n[i].parent != 0) i = tree.n[i].parent;
    return tree.n[i].parent == 0 ? i : NONE;
}

static void desk_pick(Mat4 vp)
{
    dspec_hover = NONE;
    uint32_t h = mouse_in && !menu_open ? render_pick(vp, win_w, win_h, mouse_x, mouse_y) : NONE;
    if (h != NONE && h >= DESK_IDS && h < DRV_IDS) { dspec_hover = h; h = NONE; }
    else h = h < tree.count ? desk_top(h) : NONE;
    if (h == NONE && dspec_hover == NONE && mouse_in && !menu_open)   /* the name counts too */
        for (int k = 0; k < nditem; k++) {
            DItem *it = &ditem[k];
            if (mouse_x < it->x0 || mouse_x > it->x1 || mouse_y < it->ly - 2 || mouse_y > it->y1) continue;
            if (it->id >= DESK_IDS) dspec_hover = it->id; else h = it->id;
            break;
        }
    hover = h;
    drv_hover = NONE;
}

/* ---- names under the icons ------------------------------------------------------------ */

static GHashTable *dlaunch;                        /* a launcher's own name, by path */

static int desk_is_launcher(uint32_t i)
{
    if (i >= tree.count || tree.n[i].kind == K_DIR) return 0;
    const char *n = tree_name(&tree, i), *dot = strrchr(n, '.');
    return dot && !strcmp(dot, ".desktop");
}

/* is this launcher trusted (launcher_trusted)? Asked again every couple of seconds, not every frame */
typedef struct { gint64 at; int ok; } DeskTrust;
static GHashTable *dtrust;                         /* launcher path -> DeskTrust */
static int desk_trusted(const char *p)
{
    if (!dtrust) dtrust = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    gint64 now = g_get_monotonic_time();
    DeskTrust *t = g_hash_table_lookup(dtrust, p);
    if (t && now - t->at < 2 * G_USEC_PER_SEC) return t->ok;
    if (!t) { t = g_new0(DeskTrust, 1); g_hash_table_insert(dtrust, g_strdup(p), t); }
    t->at = now; t->ok = launcher_trusted(p);
    return t->ok;
}
static void desk_trust_changed(const char *p) { if (dtrust) g_hash_table_remove(dtrust, p); }

/* a launcher not marked safe goes by its file name, with no icon of its own: the
 * name and icon it gives itself could be a document's */
const char *desk_label(uint32_t id)
{
    if (id >= DESK_IDS) return desk_spec_title(id);
    if (id >= tree.count) return "";
    if (!desk_is_launcher(id)) return tree_name(&tree, id);
    char p[PATH_MAX];
    if (tree_path(&tree, id, p, sizeof p) || !desk_trusted(p)) return tree_name(&tree, id);
    if (!dlaunch) dlaunch = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    char *k = g_strdup_printf("%s\n%lld", p, (long long)tree.n[id].mtime);
    const char *got = g_hash_table_lookup(dlaunch, k);
    if (got) { g_free(k); return got; }
    GKeyFile *kf = g_key_file_new();
    char *nm = NULL;
    if (g_key_file_load_from_file(kf, p, G_KEY_FILE_NONE, NULL))
        nm = g_key_file_get_locale_string(kf, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, NULL, NULL);
    g_key_file_free(kf);
    if (!nm || !*nm) { g_free(nm); nm = g_strdup(tree_name(&tree, id)); }
    g_hash_table_insert(dlaunch, k, nm);
    return nm;
}

/* a launcher's icon, as a file: from the icon theme the desktop uses, as GTK finds it */
static GHashTable *dicons;                         /* launcher path + mtime -> icon file, or "" */

static char *icon_in_theme(const char *theme, const char *name, int depth)
{
    const char *const *sys = g_get_system_data_dirs();
    char *roots[32];
    int nr = 0;
    roots[nr++] = g_build_filename(g_get_home_dir(), ".icons", NULL);
    roots[nr++] = g_build_filename(g_get_user_data_dir(), "icons", NULL);
    for (int k = 0; sys[k] && nr < 30; k++) roots[nr++] = g_build_filename(sys[k], "icons", NULL);
    char *best = NULL, *inherits = NULL;
    int best_size = -1;
    static const char *exts[] = {"svg", "png"};
    for (int r = 0; r < nr; r++) {
        char *tdir = g_build_filename(roots[r], theme, NULL);
        GDir *d = g_dir_open(tdir, 0, NULL);
        if (!inherits) {
            char *idx = g_build_filename(tdir, "index.theme", NULL);
            GKeyFile *kf = g_key_file_new();
            if (g_key_file_load_from_file(kf, idx, G_KEY_FILE_NONE, NULL)) inherits = g_key_file_get_string(kf, "Icon Theme", "Inherits", NULL);
            g_key_file_free(kf);
            g_free(idx);
        }
        const char *a;
        while (d && (a = g_dir_read_name(d))) {     /* 48x48/apps/x.png, scalable/apps/x.svg, apps/48/x.svg ... */
            char *ad = g_build_filename(tdir, a, NULL);
            GDir *d2 = g_dir_open(ad, 0, NULL);
            const char *b;
            while (d2 && (b = g_dir_read_name(d2))) {
                for (int e = 0; e < 2; e++) {
                    char *f = g_strdup_printf("%s/%s/%s.%s", ad, b, name, exts[e]);
                    if (safe_exists(f)) {
                        int size = strstr(f, "scalable") || e == 0 ? 1000 : atoi(strchr(a, 'x') ? a : b);
                        if (!size) size = atoi(a) ? atoi(a) : atoi(b);
                        if (size > best_size) { g_free(best); best = f; best_size = size; f = NULL; }
                    }
                    g_free(f);
                }
            }
            if (d2) g_dir_close(d2);
            g_free(ad);
        }
        if (d) g_dir_close(d);
        g_free(tdir);
    }
    for (int r = 0; r < nr; r++) g_free(roots[r]);
    if (!best && inherits && depth < 4) {
        char **parents = g_strsplit(inherits, ",", -1);
        for (int k = 0; parents[k] && !best; k++) best = icon_in_theme(g_strstrip(parents[k]), name, depth + 1);
        g_strfreev(parents);
    }
    g_free(inherits);
    return best;
}

/* the desktop's own settings: Orrery's in an Orrery session, else Cinnamon's */
static const char *desktop_schema(const char *rest)
{
    static char buf[2][128]; static int t;
    const char *d = getenv("XDG_CURRENT_DESKTOP");
    t ^= 1;
    snprintf(buf[t], sizeof buf[t], "%s.%s", d && strstr(d, "Orrery") ? "org.orrery" : "org.cinnamon", rest);
    return buf[t];
}

static const char *desk_icon(uint32_t id)
{
    if (!desk_mode || id >= tree.count || !desk_is_launcher(id)) return NULL;
    char p[PATH_MAX];
    if (tree_path(&tree, id, p, sizeof p) || !desk_trusted(p)) return NULL;
    if (!dicons) dicons = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    char *k = g_strdup_printf("%s\n%lld", p, (long long)tree.n[id].mtime);
    const char *got = g_hash_table_lookup(dicons, k);
    if (got) { g_free(k); return *got ? got : NULL; }
    GKeyFile *kf = g_key_file_new();
    char *icon = g_key_file_load_from_file(kf, p, G_KEY_FILE_NONE, NULL)
               ? g_key_file_get_string(kf, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_ICON, NULL) : NULL;
    g_key_file_free(kf);
    char *file = NULL;
    if (icon && g_path_is_absolute(icon)) file = safe_exists(icon) ? g_strdup(icon) : NULL;
    else if (icon && *icon) {
        char *theme = NULL;
        const char *schemas[] = {desktop_schema("desktop.interface"), "org.gnome.desktop.interface"};
        GSettingsSchemaSource *src = g_settings_schema_source_get_default();
        for (int q = 0; q < 2 && !theme && src; q++) {
            GSettingsSchema *sc = g_settings_schema_source_lookup(src, schemas[q], TRUE);
            if (!sc) continue;
            GSettings *g = g_settings_new(schemas[q]);
            theme = g_settings_get_string(g, "icon-theme");
            g_object_unref(g);
            g_settings_schema_unref(sc);
        }
        file = icon_in_theme(theme && *theme ? theme : "hicolor", icon, 0);
        if (!file) file = icon_in_theme("hicolor", icon, 0);
        for (int e = 0; !file && e < 3; e++) {
            static const char *ex[] = {"png", "svg", "xpm"};
            char *f = g_strdup_printf("/usr/share/pixmaps/%s.%s", icon, ex[e]);
            if (safe_exists(f)) file = f; else g_free(f);
        }
        g_free(theme);
    }
    g_free(icon);
    g_hash_table_insert(dicons, k, file ? file : g_strdup(""));
    return file;
}

/* a name broken into lines that fit; the last one cut short with … if there's more */
static int desk_wrap(const char *s, int px, float width, int most, char out[][256])
{
    int n = 0;
    const char *p = s;
    while (*p && n < most) {
        const char *best = NULL, *q = p, *last_fit = p;
        char buf[256];
        while (*q) {                                 /* as far as fits */
            const char *nx = q;
            do nx++; while (((unsigned char)*nx & 0xC0) == 0x80);
            size_t l = (size_t)(nx - p);
            if (l >= sizeof buf) break;
            memcpy(buf, p, l); buf[l] = 0;
            if (text_width(px, buf) > width) break;
            last_fit = nx;
            if (*q == ' ' || *q == '-' || *q == '_' || *q == '.') best = nx;   /* a good place to break */
            q = nx;
        }
        if (last_fit == p) { last_fit = p; do last_fit++; while (((unsigned char)*last_fit & 0xC0) == 0x80); }
        const char *end = !*last_fit ? last_fit : best && best > p + (last_fit - p) / 3 ? best : last_fit;
        size_t l = (size_t)(end - p);
        if (l > 250) l = 250;
        memcpy(out[n], p, l); out[n][l] = 0;
        p = end;
        n++;
        if (n == most && *p) {                       /* more than fits: the last line ends in … */
            char t[256];
            snprintf(t, sizeof t, "%s%s", out[n - 1], p);
            while (strlen(t) > 1) {
                char u[260];
                snprintf(u, sizeof u, "%s…", t);
                if (text_width(px, u) <= width) { snprintf(out[n - 1], 256, "%s", u); break; }
                size_t tl = strlen(t);
                do tl--; while (tl > 0 && ((unsigned char)t[tl] & 0xC0) == 0x80);
                t[tl] = 0;
            }
        }
    }
    return n;
}

static void desk_labels(void)
{
    const uint8_t SELBG[4] = {LC(LK_ACCENT2), 170}, DROPBG[4] = {LC(LK_ACCENT), 150};
    int lines = dprefs.lines > 0 ? dprefs.lines : 3;
    int px = (int)(13 * (desk_arrange()->scale < 1 ? desk_arrange()->scale * 0.3f + 0.7f : 1));
    uint32_t to = carrying != NONE || dropping ? desk_drop_on() : NONE;
    for (int k = 0; k < nditem; k++) {
        DItem *it = &ditem[k];
        if (editing == E_RENAME && it->id == edit_target) continue;      /* the box is there */
        int on = it->id < DESK_IDS ? is_sel(it->id) : dspec_sel == (int)(it->id - DESK_IDS);
        int full = on || it->id == hover || it->id == dspec_hover;        /* picked or pointed at: all of it */
        char ln[8][256];
        int n = desk_wrap(desk_label(it->id), px, dcw - 12, full ? 6 : lines, ln);
        uint8_t fg[4] = {LC(LK_TEXT), 255};
        if (it->id < DESK_IDS && tree.n[it->id].kind != K_DIR) { fg[0] = 232; fg[1] = 228; fg[2] = 250; }
        if (it->id < DESK_IDS && tree.n[it->id].hidden) fg[3] = 170;
        const uint8_t *bg = it->id == to ? DROPBG : on ? SELBG : LABEL_BG;
        for (int l = 0; l < n; l++) {
            float w = text_width(px, ln[l]), y = it->ly + l * (px + 3);
            text_rect(it->cx - w / 2 - 4, y, w + 8, (float)px + 4, bg);
            text_draw(it->cx - w / 2, y + px, px, ln[l], fg);
        }
    }
    if (band_on) {                                   /* the box being dragged out */
        float x0 = (float)(band_x0 < mouse_x ? band_x0 : mouse_x), y0 = (float)(band_y0 < mouse_y ? band_y0 : mouse_y);
        float w = fabsf((float)(mouse_x - band_x0)), h = fabsf((float)(mouse_y - band_y0));
        text_rect(x0, y0, w, h, (const uint8_t[4]){LC(LK_ACCENT), 40});
        text_rect(x0, y0, w, 1, CYAN); text_rect(x0, y0 + h - 1, w, 1, CYAN);
        text_rect(x0, y0, 1, h, CYAN); text_rect(x0 + w - 1, y0, 1, h, CYAN);
    }
}

/* ---- opening -------------------------------------------------------------------------- */

static char desk_self[PATH_MAX];

static void desk_atlas(const char *a, const char *b)   /* a window of Atlas */
{
    char *argv[] = {desk_self, (char *)a, (char *)b, NULL};
    spawn(argv);
}

static void desk_open_special(int k)
{
    if (k < 0 || k >= ndspec) return;
    switch (dspec[k].kind) {
    case DS_COMPUTER: desk_atlas("--computer", NULL); break;
    case DS_HOME:     desk_atlas(dspec[k].path, NULL); break;
    case DS_TRASH:    desk_atlas("--trash", NULL); break;
    case DS_NETWORK:  desk_atlas("--network", NULL); break;
    default:          desk_atlas(dspec[k].path, NULL); break;
    }
}

static void desk_open(uint32_t i)
{
    char p[PATH_MAX];
    if (i == NONE || i >= tree.count || tree_path(&tree, i, p, sizeof p)) return;
    struct stat st;
    if (tree.n[i].kind == K_DIR || (tree.n[i].kind == K_LINK && !safe_stat(p, &st) && S_ISDIR(st.st_mode))) { desk_atlas(p, NULL); return; }
    if (is_archive(i)) { desk_atlas("--open", p); return; }    /* in a window of its own, opened like a folder */
    open_node(i);                                    /* launchers, programs and files: as anywhere in Atlas */
}

static void desk_open_selection(void)
{
    if (dspec_sel >= 0) { desk_open_special(dspec_sel); return; }
    for (uint32_t k = 0; k < nsel && k < 32; k++) desk_open(sel[k]);
}

/* ---- dropping ------------------------------------------------------------------------- */

/* what a drop lands on: a folder, the Trash, a drive, Home, a launcher; NONE: the desktop itself */
static uint32_t desk_drop_on(void)
{
    if (dspec_hover != NONE) {
        int k = (int)(dspec_hover - DESK_IDS);
        return dspec[k].kind == DS_COMPUTER || dspec[k].kind == DS_NETWORK ? NONE : dspec_hover;
    }
    if (hover == NONE || (carrying != NONE && (hover == carrying || is_sel(hover)))) return NONE;
    if (tree.n[hover].kind == K_DIR && !tree.n[hover].inarch) return hover;
    if (desk_is_launcher(hover)) return hover;
    return NONE;
}

static void desk_launch_with(uint32_t l, char *const *paths, int n)   /* files dropped on a launcher: it opens them */
{
    char p[PATH_MAX];
    if (tree_path(&tree, l, p, sizeof p)) return;
    if (!launcher_trusted(p)) {                      /* as opening it would: not without the question */
        sayf("%s isn't marked safe to start: open it once (or right-click: Allow launching) first", desk_label(l));
        return;
    }
    GDesktopAppInfo *ai = g_desktop_app_info_new_from_filename(p);
    if (!ai) { say("That launcher can't be read"); return; }
    GList *files = NULL;
    for (int k = n - 1; k >= 0; k--) files = g_list_prepend(files, g_file_new_for_path(paths[k]));
    GError *err = NULL;
    if (!g_app_info_launch(G_APP_INFO(ai), files, NULL, &err)) { sayf("Couldn't start it: %s", err->message); g_error_free(err); }
    else sayf("Opening with %s", g_app_info_get_display_name(G_APP_INFO(ai)));
    g_list_free_full(files, g_object_unref);
    g_object_unref(ai);
}

/* paths dropped (or carried) onto an icon; move: as asked */
static void desk_drop_paths(uint32_t on, char *const *paths, int n, int move)
{
    if (on >= DESK_IDS && on < DRV_IDS) {
        DSpecial *s = &dspec[on - DESK_IDS];
        if (s->kind == DS_TRASH) {                   /* the Trash: Atlas's own, undoable */
            uint32_t ids[256];
            int m = 0, away = 0;
            for (int k = 0; k < n && m < 256; k++) {
                uint32_t id = find_any(paths[k]);
                if (id != NONE && id != 0) ids[m++] = id; else away++;
            }
            if (m && ops_trash(ids, m)) { sel_prune(); prune_results(); relayout_soon(); }
            if (away) {                              /* things from elsewhere: straight into the Trash */
                int put = 0;
                for (int k = 0; k < n; k++) if (find_any(paths[k]) == NONE && trash_put(paths[k])) put++;
                if (put) sayf("Put %d item%s in the Trash", put, put == 1 ? "" : "s");
            }
            return;
        }
        int same = 1;                                 /* Home or a drive: move on the same drive, copy to another */
        struct stat a, b;
        if (safe_stat(s->path, &b)) return;
        for (int k = 0; k < n; k++) if (safe_stat(paths[k], &a) || a.st_dev != b.st_dev) same = 0;
        ops_to_path(paths, n, s->path, move >= 0 ? move : same);
        sayf("%s %d item%s to %s…", (move >= 0 ? move : same) ? "Moving" : "Copying", n, n == 1 ? "" : "s", s->label);
        return;
    }
    if (on != NONE && desk_is_launcher(on)) { desk_launch_with(on, paths, n); return; }
    uint32_t to = on == NONE ? 0 : on;
    open_dest(to);
    ops_paths(paths, n, to, move > 0);
    sayf("%s %d item%s into %s…", move > 0 ? "Moving" : "Copying", n, n == 1 ? "" : "s", to == 0 ? "the Desktop" : short_name(to));
}

/* what's being carried, let go */
static void desk_carry_drop(int dx, int dy)
{
    int n;
    uint32_t *t = targets_for(carrying, &n);
    if (!n) return;
    uint32_t tmp[n];
    memcpy(tmp, t, (size_t)n * sizeof *tmp);
    uint32_t on = desk_drop_on();
    SDL_Keymod km = SDL_GetModState();
    if (on == NONE) {                                 /* onto the desktop: they stand where they were let go */
        DeskArrange *A = desk_arrange();
        if (A->arrange != DA_FREE) {                 /* kept in order: from now on they stay where they're put */
            for (int k = 0; k < nditem; k++) desk_pos_set(desk_key(ditem[k].id), desk_ino(ditem[k].id), (int)ditem[k].cx, (int)ditem[k].cy);
            A->arrange = DA_FREE;
            say("Icons now stay where you put them (right-click the desktop: Arrange, to keep them in order)");
        }
        for (int k = 0; k < n; k++) {
            DItem *it = desk_item(tmp[k]);
            if (!it) continue;
            desk_mark_moved(desk_key(it->id));
            desk_pos_set(desk_key(it->id), desk_ino(it->id), (int)(it->cx + dx), (int)(it->cy + dy));
        }
        desk_pos_save();
        desk_moved_since_save = 1;
        relayout_soon();
        return;
    }
    if (on < tree.count && !desk_is_launcher(on)) {   /* a folder: into it, as anywhere in Atlas */
        if ((km & KMOD_CTRL) && (km & KMOD_SHIFT)) { if (ops_make_links(tmp, n, on)) relayout_soon(); }
        else if (km & KMOD_CTRL) { ops_copy(tmp, n, on); say("Copying…"); }
        else if (!arch_locked(tmp, n, "move") && ops_move(tmp, n, on)) relayout_soon();
        return;
    }
    char **paths = calloc((size_t)n, sizeof *paths), p[PATH_MAX];
    int np = 0;
    for (int k = 0; k < n; k++) if (!tree_path(&tree, tmp[k], p, sizeof p)) paths[np++] = strdup(p);
    desk_drop_paths(on, paths, np, km & KMOD_CTRL ? 0 : km & KMOD_SHIFT ? 1 : -1);
    for (int k = 0; k < np; k++) free(paths[k]);
    free(paths);
}

/* ---- selecting ------------------------------------------------------------------------- */

static void desk_band_update(void)
{
    float x0 = (float)(band_x0 < mouse_x ? band_x0 : mouse_x), x1 = (float)(band_x0 < mouse_x ? mouse_x : band_x0);
    float y0 = (float)(band_y0 < mouse_y ? band_y0 : mouse_y), y1 = (float)(band_y0 < mouse_y ? mouse_y : band_y0);
    sel_clear();
    for (uint32_t k = 0; k < nband_keep; k++) if (tree_alive(&tree, band_keep[k])) sel_add(band_keep[k]);
    for (int k = 0; k < nditem; k++) {
        DItem *it = &ditem[k];
        if (it->id >= DESK_IDS) continue;
        if (it->x1 < x0 || it->x0 > x1 || it->y1 < y0 || it->y0 > y1) continue;
        sel_add(it->id);
    }
}

static void desk_pick_spec(int k)
{
    if (dspec_sel != k) { dspec_sel = k; marks_changed = 1; }
}

int desk_spec_on(uint32_t id) { return dspec_sel >= 0 && id == DESK_IDS + (uint32_t)dspec_sel; }

/* arrows: to the nearest icon that way */
static void desk_arrow(int dx, int dy, int add)
{
    DItem *from = NULL;
    if (dspec_sel >= 0) from = desk_item(DESK_IDS + (uint32_t)dspec_sel);
    else if (nsel) from = desk_item(sel[nsel - 1]);
    DItem *best = NULL;
    if (!from) best = nditem ? &ditem[0] : NULL;
    float bd = 1e30f;
    for (int k = 0; k < nditem && from; k++) {
        DItem *it = &ditem[k];
        float ex = it->cx - from->cx, ey = it->cy - from->cy;
        float along = ex * dx + ey * dy, side = fabsf(ex * dy) + fabsf(ey * dx);
        if (along <= 1) continue;
        float d = along + side * 2.5f;
        if (d < bd) { bd = d; best = it; }
    }
    if (!best) return;
    if (best->id >= DESK_IDS) { sel_clear(); desk_pick_spec((int)(best->id - DESK_IDS)); return; }
    if (!add) sel_clear();
    if (dspec_sel >= 0) desk_pick_spec(-1);
    sel_add(best->id);
}

static void desk_typeahead(const char *ch)
{
    double t = now();
    if (t - dtype_at > 1.0) dtype[0] = 0;
    dtype_at = t;
    if (strlen(dtype) + strlen(ch) < sizeof dtype) strcat(dtype, ch);
    DItem *hit = NULL;
    for (int pass = 0; pass < 2 && !hit; pass++)     /* in the order they stand: down the columns */
        for (int k = 0; k < nditem; k++) {
            if (!g_ascii_strncasecmp(desk_label(ditem[k].id), dtype, strlen(dtype)) &&
                (!hit || ditem[k].cx < hit->cx || (ditem[k].cx == hit->cx && ditem[k].cy < hit->cy))) hit = &ditem[k];
        }
    if (!hit) return;
    sel_clear();
    if (hit->id >= DESK_IDS) desk_pick_spec((int)(hit->id - DESK_IDS));
    else { desk_pick_spec(-1); sel_add(hit->id); }
}

/* ---- menus ------------------------------------------------------------------------------ */

enum { A_DESK = 4900, A_D_FREE = A_DESK, A_D_NAME, A_D_SIZE, A_D_TYPE, A_D_DATE, A_D_REV, A_D_ONCE, A_D_BIG, A_D_SMALL,
       A_D_GRID, A_D_HIDDEN, A_D_BG, A_D_SETTINGS, A_D_ARRANGE, A_D_SPOPEN, A_D_SPTERM, A_D_SPEMPTY, A_D_SPEJECT,
       A_D_SPCONNECT, A_D_SPPATH, A_D_SPPASTE, A_D_ATLAS, A_D_TRUST, A_D_PROPS, A_D_SHOWIN, A_D_REPORT, A_D_LAST };

static void desk_ground_menu(int x, int y)
{
    dmenu_x = x; dmenu_y = y;
    open_menu(NONE, x, y);                           /* Atlas's own, for the Desktop folder, then the desktop's */
    nmenu = 0;
    add_item(A_NEWDIR, "New folder");
    add_item(A_NEWFILE, "New file…");
    if (nclip || xshare_has_files()) add_item(A_PASTE, clip_cut && xshare_ours() ? "Move here (paste)" : "Paste");
    add_item(A_SELALL, "Select everything");
    add_item(A_TERM, "Open a terminal here");
    add_item(A_D_ATLAS, "Open the Desktop in Atlas");
    add_item(A_D_ARRANGE, "Arrange the icons…");
    add_item(A_D_BG, "Change the background…");
    add_item(A_D_SETTINGS, "Desktop settings…");
    add_item(A_LOOKS, "Look…");
    {
        int crashes = 0, fresh = log_unseen(&crashes);
        add_item(A_D_REPORT, crashes ? "What went wrong (Atlas stopped)…" : fresh ? "What Atlas couldn't do (new)…" : "What Atlas couldn't do…");
    }
    act_gather(NONE);
    if (nact) add_item(A_ACTIONS, "Actions…");
}

static void desk_arrange_menu(void)
{
    DeskArrange *A = desk_arrange();
    nmenu = 0; menu_sel = -1;
    add_item(A_D_FREE, A->arrange == DA_FREE ? "•  Leave them where I put them" : "    Leave them where I put them");
    add_item(A_D_NAME, A->arrange == DA_NAME ? "•  Keep them in order: by name" : "    Keep them in order: by name");
    add_item(A_D_SIZE, A->arrange == DA_SIZE ? "•  Keep them in order: by size" : "    Keep them in order: by size");
    add_item(A_D_TYPE, A->arrange == DA_TYPE ? "•  Keep them in order: by type" : "    Keep them in order: by type");
    add_item(A_D_DATE, A->arrange == DA_DATE ? "•  Keep them in order: newest first" : "    Keep them in order: newest first");
    if (A->arrange != DA_FREE) add_item(A_D_REV, A->reverse ? "•  The other way round" : "    The other way round");
    else add_item(A_D_ONCE, "    Put them in order by name, once");
    add_item(A_D_GRID, dprefs.grid ? "•  Line them up on a grid" : "    Line them up on a grid");
    add_item(A_D_BIG, "    Bigger icons   Ctrl+=");
    add_item(A_D_SMALL, "    Smaller icons   Ctrl+-");
    add_item(A_D_HIDDEN, show_hidden ? "•  Show hidden files   Ctrl+H" : "    Show hidden files   Ctrl+H");
    menu_open = 1;
}

static char dmenu_spec[96];                         /* which special icon the menu is for, by its key: drives come and go */

static void desk_special_menu(int k, int x, int y)
{
    snprintf(dmenu_spec, sizeof dmenu_spec, "%s", dspec[k].key);
    open_menu(NONE, x, y);
    nmenu = 0;
    menu_target = DESK_IDS + (uint32_t)k;
    DSpecial *s = &dspec[k];
    add_item(A_D_SPOPEN, "Open");
    if (s->kind == DS_HOME || s->kind == DS_VOLUME) {
        if (nclip || xshare_has_files()) add_item(A_D_SPPASTE, "Paste into it");
        add_item(A_D_SPTERM, "Open a terminal there");
        add_item(A_D_SPPATH, "Copy its path");
    }
    if (s->kind == DS_TRASH) add_item(A_D_SPEMPTY, "Empty the Trash…");
    if (s->kind == DS_NETWORK) add_item(A_D_SPCONNECT, "Connect to a server…");
    if (s->kind == DS_VOLUME) add_item(A_D_SPEJECT, drv[s->drive].removable || drv[s->drive].rom ? "Eject" : "Unmount");
}

/* the menu for things on the desktop: Atlas's, with the desktop's own changes */
static void desk_item_menu(uint32_t t, int x, int y)
{
    open_menu(t, x, y);
    for (int k = 0; k < nmenu; k++) {               /* here, "in a window": there's no map to go to */
        if (menu_items[k].act == A_WINDOW) {
            menu_items[k].act = A_D_SHOWIN;
            snprintf(menu_items[k].label, sizeof menu_items[k].label, "%s", tree.n[t].kind == K_DIR ? "Open in a new window" : "Show in Atlas");
        }
        if (menu_items[k].act == A_PIN || menu_items[k].act == A_UNPIN || menu_items[k].act == A_GOTO) {
            memmove(&menu_items[k], &menu_items[k + 1], (size_t)(nmenu - k - 1) * sizeof *menu_items);
            nmenu--; k--;
        }
    }
    int n;
    targets_for(t, &n);
    char p[PATH_MAX];
    if (n == 1 && desk_is_launcher(t) && !tree_path(&tree, t, p, sizeof p) && !launcher_trusted(p))
        add_item(A_D_TRUST, "Allow launching");
    if (n == 1) add_item(A_D_PROPS, "Properties");
}

static void desk_scale(float by)
{
    DeskArrange *A = desk_arrange();
    float s = A->scale * by;
    if (s < 0.6f) s = 0.6f;
    if (s > 2.0f) s = 2.0f;
    if (fabsf(s - A->scale) < 0.001f) return;
    /* each icon keeps its place: the same column and row on its screen (or, off the grid,
     * the same place in proportion), with the new size's cells */
    int lines = dprefs.lines > 0 ? dprefs.lines : 3;
    float ncw = 104 * s * dprefs.hadj, nch = (DESK_IH * s + 10 + lines * 16) * dprefs.vadj;
    if (A->arrange == DA_FREE)
        for (int k = 0; k < nditem; k++) {
            DItem *it = &ditem[k];
            int sx, sy;                              /* from its own spot: where it's shown may be a stand-in */
            if (!desk_pos_get(desk_key(it->id), 0, NULL, 0, &sx, &sy)) { sx = (int)it->cx; sy = (int)it->cy; }
            int m = dmon_at((float)sx, (float)sy, 0);
            if (m < 0) continue;                     /* on a screen that's away: kept as it is */
            float ox = dmon[m].x + 6, oy = dmon[m].y + 6, nx, ny;
            if (dprefs.grid) {
                int c = (int)((sx - ox) / dcw), r = (int)((sy - oy) / dch);
                nx = ox + c * ncw + ncw / 2; ny = oy + r * nch + nch / 2;
            } else { nx = ox + (sx - ox) * ncw / dcw; ny = oy + (sy - oy) * nch / dch; }
            desk_pos_set(desk_key(it->id), desk_ino(it->id), (int)nx, (int)ny);
        }
    A->scale = s;
    desk_pos_save();
    relayout_soon();
}

static void set_nemo_bool(const char *key, int on)
{
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *sc = src ? g_settings_schema_source_lookup(src, desk_schema(), TRUE) : NULL;
    if (!sc) return;
    GSettings *g = g_settings_new(desk_schema());
    g_settings_set_boolean(g, key, on);
    g_settings_sync();
    g_object_unref(g);
    g_settings_schema_unref(sc);
}

/* 1: it was the desktop's own */
int desk_menu_do(int a)
{
    if (a == A_OPEN && menu_target != NONE && menu_target < tree.count) { desk_open(menu_target); return 1; }   /* not a flight: a window */
    if (a < A_DESK || a >= A_D_LAST) return 0;
    DeskArrange *A = desk_arrange();
    uint32_t t = menu_target;
    int sk = -1;                                     /* the same icon as when the menu opened, or none */
    if (t != NONE && t >= DESK_IDS && t < DRV_IDS)
        for (int k = 0; k < ndspec; k++) if (!strcmp(dspec[k].key, dmenu_spec)) sk = k;
    if (t != NONE && t >= DESK_IDS && t < DRV_IDS && sk < 0 && a != A_D_ARRANGE) { say("That's gone from the desktop"); return 1; }
    char p[PATH_MAX];
    menu_open = 0;
    switch (a) {
    case A_D_ARRANGE: desk_arrange_menu(); return 1;
    case A_D_FREE: case A_D_NAME: case A_D_SIZE: case A_D_TYPE: case A_D_DATE:
        if (a == A_D_FREE && A->arrange != DA_FREE)   /* from now on where they are is theirs */
            for (int k = 0; k < nditem; k++) desk_pos_set(desk_key(ditem[k].id), desk_ino(ditem[k].id), (int)ditem[k].cx, (int)ditem[k].cy);
        A->arrange = a - A_D_FREE;
        desk_pos_save();
        relayout_soon();
        break;
    case A_D_REV: A->reverse = !A->reverse; desk_pos_save(); relayout_soon(); break;
    case A_D_ONCE:
        A->arrange = DA_NAME; A->reverse = 0;
        desk_relayout();
        for (int k = 0; k < nditem; k++) desk_pos_set(desk_key(ditem[k].id), desk_ino(ditem[k].id), (int)ditem[k].cx, (int)ditem[k].cy);
        A->arrange = DA_FREE;
        desk_pos_save();
        relayout_soon();
        break;
    case A_D_GRID: set_nemo_bool("use-desktop-grid", !dprefs.grid); break;
    case A_D_BIG: desk_scale(1.15f); break;
    case A_D_SMALL: desk_scale(1 / 1.15f); break;
    case A_D_HIDDEN: show_hidden = !show_hidden; A->hidden = show_hidden; desk_pos_save(); relayout_soon(); break;
    case A_D_BG: case A_D_SETTINGS: {                /* Orrery's Settings › Desktop in an Orrery session, else Cinnamon's */
        const char *cur = g_getenv("XDG_CURRENT_DESKTOP");
        if (cur && strstr(cur, "Orrery")) { char *argv[] = {"orrery-settings", "desktop", NULL}; spawn(argv); }
        else { char *argv[] = {"cinnamon-settings", a == A_D_BG ? "backgrounds" : "desktop", NULL}; spawn(argv); }
    } break;
    case A_D_REPORT: {                               /* the record, readable, in the text editor */
        char *p = g_build_filename(g_get_user_state_dir(), "atlas", "report.txt", NULL);
        FILE *f = fopen(p, "w");
        if (f) { fprintf(f, "Atlas: what went wrong, and what was asked for that it doesn't do\n"); log_report(f, 1); fclose(f); log_mark_told(); show_as_text(p); }
        else sayf("Couldn't write the report: %s", g_strerror(errno));
        g_free(p);
    } break;
    case A_D_ATLAS: if (!tree_path(&tree, 0, p, sizeof p)) desk_atlas(p, NULL); break;
    case A_D_SHOWIN:
        if (t < tree.count && !tree_path(&tree, t, p, sizeof p)) desk_atlas(p, NULL);   /* a file: its folder, on it */
        break;
    case A_D_TRUST:
        if (t < tree.count && !tree_path(&tree, t, p, sizeof p)) { launcher_trust(p); desk_trust_changed(p); sayf("%s can be launched now", desk_label(t)); }
        break;
    case A_D_PROPS:
        if (t < tree.count) {
            DItem *it = desk_item(t);
            int m = it ? dmon_at(it->cx, it->cy, 0) : 0;
            if (m < 0) m = 0;
            dcard = t;
            inspect(t);
            dcard_x = it && it->cx > dmon[m].x + dmon[m].w / 2 ? dmon[m].x + 16 : dmon[m].x + dmon[m].w - PANEL_W - 16;
            dcard_y = (float)dmon[m].y + 16;
        }
        break;
    case A_D_SPOPEN: desk_open_special(sk); break;
    case A_D_SPTERM:
        if (sk >= 0) {                               /* a folder that isn't on this map: start the terminal there */
            uint32_t r = find_any(dspec[sk].path);
            if (r != NONE) open_in_terminal(r);
            else {
                char cmd[PATH_MAX + 64];
                char *q = g_shell_quote(dspec[sk].path);
                snprintf(cmd, sizeof cmd, "cd %s && exec x-terminal-emulator", q);
                g_free(q);
                char *argv[] = {"sh", "-c", cmd, NULL};
                spawn(argv);
            }
        }
        break;
    case A_D_SPPATH: if (sk >= 0) { SDL_SetClipboardText(dspec[sk].path); say("Path copied"); } break;
    case A_D_SPPASTE:
        if (sk >= 0) {
            char **pp = NULL;
            int np = 0;
            for (uint32_t k = 0; k < nclip; k++)
                if (!tree_path(&tree, clip[k], p, sizeof p)) { pp = realloc(pp, (size_t)(np + 1) * sizeof *pp); pp[np++] = strdup(p); }
            if (np && xshare_ours()) { ops_to_path(pp, np, dspec[sk].path, clip_cut); sayf("%s into %s…", clip_cut ? "Moving" : "Copying", dspec[sk].label); }
            else say("Copy the files here first (Ctrl+C), then paste");
            for (int k = 0; k < np; k++) free(pp[k]);
            free(pp);
        }
        break;
    case A_D_SPEMPTY: ask_empty(); break;
    case A_D_SPCONNECT: desk_atlas("--connect", NULL); break;
    case A_D_SPEJECT:
        if (sk >= 0) {
            if (ops_copying()) { say("Wait for the copying to finish, then eject"); break; }
            const char *dev = strncmp(dspec[sk].key, "\x01vol:", 5) ? "" : dspec[sk].key + 5;
            int d = -1;                              /* the drive with that part on it now */
            for (int q = 0; q < ndrv && d < 0; q++)
                for (int r = 0; r < drv[q].nparts; r++) if (*dev && !strcmp(drv[q].parts[r].dev, dev)) d = q;
            if (d < 0) { say("That drive is gone already"); break; }
            sayf("Ejecting %s…", dspec[sk].label);
            drives_eject(&drv[d]);
        }
        break;
    }
    return 1;
}

/* ---- the mouse and keys ------------------------------------------------------------------ */

static int desk_card_hit(int x, int y)
{
    return dcard != NONE && x >= dcard_x && x < dcard_x + PANEL_W && y >= dcard_y && y < dcard_y + card_h();
}

static void desk_card_close(void) { if (dcard != NONE) { dcard = NONE; inspect(NONE); } }

/* drawn each in a window of its own, over other programs' windows (popmenu.c) */
void desk_draw_card(void)                            /* Properties, on the desktop: the card by itself */
{
    if (dcard == NONE || !tree_alive(&tree, dcard)) return;
    text_rect(dcard_x - 1, dcard_y - 1, PANEL_W + 2, (float)card_h() + 2, (const uint8_t[4]){LC(LK_ACCENT), 160});
    draw_card(dcard_x, dcard_y);
}

void desk_draw_picture(void)                         /* (over the card, once that's drawn) */
{
    if (dcard != NONE && pic_state == PV_READY)
        render_picture(dcard_x + 4 + (PANEL_W - 4 - pic_w) / 2.0f, dcard_y + 12 + (pic_space() - pic_h) / 2.0f, win_w, win_h);
}

void desk_draw_edit(void)                            /* renaming: the box at the icon; anything else: on the main screen */
{
    if (!editing) return;
    DItem *it = editing == E_RENAME ? desk_item(edit_target) : NULL;
    float bx = it ? it->cx - 280 : ui_x + (ui_w - 560) / 2, oy = it ? it->ly - 51 : ui_y;
    int m = it ? dmon_at(it->cx, it->cy, 0) : 0;
    if (m < 0) m = 0;
    if (bx < dmon[m].x + 8) bx = (float)dmon[m].x + 8;
    if (bx + 568 > dmon[m].x + dmon[m].w) bx = (float)(dmon[m].x + dmon[m].w) - 568;
    draw_edit(bx, oy);
}

/* 1: handled here, not by the map's own handling */
static int desk_event(SDL_Event *ev)
{
    switch (ev->type) {
    case SDL_QUIT: return 1;                         /* Alt+F4 on the desktop: it stays */
    case SDL_WINDOWEVENT:
        if (ev->window.event == SDL_WINDOWEVENT_CLOSE) return 1;
        if (ev->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {   /* another program came forward: the card and the name */
            desk_card_close();                                     /* box would float over it, so they go */
            if (editing == E_RENAME) end_edit(1);                  /* (as clicking away does: the new name kept) */
            else if (editing == E_CONNECT || editing == E_GOTO || editing == E_BATCH || editing == E_COPYTO || editing == E_MOVETO) end_edit(0);
        }
        return 0;
    case SDL_DISPLAYEVENT:
        relayout_soon();
        return 0;
    case SDL_MOUSEBUTTONDOWN:
        if (menu_open || button_at(ev->button.x, ev->button.y) >= 0) return 0;
        if (desk_card_hit(ev->button.x, ev->button.y)) {   /* the card's rows you can change */
            float cy = (float)ev->button.y;
            int on_acc = card_access_y >= 0 && cy >= card_access_y - 14 && cy < card_access_y + 6;
            int on_app = card_app_y >= 0 && cy >= card_app_y - 14 && cy < card_app_y + 6;
            if (on_acc || on_app) {
                menu_target = inspected; menu_x0 = ev->button.x - 300; menu_y0 = ev->button.y + 8;
                if (menu_x0 < 0) menu_x0 = 0;
                if (on_acc) perm_begin(inspected); else ow_begin(inspected);
            }
            button = 0; dirty = 1;
            return 1;
        }
        desk_card_close();
        {                                            /* what's under it now: a menu just closed may have hidden it */
            float e[3];
            mouse_x = ev->button.x; mouse_y = ev->button.y; mouse_in = 1;
            desk_pick(desk_vp(e));
        }
        dpress_spec = dspec_hover != NONE && ev->button.button == SDL_BUTTON_LEFT ? (int)(dspec_hover - DESK_IDS) : -1;
        return 0;                                    /* the rest as on the map: what was pressed, where */
    case SDL_MOUSEMOTION: {
        if (menu_open) return 0;
        mouse_x = ev->motion.x; mouse_y = ev->motion.y; mouse_in = 1;
        int slack = press_ctrl ? 10 : 4;
        if (button && (abs(mouse_x - down_x) > slack || abs(mouse_y - down_y) > slack)) dragging = 1;
        if (dragging && button == SDL_BUTTON_LEFT && pressed_on != NONE) {
            if (!is_sel(pressed_on)) { if (!press_ctrl) sel_clear(); sel_add(pressed_on); }
            if (dspec_sel >= 0) desk_pick_spec(-1);
            carrying = pressed_on;
            carry_check();
        } else if (dragging && button == SDL_BUTTON_LEFT && dpress_spec < 0) {
            if (!band_on) {
                band_on = 1; band_x0 = down_x; band_y0 = down_y;
                nband_keep = 0;
                if (press_ctrl && nsel) { band_keep = realloc(band_keep, nsel * sizeof *band_keep); memcpy(band_keep, sel, nsel * sizeof *sel); nband_keep = nsel; }
                if (dspec_sel >= 0) desk_pick_spec(-1);
            }
            desk_band_update();
        }
        need_pick = 1; dirty = 1;
        return 1;
    }
    case SDL_MOUSEBUTTONUP: {
        if (!button) return 1;
        if (ext_drag) return 0;                      /* let go over another program: as on the map */
        int x = ev->button.x, y = ev->button.y;
        if (carrying != NONE) {
            desk_carry_drop(x - down_x, y - down_y);
            carrying = NONE;
        } else if (band_on) {
            band_on = 0;
        } else if (!dragging && ev->button.button == SDL_BUTTON_LEFT) {
            int twice = ev->button.clicks == 2;        /* a third click doesn't open it again */
            if (hover != NONE) {
                if (twice && !press_ctrl && !press_shift) { sel_clear(); sel_add(hover); desk_open(hover); }
                else if (press_ctrl || press_shift) { if (is_sel(hover)) sel_toggle(hover); else sel_add(hover); }
                else { sel_clear(); sel_add(hover); }
                if (dspec_sel >= 0) desk_pick_spec(-1);
            } else if (dspec_hover != NONE) {
                sel_clear();
                desk_pick_spec((int)(dspec_hover - DESK_IDS));
                if (twice) desk_open_special(dspec_sel);
            } else { sel_clear(); desk_pick_spec(-1); }
        }
        if (!dragging && ev->button.button == SDL_BUTTON_RIGHT) {
            if (hover != NONE) {
                if (!is_sel(hover)) { sel_clear(); sel_add(hover); }
                if (dspec_sel >= 0) desk_pick_spec(-1);
                desk_item_menu(hover, x, y);
            } else if (dspec_hover != NONE) {
                sel_clear();
                desk_pick_spec((int)(dspec_hover - DESK_IDS));
                desk_special_menu(dspec_sel, x, y);
            } else desk_ground_menu(x, y);
        }
        pressed_on = NONE; dpress_spec = -1;
        dirty = 1; need_pick = 1;
        button = 0; dragging = 0;
        return 1;
    }
    case SDL_MOUSEWHEEL:
        if (SDL_GetModState() & KMOD_CTRL) desk_scale(ev->wheel.y > 0 ? 1.15f : 1 / 1.15f);
        return 1;
    case SDL_DROPCOMPLETE: {                         /* from another program */
        dropping = 0; dirty = 1;
        if (!ndrops) return 1;
        uint32_t on = desk_drop_on();
        int move = xshare_shift();
        if (on == NONE) {                            /* onto the desktop: they stand where they were dropped */
            char dp[PATH_MAX];
            int placed_n = 0;
            for (int k = 0; k < ndrops && !tree_path(&tree, 0, dp, sizeof dp); k++) {
                const char *b = strrchr(drops[k], '/');
                b = b ? b + 1 : drops[k];
                char *there = g_build_filename(dp, b, NULL);
                struct stat st;
                int taken = !safe_lstat(there, &st);      /* the name's taken: the copy gets another, and that icon stays put */
                g_free(there);
                if (!taken) desk_pos_set(b, 0, mouse_x, (int)(mouse_y + placed_n++ * dch));
            }
            desk_pos_save();
            /* copied, as in Atlas's windows (Shift moves): the program it came from may not want to lose it */
        }
        desk_drop_paths(on, drops, ndrops, on == NONE || on < tree.count ? move : (move ? 1 : -1));
        for (int k = 0; k < ndrops; k++) free(drops[k]);
        ndrops = 0;
        return 1;
    }
    case SDL_TEXTINPUT:
        if (menu_open || editing) return 0;
        desk_typeahead(ev->text.text);
        dirty = 1;
        return 1;
    case SDL_KEYDOWN: {
        SDL_Keycode k = ev->key.keysym.sym;
        int ctrl = (ev->key.keysym.mod & KMOD_CTRL) != 0, shift = (ev->key.keysym.mod & KMOD_SHIFT) != 0;
        if (ext_drag || confirm || menu_open || editing || ow_mode) return 0;
        if (ops_copying()) { XferState xs; xfer_state(&xs); if (xs.asking) return 0; }
        dirty = 1;
        if (k == SDLK_ESCAPE) {
            if (carrying != NONE) { carrying = NONE; pressed_on = NONE; dragging = 0; }
            else if (dcard != NONE) desk_card_close();
            else { sel_clear(); desk_pick_spec(-1); }
            return 1;
        }
        if (ctrl && (k == SDLK_z || k == SDLK_y)) return 0;   /* undo, redo: Atlas's own */
        if (ctrl && (k == SDLK_c || k == SDLK_x)) { if (nsel) do_copy(NONE, k == SDLK_x); return 1; }
        if (ctrl && k == SDLK_v) { do_paste(0); return 1; }
        if (ctrl && k == SDLK_a) { sel_clear(); desk_pick_spec(-1); for (int j = 0; j < nditem; j++) if (ditem[j].id < DESK_IDS) sel_add(ditem[j].id); return 1; }
        if (ctrl && shift && k == SDLK_n) { dmenu_x = mouse_x; dmenu_y = mouse_y; do_new_folder(0); return 1; }
        if (ctrl && k == SDLK_h) { show_hidden = !show_hidden; desk_arrange()->hidden = show_hidden; desk_pos_save(); relayout_soon(); return 1; }
        if (ctrl && (k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_KP_PLUS)) { desk_scale(1.15f); return 1; }
        if (ctrl && (k == SDLK_MINUS || k == SDLK_KP_MINUS)) { desk_scale(1 / 1.15f); return 1; }
        if (ctrl && k == SDLK_0) { desk_scale(1.0f / desk_arrange()->scale); return 1; }
        if (k == SDLK_DELETE && shift) { if (nsel) ask_purge_any(NONE); return 1; }
        if (k == SDLK_DELETE) { if (nsel) do_trash(NONE); return 1; }
        if (k == SDLK_F2) { if (nsel) do_rename(NONE); return 1; }
        if (k == SDLK_F5) { ops_resync(0); for (uint32_t d = 0; d < scene.ndirs; d++) ops_resync(scene.dirs[d]); relayout_soon(); say("Refreshed"); return 1; }
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) { desk_open_selection(); return 1; }
        if (k == SDLK_LEFT || k == SDLK_RIGHT || k == SDLK_UP || k == SDLK_DOWN) {
            desk_arrow(k == SDLK_LEFT ? -1 : k == SDLK_RIGHT ? 1 : 0, k == SDLK_UP ? -1 : k == SDLK_DOWN ? 1 : 0, shift);
            return 1;
        }
        if (k == SDLK_APPLICATION || (shift && k == SDLK_F10)) {   /* the menu key: the menu for what's picked */
            DItem *it = dspec_sel >= 0 ? desk_item(DESK_IDS + (uint32_t)dspec_sel) : nsel ? desk_item(sel[nsel - 1]) : NULL;
            if (!it) desk_ground_menu(mouse_x, mouse_y);
            else if (it->id >= DESK_IDS) desk_special_menu(dspec_sel, (int)it->cx, (int)it->ly);
            else desk_item_menu(it->id, (int)it->cx, (int)it->ly);
            return 1;
        }
        if (ctrl || (ev->key.keysym.mod & KMOD_ALT) || k >= 128 || k <= ' ') key_gap(&ev->key.keysym);   /* letters: picking by name */
        return 1;                                    /* nothing else: the desktop doesn't fly or quit */
    }
    }
    return 0;
}

/* a name was just made on the desktop: it stands where the menu was asked for */
void desk_made(uint32_t id)
{
    if (!desk_mode || id == NONE || tree.n[id].parent != 0) return;
    desk_pos_set(tree_name(&tree, id), desk_ino(id), dmenu_x, dmenu_y);
    desk_pos_save();
    desk_mark_moved(tree_name(&tree, id));
    sel_clear(); sel_add(id); desk_pick_spec(-1);   /* the new one is the one you are working on */
}

/* carrying: where it would go */
static void desk_carry_words(void)
{
    if (carrying == NONE || ext_drag) return;
    uint32_t on = desk_drop_on();
    if (on == NONE) return;                          /* to a new spot: the block shows where */
    int n;
    targets_for(carrying, &n);
    char what[PATH_MAX], line[PATH_MAX + 64];
    if (n > 1) snprintf(what, sizeof what, "%d items", n); else snprintf(what, sizeof what, "%s", desk_label(carrying));
    if (on >= DESK_IDS) {
        DSpecial *s = &dspec[on - DESK_IDS];
        if (s->kind == DS_TRASH) snprintf(line, sizeof line, "Move %s to the Trash", what);
        else snprintf(line, sizeof line, "%s %s to %s   (Ctrl: copy, Shift: move)", "Send", what, s->label);
    } else if (desk_is_launcher(on)) snprintf(line, sizeof line, "Open %s with %s", what, desk_label(on));
    else snprintf(line, sizeof line, "Move %s into %s   (Ctrl: copy)", what, desk_label(on));
    float w = text_width(14, line), x = mouse_x + 18, y = mouse_y + 10;
    if (x + w + 16 > win_w) x = win_w - w - 16;
    text_rect(x - 8, y, w + 16, 26, PANEL);
    text_draw(x, y + 18, 14, line, PINK);
}

/* while carrying onto the desktop itself: a ghost of each block at its new spot */
static void desk_carry_ghost(void)
{
    if (carrying == NONE || ext_drag || desk_drop_on() != NONE) return;
    int n;
    uint32_t *t = targets_for(carrying, &n);
    int dx = mouse_x - down_x, dy = mouse_y - down_y;
    for (int k = 0; k < n && k < 64; k++) {
        DItem *it = desk_item(t[k]);
        if (!it) continue;
        float x0 = it->x0 + dx, y0 = it->y0 + dy, w = it->x1 - it->x0, h = it->ly - it->y0;
        text_rect(x0, y0, w, h, (const uint8_t[4]){LC(LK_ACCENT2), 40});
        text_rect(x0, y0, w, 1, PINK); text_rect(x0, y0 + h - 1, w, 1, PINK);
        text_rect(x0, y0, 1, h, PINK); text_rect(x0 + w - 1, y0, 1, h, PINK);
    }
}

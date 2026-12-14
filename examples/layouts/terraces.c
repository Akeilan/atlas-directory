/* Terraces: an example Atlas layout, the one docs/making-a-layout.md walks
 * through. Small on purpose: everything a layout must do, nothing more.
 *
 * Each top folder (the start folder, each drive) stands at the front. Its
 * subfolders stand in a terrace behind it, theirs in the terrace behind that,
 * and so on, each folder centred over its own. A folder's files stand on its
 * platform in a square, front-left first. The drives stand side by side, the
 * computer in front of them; the network's places float above, beamed to it.
 *
 * Build it, and put it where Atlas looks for layouts:
 *     make layouts/terraces.so
 *     mkdir -p ~/.local/lib/atlas/layouts && cp layouts/terraces.so ~/.local/lib/atlas/layouts/
 * then right-click the ground: Layout… → Terraces.
 *
 * Not done here, that City does: arranging a platform by date or by type
 * (t->n[dir].order), folders dragged to a spot of their own (has_spot), and
 * keeping roads from crossing. Coordinates: x across, z towards you (the front
 * is +z), y up; sizes in metres, more or less. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/atlas_layout.h"

static const AtlasHost *H;          /* what Atlas offers: names, types, the look's colours */

#define ROW_GAP    4.0f             /* from a folder's back edge to its subfolders' front edges */
#define SIB_GAP    1.5f             /* between folders side by side */
#define CELL_GAP   0.35f            /* between files on a platform */
#define MARGIN     0.6f             /* round the files, on a platform */
#define PART_GAP   5.0f             /* between a drive's partitions */
#define ISLAND_GAP 12.0f            /* between drives */
#define LINE_Y     0.12f            /* roads lie just above the ground */
#define GROUND_Y   -0.5f            /* a drive's island rises a little out of the ground */

/* ---- small helpers ---------------------------------------------------------------- */

static int shown(const Node *n, int show_hidden) { return show_hidden || !n->hidden; }

/* sizes on a curve: every 1000x more data, about one block width more */
static float foot(const Node *f) { return f->ghost ? 1.0f : 0.45f + 0.32f * log10f(1.0f + (float)f->size / 1000.0f); }
static float height(const Node *f) { return 0.25f + 0.06f * log10f(1.0f + (float)f->size); }

/* The Scene's arrays are Atlas's, kept between calls: grow them with realloc. */
static void grow(void **p, uint32_t *cap, uint32_t need, size_t sz)
{
    if (need <= *cap) return;
    while (*cap < need) *cap = *cap ? *cap * 2 : 1024;
    *p = realloc(*p, *cap * sz);
}

static void box(Scene *s, float x, float y, float z, float w, float h, float d, const uint8_t rgb[3], uint8_t a, uint32_t id)
{
    grow((void **)&s->boxes, &s->cap_boxes, s->nboxes + 1, sizeof(Box));
    s->boxes[s->nboxes++] = (Box){x, y, z, w, h, d, rgb[0], rgb[1], rgb[2], a, id, 0, 0};
}

static void road(Scene *s, float y, float x0, float z0, float x1, float z1)
{
    grow((void **)&s->lines, &s->cap_lines, s->nlines + 2, sizeof(Vec3));
    s->lines[s->nlines++] = (Vec3){x0, y + LINE_Y, z0};
    s->lines[s->nlines++] = (Vec3){x1, y + LINE_Y, z1};
}

static void beam(Scene *s, int offline, Vec3 a, Vec3 b)
{
    Vec3 **v = offline ? &s->dbeams : &s->beams;
    uint32_t *n = offline ? &s->ndbeams : &s->nbeams, *cap = offline ? &s->cap_dbeams : &s->cap_beams;
    grow((void **)v, cap, *n + 2, sizeof(Vec3));
    (*v)[(*n)++] = a;
    (*v)[(*n)++] = b;
}

/* ---- a folder's files, in the order they stand ------------------------------------ */

static uint32_t *fl;
static uint32_t cap_fl;

static uint32_t *terraces_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n)
{
    uint32_t k = 0;
    for (uint32_t c = t->n[dir].first; c != NONE; c = t->n[c].next) {   /* the tree keeps them by name */
        if (t->n[c].kind == K_DIR || !shown(&t->n[c], show_hidden)) continue;
        grow((void **)&fl, &cap_fl, k + 1, sizeof *fl);
        fl[k++] = c;
    }
    *n = k;
    return fl;
}

/* ---- pass 1: how big each folder is, and how wide with all that's open under it ---- */

static int open_kids(const Node *n) { return !n->collapsed; }   /* a closed folder's subfolders aren't drawn */

static void measure(Tree *t, uint32_t i, int show_hidden)
{
    Node *n = &t->n[i];
    uint32_t nf, *f = terraces_files(t, i, show_hidden, &nf);
    float cell = 0;
    for (uint32_t k = 0; k < nf; k++) if (foot(&t->n[f[k]]) > cell) cell = foot(&t->n[f[k]]);
    cell += CELL_GAP;
    int cols = nf ? (int)ceilf(sqrtf((float)nf)) : 0, rows = cols ? ((int)nf + cols - 1) / cols : 0;
    n->w = fmaxf(2.0f, cols * cell + 2 * MARGIN);
    n->d = fmaxf(2.0f, rows * cell + 2 * MARGIN);
    n->h = PLATFORM_H;
    n->area = n->w * n->d;
    float kids = 0;
    int nk = 0;
    if (open_kids(n))
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
            Node *k = &t->n[c];
            if (k->kind != K_DIR || !shown(k, show_hidden)) continue;
            measure(t, c, show_hidden);
            kids += k->span + (nk++ ? SIB_GAP : 0);
            n->area += k->area;
        }
    n->span = fmaxf(n->w, kids);       /* Atlas reads span: how wide the folder is, with what's open under it */
}

/* ---- pass 2: put each folder, its files and its roads where they go --------------- */

static void place(Tree *t, Scene *s, uint32_t i, float left, float front, int show_hidden)
{
    Node *n = &t->n[i];
    float y = node_y(n);                               /* on the ground, or up in the sky for the network */
    n->x = left + n->span / 2;
    n->z = front - n->d / 2;
    n->arm = 0;                                        /* everything stands in arm 0's frame, see build */
    n->ox = n->oz = 0;
    uint8_t rgb[3];
    H->kind_colour(n, rgb);                            /* a folder's colour, from the look */
    box(s, n->x, y, n->z, n->w, PLATFORM_H, n->d, rgb, 128, i);
    grow((void **)&s->dirs, &s->cap_dirs, s->ndirs + 1, sizeof *s->dirs);
    s->dirs[s->ndirs++] = i;                           /* so Atlas puts its name on it */

    /* its files: rows of `cols` from the front-left corner, going back */
    uint32_t nf, *f = terraces_files(t, i, show_hidden, &nf);
    float cell = 0;
    for (uint32_t k = 0; k < nf; k++) if (foot(&t->n[f[k]]) > cell) cell = foot(&t->n[f[k]]);
    cell += CELL_GAP;
    int cols = nf ? (int)ceilf(sqrtf((float)nf)) : 1;
    for (uint32_t k = 0; k < nf; k++) {
        Node *fn = &t->n[f[k]];
        fn->w = fn->d = foot(fn);
        fn->h = height(fn);
        fn->x = n->x - n->w / 2 + MARGIN + cell * ((float)(k % cols) + 0.5f);
        fn->z = n->z + n->d / 2 - MARGIN - cell * ((float)(k / cols) + 0.5f);
        fn->arm = 0;
        H->kind_colour(fn, rgb);
        box(s, fn->x, y + PLATFORM_H, fn->z, fn->w, fn->h, fn->d, rgb, 255, f[k]);
    }

    if (!open_kids(n)) return;
    /* its subfolders: one terrace further back, centred under it as a group */
    float kids = 0;
    int nk = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next)
        if (t->n[c].kind == K_DIR && shown(&t->n[c], show_hidden)) kids += t->n[c].span + (nk++ ? SIB_GAP : 0);
    float x = left + (n->span - kids) / 2, back = n->z - n->d / 2, kfront = back - ROW_GAP, mid = back - ROW_GAP / 2;
    if (nk) road(s, y, n->x, back, n->x, mid);         /* a road back from it... */
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *k = &t->n[c];
        if (k->kind != K_DIR || !shown(k, show_hidden)) continue;
        place(t, s, c, x, kfront, show_hidden);
        road(s, y, n->x, mid, k->x, mid);              /* ...across... */
        road(s, y, k->x, mid, k->x, kfront);           /* ...and up to each subfolder's front */
        x += k->span + SIB_GAP;
    }
}

/* ---- a drive's island: the ground under its bases, a gauge, the eject button ------ */

static void dress_island(Scene *s, Island *is, int k)
{
    const uint8_t *ink = H->colour(is->offline ? LK_DRIVE_OFFLINE : LK_DRIVE), *alert = H->colour(LK_ALERT);
    float y = is->sky ? SKY_Y : 0, front = 0;
    is->x0 = 1e30f; is->x1 = -1e30f;
    for (int p = 0; p < is->nparts; p++) {
        float x = is->base_x[p], w = is->base_w[p], d = is->base_d[p];
        is->x0 = fminf(is->x0, x - w / 2);
        is->x1 = fmaxf(is->x1, x + w / 2);
        front = fmaxf(front, d / 2);
        if (is->full[p] >= 0) {                        /* how full it is: Atlas works out full[], we draw it */
            float f = fminf(is->full[p], 1), gz = d / 2 + 1.25f;
            box(s, x, y, gz, w, 0.1f, 0.6f, ink, 250, DRV_ID(k, p, DW_GAUGE));
            if (f > 0.004f) box(s, x - w / 2 + w * f / 2, y, gz, w * f, 0.18f, 0.6f, f > 0.9f ? alert : ink, 255, DRV_ID(k, p, DW_GAUGE));
        }
        float cy = y + (is->root[p] != NONE ? PLATFORM_H : 0.02f), cx = x + w / 2 - 0.7f;
        if (is->eject == p) {                          /* clicking a box with this id ejects the drive */
            box(s, cx, cy, d / 2 - 0.7f, 0.95f, 0.22f, 0.95f, ink, 255, DRV_ID(k, p, DW_EJECT));
            cx -= 1.2f;
        }
        if (is->mark[p]) box(s, cx, cy, d / 2 - 0.7f, 0.95f, 0.22f, 0.95f, ink, 255, DRV_ID(k, p, is->mark[p]));
    }
    is->x0 -= 1.6f; is->x1 += 1.6f;
    is->z1 = front + 3.3f;                             /* room for the gauge and the drive's name */
    is->z0 = -front - 1.2f;
    is->road_z = is->z1 + 1.0f;
    is->arm = 0;
    is->sky_dz = 0;
    is->sky_bx = (is->x0 + is->x1) / 2;
    box(s, (is->x0 + is->x1) / 2, y + GROUND_Y, (is->z0 + is->z1) / 2, is->x1 - is->x0, -GROUND_Y + 0.02f,
        is->z1 - is->z0, ink, 251, DRV_ID(k, SLAB_PART, DW_SLAB));
}

/* ---- everything ---------------------------------------------------------------- */

static void terraces_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl)
{
    s->nboxes = s->nlines = s->nbeams = s->ndbeams = s->ndirs = s->ngroups = 0;
    memset(s->arm, 0, sizeof s->arm);
    /* One arm, facing the way the camera starts: world x = x, world z = z. City
     * uses four, one per side of the computer; Atlas turns the camera to face
     * the arm (yaw) of whatever it flies to. */
    s->arm[0] = (Arm){.ox = 0, .oz = 0, .fx = 0, .fz = -1, .rx = 1, .rz = 0, .yaw = 0, .used = 1};
    if (!t->count) return;

    float cursor = 0;
    for (int k = 0; k < (nisl ? nisl : 1); k++) {
        Island *is = nisl ? &isl[k] : NULL;
        int nparts = is ? is->nparts : 1;
        for (int p = 0; p < nparts; p++) {
            /* island 0 is the start folder's (node 0); the others' bases are their
             * partitions, a root folder each when mounted */
            uint32_t r = k == 0 ? 0 : is->root[p];
            float x, w, d;
            if (r != NONE && r < t->count && (k == 0 || t->n[r].island)) {
                measure(t, r, show_hidden);
                place(t, s, r, cursor, t->n[r].d / 2, show_hidden);   /* its middle at z = 0 */
                x = t->n[r].x; w = t->n[r].w; d = t->n[r].d;
                cursor += t->n[r].span + PART_GAP;
            } else {                                   /* not mounted: an empty base to click */
                w = d = 3.4f;
                x = cursor + w / 2;
                box(s, x, is->sky ? SKY_Y : 0, 0, w, PLATFORM_H, d, H->colour(LK_DRIVE_OFFLINE), 252, DRV_ID(k, p, DW_BASE));
                cursor += w + PART_GAP;
            }
            if (is) { is->part_x[p] = is->base_x[p] = x; is->base_w[p] = w; is->base_d[p] = d; }
        }
        if (is) dress_island(s, is, k);
        cursor += ISLAND_GAP - PART_GAP;
    }

    /* the extent of it all, from the boxes: Atlas fits the view to it */
    s->minx = s->minz = 1e30f; s->maxx = s->maxz = -1e30f;
    for (uint32_t b = 0; b < s->nboxes; b++) {
        const Box *q = &s->boxes[b];
        s->minx = fminf(s->minx, q->x - q->w / 2); s->maxx = fmaxf(s->maxx, q->x + q->w / 2);
        s->minz = fminf(s->minz, q->z - q->d / 2); s->maxz = fmaxf(s->maxz, q->z + q->d / 2);
    }

    /* the computer, in front of the middle, a road to each drive on the ground
     * and a beam up to each place on the network */
    s->hubx = (s->minx + s->maxx) / 2;
    s->hubz = s->maxz + 6;
    s->arm[0].lo = s->minx; s->arm[0].hi = s->maxx; s->arm[0].front = s->maxz + 2;
    box(s, s->hubx, 0, s->hubz, 6.0f, 0.3f, 4.0f, H->colour(LK_HUB_DESK), 128, HUB_ID);
    box(s, s->hubx, 0.3f, s->hubz - 0.8f, 3.4f, 2.4f, 0.4f, H->colour(LK_DRIVE), 255, HUB_ID);
    for (int k = 0; k < nisl; k++) {
        Island *is = &isl[k];
        float cx = (is->x0 + is->x1) / 2;
        if (is->sky) beam(s, is->offline, (Vec3){s->hubx, 2.7f, s->hubz - 0.8f}, (Vec3){cx, SKY_Y, is->z1});
        else {
            road(s, 0, cx, is->z1, cx, s->hubz - 3);
            road(s, 0, cx, s->hubz - 3, s->hubx, s->hubz - 3);
        }
    }
    s->maxz = s->hubz + 2;
}

/* ---- search results: on a base of their own, left of everything ------------------ */

static void terraces_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base)
{
    if (!n || !t->count) return;
    int cols = (int)ceilf(sqrtf((float)n));
    float cell = 2.2f;
    base->w = cols * cell + 2; base->d = (float)((n + cols - 1) / cols) * cell + 2; base->h = PLATFORM_H;
    base->x = s->minx - 6 - base->w / 2;
    base->z = 0;
    box(s, base->x, 0, base->z, base->w, PLATFORM_H, base->d, H->colour(LK_ALERT), 128, SEARCH_BASE);
    for (uint32_t k = 0; k < n; k++) {
        Node *r = &t->n[ids[k]];
        int dir = r->kind == K_DIR;
        Spot *sp = &spots[k];
        sp->w = sp->d = dir ? 1.6f : foot(r);
        sp->h = dir ? PLATFORM_H : height(r);
        sp->x = base->x - base->w / 2 + 1 + cell * ((float)(k % cols) + 0.5f);
        sp->z = base->z + base->d / 2 - 1 - cell * ((float)(k / cols) + 0.5f);
        uint8_t rgb[3];
        H->kind_colour(r, rgb);
        box(s, sp->x, PLATFORM_H, sp->z, sp->w, sp->h, sp->d, rgb, dir ? 128 : 255, ids[k]);
    }
    s->minx = fminf(s->minx, base->x - base->w / 2);
}

/* ---- the layout, to Atlas -------------------------------------------------------- */

static const AtlasLayout TERRACES = {
    ATLAS_LAYOUT_VERSION, "terraces", "Terraces",
    "Each folder's subfolders in a terrace behind it (an example layout)",
    terraces_build, terraces_search, terraces_files, NULL,   /* way: NULL, Atlas finds City's */
};

__attribute__((visibility("default"))) const AtlasLayout *atlas_layout_v1(const AtlasHost *host);
__attribute__((visibility("default"))) const AtlasLayout *atlas_layout_v1(const AtlasHost *host)
{
    if (!host || host->version != ATLAS_LAYOUT_VERSION || host->node_size != sizeof(Node) || host->tree_size != sizeof(Tree)
        || host->scene_size != sizeof(Scene) || host->island_size != sizeof(Island) || host->box_size != sizeof(Box))
        return NULL;                                   /* built for another Atlas: it says so, and uses City */
    H = host;
    return &TERRACES;
}

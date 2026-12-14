/* Radial: a test layout for Atlas, a radial tree with the computer in the middle.
 *
 * The places (each drive's partitions, each place on the network) stand on a
 * ring round the computer, a road out to each. Each place's folders stand on
 * the rings beyond it: a folder's subfolders on the next ring out, and so on.
 * Each place and folder has a wedge of the circle, as wide as what's open under
 * it needs, and its subfolders share that wedge, so no two roads ever cross. A
 * road runs out from a folder to a ring of its own, halfway to the next, round
 * that ring, and out to each subfolder. The start folder's place is at the
 * back, facing you across the computer.
 *
 * A folder's files stand on its platform in a square, as in Terraces. The
 * network's places float above their wedge, beamed to the computer.
 *
 * Build it, and put it where Atlas looks for layouts:
 *     make layouts/radial.so
 *     mkdir -p ~/.local/lib/atlas/layouts && cp layouts/radial.so ~/.local/lib/atlas/layouts/
 * then right-click the ground: Layout… → Radial.
 *
 * Not done here: arranging a platform by date or by type, and folders dragged
 * to a spot of their own. Copies and moves still take City's way to the
 * computer (Atlas works that out, not the layout). Coordinates: x across, z
 * towards you (the front is +z), y up. Angles: 0 at the back (-z), going round
 * to the right. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/atlas_layout.h"

static const AtlasHost *H;

#define RING_GAP   4.0f             /* between one ring's folders and the next's, at the least */
#define SIB_GAP    1.5f             /* between folders side by side on a ring */
#define CELL_GAP   0.35f            /* between files on a platform */
#define MARGIN     0.6f             /* round the files, on a platform */
#define LINE_Y     0.12f            /* roads lie just above the ground */
#define GROUND_Y   -0.5f            /* a drive's island rises a little out of the ground */
#define ARC_STEP   0.08f            /* a road round a ring, in pieces this many radians long */
#define MAX_DEPTH  256

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define TAU ((float)(2 * M_PI))

static int shown(const Node *n, int show_hidden) { return show_hidden || !n->hidden; }
static int is_dir(const Tree *t, uint32_t c, int show_hidden) { return t->n[c].kind == K_DIR && shown(&t->n[c], show_hidden); }

static float foot(const Node *f) { return f->ghost ? 1.0f : 0.45f + 0.32f * log10f(1.0f + (float)f->size / 1000.0f); }
static float height(const Node *f) { return 0.25f + 0.06f * log10f(1.0f + (float)f->size); }

static void grow(void **p, uint32_t *cap, uint32_t need, size_t sz)
{
    if (need <= *cap) return;
    while (*cap < need) *cap = *cap ? *cap * 2 : 1024;
    *p = realloc(*p, *cap * sz);
}

static void box(Scene *s, float x, float y, float z, float w, float h, float d, const uint8_t rgb[3], uint8_t a, uint32_t id)
{
    grow((void **)&s->boxes, &s->cap_boxes, s->nboxes + 1, sizeof(Box));
    s->boxes[s->nboxes++] = (Box){x, y, z, w, h, d, rgb[0], rgb[1], rgb[2], a, id};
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

static uint32_t *radial_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n)
{
    uint32_t k = 0;
    for (uint32_t c = t->n[dir].first; c != NONE; c = t->n[c].next) {
        if (t->n[c].kind == K_DIR || !shown(&t->n[c], show_hidden)) continue;
        grow((void **)&fl, &cap_fl, k + 1, sizeof *fl);
        fl[k++] = c;
    }
    *n = k;
    return fl;
}

/* ---- per folder: its wedge of the circle ------------------------------------------ */

static float *weight, *phi, *wedge;  /* by node: how much of the ring it needs, its angle, its wedge */
static uint32_t cap_w;
static float ring[MAX_DEPTH + 2];    /* each ring's radius, for the circle being laid out */
static float widest[MAX_DEPTH + 2];  /* the widest folder on each ring (its diagonal) */
static float need[MAX_DEPTH + 2];    /* the radius each ring needs for its folders to fit their wedges */
static int deepest;

static float diag(const Node *n) { return sqrtf(n->w * n->w + n->d * n->d); }

/* pass 1: each folder's platform, and how much of its ring it and what's under it need */
static void measure(Tree *t, uint32_t i, int depth, int show_hidden)
{
    Node *n = &t->n[i];
    uint32_t nf, *f = radial_files(t, i, show_hidden, &nf);
    float cell = 0;
    for (uint32_t k = 0; k < nf; k++) if (foot(&t->n[f[k]]) > cell) cell = foot(&t->n[f[k]]);
    cell += CELL_GAP;
    int cols = nf ? (int)ceilf(sqrtf((float)nf)) : 0, rows = cols ? ((int)nf + cols - 1) / cols : 0;
    n->w = fmaxf(2.0f, cols * cell + 2 * MARGIN);
    n->d = fmaxf(2.0f, rows * cell + 2 * MARGIN);
    n->h = PLATFORM_H;
    n->area = n->w * n->d;
    if (depth > deepest) deepest = depth;
    if (diag(n) > widest[depth]) widest[depth] = diag(n);
    float kids = 0;
    if (!n->collapsed && depth < MAX_DEPTH)
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
            if (!is_dir(t, c, show_hidden)) continue;
            measure(t, c, depth + 1, show_hidden);
            kids += weight[c];
            n->area += t->n[c].area;
        }
    weight[i] = fmaxf(diag(n) + SIB_GAP, kids);
}

/* pass 2: each folder's angle, its subfolders sharing its wedge by what they need */
static void share(Tree *t, uint32_t i, float a0, float a1, int depth, int show_hidden)
{
    phi[i] = (a0 + a1) / 2;
    wedge[i] = a1 - a0;
    if (depth > 0) {                                   /* the ring must be big enough for it to fit its wedge */
        float r = (diag(&t->n[i]) + SIB_GAP) / fmaxf(wedge[i], 1e-4f);
        if (wedge[i] < (float)M_PI) r = fmaxf(r, (diag(&t->n[i]) / 2 + SIB_GAP / 2) / sinf(wedge[i] / 2));
        if (r > need[depth]) need[depth] = r;
    }
    if (t->n[i].collapsed || depth >= MAX_DEPTH) return;
    float total = 0;
    for (uint32_t c = t->n[i].first; c != NONE; c = t->n[c].next)
        if (is_dir(t, c, show_hidden)) total += weight[c];
    if (total <= 0) return;
    float a = a0;
    for (uint32_t c = t->n[i].first; c != NONE; c = t->n[c].next) {
        if (!is_dir(t, c, show_hidden)) continue;
        float b = a + (a1 - a0) * weight[c] / total;
        share(t, c, a, b, depth + 1, show_hidden);
        a = b;
    }
}

/* where a ray from a box's middle, at angle a, leaves the box */
static float edge(const Node *n, float a)
{
    float sx = fabsf(sinf(a)), cz = fabsf(cosf(a));
    float tx = sx > 1e-5f ? n->w / 2 / sx : 1e30f, tz = cz > 1e-5f ? n->d / 2 / cz : 1e30f;
    return fminf(tx, tz);
}

/* pass 3: put each folder, its files and its roads where they go. (cx, cz) is
 * the circle's middle. Returns how far out the folder's subtree reaches. */
static float place(Tree *t, Scene *s, uint32_t i, float cx, float cz, int depth, int show_hidden)
{
    Node *n = &t->n[i];
    float y = node_y(n), r = ring[depth];
    n->x = cx + r * sinf(phi[i]);
    n->z = cz - r * cosf(phi[i]);
    n->arm = 0;
    n->ox = n->oz = 0;
    uint8_t rgb[3];
    H->kind_colour(n, rgb);
    box(s, n->x, y, n->z, n->w, PLATFORM_H, n->d, rgb, 128, i);
    grow((void **)&s->dirs, &s->cap_dirs, s->ndirs + 1, sizeof *s->dirs);
    s->dirs[s->ndirs++] = i;

    uint32_t nf, *f = radial_files(t, i, show_hidden, &nf);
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

    float reach = r + diag(n) / 2;
    float lo = 1e30f, hi = -1e30f;
    int nk = 0;
    if (!n->collapsed && depth < MAX_DEPTH)
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
            if (!is_dir(t, c, show_hidden)) continue;
            reach = fmaxf(reach, place(t, s, c, cx, cz, depth + 1, show_hidden));
            lo = fminf(lo, phi[c]); hi = fmaxf(hi, phi[c]);
            nk++;
        }
    /* how wide it is with what's open under it: its wedge at the furthest ring */
    n->span = fmaxf(n->w, depth ? fminf(2 * reach, wedge[i] * reach) : 2 * reach);
    if (!nk) return reach;

    float rk = ring[depth + 1];
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        if (!is_dir(t, c, show_hidden) || n->collapsed) continue;
        Node *k = &t->n[c];
        float a = phi[c], s0 = depth ? (r + rk) / 2 : edge(n, a), s1 = rk - edge(k, a + (float)M_PI);
        road(s, y, cx + s0 * sinf(a), cz - s0 * cosf(a), cx + s1 * sinf(a), cz - s1 * cosf(a));
    }
    if (!depth) return reach;                          /* from the middle: straight out to each */
    /* out to its own ring, halfway to the next, and round it */
    float rm = (r + rk) / 2, a = phi[i], e = edge(n, a);
    road(s, y, n->x + e * sinf(a), n->z - e * cosf(a), cx + rm * sinf(a), cz - rm * cosf(a));
    lo = fminf(lo, a); hi = fmaxf(hi, a);
    int steps = (int)ceilf((hi - lo) / ARC_STEP);
    for (int k = 0; k < steps; k++) {
        float b0 = lo + (hi - lo) * k / steps, b1 = lo + (hi - lo) * (k + 1) / steps;
        road(s, y, cx + rm * sinf(b0), cz - rm * cosf(b0), cx + rm * sinf(b1), cz - rm * cosf(b1));
    }
    return reach;
}

/* ---- the places round the computer: each drive's partition, each network place -- */

#define MAX_PLACES 64
typedef struct {
    int      isl, part;
    uint32_t root;                   /* its folder, or NONE: a base to click to mount it */
    float    w, d;                   /* its base */
    float    pad;                    /* how much of the ring it needs: its island, gauge and name */
    float    weight, phi, wedge;
    float    x, z;                   /* where its base stands */
} Place;
static Place pl[MAX_PLACES];
static int npl;

/* its island round its base: the gauge and name go in front of it */
static float island_diag(float w, float d) { return hypotf(w + 3.2f, d + 4.5f) + 1.0f; }

/* where a ray from the middle, going (dx, dz), first meets a rectangle */
static float ray_rect(float dx, float dz, float x0, float x1, float z0, float z1)
{
    float tn = 0, tf = 1e30f;
    float o[2] = {0, 0}, v[2] = {dx, dz}, lo[2] = {x0, z0}, hi[2] = {x1, z1};
    for (int a = 0; a < 2; a++) {
        if (fabsf(v[a]) < 1e-6f) { if (o[a] < lo[a] || o[a] > hi[a]) return 0; continue; }
        float t0 = (lo[a] - o[a]) / v[a], t1 = (hi[a] - o[a]) / v[a];
        if (t0 > t1) { float q = t0; t0 = t1; t1 = q; }
        if (t0 > tn) tn = t0;
        if (t1 < tf) tf = t1;
    }
    return tn <= tf ? tn : 0;
}

/* a drive's island: the ground under its bases, a gauge, the eject button */
static void dress_island(Scene *s, Island *is, int k, const float *bz)
{
    const uint8_t *ink = H->colour(is->offline ? LK_DRIVE_OFFLINE : LK_DRIVE), *alert = H->colour(LK_ALERT);
    float y = is->sky ? SKY_Y : 0;
    is->x0 = is->z0 = 1e30f; is->x1 = is->z1 = -1e30f;
    for (int p = 0; p < is->nparts; p++) {
        float x = is->base_x[p], z = bz[p], w = is->base_w[p], d = is->base_d[p];
        is->x0 = fminf(is->x0, x - w / 2);
        is->x1 = fmaxf(is->x1, x + w / 2);
        is->z0 = fminf(is->z0, z - d / 2);
        is->z1 = fmaxf(is->z1, z + d / 2);
        if (is->full[p] >= 0) {
            float f = fminf(is->full[p], 1), gz = z + d / 2 + 1.25f;
            box(s, x, y, gz, w, 0.1f, 0.6f, ink, 250, DRV_ID(k, p, DW_GAUGE));
            if (f > 0.004f) box(s, x - w / 2 + w * f / 2, y, gz, w * f, 0.18f, 0.6f, f > 0.9f ? alert : ink, 255, DRV_ID(k, p, DW_GAUGE));
        }
        float cy = y + (is->root[p] != NONE ? PLATFORM_H : 0.02f), cx = x + w / 2 - 0.7f;
        if (is->eject == p) {
            box(s, cx, cy, z + d / 2 - 0.7f, 0.95f, 0.22f, 0.95f, ink, 255, DRV_ID(k, p, DW_EJECT));
            cx -= 1.2f;
        }
        if (is->mark[p]) box(s, cx, cy, z + d / 2 - 0.7f, 0.95f, 0.22f, 0.95f, ink, 255, DRV_ID(k, p, is->mark[p]));
    }
    is->x0 -= 1.6f; is->x1 += 1.6f;
    is->z1 += 3.3f;                                    /* room for the gauge and the drive's name */
    is->z0 -= 1.2f;
    is->road_z = is->z1 + 1.0f;
    is->arm = 0;
    is->sky_dz = 0;
    is->sky_bx = (is->x0 + is->x1) / 2;
    box(s, (is->x0 + is->x1) / 2, y + GROUND_Y, (is->z0 + is->z1) / 2, is->x1 - is->x0, -GROUND_Y + 0.02f,
        is->z1 - is->z0, ink, 251, DRV_ID(k, SLAB_PART, DW_SLAB));
}

/* ---- everything ---------------------------------------------------------------- */

#define HUB_W 6.0f
#define HUB_D 4.0f

static void radial_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl)
{
    s->nboxes = s->nlines = s->nbeams = s->ndbeams = s->ndirs = s->ngroups = 0;
    memset(s->arm, 0, sizeof s->arm);
    s->arm[0] = (Arm){.ox = 0, .oz = 0, .fx = 0, .fz = -1, .rx = 1, .rz = 0, .yaw = 0, .used = 1};
    if (!t->count) return;
    if (t->count > cap_w) {
        cap_w = t->count;
        weight = realloc(weight, cap_w * sizeof *weight);
        phi = realloc(phi, cap_w * sizeof *phi);
        wedge = realloc(wedge, cap_w * sizeof *wedge);
    }

    /* every place, with what's open under it: how much of the circle each needs */
    deepest = 1;
    memset(widest, 0, sizeof widest);
    memset(need, 0, sizeof need);
    npl = 0;
    for (int k = 0; k < (nisl ? nisl : 1); k++) {
        Island *is = nisl ? &isl[k] : NULL;
        for (int p = 0; p < (is ? is->nparts : 1) && npl < MAX_PLACES; p++) {
            Place *q = &pl[npl++];
            memset(q, 0, sizeof *q);
            q->isl = k; q->part = p;
            uint32_t r = k == 0 ? 0 : is->root[p];
            q->root = r != NONE && r < t->count && (k == 0 || t->n[r].island) ? r : NONE;
            if (q->root != NONE) {
                measure(t, q->root, 1, show_hidden);
                q->w = t->n[q->root].w; q->d = t->n[q->root].d;
            } else q->w = q->d = 3.4f;
            q->pad = is ? island_diag(q->w, q->d) : hypotf(q->w, q->d);
            q->weight = fmaxf(q->pad + SIB_GAP, q->root != NONE ? weight[q->root] : 0);
            if (q->pad > widest[1]) widest[1] = q->pad;
        }
    }
    /* round the circle, the start folder's place at the back, facing you across the computer */
    float total = 0;
    for (int i = 0; i < npl; i++) total += pl[i].weight;
    float a = -TAU * pl[0].weight / total / 2;
    for (int i = 0; i < npl; i++) {
        Place *q = &pl[i];
        float b = a + TAU * q->weight / total;
        q->phi = (a + b) / 2;
        q->wedge = b - a;
        float r = (q->pad + SIB_GAP) / q->wedge;
        if (q->wedge < (float)M_PI) r = fmaxf(r, (q->pad / 2 + SIB_GAP / 2) / sinf(q->wedge / 2));
        if (npl > 1 && r > need[1]) need[1] = r;
        if (q->root != NONE) share(t, q->root, a, b, 1, show_hidden);
        a = b;
    }
    /* the rings: the places' first, clear of the computer */
    ring[0] = 0;
    for (int d = 1; d <= deepest; d++) {
        float in = d == 1 ? hypotf(HUB_W, HUB_D) / 2 + RING_GAP : ring[d - 1] + widest[d - 1] / 2 + RING_GAP;
        ring[d] = fmaxf(in + widest[d] / 2, need[d]);
    }
    ring[deepest + 1] = ring[deepest] + widest[deepest] + RING_GAP;

    /* each place, and what's under it, out in its own wedge */
    float bz[MAX_PLACES];
    for (int i = 0; i < npl; i++) {
        Place *q = &pl[i];
        Island *is = nisl ? &isl[q->isl] : NULL;
        if (q->root != NONE) {
            place(t, s, q->root, 0, 0, 1, show_hidden);
            q->x = t->n[q->root].x; q->z = t->n[q->root].z;
        } else {
            q->x = ring[1] * sinf(q->phi); q->z = -ring[1] * cosf(q->phi);
            box(s, q->x, is && is->sky ? SKY_Y : 0, q->z, q->w, PLATFORM_H, q->d, H->colour(LK_DRIVE_OFFLINE), 252, DRV_ID(q->isl, q->part, DW_BASE));
        }
        if (is) {
            is->part_x[q->part] = is->base_x[q->part] = q->x;
            is->base_z[q->part] = q->z;                /* off City's line: says so, for the base's name */
            is->base_w[q->part] = q->w; is->base_d[q->part] = q->d;
        }
    }
    for (int k = 0; k < nisl; k++) {
        for (int i = 0; i < npl; i++) if (pl[i].isl == k) bz[pl[i].part] = pl[i].z;
        dress_island(s, &isl[k], k, bz);
    }

    s->minx = s->minz = 1e30f; s->maxx = s->maxz = -1e30f;
    for (uint32_t b = 0; b < s->nboxes; b++) {
        const Box *q = &s->boxes[b];
        s->minx = fminf(s->minx, q->x - q->w / 2); s->maxx = fmaxf(s->maxx, q->x + q->w / 2);
        s->minz = fminf(s->minz, q->z - q->d / 2); s->maxz = fmaxf(s->maxz, q->z + q->d / 2);
    }

    /* the computer in the middle: a road out to each drive, a beam up to each
     * place on the network */
    s->hubx = 0; s->hubz = 0;
    s->arm[0].lo = s->minx; s->arm[0].hi = s->maxx; s->arm[0].front = s->maxz + 2;
    box(s, 0, 0, 0, HUB_W, 0.3f, HUB_D, H->colour(LK_HUB_DESK), 128, HUB_ID);
    box(s, 0, 0.3f, -0.8f, 3.4f, 2.4f, 0.4f, H->colour(LK_DRIVE), 255, HUB_ID);
    for (int k = 0; k < nisl; k++) {
        Island *is = &isl[k];
        float cx = (is->x0 + is->x1) / 2, cz = (is->z0 + is->z1) / 2, len = hypotf(cx, cz);
        if (is->sky) { beam(s, is->offline, (Vec3){0, 2.7f, -0.8f}, (Vec3){cx, SKY_Y, cz}); continue; }
        if (len < 1e-3f) continue;
        float dx = cx / len, dz = cz / len;
        float t0 = 1 / fmaxf(fabsf(dx) / (HUB_W / 2), fabsf(dz) / (HUB_D / 2));   /* out of the desk */
        float t1 = ray_rect(dx, dz, is->x0, is->x1, is->z0, is->z1);            /* to the island's edge */
        if (t1 > t0) road(s, 0, dx * t0, dz * t0, dx * t1, dz * t1);
    }
    s->minx = fminf(s->minx, -HUB_W / 2); s->maxx = fmaxf(s->maxx, HUB_W / 2);
    s->minz = fminf(s->minz, -HUB_D / 2); s->maxz = fmaxf(s->maxz, HUB_D / 2);
}

/* ---- search results: on a base of their own, left of everything ------------------ */

static void radial_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base)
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

static const AtlasLayout RADIAL = {
    ATLAS_LAYOUT_VERSION, "radial", "Radial",
    "Each folder's subfolders on a ring round it (a test layout)",
    radial_build, radial_search, radial_files,
};

__attribute__((visibility("default"))) const AtlasLayout *atlas_layout_v1(const AtlasHost *host);
__attribute__((visibility("default"))) const AtlasLayout *atlas_layout_v1(const AtlasHost *host)
{
    if (!host || host->version != ATLAS_LAYOUT_VERSION || host->node_size != sizeof(Node) || host->tree_size != sizeof(Tree)
        || host->scene_size != sizeof(Scene) || host->island_size != sizeof(Island) || host->box_size != sizeof(Box))
        return NULL;
    H = host;
    return &RADIAL;
}

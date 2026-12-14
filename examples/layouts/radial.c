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
 * network's places stand in their wedges like the drives, each on a plateau
 * (PLATEAU_Y high), a ramp up onto it from the computer's road.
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
#include <strings.h>
#include "../../src/atlas_layout.h"

static const AtlasHost *H;

#define RING_GAP   4.0f             /* between one ring's folders and the next's, at the least */
#define SIB_GAP    1.5f             /* between folders side by side on a ring */
#define CELL_GAP   0.35f            /* between files on a platform */
#define MARGIN     0.6f             /* round the files, on a platform */
#define LINE_Y     0.12f            /* roads lie just above the ground */
#define GROUND_Y   -0.5f            /* a drive's island rises a little out of the ground */
#define PLATEAU_Y  2.5f             /* the network's places: on plateaus this high */
#define RAMP_L     5.0f             /* the road up onto a plateau: this long */
#define ARC_STEP   0.08f            /* a road round a ring, in pieces this many radians long */
#define MAX_DEPTH  256

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define TAU ((float)(2 * M_PI))

static float ground(const Node *n) { return n->net ? PLATEAU_Y : 0; }   /* the network: up on its plateau */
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

static Box *box(Scene *s, float x, float y, float z, float w, float h, float d, const uint8_t rgb[3], uint8_t a, uint32_t id)
{
    grow((void **)&s->boxes, &s->cap_boxes, s->nboxes + 1, sizeof(Box));
    s->boxes[s->nboxes] = (Box){x, y, z, w, h, d, rgb[0], rgb[1], rgb[2], a, id, 0, 0};
    return &s->boxes[s->nboxes++];
}

/* Things stand square to the circle. A point in a thing's own frame on its
 * ring (radius r, at angle a): lx along the ring, lz in towards the middle.
 * Where it is in the world, and the turn that faces it in. */
static void on_ring(float cx, float cz, float r, float a, float lx, float lz, float *x, float *z, float *yaw)
{
    float th = r > 0 ? lx / r : 0, rho = r - lz;
    *x = cx + rho * sinf(a + th);
    *z = cz - rho * cosf(a + th);
    if (yaw) *yaw = -(a + th);
}

/* a box square to the circle: turned to face the middle; bent round it if it's long */
static Box *ring_box(Scene *s, float cx, float cz, float r, float a, float lx, float lz, float y, float w, float h, float d,
                     const uint8_t rgb[3], uint8_t kind, uint32_t id, int bent)
{
    float x, z, yaw;
    on_ring(cx, cz, r, a, lx, lz, &x, &z, &yaw);
    Box *b = box(s, x, y, z, w, h, d, rgb, kind, id);
    b->yaw = yaw;
    if (bent && r - lz > 0) b->bend = 1 / (r - lz);
    return b;
}

/* the link in the tree the roads laid now are part of (see RoadOf) */
static uint32_t road_a = NONE, road_b = NONE;
static void road_for(uint32_t a, uint32_t b) { road_a = a; road_b = b; }

static void slope(Scene *s, float x0, float y0, float z0, float x1, float y1, float z1)
{
    grow((void **)&s->lines, &s->cap_lines, s->nlines + 2, sizeof(Vec3));
    s->lines[s->nlines++] = (Vec3){x0, y0 + LINE_Y, z0};
    s->lines[s->nlines++] = (Vec3){x1, y1 + LINE_Y, z1};
    if (s->nroad_of == s->nlines / 2 - 1) {             /* (every piece so far has its link) */
        grow((void **)&s->road_of, &s->cap_road_of, s->nroad_of + 1, sizeof(RoadOf));
        s->road_of[s->nroad_of++] = (RoadOf){road_a, road_b};
    }
}

static void road(Scene *s, float y, float x0, float z0, float x1, float z1) { slope(s, x0, y, z0, x1, y, z1); }

/* ---- a folder's files, in the order they stand: by name, newest first, or
 * in groups by type (each group from a row of its own, biggest first) ---- */

#define GROUP_GAP 0.6f               /* between one type's rows and the next's */

static uint32_t *fl;
static uint32_t cap_fl;
static const Tree *ST;               /* for the sorts below */
typedef struct { uint32_t at, n, id; } Run;    /* a type's files, in the list: from, how many, one of them */
static Run *runs;
static uint32_t nruns, cap_runs;

static int by_place(uint32_t a, uint32_t b) { return a < b ? -1 : a > b; }
static int cmp_newest(const void *pa, const void *pb)
{
    uint32_t a = *(const uint32_t *)pa, b = *(const uint32_t *)pb;
    int64_t x = ST->n[a].mtime, y = ST->n[b].mtime;
    return x < y ? 1 : x > y ? -1 : by_place(a, b);
}
static int cmp_type(const void *pa, const void *pb)
{
    uint32_t a = *(const uint32_t *)pa, b = *(const uint32_t *)pb;
    const Node *x = &ST->n[a], *y = &ST->n[b];
    if (x->kind != y->kind) return x->kind < y->kind ? -1 : 1;
    const char *tx = H->type(ST, a), *ty = H->type(ST, b);
    int d = strcasecmp(tx, ty);
    if (d) return d;
    if (!*tx && x->cat != y->cat) return x->cat < y->cat ? -1 : 1;
    d = strcasecmp(H->name(ST, a), H->name(ST, b));
    return d ? d : by_place(a, b);
}
static int cmp_run(const void *pa, const void *pb)       /* kinds together, biggest group first */
{
    const Run *a = pa, *b = pb;
    const Node *x = &ST->n[a->id], *y = &ST->n[b->id];
    if (x->cat != y->cat) return x->cat < y->cat ? -1 : 1;
    if (a->n != b->n) return a->n > b->n ? -1 : 1;
    return a->at < b->at ? -1 : 1;
}

/* (and runs: one for all of them, or by type, one per type) */
static uint32_t *radial_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n)
{
    static uint32_t *tmp, captmp;
    uint32_t k = 0;
    for (uint32_t c = t->n[dir].first; c != NONE; c = t->n[c].next) {
        if (t->n[c].kind == K_DIR || !shown(&t->n[c], show_hidden)) continue;
        grow((void **)&fl, &cap_fl, k + 1, sizeof *fl);
        fl[k++] = c;
    }
    *n = k;
    ST = t;
    grow((void **)&runs, &cap_runs, 1, sizeof *runs);
    runs[0] = (Run){0, k, k ? fl[0] : NONE};
    nruns = k ? 1 : 0;
    if (!k) return fl;
    if (t->n[dir].order == O_NEWEST) qsort(fl, k, sizeof *fl, cmp_newest);
    if (t->n[dir].order != O_TYPE) return fl;
    qsort(fl, k, sizeof *fl, cmp_type);
    nruns = 0;
    for (uint32_t j = 0; j < k; j++) {
        if (nruns && H->same_type(t, fl[j], runs[nruns - 1].id)) { runs[nruns - 1].n++; continue; }
        grow((void **)&runs, &cap_runs, nruns + 1, sizeof *runs);
        runs[nruns++] = (Run){j, 1, fl[j]};
    }
    qsort(runs, nruns, sizeof *runs, cmp_run);
    grow((void **)&tmp, &captmp, k, sizeof *tmp);
    uint32_t o = 0;
    for (uint32_t r = 0; r < nruns; r++) {
        memcpy(tmp + o, fl + runs[r].at, runs[r].n * sizeof *fl);
        runs[r].at = o;
        o += runs[r].n;
    }
    memcpy(fl, tmp, k * sizeof *fl);
    return fl;
}

/* in a grid cols wide, after radial_files: how deep the files go (rows of
 * cells, and the gaps between groups) */
static float files_depth(int cols, float cell)
{
    float d = 0;
    for (uint32_t r = 0; r < nruns; r++) d += (float)((runs[r].n + (uint32_t)cols - 1) / (uint32_t)cols) * cell + (r ? GROUP_GAP : 0);
    return d;
}
/* where the k-th file's cell is: its column, and how far in from the first row's edge to its middle */
static void file_slot(uint32_t k, int cols, float cell, int *col, float *in)
{
    float z = 0;
    for (uint32_t r = 0; r < nruns; r++) {
        if (k < runs[r].at + runs[r].n) {
            uint32_t j = k - runs[r].at;
            *col = (int)(j % (uint32_t)cols);
            *in = z + cell * ((float)(j / (uint32_t)cols) + 0.5f);
            return;
        }
        z += (float)((runs[r].n + (uint32_t)cols - 1) / (uint32_t)cols) * cell + GROUP_GAP;
    }
    *col = 0; *in = cell / 2;
}
/* By type, as City has it: every type on a patch of its own, its files in a
 * square-ish grid of their own size, the patches in rows with aisles between.
 * After radial_files: each patch's place in from the platform's front-left
 * corner, its size, its grid; and how much room they all take. */
#define AISLE   0.9f                 /* between the patches of different types */
#define PATCH_H 0.05f
typedef struct { float x, z, w, d, cell; int cols; } Patch;
static Patch *pat;
static uint32_t cap_pat;

static void lay_patches(const Tree *t, const uint32_t *f, float *W, float *D)
{
    grow((void **)&pat, &cap_pat, nruns ? nruns : 1, sizeof *pat);
    float area = 0;
    for (uint32_t r = 0; r < nruns; r++) {
        Patch *p = &pat[r];
        p->cell = 0;
        for (uint32_t k = runs[r].at; k < runs[r].at + runs[r].n; k++) p->cell = fmaxf(p->cell, foot(&t->n[f[k]]));
        p->cell += CELL_GAP;
        p->cols = (int)ceilf(sqrtf((float)runs[r].n));
        p->w = p->cols * p->cell;
        p->d = (float)((runs[r].n + (uint32_t)p->cols - 1) / (uint32_t)p->cols) * p->cell;
        area += (p->w + AISLE) * (p->d + AISLE);
    }
    float roww = sqrtf(area) * 1.25f, x = 0, z = 0, rowd = 0, w = 0;
    for (uint32_t r = 0; r < nruns; r++) {
        Patch *p = &pat[r];
        if (x > 0 && x + p->w > roww) { z += rowd + AISLE; x = 0; rowd = 0; }
        p->x = x; p->z = z;
        if (x + p->w > w) w = x + p->w;
        x += p->w + AISLE;
        if (p->d > rowd) rowd = p->d;
    }
    *W = w; *D = z + rowd;
}
static void add_group(Scene *s, float x, float z, float w, uint32_t r)
{
    grow((void **)&s->groups, &s->cap_groups, s->ngroups + 1, sizeof *s->groups);
    s->groups[s->ngroups++] = (Group){x, z, w, runs[r].id, runs[r].n};
}

/* ---- per folder: its wedge of the circle ------------------------------------------ */

static float *weight, *phi, *wedge;  /* by node: the angle it and what's under it need, its angle, its wedge */
static uint32_t cap_w;
static float ring[MAX_DEPTH + 2];    /* each ring's radius, for the circle being laid out */
static float thick[MAX_DEPTH + 2];   /* the deepest folder on each ring, across it (in to out) */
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
    int cols = nf ? (int)ceilf(sqrtf((float)nf)) : 0;
    float fw = cols * cell, fd = cols ? files_depth(cols, cell) : 0;
    if (n->order == O_TYPE && nf) lay_patches(t, f, &fw, &fd);
    n->w = fmaxf(2.0f, fw + 2 * MARGIN);
    n->d = fmaxf(2.0f, fd + 2 * MARGIN);
    n->h = PLATFORM_H;
    n->area = n->w * n->d;
    if (depth > deepest) deepest = depth;
    if (depth > 1 && n->d > thick[depth]) thick[depth] = n->d;
    if (!n->collapsed && depth < MAX_DEPTH)
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
            if (!is_dir(t, c, show_hidden)) continue;
            measure(t, c, depth + 1, show_hidden);
            n->area += t->n[c].area;
        }
}

/* pass 2, once the rings are known: the angle each folder needs, its own arc
 * along its ring (a folder's an arc: only its width counts, not its diagonal)
 * or what's under it, whichever is more */
static float angle_need(Tree *t, uint32_t i, int depth, int show_hidden)
{
    Node *n = &t->n[i];
    float kids = 0;
    if (!n->collapsed && depth < MAX_DEPTH)
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next)
            if (is_dir(t, c, show_hidden)) kids += angle_need(t, c, depth + 1, show_hidden);
    return weight[i] = fmaxf((n->w + SIB_GAP) / ring[depth], kids);
}

/* the road round a ring: in the middle of the gap outside it */
static float arc_r(int depth) { return ring[depth] + thick[depth] / 2 + RING_GAP / 2; }

/* pass 3: each folder's angle, its subfolders sharing its wedge: each what
 * it needs, and what's spare split evenly between them (not by size: a big
 * folder doesn't get a big gap round it) */
static void share(Tree *t, uint32_t i, float a0, float a1, int depth, int show_hidden)
{
    phi[i] = (a0 + a1) / 2;
    wedge[i] = a1 - a0;
    if (t->n[i].collapsed || depth >= MAX_DEPTH) return;
    float total = 0;
    int nk = 0;
    for (uint32_t c = t->n[i].first; c != NONE; c = t->n[c].next)
        if (is_dir(t, c, show_hidden)) { total += weight[c]; nk++; }
    if (total <= 0) return;
    float spare = (a1 - a0) - total, fit = spare < 0 ? (a1 - a0) / total : 1;   /* (short: all shrunk alike) */
    if (spare < 0) spare = 0;
    float a = a0;
    for (uint32_t c = t->n[i].first; c != NONE; c = t->n[c].next) {
        if (!is_dir(t, c, show_hidden)) continue;
        float b = a + weight[c] * fit + spare / nk;
        share(t, c, a, b, depth + 1, show_hidden);
        a = b;
    }
}

/* pass 3: put each folder, its files and its roads where they go. (cx, cz) is
 * the circle's middle. Returns how far out the folder's subtree reaches. */
static float place(Tree *t, Scene *s, uint32_t i, float cx, float cz, int depth, int show_hidden)
{
    Node *n = &t->n[i];
    float y = ground(n), r = ring[depth];
    n->x = cx + r * sinf(phi[i]);
    n->z = cz - r * cosf(phi[i]);
    n->arm = 0;
    n->ox = n->oz = 0;
    uint8_t rgb[3];
    H->kind_colour(n, rgb);
    ring_box(s, cx, cz, r, phi[i], 0, 0, y, n->w, PLATFORM_H, n->d, rgb, 128, i, 1);   /* an arc of its ring */
    grow((void **)&s->dirs, &s->cap_dirs, s->ndirs + 1, sizeof *s->dirs);
    s->dirs[s->ndirs++] = i;

    uint32_t nf, *f = radial_files(t, i, show_hidden, &nf);
    float cell = 0;
    for (uint32_t k = 0; k < nf; k++) if (foot(&t->n[f[k]]) > cell) cell = foot(&t->n[f[k]]);
    cell += CELL_GAP;
    int cols = nf ? (int)ceilf(sqrtf((float)nf)) : 1;
    int by_type = n->order == O_TYPE && nf;
    float pw, pd;
    if (by_type) lay_patches(t, f, &pw, &pd);
    uint32_t pr = 0;                                    /* (by type: the patch file k is on) */
    for (uint32_t k = 0; k < nf; k++) {
        Node *fn = &t->n[f[k]];
        fn->w = fn->d = foot(fn);
        fn->h = height(fn);
        /* rows along the arc, the first nearest the middle; each block square to it */
        float lx, lz;
        if (by_type) {
            while (k >= runs[pr].at + runs[pr].n) pr++;
            const Patch *p = &pat[pr];
            uint32_t j = k - runs[pr].at;
            lx = -n->w / 2 + MARGIN + p->x + p->cell * ((float)(j % (uint32_t)p->cols) + 0.5f);
            lz = n->d / 2 - MARGIN - p->z - p->cell * ((float)(j / (uint32_t)p->cols) + 0.5f);
        } else {
            int col; float in;
            file_slot(k, cols, cell, &col, &in);
            lx = -n->w / 2 + MARGIN + cell * ((float)col + 0.5f); lz = n->d / 2 - MARGIN - in;
        }
        fn->arm = 0;
        H->kind_colour(fn, rgb);
        Box *b = ring_box(s, cx, cz, r, phi[i], lx, lz, y + PLATFORM_H, fn->w, fn->h, fn->d, rgb, 255, f[k], 0);
        fn->x = b->x; fn->z = b->z;
    }
    if (by_type)                                        /* each type's patch, its heading at the front */
        for (uint32_t q = 0; q < nruns; q++) {
            const Patch *p = &pat[q];
            float lx = -n->w / 2 + MARGIN + p->x + p->w / 2, lz = n->d / 2 - MARGIN - p->z, gx, gz;
            H->kind_colour(&t->n[runs[q].id], rgb);
            ring_box(s, cx, cz, r, phi[i], lx, lz - p->d / 2, y + PLATFORM_H, p->w + 0.1f, PATCH_H, p->d + 0.1f, rgb, 128, i, 0);
            on_ring(cx, cz, ring[depth], phi[i], lx, lz + 0.05f, &gx, &gz, NULL);
            add_group(s, gx, gz, p->w, q);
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
        float a = phi[c], s0 = depth ? arc_r(depth) : n->d / 2, s1 = rk - k->d / 2;   /* to its arc's inner edge */
        road_for(i, c);
        road(s, y, cx + s0 * sinf(a), cz - s0 * cosf(a), cx + s1 * sinf(a), cz - s1 * cosf(a));
    }
    if (!depth) return reach;                          /* from the middle: straight out to each */
    /* out to its own ring, halfway to the next, and round it */
    float rm = arc_r(depth), a = phi[i], e = n->d / 2;                  /* from its arc's outer edge */
    road_for(i, i);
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
    float    reach;                  /* how far out from the computer its folders go */
} Place;
static Place pl[MAX_PLACES];
static int npl;


/* where a place's island starts, in towards the computer, and how far it reaches out */
#define ISLE_IN  3.3f                /* room for the gauge and the drive's name, in front */
#define ISLE_OUT 1.2f
static float isle_in(const Place *q) { return ring[1] - q->d / 2 - ISLE_IN; }

static void isle_grow(Island *is, float r, float a, float lx, float lz)
{
    float x, z;
    on_ring(0, 0, r, a, lx, lz, &x, &z, NULL);
    is->x0 = fminf(is->x0, x); is->x1 = fmaxf(is->x1, x);
    is->z0 = fminf(is->z0, z); is->z1 = fmaxf(is->z1, z);
}

/* a place's piece of its island, square to the circle: the ground under its
 * base (a plateau, on the network), a gauge in front, the eject button */
static void dress_place(Scene *s, Island *is, int k, const Place *q)
{
    const uint8_t *ink = H->colour(is->offline ? LK_DRIVE_OFFLINE : LK_DRIVE), *alert = H->colour(LK_ALERT);
    float y = is->sky ? PLATEAU_Y : 0, r = ring[1], a = q->phi, w = q->w, d = q->d;
    int p = q->part;
    if (is->full[p] >= 0) {
        float f = fminf(is->full[p], 1), gz = d / 2 + 1.25f;
        ring_box(s, 0, 0, r, a, 0, gz, y, w, 0.1f, 0.6f, ink, 250, DRV_ID(k, p, DW_GAUGE), 1);
        if (f > 0.004f) ring_box(s, 0, 0, r, a, -w / 2 + w * f / 2, gz, y, w * f, 0.18f, 0.6f, f > 0.9f ? alert : ink, 255, DRV_ID(k, p, DW_GAUGE), 1);
    }
    float cy = y + (is->root[p] != NONE ? PLATFORM_H : 0.02f), bx = w / 2 - 0.7f;
    if (is->eject == p) {
        ring_box(s, 0, 0, r, a, bx, d / 2 - 0.7f, cy, 0.95f, 0.22f, 0.95f, ink, 255, DRV_ID(k, p, DW_EJECT), 0);
        bx -= 1.2f;
    }
    if (is->mark[p]) ring_box(s, 0, 0, r, a, bx, d / 2 - 0.7f, cy, 0.95f, 0.22f, 0.95f, ink, 255, DRV_ID(k, p, is->mark[p]), 0);
    /* its ground: under its base; on the network, a plateau under the whole of
     * its wedge, out past its furthest folder */
    float in = r - d / 2 - ISLE_IN, out = r + d / 2 + ISLE_OUT;
    if (is->sky) out = fmaxf(out, q->reach + 2.0f);
    float rm = (in + out) / 2, W = (w + 3.2f) * rm / r;
    if (is->sky) W = fmaxf(W, q->wedge * 0.97f * rm);
    ring_box(s, 0, 0, r, a, 0, r - rm, GROUND_Y, W, y - GROUND_Y + 0.02f, out - in, ink, 251, DRV_ID(k, SLAB_PART, DW_SLAB), 1);
    for (int u = -2; u <= 2; u++) {                    /* round its edges */
        isle_grow(is, rm, a, u * W / 4, rm - in);     /* (along the arc at rm: the same angle in and out) */
        isle_grow(is, rm, a, u * W / 4, rm - out);
    }
}

/* ---- everything ---------------------------------------------------------------- */

#define HUB_W 6.0f
#define HUB_D 4.0f

static void radial_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl)
{
    s->nboxes = s->nlines = s->nbeams = s->ndbeams = s->ndirs = s->ngroups = s->nroad_of = 0;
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
    memset(thick, 0, sizeof thick);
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
            q->pad = is ? q->w + 3.2f : q->w;          /* along the ring: its island, a little wider than its base */
            float th = q->d + 2 * ISLE_IN;              /* across it: room for the gauge and name in front */
            if (th > thick[1]) thick[1] = th;
        }
    }
    /* the rings, each as close in as its folders' depth across it allows: the places' first, clear of the computer */
    ring[0] = 0;
    for (int d = 1; d <= deepest + 1; d++)
        ring[d] = (d == 1 ? hypotf(HUB_W, HUB_D) / 2 : ring[d - 1] + thick[d - 1] / 2) + RING_GAP + thick[d] / 2;
    /* the angle each place needs; if it's more than the circle, every ring
     * out further alike (each angle needed shrinks as its ring grows) */
    float total = 0;
    for (int i = 0; i < npl; i++) {
        Place *q = &pl[i];
        q->weight = fmaxf((q->pad + SIB_GAP) / ring[1], q->root != NONE ? angle_need(t, q->root, 1, show_hidden) : 0);
        total += q->weight;
    }
    if (total > TAU) {
        float k = total / TAU * 1.0001f;
        for (int d = 0; d <= deepest + 1; d++) ring[d] *= k;
        total = 0;
        for (int i = 0; i < npl; i++) {
            Place *q = &pl[i];
            q->weight = fmaxf((q->pad + SIB_GAP) / ring[1], q->root != NONE ? angle_need(t, q->root, 1, show_hidden) : 0);
            total += q->weight;
        }
    }
    /* round the circle, the start folder's place at the back, facing you across
     * the computer; what's spare split evenly between the places */
    float spare = fmaxf(TAU - total, 0) / npl, fit = total > TAU ? TAU / total : 1;
    float a = -(pl[0].weight * fit + spare) / 2;
    for (int i = 0; i < npl; i++) {
        Place *q = &pl[i];
        float b = a + q->weight * fit + spare;
        q->phi = (a + b) / 2;
        q->wedge = b - a;
        if (q->root != NONE) share(t, q->root, a, b, 1, show_hidden);
        a = b;
    }

    /* each place, and what's under it, out in its own wedge */
    for (int i = 0; i < npl; i++) {
        Place *q = &pl[i];
        Island *is = nisl ? &isl[q->isl] : NULL;
        if (q->root != NONE) {
            q->reach = place(t, s, q->root, 0, 0, 1, show_hidden);
            q->x = t->n[q->root].x; q->z = t->n[q->root].z;
        } else {
            Box *b = ring_box(s, 0, 0, ring[1], q->phi, 0, 0, is && is->sky ? PLATEAU_Y : 0, q->w, PLATFORM_H, q->d,
                              H->colour(LK_DRIVE_OFFLINE), 252, DRV_ID(q->isl, q->part, DW_BASE), 1);
            q->x = b->x; q->z = b->z;
        }
        if (is) {
            is->part_x[q->part] = is->base_x[q->part] = q->x;
            is->base_z[q->part] = q->z;                /* off City's line: says so, for the base's name */
            is->base_w[q->part] = q->w; is->base_d[q->part] = q->d;
        }
    }
    for (int k = 0; k < nisl; k++) {
        Island *is = &isl[k];
        is->x0 = is->z0 = 1e30f; is->x1 = is->z1 = -1e30f;
        for (int i = 0; i < npl; i++) if (pl[i].isl == k) dress_place(s, is, k, &pl[i]);
        is->road_z = is->z1 + 1.0f;
        is->arm = 0;
        is->sky_dz = 0;
        is->sky_bx = (is->x0 + is->x1) / 2;
    }

    s->minx = s->minz = 1e30f; s->maxx = s->maxz = -1e30f;
    for (uint32_t b = 0; b < s->nboxes; b++) {
        const Box *q = &s->boxes[b];
        s->minx = fminf(s->minx, q->x - q->w / 2); s->maxx = fmaxf(s->maxx, q->x + q->w / 2);
        s->minz = fminf(s->minz, q->z - q->d / 2); s->maxz = fmaxf(s->maxz, q->z + q->d / 2);
    }

    /* the computer in the middle: a road out to each drive, and up a ramp onto
     * each place on the network */
    s->hubx = 0; s->hubz = 0;
    s->net_y = PLATEAU_Y;
    s->arm[0].lo = s->minx; s->arm[0].hi = s->maxx; s->arm[0].front = s->maxz + 2;
    box(s, 0, 0, 0, HUB_W, 0.3f, HUB_D, H->colour(LK_HUB_DESK), 128, HUB_ID);
    box(s, 0, 0.3f, -0.8f, 3.4f, 2.4f, 0.4f, H->colour(LK_DRIVE), 255, HUB_ID);
    for (int i = 0; i < npl && nisl; i++) {
        const Place *q = &pl[i];
        const Island *is = &isl[q->isl];
        float dx = sinf(q->phi), dz = -cosf(q->phi);
        float t0 = 1 / fmaxf(fabsf(dx) / (HUB_W / 2), fabsf(dz) / (HUB_D / 2));   /* out of the desk */
        float t1 = isle_in(q);                                                   /* to its island's edge */
        float tr = is->sky ? fmaxf(t0, t1 - RAMP_L) : t1;                        /* the foot of the ramp */
        road_for(NONE, NONE);
        if (tr > t0) road(s, 0, dx * t0, dz * t0, dx * tr, dz * tr);
        if (t1 > tr) slope(s, dx * tr, 0, dz * tr, dx * t1, PLATEAU_Y, dz * t1);
    }
    s->minx = fminf(s->minx, -HUB_W / 2); s->maxx = fmaxf(s->maxx, HUB_W / 2);
    s->minz = fminf(s->minz, -HUB_D / 2); s->maxz = fmaxf(s->maxz, HUB_D / 2);
}

/* ---- the way by road, for copies and moves: along the roads build drew ------- */

static int put(float *xyz, int n, int max, float x, float y, float z)
{
    if (n >= max) return -1;
    xyz[n * 3] = x; xyz[n * 3 + 1] = y; xyz[n * 3 + 2] = z;
    return n + 1;
}

/* which place a folder is under, and how deep (its place's folder: 1); -1: not laid out */
static int place_of(const Tree *t, uint32_t i, int *depth)
{
    int d = 1;
    for (uint32_t a = i; a != NONE && a < t->count; a = t->n[a].parent, d++)
        for (int k = 0; k < npl; k++)
            if (pl[k].root == a) { *depth = d; return a < cap_w && i < cap_w ? k : -1; }
    return -1;
}

static int radial_way(const Tree *t, const Scene *s, const Island *isl, int nisl, uint32_t from, uint32_t to,
                      float *xyz, int max)
{
    int n = 0, dt, df;
    if (to == NONE || to >= t->count) return 0;
    int q = place_of(t, to, &dt);
    if (q < 0) return 0;
    if (from == NONE) {                                /* the computer, out along the place's road */
        if (pl[q].root != to || !nisl || pl[q].isl >= nisl) return 0;
        const Island *is = &isl[pl[q].isl];
        float dx = sinf(pl[q].phi), dz = -cosf(pl[q].phi), t1 = isle_in(&pl[q]);
        float y = ground(&t->n[to]);
        if ((n = put(xyz, n, max, s->hubx, 0, s->hubz)) < 0) return 0;
        if (is->sky && (n = put(xyz, n, max, dx * (t1 - RAMP_L), 0, dz * (t1 - RAMP_L))) < 0) return 0;   /* up the ramp */
        if ((n = put(xyz, n, max, dx * t1, y, dz * t1)) < 0) return 0;
        if ((n = put(xyz, n, max, t->n[to].x, y, t->n[to].z)) < 0) return 0;
        return n;
    }
    if (place_of(t, from, &df) != q || df > dt) return 0;
    uint32_t chain[MAX_DEPTH];                         /* to, back up to from */
    int nc = 0;
    for (uint32_t a = to; a != from; a = t->n[a].parent) {
        if (a == NONE || nc == MAX_DEPTH) return 0;
        chain[nc++] = a;
    }
    float y = ground(&t->n[from]);
    if ((n = put(xyz, n, max, t->n[from].x, y, t->n[from].z)) < 0) return 0;
    uint32_t p = from;
    for (int k = nc - 1; k >= 0; k--, df++) {          /* out to p's own ring, round it, out to the next */
        uint32_t c = chain[k];
        float rm = arc_r(df), a0 = phi[p], a1 = phi[c];
        int steps = (int)ceilf(fabsf(a1 - a0) / ARC_STEP);
        for (int j = 0; j <= steps; j++) {
            float a = a0 + (a1 - a0) * (steps ? (float)j / steps : 0);
            if ((n = put(xyz, n, max, s->hubx + rm * sinf(a), y, s->hubz - rm * cosf(a))) < 0) return 0;
        }
        if ((n = put(xyz, n, max, t->n[c].x, y, t->n[c].z)) < 0) return 0;
        p = c;
    }
    return n;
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
    radial_build, radial_search, radial_files, radial_way,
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

/* Village: a layout for Atlas where each folder is a village green.
 *
 * A folder's files stand on its green in rows, each with room round it. Its
 * subfolders' greens stand in a ring round it, each in a wedge of the circle
 * of its own, as far out as what's open under it needs, so no two lanes ever
 * cross and every folder's family stays together: villages of hamlets. Lanes
 * run out to each, winding a little; round a folder with many subfolders, a
 * lane runs in a circle round its green, and short ones out from it to each.
 * The way in, from the folder's own parent, is kept clear.
 *
 * Each green is turned to face the lane coming in from its parent, square to
 * the circle it stands on, its buildings' doors facing that way.
 *
 * The places (each drive's partitions, each place on the network) stand round
 * the computer, a round town square in the middle, the same way, the start folder's at the back,
 * facing you across the computer. A drive's place has a patch of meadow
 * under its green, with its gauge on the side facing the computer; the
 * network's places stand up on hills (HILL_Y high), a lane up onto each.
 *
 * Build it, and put it where Atlas looks for layouts:
 *     make layouts/village.so
 *     mkdir -p ~/.local/lib/atlas/layouts && cp layouts/village.so ~/.local/lib/atlas/layouts/
 * then right-click the ground: Layout… → Village. It goes with the Burrows
 * look, and works with any.
 *
 * Not done here: arranging a green by date or by type, and folders dragged to
 * a spot of their own. Coordinates: x across, z towards you (the front is +z),
 * y up. Angles: 0 at the back (-z), going round to the right. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../../src/atlas_layout.h"

static const AtlasHost *H;

#define GAP        2.4f             /* between neighbouring greens, at the least */
#define CELL_GAP   1.6f             /* between files on a green: room for a garden round each */
#define MARGIN     1.0f             /* round the files, on a green */
#define LANE       1.3f             /* a lane's width (Burrows' road_width) */
#define YARD       1.4f             /* from a green's corner to the lane round it */
#define RING_FROM  7                /* more subfolders than this: in rings round the green, a lane round each */
#define LINE_Y     0.12f            /* lanes lie just above the ground */
#define GROUND_Y   -0.5f            /* a drive's meadow rises a little out of the ground */
#define HILL_Y     1.6f             /* the network's places: on hills this high */
#define RAMP_L     4.5f             /* the lane up a hill: this long */
#define ISLE       2.2f             /* a drive's meadow: this far round its green, more in front for the gauge */
#define ARC_STEP   0.06f            /* a lane round a circle, in pieces this many radians long */
#define WIND_STEP  0.9f             /* a winding lane, in pieces about this long */
#define MAX_DEPTH  256
#define MAXPT      4096             /* points in one lane, at most */

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define TAU ((float)(2 * M_PI))

static int shown(const Node *n, int show_hidden) { return show_hidden || !n->hidden; }
static int is_dir(const Tree *t, uint32_t c, int show_hidden) { return t->n[c].kind == K_DIR && shown(&t->n[c], show_hidden); }
static float ground(const Node *n) { return n->net ? HILL_Y : 0; }

static float foot(const Node *f) { return f->ghost ? 1.0f : 0.45f + 0.32f * log10f(1.0f + (float)f->size / 1000.0f); }
static float height(const Node *f) { return 0.25f + 0.06f * log10f(1.0f + (float)f->size); }

static float dirx(float a) { return sinf(a); }
static float dirz(float a) { return -cosf(a); }
static float wrap(float a) { while (a > (float)M_PI) a -= TAU; while (a <= -(float)M_PI) a += TAU; return a; }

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
static uint32_t *village_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n)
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

/* in a grid cols wide, after village_files: how deep the files go (rows of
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
 * After village_files: each patch's place in from the green's front-left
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

/* ---- per folder: how far what's under it reaches, and where each subfolder goes ---- */

static float *reach;                 /* by node: the circle round it that holds it and all that's open under it */
static float *dist, *rel;            /* by node: how far from its parent, at what angle from straight on */
static float *onring;                /* by node: the ring lane round its parent it stands beside (0: a lane of its own) */
static float *outer;                 /* by node: its own outermost ring lane (0: none) */
static float *wide;                  /* by node: half the angle its wedge takes */
static float *yaw_of;                /* by node: its green's turn (radians from +z towards +x): its +z side faces its parent */
static uint32_t cap_n;

/* how far from the middle a lane at angle a leaves a w x d green */
static float edge(float w, float d, float a)
{
    float dx = fabsf(dirx(a)), dz = fabsf(dirz(a));
    float tx = dx > 1e-5f ? w / 2 / dx : 1e30f, tz = dz > 1e-5f ? d / 2 / dz : 1e30f;
    return fminf(tx, tz);
}

/* (lx, lz) on a green turned by yaw, from its middle: where it is in the world */
static float rot_x(float lx, float lz, float yaw) { return lx * cosf(yaw) + lz * sinf(yaw); }
static float rot_z(float lx, float lz, float yaw) { return -lx * sinf(yaw) + lz * cosf(yaw); }
/* the turn that faces a green's +z side at angle back (towards its parent) */
static float facing(float back) { return wrap((float)M_PI - back); }

/* the green's own circle: its corners */
static float own(const Node *n) { return sqrtf(n->w * n->w + n->d * n->d) / 2; }

/* the way in from the parent: half the angle kept clear for it */
static float way_in(float r) { return asinf(fminf(1.0f, (LANE / 2 + 1.0f) / fmaxf(r, 0.1f))) + 0.08f; }

/* Children round a middle of radius r0 (lanes from r0, or a ring lane at
 * ring): each child k needs a circle R[k] round it. Puts each at dist d[k] and
 * an angle a[k] from straight on (the way in is at +-pi), each in a wedge of
 * its own; returns how far out the farthest reaches. */
static float arrange(int n, const float *R, const float *own_r, float r0, float ring, float clear, float *d, float *a, float *half, float *pushed)
{
    if (pushed) *pushed = 0;
    if (!n) return r0;
    float avail = TAU - 2 * clear;
    float base = ring > 0 ? ring + LANE / 2 : r0;
    for (int k = 0; k < n; k++) d[k] = fmaxf(base + GAP + R[k], base + own_r[k] + 3.0f);
    /* the angle each needs at its distance; if more than there is, all further out alike */
    float extra = 0, need = 0;
    for (int pass = 0; pass < 60; pass++) {
        need = 0;
        for (int k = 0; k < n; k++) need += 2 * asinf(fminf(1.0f, (R[k] + GAP / 2) / (d[k] + extra)));
        if (need <= avail * 0.999f) break;
        extra = extra ? extra * 1.5f : fmaxf(1.0f, base * 0.25f);
    }
    if (extra > 0) {                                     /* then back in, as close as fits */
        float lo = extra / 1.5f, hi = extra;
        if (extra <= fmaxf(1.0f, base * 0.25f)) lo = 0;
        for (int it = 0; it < 30; it++) {
            float mid = (lo + hi) / 2, nd = 0;
            for (int k = 0; k < n; k++) nd += 2 * asinf(fminf(1.0f, (R[k] + GAP / 2) / (d[k] + mid)));
            if (nd <= avail * 0.999f) hi = mid; else lo = mid;
        }
        extra = hi;
    }
    if (pushed) *pushed = extra;
    need = 0;
    for (int k = 0; k < n; k++) {
        d[k] += extra;
        half[k] = asinf(fminf(1.0f, (R[k] + GAP / 2) / d[k]));
        need += 2 * half[k];
    }
    /* round from the left, what's spare split evenly between them */
    float spare = fmaxf(avail - need, 0) / n, at = -avail / 2, far = r0;
    if (n == 1) at = -half[0] - spare / 2;               /* one: straight on */
    for (int k = 0; k < n; k++) {
        float w = 2 * half[k] + spare;
        a[k] = at + w / 2;
        half[k] = w / 2;
        at += w;
        far = fmaxf(far, d[k] + R[k]);
    }
    return far;
}

/* Many children: in rings round a middle of radius r0, a lane round each
 * ring, each child just outside its ring's lane. The small ones go in the
 * inner rings and the big ones (with much open under them) further out, so
 * no ring is made wide by one big one among many small; round each ring
 * they're in their order. The way in (at +-pi) crosses them all, kept clear.
 * ring[k]: the lane child k stands beside. Returns how far out the farthest
 * reaches; *last: the outermost lane. */
static int *by_size, *in_ring;
static int cap_rings;
static const float *sort_R;
static int cmp_size(const void *x, const void *y)
{
    int i = *(const int *)x, j = *(const int *)y;
    float a = sort_R[i], b = sort_R[j];
    return a < b - 0.25f ? -1 : a > b + 0.25f ? 1 : i - j;   /* (about the same size: in their order) */
}
static int cmp_int(const void *x, const void *y) { return *(const int *)x - *(const int *)y; }

static float rings(int n, const float *R, float r0, float *d, float *a, float *half, float *ring, float *last)
{
    if (n > cap_rings) { cap_rings = n * 2; by_size = realloc(by_size, cap_rings * sizeof *by_size); in_ring = realloc(in_ring, cap_rings * sizeof *in_ring); }
    for (int k = 0; k < n; k++) by_size[k] = k;
    sort_R = R;
    qsort(by_size, (size_t)n, sizeof *by_size, cmp_size);
    float rho = r0 + YARD + LANE / 2, far = r0;
    int k = 0;
    *last = rho;
    while (k < n) {
        float clear = asinf(fminf(1.0f, (LANE / 2 + GAP / 2 + 0.4f) / rho)) + 0.03f, avail = TAU - 2 * clear;
        int start = k;
        float need = 0, thick = 0;
        while (k < n) {
            int c = by_size[k];
            float D = rho + LANE / 2 + GAP / 2 + R[c], b = 2 * asinf(fminf(1.0f, (R[c] + GAP / 2) / D));
            if (k > start && need + b > avail) break;
            need += b; thick = fmaxf(thick, 2 * R[c]);
            d[c] = D; half[c] = b / 2; ring[c] = rho;
            k++;
        }
        int m = k - start;
        memcpy(in_ring, by_size + start, (size_t)m * sizeof *in_ring);
        qsort(in_ring, (size_t)m, sizeof *in_ring, cmp_int);      /* round the ring in their order */
        float spare = fmaxf(avail - need, 0) / m, at = -avail / 2;
        for (int j = 0; j < m; j++) {
            int c = in_ring[j];
            float w = 2 * half[c] + spare;
            a[c] = at + w / 2; half[c] = w / 2; at += w;
            far = fmaxf(far, d[c] + R[c]);
        }
        *last = rho;
        rho += LANE + GAP + thick;
    }
    return far;
}

static float *tmpR, *tmpO, *tmpD, *tmpA, *tmpH, *tmpG;
static uint32_t cap_tmp;

static void tmp_grow(uint32_t n)
{
    if (n <= cap_tmp) return;
    cap_tmp = n * 2;
    tmpR = realloc(tmpR, cap_tmp * sizeof *tmpR); tmpO = realloc(tmpO, cap_tmp * sizeof *tmpO);
    tmpD = realloc(tmpD, cap_tmp * sizeof *tmpD); tmpA = realloc(tmpA, cap_tmp * sizeof *tmpA);
    tmpH = realloc(tmpH, cap_tmp * sizeof *tmpH); tmpG = realloc(tmpG, cap_tmp * sizeof *tmpG);
}

static int open_under(const Tree *t, uint32_t i, int depth) { return !t->n[i].collapsed && depth < MAX_DEPTH; }

/* the green's size from its files: as near square as they go */
static void green(Tree *t, uint32_t i, int show_hidden, int *cols_out, float *cell_out)
{
    Node *n = &t->n[i];
    uint32_t nf, *f = village_files(t, i, show_hidden, &nf);
    float cell = 0;
    for (uint32_t k = 0; k < nf; k++) if (foot(&t->n[f[k]]) > cell) cell = foot(&t->n[f[k]]);
    cell += CELL_GAP;
    int cols = nf ? (int)ceilf(sqrtf((float)nf)) : 1;
    float fw = cols * cell, fd = files_depth(cols, cell);
    if (n->order == O_TYPE && nf) lay_patches(t, f, &fw, &fd);
    n->w = fmaxf(2.4f, fw + 2 * MARGIN);
    n->d = fmaxf(2.4f, fd + 2 * MARGIN);
    n->h = PLATFORM_H;
    if (cols_out) *cols_out = cols;
    if (cell_out) *cell_out = cell;
}

/* pass 1, from the leaves up: each green, and where its subfolders go round it */
static void measure(Tree *t, uint32_t i, int depth, int show_hidden)
{
    Node *n = &t->n[i];
    green(t, i, show_hidden, NULL, NULL);
    n->area = n->w * n->d;
    float r0 = own(n);
    int nk = 0;
    if (open_under(t, i, depth))
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
            if (!is_dir(t, c, show_hidden)) continue;
            measure(t, c, depth + 1, show_hidden);
            n->area += t->n[c].area;
            nk++;
        }
    outer[i] = 0;
    if (!nk) { reach[i] = r0 + 0.6f; return; }
    tmp_grow((uint32_t)nk);
    int k = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        if (!is_dir(t, c, show_hidden)) continue;
        tmpR[k] = reach[c]; tmpO[k] = own(&t->n[c]); k++;
    }
    /* a few: each a lane of its own, unless that pushes them far out; many: in rings */
    float pushed = 0, far = 0;
    int ringed = nk > RING_FROM;
    if (!ringed) {
        far = arrange(nk, tmpR, tmpO, r0, 0, way_in(r0 + 1.0f), tmpD, tmpA, tmpH, &pushed);
        ringed = pushed > fmaxf(8.0f, 1.5f * r0);
    }
    if (ringed) far = rings(nk, tmpR, r0, tmpD, tmpA, tmpH, tmpG, &outer[i]);
    k = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        if (!is_dir(t, c, show_hidden)) continue;
        dist[c] = tmpD[k]; rel[c] = tmpA[k]; wide[c] = tmpH[k]; onring[c] = ringed ? tmpG[k] : 0; k++;
    }
    if (ringed) outer[i] += LANE / 2;
    reach[i] = fmaxf(far, outer[i] + LANE);
}

/* ---- the lanes -------------------------------------------------------------------- */

/* A lane from (x0, z0) to (x1, z1), winding a little to one side and back
 * (none when short): its points, the first and last included. side: which way. */
static int wind(float x0, float z0, float x1, float z1, float amp, float side, float *xz, int max)
{
    float dx = x1 - x0, dz = z1 - z0, L = sqrtf(dx * dx + dz * dz);
    int n = L > 4 * WIND_STEP && amp > 0.05f ? (int)ceilf(L / WIND_STEP) : 1;
    if (n + 1 > max) n = max - 1;
    float px = L > 0 ? -dz / L : 0, pz = L > 0 ? dx / L : 0;
    for (int k = 0; k <= n; k++) {
        float s = (float)k / n, o = amp * side * sinf((float)M_PI * s) * sinf((float)M_PI * s);
        xz[k * 2] = x0 + dx * s + px * o;
        xz[k * 2 + 1] = z0 + dz * s + pz * o;
    }
    return n + 1;
}

/* how far a lane to a child may wander: well inside its wedge */
static float amp_of(float d, float half, float R) { return fminf(fminf(0.08f * d, 0.3f * R), fminf(1.6f, 0.25f * d * tanf(fminf(half, 1.2f)))); }

static float lane_xz[MAXPT * 2], wind_xz[MAXPT * 2];

/* The lane from folder p (at px, pz, its way in from angle back) out to its
 * child c, at angle a and distance D: from p's middle out of its green (or,
 * for a child in a ring, out along the way in to its ring and round it),
 * winding out to c, across c's own rings if it has any, to c's green, to c's
 * middle. In xz; how many points. The part that's c's alone starts at
 * lane_from(); its last two points are where it meets c's green, and c. */
static int lane(const Tree *t, uint32_t p, uint32_t c, float px, float pz, float back, float a, float D, float half, float *xz, int max)
{
    const Node *P = &t->n[p], *C = &t->n[c];
    float cx = px + D * dirx(a), cz = pz + D * dirz(a);
    float e1 = C->d / 2, ex = cx - e1 * dirx(a), ez = cz - e1 * dirz(a);   /* (it faces this way: its front edge) */
    float o1 = outer[c] > e1 ? outer[c] : e1, tx = cx - o1 * dirx(a), tz = cz - o1 * dirz(a);
    float side = (c & 1) ? 1.0f : -1.0f, sx, sz, amp;
    int n = 1, skip = 0;
    xz[0] = px; xz[1] = pz;
    if (onring[c] > 0) {                                 /* out to its ring, round it */
        float r = onring[c], d = wrap(a - back);
        int steps = (int)ceilf(fabsf(d) / ARC_STEP);
        for (int k = 0; k <= steps && n < max; k++) {
            float b = back + d * (steps ? (float)k / steps : 0);
            xz[n * 2] = px + r * dirx(b); xz[n * 2 + 1] = pz + r * dirz(b); n++;
        }
        sx = px + r * dirx(a); sz = pz + r * dirz(a);
        amp = 0;
        skip = 1;                                        /* (the ring's last point is where it starts) */
    } else {
        float e0 = edge(P->w, P->d, a + yaw_of[p]);
        sx = px + e0 * dirx(a); sz = pz + e0 * dirz(a);
        amp = amp_of(D - o1, half, reach[c]);
    }
    int m = wind(sx, sz, tx, tz, amp, side, wind_xz, MAXPT);
    for (int k = skip; k < m && n < max; k++) { xz[n * 2] = wind_xz[k * 2]; xz[n * 2 + 1] = wind_xz[k * 2 + 1]; n++; }
    if (o1 > e1 && n < max) { xz[n * 2] = ex; xz[n * 2 + 1] = ez; n++; }   /* straight in across its rings */
    if (n < max) { xz[n * 2] = cx; xz[n * 2 + 1] = cz; n++; }
    return n;
}

static int lane_from(uint32_t c, float back, float a) { return onring[c] > 0 ? 1 + (int)ceilf(fabsf(wrap(a - back)) / ARC_STEP) : 1; }

/* ---- pass 2: put each folder, its files and its lanes where they go ------------------- */

/* a lane round (x, z) at radius r, from angle back + lo to back + hi */
static void ring_lane(Scene *s, float x, float y, float z, float r, float back, float lo, float hi)
{
    int steps = (int)ceilf((hi - lo) / ARC_STEP);
    for (int k = 0; k < steps; k++) {
        float b0 = back + lo + (hi - lo) * k / steps, b1 = back + lo + (hi - lo) * (k + 1) / steps;
        slope(s, x + r * dirx(b0), y, z + r * dirz(b0), x + r * dirx(b1), y, z + r * dirz(b1));
    }
}

static float *back_of;               /* by node: the angle its way in comes from */

static void place(Tree *t, Scene *s, uint32_t i, float x, float z, float back, int depth, int show_hidden)
{
    Node *n = &t->n[i];
    float y = ground(n);
    n->x = x; n->z = z;
    n->arm = 0;
    n->ox = n->oz = 0;
    n->span = 2 * reach[i];
    back_of[i] = back;
    float yw = yaw_of[i] = facing(back);
    uint8_t rgb[3];
    H->kind_colour(n, rgb);
    box(s, x, y, z, n->w, PLATFORM_H, n->d, rgb, 128, i)->yaw = yw;
    grow((void **)&s->dirs, &s->cap_dirs, s->ndirs + 1, sizeof *s->dirs);
    s->dirs[s->ndirs++] = i;

    int cols; float cell;
    green(t, i, show_hidden, &cols, &cell);
    uint32_t nf, *f = village_files(t, i, show_hidden, &nf);
    int by_type = n->order == O_TYPE && nf;
    float pw, pd;
    if (by_type) lay_patches(t, f, &pw, &pd);
    uint32_t pr = 0;                                    /* (by type: the patch file k is on) */
    for (uint32_t k = 0; k < nf; k++) {
        Node *fn = &t->n[f[k]];
        fn->w = fn->d = foot(fn);
        fn->h = height(fn);
        fn->arm = 0;
        float lx, lz;                                   /* from the front, by the way in */
        if (by_type) {
            while (k >= runs[pr].at + runs[pr].n) pr++;
            const Patch *p = &pat[pr];
            uint32_t j = k - runs[pr].at;
            lx = -n->w / 2 + MARGIN + p->x + p->cell * ((float)(j % (uint32_t)p->cols) + 0.5f);
            lz = n->d / 2 - MARGIN - p->z - p->cell * ((float)(j / (uint32_t)p->cols) + 0.5f);
        } else {
            int col; float in;
            file_slot(k, cols, cell, &col, &in);
            lx = -n->w / 2 + MARGIN + cell * ((float)col + 0.5f);
            lz = n->d / 2 - MARGIN - in;
        }
        fn->x = x + rot_x(lx, lz, yw);
        fn->z = z + rot_z(lx, lz, yw);
        H->kind_colour(fn, rgb);
        box(s, fn->x, y + PLATFORM_H, fn->z, fn->w, fn->h, fn->d, rgb, 255, f[k])->yaw = yw;
    }
    if (by_type)                                        /* each type's patch, its heading at the front */
        for (uint32_t q = 0; q < nruns; q++) {
            const Patch *p = &pat[q];
            float lx = -n->w / 2 + MARGIN + p->x + p->w / 2, lz = n->d / 2 - MARGIN - p->z, mz = lz - p->d / 2;
            H->kind_colour(&t->n[runs[q].id], rgb);
            box(s, x + rot_x(lx, mz, yw), y + PLATFORM_H, z + rot_z(lx, mz, yw), p->w + 0.1f, PATCH_H, p->d + 0.1f, rgb, 128, i)->yaw = yw;
            add_group(s, x + rot_x(lx, lz + 0.05f, yw), z + rot_z(lx, lz + 0.05f, yw), p->w, q);
        }
    if (!open_under(t, i, depth)) return;

    float fwd = back + (float)M_PI;
    enum { RINGS = 32 };
    float ring_r[RINGS], ring_lo[RINGS], ring_hi[RINGS];   /* each ring round it: how far round it's used */
    int nring = 0;
    int nk = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        if (!is_dir(t, c, show_hidden)) continue;
        float a = fwd + rel[c];
        int m = lane(t, i, c, x, z, back, a, dist[c], wide[c], lane_xz, MAXPT);
        /* draw it from where it leaves this green (or the ring) to where it meets the child's */
        int from = lane_from(c, back, a);
        road_for(i, c);
        for (int k = from; k + 1 < m - 1; k++)
            slope(s, lane_xz[k * 2], y, lane_xz[k * 2 + 1], lane_xz[k * 2 + 2], y, lane_xz[k * 2 + 3]);
        if (onring[c] > 0) {                            /* the rings: each drawn once, as far round as it's used */
            float d = wrap(a - back);
            int r = 0;
            while (r < nring && ring_r[r] != onring[c]) r++;
            if (r == nring && nring < RINGS) { ring_r[r] = onring[c]; ring_lo[r] = ring_hi[r] = 0; nring++; }
            if (r < nring) { ring_lo[r] = fminf(ring_lo[r], d); ring_hi[r] = fmaxf(ring_hi[r], d); }
        }
        nk++;
        place(t, s, c, x + dist[c] * dirx(a), z + dist[c] * dirz(a), a + (float)M_PI, depth + 1, show_hidden);
    }
    road_for(i, i);                                     /* the rings: each drawn once, one arc, as far round as it's used */
    for (int r = 0; r < nring; r++) ring_lane(s, x, y, z, ring_r[r], back, ring_lo[r], ring_hi[r]);
    (void)nk;
}

/* ---- the places round the computer -------------------------------------------------- */

#define MAX_PLACES 64
#define HUB_R 4.2f                   /* the town square round the computer */
typedef struct {
    int      isl, part;
    uint32_t root;                   /* its folder, or NONE: a base to click to mount it */
    int      hill;                   /* on the network: up on a hill */
    float    w, d;                   /* its green (or base) */
    float    R;                      /* the circle that holds it all, meadow and hill included */
    float    hill_r;                 /* its hill's half-width */
    float    D, a, half;             /* how far from the computer, at what angle, its wedge */
    float    x, z;
} Place;
static Place pl[MAX_PLACES];
static int npl;
static float hub_r;                  /* the lane round the computer (0: none) */

/* a drive's meadow and its gauge, eject button and mark; a hill for the network */
static void dress_place(Scene *s, Island *is, int k, const Place *q)
{
    const uint8_t *ink = H->colour(is->offline ? LK_DRIVE_OFFLINE : LK_DRIVE), *alert = H->colour(LK_ALERT);
    int p = q->part;
    float y = q->hill ? HILL_Y : 0, back = q->a + (float)M_PI, yw = facing(back);
    /* in the green's own frame: x across, +z towards the computer */
    float lx0 = -q->w / 2 - ISLE, lx1 = q->w / 2 + ISLE, lz0 = -q->d / 2 - ISLE, lz1 = q->d / 2 + ISLE;
    if (is->full[p] >= 0) {                              /* the gauge, across the way in, in front of the green */
        float f = fminf(is->full[p], 1), gl = fminf(q->w, q->d) * 0.8f + 1.0f, gr = q->d / 2 + 1.3f;
        float gx = q->x + gr * dirx(back), gz = q->z + gr * dirz(back), gy = -back;
        Box *g = box(s, gx, y, gz, gl, 0.1f, 0.6f, ink, 250, DRV_ID(k, p, DW_GAUGE));
        g->yaw = gy;
        if (f > 0.004f) {
            float off = -gl / 2 + gl * f / 2;               /* from its left end, seen from the computer */
            float ox = cosf(back) * off, oz = sinf(back) * off;
            Box *b = box(s, gx + ox, y, gz + oz, gl * f, 0.18f, 0.6f, f > 0.9f ? alert : ink, 255, DRV_ID(k, p, DW_GAUGE));
            b->yaw = gy;
        }
        lx0 = fminf(lx0, -gl / 2 - 0.8f); lx1 = fmaxf(lx1, gl / 2 + 0.8f);   /* the meadow out round it */
        lz1 = fmaxf(lz1, gr + 1.2f);
    }
    float cy = y + (q->root != NONE ? PLATFORM_H : 0.02f), bl = q->w / 2 - 0.7f, bz = -q->d / 2 + 0.7f;
    if (is->eject == p) {
        box(s, q->x + rot_x(bl, bz, yw), cy, q->z + rot_z(bl, bz, yw), 0.95f, 0.22f, 0.95f, ink, 255, DRV_ID(k, p, DW_EJECT))->yaw = yw;
        bl -= 1.2f;
    }
    if (is->mark[p]) box(s, q->x + rot_x(bl, bz, yw), cy, q->z + rot_z(bl, bz, yw), 0.95f, 0.22f, 0.95f, ink, 255, DRV_ID(k, p, is->mark[p]))->yaw = yw;
    float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
    if (q->hill) {                                       /* a hill: two squares, one turned, an octagon */
        float hw = q->hill_r * 2;
        box(s, q->x, GROUND_Y, q->z, hw, HILL_Y - GROUND_Y + 0.02f, hw, ink, 251, DRV_ID(k, SLAB_PART, DW_SLAB));
        Box *b = box(s, q->x, GROUND_Y, q->z, hw, HILL_Y - GROUND_Y + 0.019f, hw, ink, 251, DRV_ID(k, SLAB_PART, DW_SLAB));
        b->yaw = (float)M_PI / 4;
        float r = q->hill_r * 1.0824f;
        x0 = q->x - r; x1 = q->x + r; z0 = q->z - r; z1 = q->z + r;
    } else {                                             /* the common, turned with its green */
        float mx = (lx0 + lx1) / 2, mz = (lz0 + lz1) / 2;
        box(s, q->x + rot_x(mx, mz, yw), GROUND_Y, q->z + rot_z(mx, mz, yw), lx1 - lx0, y - GROUND_Y + 0.02f, lz1 - lz0, ink, 251,
            DRV_ID(k, SLAB_PART, DW_SLAB))->yaw = yw;
        for (int c = 0; c < 4; c++) {
            float lx = c & 1 ? lx1 : lx0, lz = c & 2 ? lz1 : lz0;
            float wx = q->x + rot_x(lx, lz, yw), wz = q->z + rot_z(lx, lz, yw);
            x0 = fminf(x0, wx); x1 = fmaxf(x1, wx); z0 = fminf(z0, wz); z1 = fmaxf(z1, wz);
        }
    }
    is->x0 = fminf(is->x0, x0); is->x1 = fmaxf(is->x1, x1);
    is->z0 = fminf(is->z0, z0); is->z1 = fmaxf(is->z1, z1);
}

/* where the lane from the computer meets a place: the foot of its hill, or its meadow's edge */
static float place_near(const Place *q) { return q->D - (q->hill ? q->hill_r * 1.0824f + RAMP_L : q->d / 2 + 3.0f); }
static float place_top(const Place *q) { return q->D - (q->hill ? q->hill_r * 1.0824f : q->d / 2 + 3.0f); }

static void village_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl)
{
    road_for(NONE, NONE);
    s->nboxes = s->nlines = s->nbeams = s->ndbeams = s->ndirs = s->ngroups = s->nroad_of = 0;
    memset(s->arm, 0, sizeof s->arm);
    s->arm[0] = (Arm){.ox = 0, .oz = 0, .fx = 0, .fz = -1, .rx = 1, .rz = 0, .yaw = 0, .used = 1};
    if (!t->count) return;
    if (t->count > cap_n) {
        cap_n = t->count;
        reach = realloc(reach, cap_n * sizeof *reach);
        dist = realloc(dist, cap_n * sizeof *dist);
        rel = realloc(rel, cap_n * sizeof *rel);
        onring = realloc(onring, cap_n * sizeof *onring);
        outer = realloc(outer, cap_n * sizeof *outer);
        wide = realloc(wide, cap_n * sizeof *wide);
        back_of = realloc(back_of, cap_n * sizeof *back_of);
        yaw_of = realloc(yaw_of, cap_n * sizeof *yaw_of);
    }

    /* every place, with what's open under it: how big a circle each needs */
    npl = 0;
    for (int k = 0; k < (nisl ? nisl : 1); k++) {
        Island *is = nisl ? &isl[k] : NULL;
        for (int p = 0; p < (is ? is->nparts : 1) && npl < MAX_PLACES; p++) {
            Place *q = &pl[npl++];
            memset(q, 0, sizeof *q);
            q->isl = k; q->part = p;
            q->hill = is && is->sky;
            uint32_t r = k == 0 ? 0 : is->root[p];
            q->root = r != NONE && r < t->count && (k == 0 || t->n[r].island) ? r : NONE;
            if (q->root != NONE) {
                measure(t, q->root, 1, show_hidden);
                q->w = t->n[q->root].w; q->d = t->n[q->root].d;
                q->R = reach[q->root];
            } else { q->w = q->d = 3.4f; q->R = own(&(Node){.w = 3.4f, .d = 3.4f}); }
            if (q->hill) { q->hill_r = q->R + 1.2f; q->R = q->hill_r * 1.0824f + 0.6f; }
            else q->R += ISLE + 1.0f;                     /* its meadow, and the gauge in front */
        }
    }
    /* round the computer, the start folder's place at the back */
    float hub_own = HUB_R;
    hub_r = npl > RING_FROM ? hub_own + YARD + LANE / 2 : 0;
    tmp_grow((uint32_t)npl);
    float own_r[MAX_PLACES];
    for (int i = 0; i < npl; i++) { tmpR[i] = pl[i].R + (pl[i].hill ? RAMP_L : 0); own_r[i] = pl[i].R; }
    float D[MAX_PLACES], A[MAX_PLACES], HF[MAX_PLACES];
    arrange(npl, tmpR, own_r, hub_own, hub_r, 0, D, A, HF, NULL);
    /* (arrange starts at the left of the way in; the computer has none: turn
     * them all so the first place is at the back) */
    float turn = -(A[0]) + (float)M_PI;
    for (int i = 0; i < npl; i++) {
        Place *q = &pl[i];
        q->D = D[i]; q->half = HF[i];
        q->a = wrap(A[i] + turn + (float)M_PI);           /* (arrange's straight on is pi from the way in, at 0) */
        if (q->hill) q->D += RAMP_L;
        q->x = q->D * dirx(q->a); q->z = q->D * dirz(q->a);
    }

    /* each place, and what's under it, out in its own wedge */
    for (int i = 0; i < npl; i++) {
        Place *q = &pl[i];
        Island *is = nisl ? &isl[q->isl] : NULL;
        if (q->root != NONE) place(t, s, q->root, q->x, q->z, q->a + (float)M_PI, 1, show_hidden);
        else box(s, q->x, q->hill ? HILL_Y : 0, q->z, q->w, PLATFORM_H, q->d, H->colour(LK_DRIVE_OFFLINE), 252,
                 DRV_ID(q->isl, q->part, DW_BASE))->yaw = facing(q->a + (float)M_PI);
        if (is) {
            is->part_x[q->part] = is->base_x[q->part] = q->x;
            is->base_z[q->part] = q->z;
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

    /* the computer in the middle: a round town square (one box bent all the way
     * round its middle), the village notice board in it; a lane out to each
     * place, up a slope onto each hill */
    s->hubx = 0; s->hubz = 0;
    s->net_y = HILL_Y;
    Box *sq = box(s, 0, 0, -HUB_R / 2, TAU * HUB_R / 2, 0.3f, HUB_R, H->colour(LK_HUB_DESK), 128, HUB_ID);
    sq->bend = 2 / HUB_R;
    box(s, 0, 0.3f, 0, 3.4f, 2.4f, 0.4f, H->colour(LK_DRIVE), 255, HUB_ID);
    float lo = 0, hi = 0;
    for (int i = 0; i < npl && nisl; i++) {
        const Place *q = &pl[i];
        float a = q->a, t0 = hub_r > 0 ? hub_r : HUB_R, t1 = place_near(q), t2 = place_top(q);
        road_for(NONE, q->root);                           /* from the computer to the place */
        if (t1 > t0) {
            int m = wind(t0 * dirx(a), t0 * dirz(a), t1 * dirx(a), t1 * dirz(a), amp_of(t1 - t0, q->half, q->R) * 0.5f, (i & 1) ? 1 : -1, lane_xz, MAXPT);
            for (int k = 0; k + 1 < m; k++) slope(s, lane_xz[k * 2], 0, lane_xz[k * 2 + 1], lane_xz[k * 2 + 2], 0, lane_xz[k * 2 + 3]);
        }
        if (t2 > t1) slope(s, t1 * dirx(a), 0, t1 * dirz(a), t2 * dirx(a), q->hill ? HILL_Y : 0, t2 * dirz(a));
        if (q->hill && q->root != NONE) {                  /* over the hill's top to the green */
            float e = q->D - q->d / 2;
            if (e > t2) slope(s, t2 * dirx(a), HILL_Y, t2 * dirz(a), e * dirx(a), HILL_Y, e * dirz(a));
        }
        if (i == 0) lo = hi = wrap(a); else { lo = fminf(lo, wrap(a)); hi = fmaxf(hi, wrap(a)); }
    }
    if (hub_r > 0) {
        road_for(NONE, NONE);                              /* the ring round the computer */
        int steps = (int)ceilf((hi - lo) / ARC_STEP);
        for (int k = 0; k < steps; k++) {
            float b0 = lo + (hi - lo) * k / steps, b1 = lo + (hi - lo) * (k + 1) / steps;
            slope(s, hub_r * dirx(b0), 0, hub_r * dirz(b0), hub_r * dirx(b1), 0, hub_r * dirz(b1));
        }
        slope(s, 0, 0, -HUB_R, 0, 0, -hub_r);
    }

    s->minx = s->minz = 1e30f; s->maxx = s->maxz = -1e30f;
    for (uint32_t b = 0; b < s->nboxes; b++) {
        const Box *q = &s->boxes[b];
        float cx = q->x, cz = q->z, r = q->yaw != 0 ? sqrtf(q->w * q->w + q->d * q->d) / 2 : 0;
        if (q->bend != 0) {                              /* bent round a circle: all of that circle */
            cx += sinf(q->yaw) / q->bend; cz += cosf(q->yaw) / q->bend;
            r = 1 / q->bend + q->d / 2;
        }
        float hx = r > 0 ? r : q->w / 2, hz = r > 0 ? r : q->d / 2;
        s->minx = fminf(s->minx, cx - hx); s->maxx = fmaxf(s->maxx, cx + hx);
        s->minz = fminf(s->minz, cz - hz); s->maxz = fmaxf(s->maxz, cz + hz);
    }
    s->arm[0].lo = s->minx; s->arm[0].hi = s->maxx; s->arm[0].front = s->maxz + 2;
}

/* ---- the way by lane, for copies and moves: along the lanes build drew -------------- */

static int put(float *xyz, int n, int max, float x, float y, float z)
{
    if (n < 0 || n >= max) return -1;
    xyz[n * 3] = x; xyz[n * 3 + 1] = y; xyz[n * 3 + 2] = z;
    return n + 1;
}

/* which place a folder is under; -1: not laid out */
static int place_of(const Tree *t, uint32_t i)
{
    for (uint32_t a = i; a != NONE && a < t->count; a = t->n[a].parent)
        for (int k = 0; k < npl; k++)
            if (pl[k].root == a) return a < cap_n && i < cap_n ? k : -1;
    return -1;
}

static int village_way(const Tree *t, const Scene *s, const Island *isl, int nisl, uint32_t from, uint32_t to,
                       float *xyz, int max)
{
    int n = 0;
    (void)isl;
    if (to == NONE || to >= t->count) return 0;
    int q = place_of(t, to);
    if (q < 0) return 0;
    if (from == NONE) {                                  /* the computer, out along the place's lane */
        if (pl[q].root != to || !nisl) return 0;
        const Place *p = &pl[q];
        float a = p->a, t0 = hub_r > 0 ? hub_r : HUB_R, t1 = place_near(p), t2 = place_top(p), y = ground(&t->n[to]);
        n = put(xyz, n, max, s->hubx, 0, s->hubz);
        int m = t1 > t0 ? wind(t0 * dirx(a), t0 * dirz(a), t1 * dirx(a), t1 * dirz(a), amp_of(t1 - t0, p->half, p->R) * 0.5f, (q & 1) ? 1 : -1, lane_xz, MAXPT) : 0;
        for (int k = 0; k < m; k++) n = put(xyz, n, max, lane_xz[k * 2], 0, lane_xz[k * 2 + 1]);
        n = put(xyz, n, max, t2 * dirx(a), y, t2 * dirz(a));
        n = put(xyz, n, max, t->n[to].x, y, t->n[to].z);
        return n < 0 ? 0 : n;
    }
    if (place_of(t, from) != q) return 0;
    uint32_t chain[MAX_DEPTH];                           /* to, back up to from */
    int nc = 0;
    for (uint32_t a = to; a != from; a = t->n[a].parent) {
        if (a == NONE || nc == MAX_DEPTH) return 0;
        chain[nc++] = a;
    }
    float y = ground(&t->n[from]);
    n = put(xyz, n, max, t->n[from].x, y, t->n[from].z);
    uint32_t p = from;
    for (int k = nc - 1; k >= 0; k--) {                  /* out along each lane in turn */
        uint32_t c = chain[k];
        const Node *P = &t->n[p];
        float back = back_of[p], a = back + (float)M_PI + rel[c];
        int m = lane(t, p, c, P->x, P->z, back, a, dist[c], wide[c], lane_xz, MAXPT);
        for (int j = 1; j < m; j++) n = put(xyz, n, max, lane_xz[j * 2], y, lane_xz[j * 2 + 1]);
        if (n < 0) return 0;
        p = c;
    }
    return n;
}

/* ---- search results: on a green of their own, left of everything --------------------- */

static void village_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base)
{
    road_for(NONE, NONE);
    if (!n || !t->count) return;
    int cols = (int)ceilf(sqrtf((float)n));
    float cell = 2.4f;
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

static const AtlasLayout VILLAGE = {
    ATLAS_LAYOUT_VERSION, "village", "Village",
    "Each folder a village green, its subfolders' greens round it, lanes between",
    village_build, village_search, village_files, village_way,
};

__attribute__((visibility("default"))) const AtlasLayout *atlas_layout_v1(const AtlasHost *host);
__attribute__((visibility("default"))) const AtlasLayout *atlas_layout_v1(const AtlasHost *host)
{
    if (!host || host->version != ATLAS_LAYOUT_VERSION || host->node_size != sizeof(Node) || host->tree_size != sizeof(Tree)
        || host->scene_size != sizeof(Scene) || host->island_size != sizeof(Island) || host->box_size != sizeof(Box))
        return NULL;
    H = host;
    return &VILLAGE;
}

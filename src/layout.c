#include "layout.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define GAP       0.3f    /* space between file blocks */
#define MARGIN    0.55f   /* platform border around its files */
#define AISLE     0.9f    /* between the patches of different types */
#define PATCH_H   0.05f
#define SIB_GAP   2.5f    /* space between neighbouring subtrees */
#define LINE_Y    0.12f
#define MARK_STRIP 1.3f   /* along a drive base's front, for the eject button and marks */

static const uint8_t PALETTE[C_COUNT][3] = {
    [C_DIR]     = { 79, 227, 255},   /* cyan edges on indigo */
    [C_IMAGE]   = {255,  79, 216},   /* pink */
    [C_VIDEO]   = {255, 184,  79},   /* amber */
    [C_AUDIO]   = { 57, 255,  20},   /* green */
    [C_DOC]     = { 79, 227, 255},   /* cyan */
    [C_CODE]    = { 51, 242, 191},   /* mint */
    [C_ARCHIVE] = {178, 171, 230},   /* lilac */
    [C_EXEC]    = {255, 107,  79},   /* orange-red */
    [C_OTHER]   = {216, 212, 240},   /* soft white */
};

void layout_colour(const Node *n, uint8_t rgb[3])
{
    const uint8_t *c = PALETTE[n->cat < C_COUNT ? n->cat : C_OTHER];
    float k = n->hidden ? 0.55f : 1.0f;
    for (int i = 0; i < 3; i++) rgb[i] = (uint8_t)(c[i] * k);
}

static int shown(const Node *n, int show_hidden) { return show_hidden || !n->hidden; }

/* Size is shown on a curve, not to scale: every 1000x more data adds about one
 * block width. Blocks stay low so their labels can be read from above. */
float file_foot(uint64_t size) { return 0.45f + 0.32f * log10f(1.0f + (float)size / 1000.0f); }
float file_height(uint64_t size) { return 0.25f + 0.06f * log10f(1.0f + (float)size); }

/* ---- arranging a platform: by name, newest first, or in groups by type ---------- */

static const Tree *ST;                       /* for the sorts below */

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
    const char *tx = tree_type(ST, a), *ty = tree_type(ST, b);
    int d = strcasecmp(tx, ty);
    if (d) return d;
    if (!*tx && x->cat != y->cat) return x->cat < y->cat ? -1 : 1;
    d = strcasecmp(tree_name(ST, a), tree_name(ST, b));
    return d ? d : by_place(a, b);
}

typedef struct { uint32_t at, n, id; } Run;  /* a type's files, in the sorted list */

static int cmp_run(const void *pa, const void *pb)       /* kinds together, biggest group first */
{
    const Run *a = pa, *b = pb;
    const Node *x = &ST->n[a->id], *y = &ST->n[b->id];
    if (x->cat != y->cat) return x->cat < y->cat ? -1 : 1;
    if (a->n != b->n) return a->n > b->n ? -1 : 1;
    return a->at < b->at ? -1 : 1;
}

static Run *runs;
static uint32_t nruns, cap_runs;

static void grow(void **p, uint32_t *cap, uint32_t need, size_t sz);

uint32_t *layout_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *count)
{
    static uint32_t *ids, *tmp, cap, captmp;
    uint32_t n = 0;
    nruns = 0;
    for (uint32_t c = t->n[dir].first; c != NONE; c = t->n[c].next) {       /* kept in name order */
        if (t->n[c].kind == K_DIR || !shown(&t->n[c], show_hidden)) continue;
        grow((void **)&ids, &cap, n + 1, sizeof *ids);
        ids[n++] = c;
    }
    *count = n;
    ST = t;
    if (!n) return ids;
    if (t->n[dir].order == O_NEWEST) qsort(ids, n, sizeof *ids, cmp_newest);
    if (t->n[dir].order != O_TYPE) return ids;

    qsort(ids, n, sizeof *ids, cmp_type);
    for (uint32_t k = 0; k < n; k++) {
        if (nruns && tree_same_type(t, ids[k], runs[nruns - 1].id)) { runs[nruns - 1].n++; continue; }
        grow((void **)&runs, &cap_runs, nruns + 1, sizeof *runs);
        runs[nruns++] = (Run){k, 1, ids[k]};
    }
    qsort(runs, nruns, sizeof *runs, cmp_run);
    grow((void **)&tmp, &captmp, n, sizeof *tmp);
    uint32_t o = 0;
    for (uint32_t r = 0; r < nruns; r++) {
        memcpy(tmp + o, ids + runs[r].at, runs[r].n * sizeof *ids);
        runs[r].at = o;
        o += runs[r].n;
    }
    memcpy(ids, tmp, n * sizeof *ids);
    return ids;
}

/* Pack some files in rows (front-left first), blocks of different widths side by
 * side. Without place: only how much room they take. */
#define GHOST_FOOT 1.0f
#define GHOST_H    0.06f
static float foot_of(const Node *f) { return f->ghost ? GHOST_FOOT : file_foot(f->size); }

static void pack_rows(Tree *t, const uint32_t *ids, uint32_t n, float left, float front, int place, float *w, float *d)
{
    float area = 0;
    for (uint32_t k = 0; k < n; k++) { float cell = foot_of(&t->n[ids[k]]) + GAP; area += cell * cell; }
    float roww = sqrtf(area) * 1.15f, x = 0, z = 0, rowd = 0, maxw = 0;
    for (uint32_t k = 0; k < n; k++) {
        Node *f = &t->n[ids[k]];
        float s = foot_of(f), cell = s + GAP;
        if (x > 0 && x + cell > roww) { z += rowd; x = 0; rowd = 0; }
        if (place) {
            f->x = left + x + cell / 2;
            f->z = front - z - cell / 2;
            f->w = f->d = s;
            f->h = f->ghost ? GHOST_H : file_height(f->size);
        }
        x += cell;
        if (cell > rowd) rowd = cell;
        if (x > maxw) maxw = x;
    }
    *w = maxw; *d = z + rowd;
}

static void add_box(Scene *s, float x, float y, float z, float w, float h, float d,
                    const uint8_t rgb[3], uint8_t a, uint32_t id);

/* A folder's files on its platform. With a scene: put them there. Without: only
 * work out the platform's size. */
static void pack_files(Tree *t, Scene *s, uint32_t i, int show_hidden)
{
    Node *n = &t->n[i];
    uint32_t count;
    uint32_t *ids = layout_files(t, i, show_hidden, &count);
    float strip = n->parent == NONE && i != 0 ? MARK_STRIP : 0;   /* a drive's base: room in front for its marks */
    float left = n->x - n->w / 2 + MARGIN, front = n->z + n->d / 2 - MARGIN - strip, w = 0, d = 0;
    if (n->order != O_TYPE) pack_rows(t, ids, count, left, front, s != NULL, &w, &d);
    else {
        /* every type on a patch of its own, patches in rows with aisles between */
        float area = 0, gw, gd, x = 0, z = 0, rowd = 0;
        for (uint32_t r = 0; r < nruns; r++) {
            pack_rows(t, ids + runs[r].at, runs[r].n, 0, 0, 0, &gw, &gd);
            area += (gw + AISLE) * (gd + AISLE);
        }
        float roww = sqrtf(area) * 1.25f;
        for (uint32_t r = 0; r < nruns; r++) {
            pack_rows(t, ids + runs[r].at, runs[r].n, 0, 0, 0, &gw, &gd);
            if (x > 0 && x + gw > roww) { z += rowd + AISLE; x = 0; rowd = 0; }
            if (s) {
                uint8_t rgb[3];
                layout_colour(&t->n[runs[r].id], rgb);
                pack_rows(t, ids + runs[r].at, runs[r].n, left + x, front - z, 1, &gw, &gd);
                add_box(s, left + x + gw / 2, PLATFORM_H, front - z - gd / 2, gw + 0.1f, PATCH_H, gd + 0.1f, rgb, 128, i);
                grow((void **)&s->groups, &s->cap_groups, s->ngroups + 1, sizeof *s->groups);
                s->groups[s->ngroups++] = (Group){left + x + gw / 2, front - z + 0.05f, gw, runs[r].id, runs[r].n};
            }
            if (x + gw > w) w = x + gw;
            x += gw + AISLE;
            if (gd > rowd) rowd = gd;
        }
        d = z + rowd;
    }
    if (!s) {
        n->w = w + 2 * MARGIN;
        n->d = d + 2 * MARGIN + strip;
        float least = strip ? 3.4f : 2.2f;
        if (n->w < least) n->w = least;
        if (n->d < least) n->d = least;
    }
}

/* Many subfolders don't go in one long row: they wrap into a block of rows,
 * about WRAP_ASPECT times wider than deep, with the road running up an aisle
 * in the middle and a cross street in front of each row. Up to WRAP_MIN wide
 * it stays one row, as it always was. */
#define WRAP_MIN    60.0f
#define WRAP_ASPECT 2.5f
#define TRUNK_GAP   3.0f  /* the aisle the road runs up */

/* rows no wider than W, in order; returns how many, starts in brk */
static int fill_rows(Tree *t, const uint32_t *kid, int n, float W, int *brk)
{
    int nr = 0;
    float row = 0;
    brk[nr++] = 0;
    for (int k = 0; k < n; k++) {
        float w = t->n[kid[k]].w, add = row > 0 ? SIB_GAP + w : w;   /* by their own size: opening one never re-wraps */
        if (row > 0 && row + add > W + 0.01f) { brk[nr++] = k; row = w; }
        else row += add;
    }
    return nr;
}

/* the shown subfolders of i, and where each row starts (indices into kid);
 * returns the number of rows. kid and brk are malloc'd for the caller */
static int break_rows(Tree *t, uint32_t i, int show_hidden, uint32_t **kidp, int **brkp, int *nkid)
{
    int n = 0, cap = 0, nr = 0;
    uint32_t *kid = NULL;
    float total = 0, depth = 0;
    for (uint32_t c = t->n[i].first; c != NONE; c = t->n[c].next) {
        Node *k = &t->n[c];
        if (k->kind != K_DIR || !shown(k, show_hidden)) continue;
        if (n == cap) { cap = cap ? cap * 2 : 32; kid = realloc(kid, (size_t)cap * sizeof *kid); }
        kid[n++] = c;
        total += k->w; depth += k->d;
    }
    int *brk = malloc((size_t)(n ? n : 1) * sizeof *brk);
    *kidp = kid; *brkp = brk; *nkid = n;
    if (!n) return 0;
    total += SIB_GAP * (n - 1);
    float W = total;                              /* one row */
    if (total > WRAP_MIN) {
        W = sqrtf(total * (depth / n + LEVEL_GAP) * WRAP_ASPECT);
        if (W < WRAP_MIN) W = WRAP_MIN;
    }
    nr = fill_rows(t, kid, n, W, brk);
    if (nr > 1) {                                 /* as many rows, but even: no lone one at the back */
        float even = total / nr;
        while (even < W && fill_rows(t, kid, n, even, brk) > nr) even *= 1.03f;
        nr = fill_rows(t, kid, n, even < W ? even : W, brk);
    }
    return nr;
}

/* in a block, where row a..b splits either side of the aisle: the first on the
 * right, about evenly by width (at least one on the left) */
static int split_row(Tree *t, const uint32_t *kid, int a, int b)
{
    float sum = SIB_GAP * (b - a - 1), run = 0;
    for (int k = a; k < b; k++) sum += t->n[kid[k]].span;
    int split = a;
    while (split < b) {
        float w = t->n[kid[split]].span;
        if (run + w / 2 > sum / 2) break;
        run += w + SIB_GAP; split++;
    }
    if (split == a && b - a > 1) split = a + 1;
    return split;
}

/* pass 1: platform sizes, and how wide each folder's row of subfolders is */
static void measure(Tree *t, uint32_t i, int show_hidden)
{
    Node *n = &t->n[i];
    pack_files(t, NULL, i, show_hidden);
    float widest = 0;
    if (!n->collapsed) {
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
            Node *k = &t->n[c];
            if (k->kind == K_DIR && shown(k, show_hidden)) measure(t, c, show_hidden);
        }
        uint32_t *kid; int *brk, nk;
        int nr = break_rows(t, i, show_hidden, &kid, &brk, &nk);
        for (int r = 0; r < nr; r++) {
            int a = brk[r], b = r + 1 < nr ? brk[r + 1] : nk;
            float w;
            if (nr == 1) {
                w = SIB_GAP * (b - a - 1);
                for (int k = a; k < b; k++) w += t->n[kid[k]].span;
            } else {                                   /* centred on the aisle: as wide as twice its wider side */
                int split = split_row(t, kid, a, b);
                float l = TRUNK_GAP / 2, rt = TRUNK_GAP / 2;
                for (int k = a; k < split; k++) l += t->n[kid[k]].span + (k > a ? SIB_GAP : 0);
                for (int k = split; k < b; k++) rt += t->n[kid[k]].span + (k > split ? SIB_GAP : 0);
                w = 2 * (l > rt ? l : rt);
            }
            if (w > widest) widest = w;
        }
        free(kid); free(brk);
    }
    n->span = widest > n->w ? widest : n->w;
}

static void grow(void **p, uint32_t *cap, uint32_t need, size_t sz)
{
    if (need <= *cap) return;
    while (*cap < need) *cap = *cap ? *cap * 2 : 4096;
    *p = realloc(*p, *cap * sz);
}

static void add_box(Scene *s, float x, float y, float z, float w, float h, float d,
                    const uint8_t rgb[3], uint8_t a, uint32_t id)
{
    grow((void **)&s->boxes, &s->cap_boxes, s->nboxes + 1, sizeof(Box));
    s->boxes[s->nboxes++] = (Box){x, y, z, w, h, d, rgb[0], rgb[1], rgb[2], a, id};
}

static void add_line(Scene *s, float x0, float z0, float x1, float z1)
{
    grow((void **)&s->lines, &s->cap_lines, s->nlines + 2, sizeof(Vec3));
    s->lines[s->nlines++] = (Vec3){x0, LINE_Y, z0};
    s->lines[s->nlines++] = (Vec3){x1, LINE_Y, z1};
}

/* pass 2: positions, boxes and connecting lines.
 *
 * A folder's subfolders stand in one row behind it, each taking only its own
 * platform's width, so opening a folder never pushes its neighbours apart.
 * An open subfolder's own row goes behind everything laid out so far, at the
 * end of a road running straight back from it. */
static void place_self(Tree *t, Scene *s, uint32_t i, float x, float z, int show_hidden)
{
    Node *n = &t->n[i];
    n->x = x; n->z = z; n->h = PLATFORM_H;
    uint8_t rgb[3];
    layout_colour(n, rgb);
    add_box(s, x, 0, z, n->w, PLATFORM_H, n->d, rgb, 128, i);
    grow((void **)&s->dirs, &s->cap_dirs, s->ndirs + 1, sizeof(uint32_t));
    s->dirs[s->ndirs++] = i;
    if (x - n->w / 2 < s->minx) s->minx = x - n->w / 2;
    if (x + n->w / 2 > s->maxx) s->maxx = x + n->w / 2;
    if (z + n->d / 2 > s->maxz) s->maxz = z + n->d / 2;
    if (z - n->d / 2 < s->minz) s->minz = z - n->d / 2;

    pack_files(t, s, i, show_hidden);
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *fn = &t->n[c];
        if (fn->kind == K_DIR || !shown(fn, show_hidden)) continue;
        layout_colour(fn, rgb);
        add_box(s, fn->x, PLATFORM_H, fn->z, fn->w, fn->h, fn->d, rgb, fn->ghost ? 253 : 255, c);   /* 253: the shader makes it glow */
    }
}

/* Lay out folder i's subfolders with the crossbar of its road at depth mid.
 * Returns the deepest z used, so the next road can start behind it. */
static float place_children(Tree *t, Scene *s, uint32_t i, float mid, int show_hidden)
{
    Node *n = &t->n[i];
    float deepest = n->z - n->d / 2;
    if (n->collapsed) return deepest;
    uint32_t *kid; int *brk, nk;
    int nr = break_rows(t, i, show_hidden, &kid, &brk, &nk);
    if (!nr) { free(kid); free(brk); return deepest; }

    /* each subfolder takes a slot as wide as everything open under it (its
     * span), so what's open behind one never runs into its neighbours' */
    float rmid = mid, road_at = n->z - n->d / 2;
    for (int r = 0; r < nr; r++) {
        int a = brk[r], b = r + 1 < nr ? brk[r + 1] : nk;
        /* the road: straight back from the folder, one stretch per cross street,
         * so it meets each one rather than crossing it */
        add_line(s, n->x, road_at, n->x, rmid);
        road_at = rmid;
        float front = rmid - LEVEL_GAP / 2, rowd = 0, lo = n->x, hi = n->x;
        /* where each one stands across: one row centred on the folder; in a
         * block, the row split either side of the aisle, about evenly */
        float xs[b - a > 0 ? b - a : 1];
        if (nr == 1) {
            float total = SIB_GAP * (b - a - 1);
            for (int k = a; k < b; k++) total += t->n[kid[k]].span;
            float cx = n->x - total / 2;
            for (int k = a; k < b; k++) { xs[k - a] = cx + t->n[kid[k]].span / 2; cx += t->n[kid[k]].span + SIB_GAP; }
        } else {
            int split = split_row(t, kid, a, b);      /* the first on the right */
            float cx = n->x - TRUNK_GAP / 2;
            for (int k = split - 1; k >= a; k--) { xs[k - a] = cx - t->n[kid[k]].span / 2; cx -= t->n[kid[k]].span + SIB_GAP; }
            cx = n->x + TRUNK_GAP / 2;
            for (int k = split; k < b; k++) { xs[k - a] = cx + t->n[kid[k]].span / 2; cx += t->n[kid[k]].span + SIB_GAP; }
        }
        for (int k = a; k < b; k++) {
            uint32_t c = kid[k];
            Node *kn = &t->n[c];
            float kx = xs[k - a], kz = front - kn->d / 2;
            if (kx < lo) lo = kx;
            if (kx > hi) hi = kx;
            add_line(s, kx, rmid, kx, front);       /* the spur to it */
            place_self(t, s, c, kx, kz, show_hidden);
            if (kz - kn->d / 2 < deepest) deepest = kz - kn->d / 2;
            if (kn->d > rowd) rowd = kn->d;
        }
        add_line(s, lo, rmid, hi, rmid);            /* the cross street */
        /* the open ones: each one's own subfolders right behind it, side by
         * side in their slots; the next row goes behind the deepest of them */
        float back = front - rowd;
        for (int k = a; k < b; k++) {
            if (t->n[kid[k]].collapsed) continue;
            float d = place_children(t, s, kid[k], front - rowd - LEVEL_GAP / 2, show_hidden);
            if (d < back) back = d;
        }
        if (back < deepest) deepest = back;
        rmid = back - LEVEL_GAP / 2;
    }
    free(kid); free(brk);
    return deepest;
}

/* ---- the drives ------------------------------------------------------------------- */

#define ISLAND_GAP 16.0f    /* between islands */
#define PART_GAP   5.0f     /* between the trees of one drive's partitions */
#define BASE_W     3.4f     /* a base that isn't mounted */
#define GROUND_Y  -0.5f     /* islands rise a little out of the grid */

/* move everything laid out since `from` sideways */
typedef struct { uint32_t boxes, lines, dirs, groups; } Mark;

static Mark mark_of(const Scene *s) { return (Mark){s->nboxes, s->nlines, s->ndirs, s->ngroups}; }

static void shift(Tree *t, Scene *s, Mark m, float dx, int show_hidden)
{
    for (uint32_t k = m.boxes; k < s->nboxes; k++) s->boxes[k].x += dx;
    for (uint32_t k = m.lines; k < s->nlines; k++) s->lines[k].x += dx;
    for (uint32_t k = m.groups; k < s->ngroups; k++) s->groups[k].x += dx;
    for (uint32_t k = m.dirs; k < s->ndirs; k++) {
        uint32_t d = s->dirs[k];
        t->n[d].x += dx;
        for (uint32_t c = t->n[d].first; c != NONE; c = t->n[c].next)
            if (t->n[c].kind != K_DIR && shown(&t->n[c], show_hidden)) t->n[c].x += dx;
    }
}

static void extent(const Scene *s, Mark m, float *lo, float *hi)
{
    *lo = 1e30f; *hi = -1e30f;
    for (uint32_t k = m.boxes; k < s->nboxes; k++) {
        const Box *b = &s->boxes[k];
        if (b->x - b->w / 2 < *lo) *lo = b->x - b->w / 2;
        if (b->x + b->w / 2 > *hi) *hi = b->x + b->w / 2;
    }
    for (uint32_t k = m.lines; k < s->nlines; k++) {
        if (s->lines[k].x < *lo) *lo = s->lines[k].x;
        if (s->lines[k].x > *hi) *hi = s->lines[k].x;
    }
}

/* a folder's whole tree, from its platform at (x, 0) back */
static void place_tree(Tree *t, Scene *s, uint32_t r, float x, int show_hidden)
{
    measure(t, r, show_hidden);
    place_self(t, s, r, x, 0, show_hidden);
    place_children(t, s, r, -t->n[r].d / 2 - LEVEL_GAP / 2, show_hidden);
}

/* the gauge along a base's front edge, the symbol on its corner, its ground */
static void dress_island(Scene *s, Island *is, int k)
{
    const uint8_t cyan[3] = {79, 227, 255}, pink[3] = {255, 79, 216}, ground[3] = {79, 227, 255};
    float front = -1e30f, back = 1e30f;
    is->x0 = 1e30f; is->x1 = -1e30f;
    for (int p = 0; p < is->nparts; p++) {
        float x = is->base_x[p], w = is->base_w[p], d = is->base_d[p];
        if (x - w / 2 < is->x0) is->x0 = x - w / 2;
        if (x + w / 2 > is->x1) is->x1 = x + w / 2;
        if (d / 2 > front) front = d / 2;
        if (-d / 2 < back) back = -d / 2;
        if (is->full[p] >= 0) {
            float f = is->full[p] > 1 ? 1 : is->full[p], gz = d / 2 + 1.25f;
            add_box(s, x, 0, gz, w, 0.1f, 0.6f, cyan, 250, DRV_ID(k, p, DW_GAUGE));
            if (f > 0.004f)
                add_box(s, x - w / 2 + w * f / 2, 0, gz, w * f, 0.18f, 0.6f, f > 0.9f ? pink : cyan, 255, DRV_ID(k, p, DW_GAUGE));
        }
        float y = is->root[p] != NONE ? PLATFORM_H : 0.02f, cx = x + w / 2 - 0.7f;   /* front-right corner */
        if (is->eject == p) {
            add_box(s, cx, y, d / 2 - 0.7f, 0.95f, 0.22f, 0.95f, cyan, 255, DRV_ID(k, p, DW_EJECT));
            cx -= 1.2f;                                         /* a mark too: beside it */
        }
        if (is->mark[p]) add_box(s, cx, y, d / 2 - 0.7f, 0.95f, 0.22f, 0.95f, cyan, 255, DRV_ID(k, p, is->mark[p]));
    }
    is->x0 -= 1.6f; is->x1 += 1.6f;
    is->z1 = front + 3.3f;                  /* room for the base's name, its gauge and the drive's name */
    is->z0 = back - 1.2f;
    add_box(s, (is->x0 + is->x1) / 2, GROUND_Y, (is->z0 + is->z1) / 2, is->x1 - is->x0, -GROUND_Y + 0.02f,
            is->z1 - is->z0, ground, 251, DRV_ID(k, SLAB_PART, DW_SLAB));
}

/* Where a road running back passes over a street running across without
 * meeting it, it hops over it, like a wire on a circuit drawing: a little
 * half circle on the ground. */
#define HOP_R 0.55f

typedef struct { float z; } Hop;
static int cmp_hop(const void *a, const void *b)
{
    float x = ((const Hop *)a)->z, y = ((const Hop *)b)->z;
    return x < y ? -1 : x > y;
}

static void bridge_crossings(Scene *s, uint32_t from)   /* the lines from this one on */
{
    uint32_t n = s->nlines / 2, nacross = 0, k0 = from / 2;
    if (n - k0 < 2) return;
    const float E = 0.01f;
    uint32_t *across = malloc(n * sizeof *across);
    for (uint32_t k = k0; k < n; k++) {
        Vec3 a = s->lines[2 * k], b = s->lines[2 * k + 1];
        if (fabsf(a.z - b.z) < E && fabsf(a.x - b.x) > E) across[nacross++] = k;
    }
    Vec3 *out = NULL;
    uint32_t nout = 0, cap = 0;
    Hop *hops = NULL;
    uint32_t caph = 0;
#define PUT(P, Q) do { if (nout + 2 > cap) { cap = cap ? cap * 2 : s->nlines + 256; out = realloc(out, cap * sizeof *out); } \
                       out[nout++] = (P); out[nout++] = (Q); } while (0)
    int total = 0;
    for (uint32_t k = 0; k < k0; k++) PUT(s->lines[2 * k], s->lines[2 * k + 1]);
    for (uint32_t k = k0; k < n; k++) {
        Vec3 a = s->lines[2 * k], b = s->lines[2 * k + 1];
        int back = fabsf(a.x - b.x) < E && fabsf(a.z - b.z) > E;
        uint32_t nh = 0;
        if (back) {
            float z0 = a.z < b.z ? a.z : b.z, z1 = a.z < b.z ? b.z : a.z;
            for (uint32_t j = 0; j < nacross; j++) {
                Vec3 c = s->lines[2 * across[j]], d = s->lines[2 * across[j] + 1];
                float x0 = c.x < d.x ? c.x : d.x, x1 = c.x < d.x ? d.x : c.x;
                /* through the middle of both: a crossing, not a junction */
                if (a.x > x0 + HOP_R && a.x < x1 - HOP_R && c.z > z0 + HOP_R && c.z < z1 - HOP_R) {
                    if (nh == caph) { caph = caph ? caph * 2 : 16; hops = realloc(hops, caph * sizeof *hops); }
                    hops[nh++].z = c.z;
                }
            }
        }
        if (!nh) { PUT(a, b); continue; }
        total += (int)nh;
        qsort(hops, nh, sizeof *hops, cmp_hop);
        float z = a.z < b.z ? a.z : b.z, zend = a.z < b.z ? b.z : a.z, y = a.y, x = a.x;
        for (uint32_t h = 0; h < nh; h++) {
            float zc = hops[h].z;
            if (zc - HOP_R < z) continue;          /* too close to the last one */
            PUT(((Vec3){x, y, z}), ((Vec3){x, y, zc - HOP_R}));
            enum { ARC = 8 };
            for (int q = 0; q < ARC; q++) {        /* the half circle, bulging to the right */
                float t0 = 3.14159265f * q / ARC, t1 = 3.14159265f * (q + 1) / ARC;
                PUT(((Vec3){x + HOP_R * sinf(t0), y, zc - HOP_R * cosf(t0)}),
                    ((Vec3){x + HOP_R * sinf(t1), y, zc - HOP_R * cosf(t1)}));
            }
            z = zc + HOP_R;
        }
        if (zend > z) PUT(((Vec3){x, y, z}), ((Vec3){x, y, zend}));
    }
#undef PUT
    if (getenv("FILESCAPE_DEBUG_HOPS")) fprintf(stderr, "hops: %d crossings over %u lines\n", total, n);
    free(across); free(hops);
    free(s->lines);
    s->lines = out; s->nlines = nout; s->cap_lines = cap;
}

/* the plus: which way each arm faces out, its right, and the camera's turn to look along it */
static const float ARM_F[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
static const float ARM_R[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
static const float ARM_YAW[4] = {0, -1.5707963f, 3.14159265f, 1.5707963f};
#define HUB_R   9.0f      /* the least room between the computer and an arm */
#define ARM_GAP 6.0f      /* between an arm and the side of its neighbour */

static int arm_of(int k)    /* the start folder's drive ahead; then right, left, behind, round again */
{
    static const int o[3] = {1, 3, 2};
    return k == 0 ? 0 : o[(k - 1) % 3];
}

/* turn an arm's things from its own frame into the world */
static void turn_arm(Tree *t, Scene *s, Mark m, Mark e, int a, int show_hidden)
{
    int odd = a & 1;
    float wx, wz;
    for (uint32_t k = m.boxes; k < e.boxes; k++) {
        Box *b = &s->boxes[k];
        arm_world(s, a, b->x, b->z, &wx, &wz); b->x = wx; b->z = wz;
        if (odd) { float w = b->w; b->w = b->d; b->d = w; }
    }
    for (uint32_t k = m.lines; k < e.lines; k++) {
        arm_world(s, a, s->lines[k].x, s->lines[k].z, &wx, &wz); s->lines[k].x = wx; s->lines[k].z = wz;
    }
    for (uint32_t k = m.groups; k < e.groups; k++) {
        arm_world(s, a, s->groups[k].x, s->groups[k].z, &wx, &wz); s->groups[k].x = wx; s->groups[k].z = wz;
    }
    for (uint32_t k = m.dirs; k < e.dirs; k++) {
        uint32_t d = s->dirs[k];
        for (uint32_t c = d; c != NONE; c = c == d ? t->n[d].first : t->n[c].next) {
            Node *n = &t->n[c];
            if (c != d && (n->kind == K_DIR || !shown(n, show_hidden))) continue;
            arm_world(s, a, n->x, n->z, &wx, &wz); n->x = wx; n->z = wz;
            if (odd) { float w = n->w; n->w = n->d; n->d = w; }
            n->arm = (uint8_t)a;
        }
    }
}

/* the computer the drives belong to, at the hub, facing the way you came in */
static void add_computer(Scene *s, float x, float z)
{
    const uint8_t cyan[3] = {79, 227, 255}, pink[3] = {255, 79, 216}, blue[3] = {90, 110, 230};
    add_box(s, x, 0, z, 9.0f, 0.3f, 7.0f, blue, 128, HUB_ID);                        /* the desk */
    add_box(s, x + 3.0f, 0.3f, z - 0.6f, 1.6f, 3.6f, 3.4f, cyan, 255, HUB_ID);      /* the tower */
    add_box(s, x - 0.9f, 0.3f, z - 1.2f, 0.5f, 1.3f, 0.5f, cyan, 255, HUB_ID);      /* the stand */
    add_box(s, x - 0.9f, 1.6f, z - 1.2f, 4.6f, 2.9f, 0.35f, pink, 255, HUB_ID);     /* the screen */
    add_box(s, x - 0.9f, 0.3f, z + 1.5f, 3.8f, 0.18f, 1.1f, cyan, 255, HUB_ID);     /* the keyboard */
}

void layout_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl)
{
    s->nboxes = s->nlines = s->ndirs = s->ngroups = 0;
    s->minx = s->minz = 1e30f;
    s->maxx = s->maxz = -1e30f;
    for (int a = 0; a < 4; a++) {                       /* each arm in its own frame, until turned */
        Arm *m = &s->arm[a];
        memset(m, 0, sizeof *m);
        m->fx = 0; m->fz = -1; m->rx = 1; m->rz = 0;
    }
    s->hubx = s->hubz = 0;
    if (!t->count) return;
    Mark beg[4], end[4];
    for (int a = 0; a < 4; a++) {
        beg[a] = mark_of(s);
        float lo, right = -1e30f;
        int any = 0, first = -1;
        if (a == 0) {                                   /* the start folder, its drive's island round it */
            place_tree(t, s, 0, 0, show_hidden);
            extent(s, beg[a], &lo, &right);
            if (nisl > 0) {
                Island *is = &isl[0];
                is->base_x[0] = 0; is->base_w[0] = t->n[0].w; is->base_d[0] = t->n[0].d;
                dress_island(s, is, 0);
                if (is->x1 > right) right = is->x1;
                first = 0;
            }
            any = 1;
        }
        /* this arm's drives, left to right; nothing ever moves left, so opening a
         * folder never sends the ones beside it back and forth */
        for (int k = 1; k < nisl; k++) {
            if (arm_of(k) != a) continue;
            Island *is = &isl[k];
            float cursor = any ? right + ISLAND_GAP : 0;
            for (int p = 0; p < is->nparts; p++) {
                uint32_t r = is->root[p];
                float x, w, d, l, h;
                if (r != NONE && r < t->count && t->n[r].island) {
                    Mark m = mark_of(s);
                    place_tree(t, s, r, 0, show_hidden);
                    extent(s, m, &l, &h);
                    x = cursor - l;                               /* its left edge at the cursor */
                    if (is->part_x[p] > x) x = is->part_x[p];
                    shift(t, s, m, x, show_hidden);
                    w = t->n[r].w; d = t->n[r].d;
                    cursor = x + h + PART_GAP;
                } else {
                    w = d = BASE_W;
                    x = cursor + w / 2;
                    if (is->part_x[p] > x) x = is->part_x[p];
                    const uint8_t dim[3] = {150, 160, 220};
                    add_box(s, x, 0, 0, w, PLATFORM_H, d, dim, 252, DRV_ID(k, p, DW_BASE));
                    cursor = x + w / 2 + PART_GAP;
                }
                is->part_x[p] = x;
                is->base_x[p] = x; is->base_w[p] = w; is->base_d[p] = d;
            }
            dress_island(s, is, k);
            extent(s, beg[a], &lo, &right);
            if (first < 0) first = k;
            any = 1;
        }
        end[a] = mark_of(s);
        if (!any || (a > 0 && first < 0)) continue;
        if (a > 0) {                                    /* its first drive square on to the hub */
            float dx = -(isl[first].x0 + isl[first].x1) / 2;
            shift(t, s, beg[a], dx, show_hidden);
            for (int k = 1; k < nisl; k++)
                if (arm_of(k) == a) {
                    Island *is = &isl[k];
                    is->x0 += dx; is->x1 += dx;
                    for (int p = 0; p < is->nparts; p++) is->base_x[p] += dx;
                }
        }
        /* the road across the front of its drives, and a spur up to each base */
        float cz = 0, xa = 0, xb = 0;
        for (int k = 0; k < nisl; k++) {
            if (arm_of(k) != a) continue;
            if (isl[k].z1 + 1.0f > cz) cz = isl[k].z1 + 1.0f;
        }
        if (cz == 0) cz = t->n[0].d / 2 + 2;            /* no drives known: just in front of the start folder */
        for (int k = 0; k < nisl; k++) {
            if (arm_of(k) != a) continue;
            Island *is = &isl[k];
            is->arm = a; is->road_z = cz;
            for (int p = 0; p < is->nparts; p++) {
                float x = is->base_x[p];
                add_line(s, x, is->base_d[p] / 2, x, cz);
                if (x < xa) xa = x;
                if (x > xb) xb = x;
            }
        }
        if (nisl == 0) add_line(s, 0, t->n[0].d / 2, 0, cz);
        if (xb > xa) add_line(s, xa, cz, xb, cz);
        bridge_crossings(s, beg[a].lines);
        end[a] = mark_of(s);
        Arm *m = &s->arm[a];
        m->used = 1;
        extent(s, beg[a], &m->lo, &m->hi);
        m->front = cz;
    }
    /* how far out each arm stands: clear of the sides of the ones either side */
    for (int a = 0; a < 4; a++) {
        Arm *m = &s->arm[a];
        if (!m->used) continue;
        const Arm *rn = &s->arm[(a + 1) % 4], *ln = &s->arm[(a + 3) % 4];
        m->D = HUB_R;
        if (ln->used && ln->hi + ARM_GAP > m->D) m->D = ln->hi + ARM_GAP;    /* its right side reaches over here */
        if (rn->used && -rn->lo + ARM_GAP > m->D) m->D = -rn->lo + ARM_GAP;
    }
    /* the start folder stays where it is; the hub in front of it, the rest round that */
    s->hubx = 0; s->hubz = s->arm[0].front + s->arm[0].D;
    for (int a = 0; a < 4; a++) {
        Arm *m = &s->arm[a];
        m->fx = ARM_F[a][0]; m->fz = ARM_F[a][1]; m->rx = ARM_R[a][0]; m->rz = ARM_R[a][1]; m->yaw = ARM_YAW[a];
        m->ox = s->hubx + (m->D + m->front) * m->fx;
        m->oz = s->hubz + (m->D + m->front) * m->fz;
    }
    for (int a = 0; a < 4; a++) {
        if (!s->arm[a].used) continue;
        turn_arm(t, s, beg[a], end[a], a, show_hidden);
        float wx, wz;                                   /* the road out from the hub */
        arm_world(s, a, 0, s->arm[a].front, &wx, &wz);
        add_line(s, s->hubx, s->hubz, wx, wz);
    }
    add_computer(s, s->hubx, s->hubz);
    /* everything there is, for "see everything" */
    s->minx = s->minz = 1e30f;
    s->maxx = s->maxz = -1e30f;
    for (uint32_t k = 0; k < s->nboxes; k++) {
        const Box *b = &s->boxes[k];
        if (b->x - b->w / 2 < s->minx) s->minx = b->x - b->w / 2;
        if (b->x + b->w / 2 > s->maxx) s->maxx = b->x + b->w / 2;
        if (b->z - b->d / 2 < s->minz) s->minz = b->z - b->d / 2;
        if (b->z + b->d / 2 > s->maxz) s->maxz = b->z + b->d / 2;
    }
}

/* The search neighbourhood: every result on one base in front of the tree, in
 * rows like files on a platform. Copies share their node's id, so hovering and
 * the right-click menu work on the real file or folder. */
void layout_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base)
{
    if (!n || !t->count) return;
    float area = 0;
    for (uint32_t k = 0; k < n; k++) {
        Node *r = &t->n[ids[k]];
        float cell = (r->kind == K_DIR ? 1.6f : file_foot(r->size)) + 0.6f;
        area += cell * cell;
    }
    float roww = sqrtf(area) * 1.3f, x = 0, z = 0, rowd = 0, maxw = 0;
    for (uint32_t k = 0; k < n; k++) {                    /* size the base */
        Node *r = &t->n[ids[k]];
        float cell = (r->kind == K_DIR ? 1.6f : file_foot(r->size)) + 0.6f;
        if (x > 0 && x + cell > roww) { z += rowd; x = 0; rowd = 0; }
        x += cell; if (cell > rowd) rowd = cell; if (x > maxw) maxw = x;
    }
    Node *root = &t->n[0];
    base->w = maxw + 3; base->d = z + rowd + 3; base->h = PLATFORM_H;
    (void)root;                                      /* beside the start folder's arm, on the left, level with its road */
    base->x = s->arm[0].lo - 6 - base->w / 2;
    base->z = s->arm[0].front - base->d / 2;
    const uint8_t pink[3] = {255, 79, 216};
    add_box(s, base->x, 0, base->z, base->w, PLATFORM_H, base->d, pink, 128, SEARCH_BASE);

    float left = base->x - base->w / 2 + 1.5f, front = base->z + base->d / 2 - 1.5f;
    x = z = rowd = 0;
    for (uint32_t k = 0; k < n; k++) {
        Node *r = &t->n[ids[k]];
        int dir = r->kind == K_DIR;
        float sz = dir ? 1.6f : file_foot(r->size), cell = sz + 0.6f;
        if (x > 0 && x + cell > roww) { z += rowd; x = 0; rowd = 0; }
        Spot *sp = &spots[k];
        sp->x = left + x + cell / 2;
        sp->z = front - z - cell / 2;
        sp->w = sp->d = sz;
        sp->h = dir ? PLATFORM_H : file_height(r->size);
        uint8_t rgb[3];
        layout_colour(r, rgb);
        add_box(s, sp->x, PLATFORM_H, sp->z, sz, sp->h, sz, rgb, dir ? 128 : 255, ids[k]);
        x += cell; if (cell > rowd) rowd = cell; if (x > maxw) maxw = x;
    }
    if (base->x - base->w / 2 < s->minx) s->minx = base->x - base->w / 2;
    if (base->x + base->w / 2 > s->maxx) s->maxx = base->x + base->w / 2;
    if (base->z + base->d / 2 > s->maxz) s->maxz = base->z + base->d / 2;
}

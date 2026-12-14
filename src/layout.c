/* Atlas: City, the layout Atlas has always had: folders as platforms along
 * roads, the drives on islands in a plus around the computer, the network in
 * the sky. A layout like any other (atlas_layout.h): built into Atlas, and as
 * layouts/city.so to show how one is made. */
#include "atlas_layout.h"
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

static const AtlasHost *H;                  /* what Atlas offers: the tree's names, the look */

static int shown(const Node *n, int show_hidden) { return show_hidden || !n->hidden; }

/* Size is shown on a curve, not to scale: every 1000x more data adds about one
 * block width. Blocks stay low so their labels can be read from above. */
static float file_foot(uint64_t size) { return 0.45f + 0.32f * log10f(1.0f + (float)size / 1000.0f); }
static float file_height(uint64_t size) { return 0.25f + 0.06f * log10f(1.0f + (float)size); }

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
    const char *tx = H->type(ST, a), *ty = H->type(ST, b);
    int d = strcasecmp(tx, ty);
    if (d) return d;
    if (!*tx && x->cat != y->cat) return x->cat < y->cat ? -1 : 1;
    d = strcasecmp(H->name(ST, a), H->name(ST, b));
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

static uint32_t *city_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *count)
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
        if (nruns && H->same_type(t, ids[k], runs[nruns - 1].id)) { runs[nruns - 1].n++; continue; }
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
    uint32_t *ids = city_files(t, i, show_hidden, &count);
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
                H->kind_colour(&t->n[runs[r].id], rgb);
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
    n->area = (n->w + SIB_GAP) * (n->d + LEVEL_GAP);
    if (!n->collapsed)
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next)
            if (t->n[c].kind == K_DIR && shown(&t->n[c], show_hidden)) n->area += t->n[c].area;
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
    s->boxes[s->nboxes++] = (Box){x, y, z, w, h, d, rgb[0], rgb[1], rgb[2], a, id, 0, 0};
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
    H->kind_colour(n, rgb);
    add_box(s, x, 0, z, n->w, PLATFORM_H, n->d, rgb, 128, i);
    grow((void **)&s->dirs, &s->cap_dirs, s->ndirs + 1, sizeof(uint32_t));
    s->dirs[s->ndirs++] = i;
    if (x - n->w / 2 < s->minx) s->minx = x - n->w / 2;
    if (x + n->w / 2 > s->maxx) s->maxx = x + n->w / 2;
    if (z + n->d / 2 > s->maxz) s->maxz = z + n->d / 2;
    if (z - n->d / 2 < s->minz) s->minz = z - n->d / 2;

    if (n->arch) {                               /* an archive, opened: a crate, strapped over the top and down its ends */
        float y = PLATFORM_H + 0.02f, f = z + n->d / 2, b = z - n->d / 2;
        for (int k = -1; k <= 1; k += 2) {
            float sx = x + k * n->w / 4;
            grow((void **)&s->lines, &s->cap_lines, s->nlines + 6, sizeof(Vec3));
            s->lines[s->nlines++] = (Vec3){sx, 0.02f, f + 0.01f}; s->lines[s->nlines++] = (Vec3){sx, y, f + 0.01f};
            s->lines[s->nlines++] = (Vec3){sx, y, f};             s->lines[s->nlines++] = (Vec3){sx, y, b};
            s->lines[s->nlines++] = (Vec3){sx, y, b - 0.01f};     s->lines[s->nlines++] = (Vec3){sx, 0.02f, b - 0.01f};
        }
    }
    pack_files(t, s, i, show_hidden);
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *fn = &t->n[c];
        if (fn->kind == K_DIR || !shown(fn, show_hidden)) continue;
        H->kind_colour(fn, rgb);
        add_box(s, fn->x, PLATFORM_H, fn->z, fn->w, fn->h, fn->d, rgb, fn->ghost ? 253 : 255, c);   /* 253: the shader makes it glow */
    }
}

/* Lay out folder i's subfolders with the crossbar of its road at depth mid.
 * Returns the deepest z used, so the next road can start behind it. */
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

/* ---- where subfolders go ---------------------------------------------------------
 *
 * No fixed pattern. A folder's road runs straight back from it; every subfolder
 * hangs off a street that leaves that road, left or right, wherever there's
 * room. Each subfolder's own tree is laid out first, so its true shape is known;
 * then they go in one at a time, biggest first, and each takes the spot that
 * costs least: the folder's whole footprint kept small and squarish, little new
 * road, and names reading left to right along a street. One that still fits
 * where it stood last time stays there, so opening a folder doesn't shuffle the
 * rest. The last one in may stand at the very end of the road instead. */

#define OB      0.5f                    /* the ground in strips this deep, back from the folder */
#define SPUR    5                       /* strips from a street to the front of what hangs off it */
#define ZGAP    2                       /* strips kept clear in front of and behind things */

typedef struct { float x0, x1; uint8_t street; } Iv;
typedef struct { Iv *v; int n, cap; } Strip;
typedef struct { Strip *r; int n, cap; } Occ;

static void occ_add(Occ *o, int r0, int r1, float x0, float x1, int street)
{
    if (r0 < 0) r0 = 0;
    if (r1 >= o->cap) {
        int cap = o->cap ? o->cap : 64;
        while (cap <= r1) cap *= 2;
        o->r = realloc(o->r, (size_t)cap * sizeof *o->r);
        memset(o->r + o->cap, 0, (size_t)(cap - o->cap) * sizeof *o->r);
        o->cap = cap;
    }
    if (r1 + 1 > o->n) o->n = r1 + 1;
    for (int r = r0; r <= r1; r++) {
        Strip *st = &o->r[r];
        if (st->n == st->cap) { st->cap = st->cap ? st->cap * 2 : 4; st->v = realloc(st->v, (size_t)st->cap * sizeof *st->v); }
        st->v[st->n++] = (Iv){x0, x1, (uint8_t)street};
    }
}

static void occ_free(Occ *o)
{
    for (int r = 0; r < o->cap; r++) free(o->r[r].v);
    free(o->r);
}

/* a subfolder's tree, laid out on its own: how far it reaches each side of its
 * platform's middle, strip by strip back from its front edge */
typedef struct {
    uint32_t id;
    Mark     m, e;                  /* its things in the scene */
    float   *l, *r;                 /* per strip; l > r: nothing there */
    int      n;
    float    lo, hi;                /* overall */
    float    area;
    int      rank;                  /* its place in name order */
    /* where it went */
    int      row, dir;              /* the street's strip; dir 2: placed */
    int      side;                  /* -1 left, +1 right, 0 the end of the road */
    float    x;
} Sub;

static void sub_shape(const Scene *s, Sub *k)
{
    int cap = 64;
    k->l = malloc(cap * sizeof *k->l); k->r = malloc(cap * sizeof *k->r);
    k->n = 0; k->lo = 1e30f; k->hi = -1e30f;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t a = pass ? k->m.lines : k->m.boxes, b = pass ? k->e.lines : k->e.boxes;
        for (uint32_t q = a; q < b; q += pass ? 2 : 1) {
            float x0, x1, z0, z1;
            if (pass) {
                Vec3 p = s->lines[q], v = s->lines[q + 1];
                x0 = fminf(p.x, v.x) - 0.2f; x1 = fmaxf(p.x, v.x) + 0.2f; z0 = fminf(p.z, v.z); z1 = fmaxf(p.z, v.z);
            } else {
                const Box *bx = &s->boxes[q];
                if (bx->y > 0.01f) continue;
                x0 = bx->x - bx->w / 2; x1 = bx->x + bx->w / 2; z0 = bx->z - bx->d / 2; z1 = bx->z + bx->d / 2;
            }
            int r0 = (int)floorf(-z1 / OB), r1 = (int)floorf(-z0 / OB - 1e-4f);
            if (r0 < 0) r0 = 0;
            if (r1 < r0) r1 = r0;
            if (r1 >= cap) {
                while (cap <= r1) cap *= 2;
                k->l = realloc(k->l, cap * sizeof *k->l); k->r = realloc(k->r, cap * sizeof *k->r);
            }
            for (; k->n <= r1; k->n++) { k->l[k->n] = 1e30f; k->r[k->n] = -1e30f; }
            for (int r = r0; r <= r1; r++) {
                if (x0 < k->l[r]) k->l[r] = x0;
                if (x1 > k->r[r]) k->r[r] = x1;
            }
            if (x0 < k->lo) k->lo = x0;
            if (x1 > k->hi) k->hi = x1;
        }
    }
    if (!k->n) { k->n = 1; k->l[0] = -0.5f; k->r[0] = 0.5f; k->lo = -0.5f; k->hi = 0.5f; }
}

/* would k fit with its middle at x, hanging off a street in strip row? */
static int sub_free(const Occ *o, const Sub *k, int row, float x)
{
    for (int j = 0; j < k->n; j++) {
        if (k->l[j] > k->r[j]) continue;
        int r = row + SPUR + j;
        if (r >= o->n) break;
        const Strip *st = &o->r[r];
        for (int q = 0; q < st->n; q++)
            if (st->v[q].x1 > x + k->l[j] - (SIB_GAP - 0.02f) && st->v[q].x0 < x + k->r[j] + (SIB_GAP - 0.02f)) return 0;
    }
    for (int r = row + 1; r < row + SPUR && r < o->n; r++) {      /* its spur */
        const Strip *st = &o->r[r];
        for (int q = 0; q < st->n; q++) if (st->v[q].x1 > x - 0.4f && st->v[q].x0 < x + 0.4f) return 0;
    }
    return 1;
}

/* the nearest spot out from the road (dir +1 right, -1 left) where k fits */
static float sub_slide(const Occ *o, const Sub *k, int row, int dir, float wall)
{
    float x = dir > 0 ? wall - k->lo : wall - k->hi;
    for (int it = 0, moved = 1; moved && it < 400; it++) {
        moved = 0;
        for (int j = 0; j < k->n; j++) {
            if (k->l[j] > k->r[j]) continue;
            int r = row + SPUR + j;
            if (r >= o->n) break;
            const Strip *st = &o->r[r];
            for (int q = 0; q < st->n; q++)
                if (st->v[q].x1 > x + k->l[j] - SIB_GAP && st->v[q].x0 < x + k->r[j] + SIB_GAP) {
                    x = dir > 0 ? st->v[q].x1 + SIB_GAP - k->l[j] : st->v[q].x0 - SIB_GAP - k->r[j];
                    moved = 1;
                }
        }
        for (int r = row + 1; r < row + SPUR && r < o->n; r++) {
            const Strip *st = &o->r[r];
            for (int q = 0; q < st->n; q++)
                if (st->v[q].x1 > x - 0.4f && st->v[q].x0 < x + 0.4f) {
                    x = dir > 0 ? st->v[q].x1 + 0.4f : st->v[q].x0 - 0.4f;
                    moved = 1;
                }
        }
    }
    return x;
}

/* is the street in strip row clear from the road at xt out to x? (streets it
 * would join or run along don't count) */
static int street_free(const Occ *o, int row, float xt, float x)
{
    if (row >= o->n) return 1;
    float a = fminf(xt, x), b = fmaxf(xt, x);
    const Strip *st = &o->r[row];
    for (int q = 0; q < st->n; q++)
        if (!st->v[q].street && st->v[q].x1 > a && st->v[q].x0 < b) return 0;
    return 1;
}

typedef struct { int row, dir; float reach; } Street;

static void occ_put(Occ *o, const Sub *u, float xt)  /* what it takes up, with its street and spur */
{
    for (int j = 0; j < u->n; j++)
        if (u->l[j] <= u->r[j])
            occ_add(o, u->row + SPUR + j - ZGAP, u->row + SPUR + j + ZGAP, u->x + u->l[j], u->x + u->r[j], 0);
    if (u->side) {
        occ_add(o, u->row - 1, u->row + 1, fminf(xt, u->x), fmaxf(xt, u->x), 1);
        occ_add(o, u->row + 1, u->row + SPUR, u->x - 0.2f, u->x + 0.2f, 0);
    }
}

static void move_span(Tree *t, Scene *s, Mark m, Mark e, float dx, float dz, int show_hidden);
static float place_children(Tree *t, Scene *s, uint32_t i, float mid, int show_hidden);

static float place_children(Tree *t, Scene *s, uint32_t i, float mid, int show_hidden)
{
    (void)mid;
    Node *n = &t->n[i];
    float top = n->z - n->d / 2, deepest = top;
    if (n->collapsed) return deepest;
    int nk = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next)
        if (t->n[c].kind == K_DIR && shown(&t->n[c], show_hidden)) nk++;
    if (!nk) return deepest;
    Sub *sub = calloc((size_t)nk, sizeof *sub);
    int q = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {    /* each one's own tree, at the origin */
        Node *kn = &t->n[c];
        if (kn->kind != K_DIR || !shown(kn, show_hidden)) continue;
        Sub *k = &sub[q];
        k->id = c; k->rank = q; q++;
        k->m = mark_of(s);
        place_self(t, s, c, 0, -kn->d / 2, show_hidden);
        if (!kn->collapsed) place_children(t, s, c, -kn->d - LEVEL_GAP / 2, show_hidden);
        k->e = mark_of(s);
        sub_shape(s, k);
        k->area = (k->hi - k->lo) * (k->n * OB);
    }
    float xt = n->x, totarea = 0;
    for (int k = 0; k < nk; k++) totarea += sub[k].area;
    float scale = sqrtf(totarea) + 1;
    Occ occ = {0};
    Street *st = malloc(sizeof *st * (size_t)(nk + 1));
    int nst = 0;
    float bx0, bx1;
    int *cand = malloc(sizeof *cand * (size_t)(nk + 4));

    /* where each stood last time: kept, if every one of them still fits there
     * and they still read as addresses */
    int keep = 1;
    {
        int cur_row = -1, cur_side = 0, road_end = 0, right_open = 1;
        float cur_x = 0;
        for (int k = 0; k < nk && keep; k++) {
            Sub *u = &sub[k];
            Node *kn = &t->n[u->id];
            if (!kn->has_spot && H->spot_get(u->id, &kn->ox, &kn->oz)) kn->has_spot = 1;
            if (!kn->has_spot) { keep = 0; break; }
            int row = (int)lroundf(-kn->oz / OB) - SPUR;
            float x = xt + kn->ox;
            int dir = fabsf(kn->ox) < 0.01f ? 0 : kn->ox > 0 ? 1 : -1;
            int ok = row >= SPUR;
            if (ok && dir == 0) ok = k == nk - 1 && row >= road_end && row > cur_row;
            else if (ok) {
                if (row == cur_row && dir == cur_side) ok = (x - cur_x) * dir > 0;
                else if (row == cur_row) ok = cur_side < 0 && dir > 0 && right_open;
                else ok = row > cur_row;
                if (ok) ok = dir > 0 ? x + u->lo >= xt + TRUNK_GAP / 2 - 0.02f : x + u->hi <= xt - TRUNK_GAP / 2 + 0.02f;
                if (ok) ok = street_free(&occ, row, xt, x);
            }
            if (ok) ok = sub_free(&occ, u, row, x);
            if (!ok) { keep = 0; break; }
            if (row != cur_row) right_open = 1;
            if (row == cur_row && dir > 0) right_open = 0;
            u->row = row; u->x = x; u->side = dir;
            occ_put(&occ, u, xt);
            if (dir && row > road_end) road_end = row;
            if (!dir && row + SPUR > road_end) road_end = row + SPUR;
            cur_row = row; cur_side = dir; cur_x = x;
        }
    }

    /* otherwise planned afresh: streets of about a given length, walked in name
     * order, each new one where it can leave the road soonest; every length worth
     * trying, with and without an end one; the plan with the smallest, squarest
     * footprint for the least road wins */
    if (!keep) {
        float wmax = 0, wsum = 0;
        for (int k = 0; k < nk; k++) {
            float w = sub[k].hi - sub[k].lo + SIB_GAP;
            wsum += w;
            if (w > wmax) wmax = w;
        }
        int ntry = 0;
        float tries[40];
        for (float L = wmax; ntry < 38; L *= 1.25f) { tries[ntry++] = L; if (L > wsum) break; }
        float best_cost = 1e30f, best_L = wmax;
        int best_end = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (int tr = 0; tr < (pass ? 1 : ntry * 2); tr++) {
                float L = pass ? best_L : tries[tr / 2];
                int use_end = pass ? best_end : tr & 1;
                if (use_end && nk < 2) continue;
                occ_free(&occ); memset(&occ, 0, sizeof occ);
                int cur_row = -1, cur_side = 0, road_end = 0, bz0 = 0, ok = 1;
                float run = 0, x0 = n->x - n->w / 2, x1 = n->x + n->w / 2, road = 0, cur_x = 0;
                for (int k = 0; k < nk && ok; k++) {
                    Sub *u = &sub[k];
                    float w = u->hi - u->lo + SIB_GAP;
                    int row = -1, dir = 0;
                    float x = 0;
                    if (use_end && k == nk - 1) {       /* the end of the road */
                        int r = road_end > SPUR ? road_end : SPUR;
                        if (r <= cur_row) r = cur_row + 1;
                        while (!sub_free(&occ, u, r, xt)) r++;
                        row = r; dir = 0; x = xt;
                    } else if (cur_row >= 0 && run + w <= L + 0.01f) {   /* on along this street */
                        float xx = sub_slide(&occ, u, cur_row, cur_side, cur_x);
                        if (street_free(&occ, cur_row, xt, xx)) { row = cur_row; dir = cur_side; x = xx; }
                    }
                    if (row < 0 && cur_side < 0 && cur_row >= 0) {         /* across */
                        float xx = sub_slide(&occ, u, cur_row, +1, xt + TRUNK_GAP / 2);
                        if (street_free(&occ, cur_row, xt, xx)) { row = cur_row; dir = +1; x = xx; run = 0; }
                    }
                    if (row < 0) {                       /* a new street, on the left, as soon as it fits */
                        int nc = 0;
                        if (cur_row < SPUR) cand[nc++] = SPUR;
                        for (int k2 = 0; k2 < k; k2++) {
                            int r = sub[k2].row + SPUR + sub[k2].n + ZGAP;
                            if (r > cur_row) cand[nc++] = r;
                        }
                        int bestr = 1 << 30;
                        float bxx = 0;
                        for (int c = 0; c < nc; c++) {
                            if (cand[c] < SPUR || cand[c] <= cur_row || cand[c] >= bestr) continue;
                            float xx = sub_slide(&occ, u, cand[c], -1, xt - TRUNK_GAP / 2);
                            if (street_free(&occ, cand[c], xt, xx)) { bestr = cand[c]; bxx = xx; }
                        }
                        if (bestr == 1 << 30) { ok = 0; break; }
                        row = bestr; dir = -1; x = bxx; run = 0;
                    }
                    if (row == cur_row && dir == cur_side) run += w; else run = w;
                    u->row = row; u->x = x; u->side = dir;
                    occ_put(&occ, u, xt);
                    if (dir) road += row > road_end ? (row - road_end) * OB : 0;
                    if (dir && row > road_end) road_end = row;
                    if (!dir) { road += (row + SPUR - road_end) * OB; road_end = row + SPUR; }
                    cur_row = row; cur_side = dir; cur_x = x;
                    if (x + u->lo < x0) x0 = x + u->lo;
                    if (x + u->hi > x1) x1 = x + u->hi;
                    if (row + SPUR + u->n > bz0) bz0 = row + SPUR + u->n;
                }
                if (!ok) continue;
                /* the streets' length */
                for (int k = 0; k < nk; k++) {
                    float far = 0;
                    if (!sub[k].side) continue;
                    for (int k2 = 0; k2 < nk; k2++)
                        if (sub[k2].row == sub[k].row && sub[k2].side == sub[k].side && fabsf(sub[k2].x - xt) > far) far = fabsf(sub[k2].x - xt);
                    if (fabsf(sub[k].x - xt) >= far) road += far;
                }
                float W = 2 * fmaxf(xt - x0, x1 - xt), D = (bz0 * OB) + n->d;
                float ratio = W > D ? W / D : D / W;
                float cost = W * D * (1 + 0.3f * (ratio - 1)) + scale * road;
                if (!pass && cost < best_cost) { best_cost = cost; best_L = L; best_end = use_end; }
            }
        }
    }

    /* the streets, the footprint, and everything to its place */
    bx0 = n->x - n->w / 2; bx1 = n->x + n->w / 2;
    for (int k = 0; k < nk; k++) {
        Sub *u = &sub[k];
        Node *kn = &t->n[u->id];
        if (u->x + u->lo < bx0) bx0 = u->x + u->lo;
        if (u->x + u->hi > bx1) bx1 = u->x + u->hi;
        if (u->side) {
            int a;
            for (a = 0; a < nst; a++) if (st[a].row == u->row && st[a].dir == u->side) break;
            if (a == nst) st[nst++] = (Street){u->row, u->side, 0};
            if (fabsf(u->x - xt) > st[a].reach) st[a].reach = fabsf(u->x - xt);
        }
        float ox = u->x - xt, oz = -(u->row + SPUR) * OB;
        if (!kn->has_spot || fabsf(kn->ox - ox) > 0.01f || fabsf(kn->oz - oz) > 0.01f) H->spots_moved();
        kn->has_spot = 1; kn->ox = ox; kn->oz = oz;
        float front = top - (u->row + SPUR) * OB;
        move_span(t, s, u->m, u->e, u->x, front, show_hidden);
        if (front - u->n * OB < deepest) deepest = front - u->n * OB;
    }

    /* the roads: streets, spurs, and the road itself in a stretch between each
     * junction so it meets them; it ends at its last street (or end one) */
    int *rows = malloc(sizeof *rows * (size_t)(nst + 2));
    int nrw = 0;
    for (int a = 0; a < nst; a++) {
        float zs = top - st[a].row * OB;
        add_line(s, xt, zs, xt + st[a].dir * st[a].reach, zs);
        rows[nrw++] = st[a].row;
    }
    for (int k = 0; k < nk; k++) {
        Sub *u = &sub[k];
        float front = top - (u->row + SPUR) * OB;
        if (!u->side) rows[nrw++] = u->row + SPUR;   /* the end one: the road runs right up to it */
        else add_line(s, u->x, top - u->row * OB, u->x, front);
    }
    for (int a = 1; a < nrw; a++) for (int b = a; b > 0 && rows[b] < rows[b - 1]; b--) { int x = rows[b]; rows[b] = rows[b - 1]; rows[b - 1] = x; }
    int at = 0;
    for (int a = 0; a < nrw; a++) if (rows[a] > at) { add_line(s, xt, top - at * OB, xt, top - rows[a] * OB); at = rows[a]; }
    /* how wide it all is, for framing it */
    n->span = 2 * fmaxf(xt - bx0, bx1 - xt);
    for (int k = 0; k < nk; k++) { free(sub[k].l); free(sub[k].r); }
    free(rows); free(cand); free(st); free(sub); occ_free(&occ);
    return deepest;
}

static void move_span(Tree *t, Scene *s, Mark m, Mark e, float dx, float dz, int show_hidden)
{
    for (uint32_t k = m.boxes; k < e.boxes; k++) { s->boxes[k].x += dx; s->boxes[k].z += dz; }
    for (uint32_t k = m.lines; k < e.lines; k++) { s->lines[k].x += dx; s->lines[k].z += dz; }
    for (uint32_t k = m.groups; k < e.groups; k++) { s->groups[k].x += dx; s->groups[k].z += dz; }
    for (uint32_t k = m.dirs; k < e.dirs; k++) {
        uint32_t d = s->dirs[k];
        for (uint32_t c = d; c != NONE; c = c == d ? t->n[d].first : t->n[c].next) {
            Node *nn = &t->n[c];
            if (c != d && (nn->kind == K_DIR || !shown(nn, show_hidden))) continue;
            nn->x += dx; nn->z += dz;
        }
    }
}

/* ---- the drives ------------------------------------------------------------------- */

#define ISLAND_GAP 16.0f    /* between islands */
#define PART_GAP   5.0f     /* between the trees of one drive's partitions */
#define BASE_W     3.4f     /* a base that isn't mounted */
#define GROUND_Y  -0.5f     /* islands rise a little out of the grid */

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
    const uint8_t *cyan = H->colour(LK_DRIVE), *pink = H->colour(LK_ALERT);
    const uint8_t *ground = is->offline ? H->colour(LK_DRIVE_OFFLINE) : cyan;   /* offline: faded */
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
    if (getenv("ATLAS_DEBUG_HOPS")) fprintf(stderr, "hops: %d crossings over %u lines\n", total, n);
    free(across); free(hops);
    free(s->lines);
    s->lines = out; s->nlines = nout; s->cap_lines = cap;
}

/* the plus: which way each arm faces out, its right, and the camera's turn to look along it */
static const float ARM_F[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
static const float ARM_R[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
static const float ARM_YAW[4] = {0, -1.5707963f, 3.14159265f, 1.5707963f};
#define HUB_R   9.0f      /* the least room between the computer and an arm */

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

/* footprints on the ground, for keeping arms apart */
typedef struct { float x0, z0, x1, z1; } Rect;
#define KEEP_CLEAR 3.0f

static void gather_rects(const Scene *s, Mark m, Mark e, Rect **r, uint32_t *n, uint32_t *cap)
{
    for (uint32_t k = m.boxes; k < e.boxes; k++) {
        const Box *b = &s->boxes[k];
        if (b->y > 0.01f) continue;                     /* what stands on a platform is inside it */
        grow((void **)r, cap, *n + 1, sizeof **r);
        (*r)[(*n)++] = (Rect){b->x - b->w / 2, b->z - b->d / 2, b->x + b->w / 2, b->z + b->d / 2};
    }
    for (uint32_t k = m.lines; k + 1 < e.lines; k += 2) {
        Vec3 p = s->lines[k], q = s->lines[k + 1];
        grow((void **)r, cap, *n + 1, sizeof **r);
        (*r)[(*n)++] = (Rect){fminf(p.x, q.x) - 0.3f, fminf(p.z, q.z) - 0.3f, fmaxf(p.x, q.x) + 0.3f, fmaxf(p.z, q.z) + 0.3f};
    }
}

typedef struct { float lo, hi; } Span;
static int cmp_span(const void *a, const void *b)
{
    float x = ((const Span *)a)->lo, y = ((const Span *)b)->lo;
    return x < y ? -1 : x > y;
}

/* the least distance d >= from to move the rects `mine` along (fx, fz) so none
 * comes within KEEP_CLEAR of any of `there` */
static float slide_in(const Rect *there, uint32_t nthere, const Rect *mine, uint32_t nmine, float fx, float fz, float from)
{
    int along_x = fx != 0;
    float sgn = along_x ? fx : fz;
    static Span *sp;
    static uint32_t nsp, cap;
    nsp = 0;
    for (uint32_t i = 0; i < nmine; i++) {
        const Rect *r = &mine[i];
        float rl0 = along_x ? r->z0 : r->x0, rl1 = along_x ? r->z1 : r->x1;     /* across */
        float ra0 = along_x ? r->x0 : r->z0, ra1 = along_x ? r->x1 : r->z1;     /* along */
        for (uint32_t j = 0; j < nthere; j++) {
            const Rect *q = &there[j];
            float ql0 = along_x ? q->z0 : q->x0, ql1 = along_x ? q->z1 : q->x1;
            if (rl1 + KEEP_CLEAR <= ql0 || ql1 + KEEP_CLEAR <= rl0) continue;  /* side by side: never meet */
            float qa0 = along_x ? q->x0 : q->z0, qa1 = along_x ? q->x1 : q->z1;
            /* moved by d*sgn along: overlap while ra0 + d*sgn < qa1 + K and ra1 + d*sgn > qa0 - K */
            float lo = (qa0 - KEEP_CLEAR - ra1), hi = (qa1 + KEEP_CLEAR - ra0);
            if (sgn < 0) { float t = -hi; hi = -lo; lo = t; }
            if (hi <= from) continue;
            grow((void **)&sp, &cap, nsp + 1, sizeof *sp);
            sp[nsp++] = (Span){lo, hi};
        }
    }
    qsort(sp, nsp, sizeof *sp, cmp_span);
    float d = from;
    for (uint32_t k = 0; k < nsp; k++) {
        if (sp[k].lo >= d) break;                       /* a gap: room here */
        if (sp[k].hi > d) d = sp[k].hi;
    }
    return d;
}


/* the computer the drives belong to, at the hub, facing the way you came in */
static void add_computer(Scene *s, float x, float z)
{
    const uint8_t *cyan = H->colour(LK_DRIVE), *pink = H->colour(LK_ALERT), *blue = H->colour(LK_HUB_DESK);
    add_box(s, x, 0, z, 9.0f, 0.3f, 7.0f, blue, 128, HUB_ID);                        /* the desk */
    add_box(s, x + 3.0f, 0.3f, z - 0.6f, 1.6f, 3.6f, 3.4f, cyan, 255, HUB_ID);      /* the tower */
    add_box(s, x - 0.9f, 0.3f, z - 1.2f, 0.5f, 1.3f, 0.5f, cyan, 255, HUB_ID);      /* the stand */
    add_box(s, x - 0.9f, 1.6f, z - 1.2f, 4.6f, 2.9f, 0.35f, pink, 255, HUB_ID);     /* the screen */
    add_box(s, x - 0.9f, 0.3f, z + 1.5f, 3.8f, 0.18f, 1.1f, cyan, 255, HUB_ID);     /* the keyboard */
}

/* The network's islands: up in the sky, each over a corner between the arms of
 * the plus and pushed out till it's clear of everything on the ground (seen from
 * straight above), with a beam down to the computer: in sight of it, never in the
 * way of the roads. Each is laid out like a drive's island, facing the way the
 * start folder's arm does. */
static int clear_of(const Rect *r, uint32_t n, Rect me, float gap)
{
    for (uint32_t k = 0; k < n; k++)
        if (me.x0 - gap < r[k].x1 && me.x1 + gap > r[k].x0 && me.z0 - gap < r[k].z1 && me.z1 + gap > r[k].z0) return 0;
    return 1;
}

static void place_sky(Tree *t, Scene *s, Island *isl, int nisl, Rect **placed, uint32_t *nplaced, uint32_t *cap, int show_hidden)
{
    static const float corner[4][2] = {{1, -1}, {-1, -1}, {1, 1}, {-1, 1}};   /* front right, front left, back right, back left */
    int q = 0;
    for (int k = 1; k < nisl; k++) {
        Island *is = &isl[k];
        if (!is->sky) continue;
        Mark m = mark_of(s);
        float cursor = 0;
        for (int p = 0; p < is->nparts; p++) {          /* its shares side by side, as a drive's partitions */
            uint32_t r = is->root[p];
            float x, w, d, l, h;
            if (r != NONE && r < t->count && t->n[r].island) {
                Mark pm = mark_of(s);
                place_tree(t, s, r, 0, show_hidden);
                extent(s, pm, &l, &h);
                x = cursor - l;
                if (is->part_x[p] > x) x = is->part_x[p];
                shift(t, s, pm, x, show_hidden);
                w = t->n[r].w; d = t->n[r].d;
                cursor = x + h + PART_GAP;
            } else {
                w = d = BASE_W;
                x = cursor + w / 2;
                if (is->part_x[p] > x) x = is->part_x[p];
                const uint8_t dim[3] = {150, 160, 220}, off[3] = {70, 72, 115};
                add_box(s, x, 0, 0, w, PLATFORM_H, d, is->offline ? off : dim, 252, DRV_ID(k, p, DW_BASE));
                cursor = x + w / 2 + PART_GAP;
            }
            is->part_x[p] = x;
            is->base_x[p] = x; is->base_w[p] = w; is->base_d[p] = d;
        }
        dress_island(s, is, k);
        float cz = is->z1 + 1.0f, xa = 1e30f, xb = -1e30f;  /* its road across the front */
        for (int p = 0; p < is->nparts; p++) {
            add_line(s, is->base_x[p], is->base_d[p] / 2, is->base_x[p], cz);
            if (is->base_x[p] < xa) xa = is->base_x[p];
            if (is->base_x[p] > xb) xb = is->base_x[p];
        }
        if (xb > xa) add_line(s, xa, cz, xb, cz);
        float mid = (xa + xb) / 2;
        Mark e = mark_of(s);
        /* its footprint from above */
        Rect me = {1e30f, 1e30f, -1e30f, -1e30f};
        for (uint32_t b = m.boxes; b < e.boxes; b++) {
            const Box *bx = &s->boxes[b];
            if (bx->x - bx->w / 2 < me.x0) me.x0 = bx->x - bx->w / 2;
            if (bx->x + bx->w / 2 > me.x1) me.x1 = bx->x + bx->w / 2;
            if (bx->z - bx->d / 2 < me.z0) me.z0 = bx->z - bx->d / 2;
            if (bx->z + bx->d / 2 > me.z1) me.z1 = bx->z + bx->d / 2;
        }
        if (cz > me.z1) me.z1 = cz;
        /* out along its corner's diagonal till it's clear of the ground and the others */
        const float *c = corner[q++ % 4];
        float R = HUB_R, dx = 0, dz = 0;
        for (int step = 0; step < 4000; step++, R += 2) {
            dx = s->hubx + c[0] * R - (c[0] > 0 ? me.x0 : me.x1);
            dz = s->hubz + c[1] * R - (c[1] < 0 ? me.z1 : me.z0);
            Rect at = {me.x0 + dx, me.z0 + dz, me.x1 + dx, me.z1 + dz};
            if (clear_of(*placed, *nplaced, at, 8)) {
                grow((void **)placed, cap, *nplaced + 1, sizeof **placed);
                (*placed)[(*nplaced)++] = at;
                break;
            }
        }
        move_span(t, s, m, e, dx, dz, show_hidden);
        for (uint32_t b = m.boxes; b < e.boxes; b++) s->boxes[b].y += SKY_Y;   /* up it goes */
        for (uint32_t l = m.lines; l < e.lines; l++) s->lines[l].y += SKY_Y;
        for (uint32_t d = m.dirs; d < e.dirs; d++) {
            uint32_t dir = s->dirs[d];
            for (uint32_t ch = dir; ch != NONE; ch = ch == dir ? t->n[dir].first : t->n[ch].next) t->n[ch].arm = 0;
        }
        is->x0 += dx; is->x1 += dx; is->z0 += dz; is->z1 += dz;
        for (int p = 0; p < is->nparts; p++) is->base_x[p] += dx;
        is->arm = 0; is->road_z = cz + dz; is->sky_dz = dz; is->sky_bx = mid + dx;
        /* the beam: from the top of the computer up to the middle of its road */
        float bx = mid + dx, bz = cz + dz;
        for (int ln = 0; ln < 3; ln++) {            /* three side by side, cut into dashes */
            float o = (ln - 1) * 0.12f;
            Vec3 a = {s->hubx + 3.0f + o, 4.0f, s->hubz - 0.6f}, b = {bx + o, SKY_Y + LINE_Y, bz};
            float dx3 = b.x - a.x, dy3 = b.y - a.y, dz3 = b.z - a.z;
            float len = sqrtf(dx3 * dx3 + dy3 * dy3 + dz3 * dz3);
            const float DASH = 1.2f, SPACE = 0.8f;
            for (float u = 0; u < len; u += DASH + SPACE) {
                float u1 = u + DASH < len ? u + DASH : len;
                Vec3 **arr = is->offline ? &s->dbeams : &s->beams;
                uint32_t *cnt = is->offline ? &s->ndbeams : &s->nbeams, *cap = is->offline ? &s->cap_dbeams : &s->cap_beams;
                grow((void **)arr, cap, *cnt + 2, sizeof(Vec3));
                (*arr)[(*cnt)++] = (Vec3){a.x + dx3 * u / len, a.y + dy3 * u / len, a.z + dz3 * u / len};
                (*arr)[(*cnt)++] = (Vec3){a.x + dx3 * u1 / len, a.y + dy3 * u1 / len, a.z + dz3 * u1 / len};
            }
        }
    }
}

static void city_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl)
{
    s->nboxes = s->nlines = s->ndirs = s->ngroups = s->nbeams = s->ndbeams = 0;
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
            if (arm_of(k) != a || isl[k].sky) continue;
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
                if (arm_of(k) == a && !isl[k].sky) {
                    Island *is = &isl[k];
                    is->x0 += dx; is->x1 += dx;
                    for (int p = 0; p < is->nparts; p++) is->base_x[p] += dx;
                }
        }
        /* the road across the front of its drives, and a spur up to each base */
        float cz = 0, xa = 0, xb = 0;
        for (int k = 0; k < nisl; k++) {
            if (arm_of(k) != a || isl[k].sky) continue;
            if (isl[k].z1 + 1.0f > cz) cz = isl[k].z1 + 1.0f;
        }
        if (cz == 0) cz = t->n[0].d / 2 + 2;            /* no drives known: just in front of the start folder */
        for (int k = 0; k < nisl; k++) {
            if (arm_of(k) != a || isl[k].sky) continue;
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
    /* how far out each arm stands: the start folder's as close as it can be; then
     * each of the others slides in along its way out until its platforms and roads
     * all but touch what's already there. Shapes, not boxes round them: an arm
     * that's narrow by the hub tucks in under one that's wide further out */
    s->hubx = 0; s->hubz = s->arm[0].front + HUB_R;
    static Rect *placed;
    static uint32_t nplaced, cap_placed;
    nplaced = 0;
    static const int order[4] = {0, 1, 3, 2};
    for (int o = 0; o < 4; o++) {
        int a = order[o];
        Arm *m = &s->arm[a];
        if (!m->used) continue;
        m->fx = ARM_F[a][0]; m->fz = ARM_F[a][1]; m->rx = ARM_R[a][0]; m->rz = ARM_R[a][1]; m->yaw = ARM_YAW[a];
        m->ox = s->hubx + m->front * m->fx;             /* as if right up against the hub */
        m->oz = s->hubz + m->front * m->fz;
        turn_arm(t, s, beg[a], end[a], a, show_hidden);
        uint32_t first = nplaced;
        gather_rects(s, beg[a], end[a], &placed, &nplaced, &cap_placed);
        float D = HUB_R;
        if (o > 0) D = slide_in(placed, first, placed + first, nplaced - first, m->fx, m->fz, HUB_R);
        m->D = D;
        float dx = D * m->fx, dz = D * m->fz;
        move_span(t, s, beg[a], end[a], dx, dz, show_hidden);
        m->ox += dx; m->oz += dz;
        for (uint32_t k = first; k < nplaced; k++) {
            placed[k].x0 += dx; placed[k].x1 += dx; placed[k].z0 += dz; placed[k].z1 += dz;
        }
        float wx, wz;                                   /* the road out from the hub */
        arm_world(s, a, 0, m->front, &wx, &wz);
        add_line(s, s->hubx, s->hubz, wx, wz);
    }
    add_computer(s, s->hubx, s->hubz);
    place_sky(t, s, isl, nisl, &placed, &nplaced, &cap_placed, show_hidden);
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
static void city_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base)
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
    const uint8_t *pink = H->colour(LK_ALERT);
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
        H->kind_colour(r, rgb);
        add_box(s, sp->x, PLATFORM_H, sp->z, sz, sp->h, sz, rgb, dir ? 128 : 255, ids[k]);
        x += cell; if (cell > rowd) rowd = cell; if (x > maxw) maxw = x;
    }
    if (base->x - base->w / 2 < s->minx) s->minx = base->x - base->w / 2;
    if (base->x + base->w / 2 > s->maxx) s->maxx = base->x + base->w / 2;
    if (base->z + base->d / 2 > s->maxz) s->maxz = base->z + base->d / 2;
}

/* ---- the layout, to Atlas ---------------------------------------------------------- */

static const AtlasLayout CITY = {
    ATLAS_LAYOUT_VERSION, "city", "City",
    "Folders as platforms along roads; drives on islands round the computer; the network in the sky",
    city_build, city_search, city_files, NULL,         /* the way by road: Atlas knows City's */
};

/* built into Atlas as city_layout; as a library of its own, atlas_layout_v1 */
#ifdef CITY_BUILTIN
const AtlasLayout *city_layout(const AtlasHost *host);
const AtlasLayout *city_layout(const AtlasHost *host)
#else
__attribute__((visibility("default"))) const AtlasLayout *atlas_layout_v1(const AtlasHost *host);
__attribute__((visibility("default"))) const AtlasLayout *atlas_layout_v1(const AtlasHost *host)
#endif
{
    if (!host || host->version != ATLAS_LAYOUT_VERSION || host->node_size != sizeof(Node) || host->tree_size != sizeof(Tree)
        || host->scene_size != sizeof(Scene) || host->island_size != sizeof(Island) || host->box_size != sizeof(Box))
        return NULL;                            /* built for another Atlas */
    H = host;
    return &CITY;
}

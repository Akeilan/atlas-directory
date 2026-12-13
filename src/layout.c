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
#define LEVEL_GAP 5.0f    /* distance between a platform and its subfolders */
#define SIB_GAP   2.5f    /* space between neighbouring subtrees */
#define LINE_Y    0.12f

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
    float left = n->x - n->w / 2 + MARGIN, front = n->z + n->d / 2 - MARGIN, w = 0, d = 0;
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
        n->d = d + 2 * MARGIN;
        if (n->w < 2.2f) n->w = 2.2f;
        if (n->d < 2.2f) n->d = 2.2f;
    }
}

/* pass 1: platform sizes, and how wide each folder's row of subfolders is */
static void measure(Tree *t, uint32_t i, int show_hidden)
{
    Node *n = &t->n[i];
    pack_files(t, NULL, i, show_hidden);
    float sum = 0;
    int kids = 0;
    if (!n->collapsed)
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
            Node *k = &t->n[c];
            if (k->kind != K_DIR || !shown(k, show_hidden)) continue;
            measure(t, c, show_hidden);
            sum += k->w;
            kids++;
        }
    if (kids) sum += SIB_GAP * (kids - 1);
    n->span = sum > n->w ? sum : n->w;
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
    float total = 0, first = 0, last = 0;
    int kids = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *kn = &t->n[c];
        if (kn->kind != K_DIR || !shown(kn, show_hidden)) continue;
        total += kn->w;
        kids++;
    }
    if (!kids) return deepest;
    total += SIB_GAP * (kids - 1);

    /* the road: straight back from the folder to the crossbar */
    add_line(s, n->x, n->z - n->d / 2, n->x, mid);
    float cx = n->x - total / 2, front = mid - LEVEL_GAP / 2;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *kn = &t->n[c];
        if (kn->kind != K_DIR || !shown(kn, show_hidden)) continue;
        float kx = cx + kn->w / 2, kz = front - kn->d / 2;
        if (cx == n->x - total / 2) first = kx;
        last = kx;
        add_line(s, kx, mid, kx, front);
        place_self(t, s, c, kx, kz, show_hidden);
        if (kz - kn->d / 2 < deepest) deepest = kz - kn->d / 2;
        cx += kn->w + SIB_GAP;
    }
    float lo = first < n->x ? first : n->x, hi = last > n->x ? last : n->x;
    add_line(s, lo, mid, hi, mid);

    /* open subfolders: each one's row goes further back, down its own road,
     * in the order they were opened, so opening one never moves the others */
    uint32_t open[256], nopen = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *kn = &t->n[c];
        if (kn->kind != K_DIR || !shown(kn, show_hidden) || kn->collapsed) continue;
        if (nopen == 256) {                       /* lots open at once: flush in turn */
            for (uint32_t k = 0; k < nopen; k++) {
                float d = place_children(t, s, open[k], deepest - LEVEL_GAP / 2, show_hidden);
                if (d < deepest) deepest = d;
            }
            nopen = 0;
        }
        uint32_t k = nopen++;                     /* insertion sort by opening order */
        while (k > 0 && t->n[open[k - 1]].opened > kn->opened) { open[k] = open[k - 1]; k--; }
        open[k] = c;
    }
    for (uint32_t k = 0; k < nopen; k++) {
        float d = place_children(t, s, open[k], deepest - LEVEL_GAP / 2, show_hidden);
        if (d < deepest) deepest = d;
    }
    return deepest;
}

void layout_build(Tree *t, Scene *s, int show_hidden)
{
    s->nboxes = s->nlines = s->ndirs = s->ngroups = 0;
    s->minx = s->minz = 1e30f;
    s->maxx = s->maxz = -1e30f;
    if (!t->count) return;
    measure(t, 0, show_hidden);
    Node *root = &t->n[0];
    place_self(t, s, 0, 0, 0, show_hidden);
    place_children(t, s, 0, -root->d / 2 - LEVEL_GAP / 2, show_hidden);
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
    base->x = root->x;
    base->z = root->z + root->d / 2 + 14 + base->d / 2;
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

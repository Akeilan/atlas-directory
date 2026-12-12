#include "layout.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>

#define GAP       0.3f    /* space between file blocks */
#define MARGIN    0.55f   /* platform border around its files */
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

/* Pack a folder's files in rows on its platform (front-left first), blocks of
 * different widths side by side. Without place: only the platform size. */
static void pack_files(Tree *t, Node *n, int show_hidden, int place)
{
    float area = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *f = &t->n[c];
        if (f->kind == K_DIR || !shown(f, show_hidden)) continue;
        float cell = file_foot(f->size) + GAP;
        area += cell * cell;
    }
    float roww = sqrtf(area) * 1.15f;
    float left = n->x - n->w / 2 + MARGIN, front = n->z + n->d / 2 - MARGIN;
    float x = 0, z = 0, rowd = 0, maxw = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *f = &t->n[c];
        if (f->kind == K_DIR || !shown(f, show_hidden)) continue;
        float s = file_foot(f->size), cell = s + GAP;
        if (x > 0 && x + cell > roww) { z += rowd; x = 0; rowd = 0; }
        if (place) {
            f->x = left + x + cell / 2;
            f->z = front - z - cell / 2;
            f->w = f->d = s;
            f->h = file_height(f->size);
        }
        x += cell;
        if (cell > rowd) rowd = cell;
        if (x > maxw) maxw = x;
    }
    if (!place) {
        n->w = maxw + 2 * MARGIN;
        n->d = z + rowd + 2 * MARGIN;
        if (n->w < 2.2f) n->w = 2.2f;
        if (n->d < 2.2f) n->d = 2.2f;
    }
}

/* pass 1: platform sizes, and how wide each folder's row of subfolders is */
static void measure(Tree *t, uint32_t i, int show_hidden)
{
    Node *n = &t->n[i];
    pack_files(t, n, show_hidden, 0);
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

    pack_files(t, n, show_hidden, 1);            /* files: packed in rows on the platform */
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *fn = &t->n[c];
        if (fn->kind == K_DIR || !shown(fn, show_hidden)) continue;
        layout_colour(fn, rgb);
        add_box(s, fn->x, PLATFORM_H, fn->z, fn->w, fn->h, fn->d, rgb, 255, c);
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
    s->nboxes = s->nlines = s->ndirs = 0;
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

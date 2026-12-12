#include "layout.h"
#include <math.h>
#include <stdlib.h>

#define CELL      1.0f    /* grid step of files on a platform */
#define FOOT      0.72f   /* file block footprint */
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

static uint32_t files_shown(const Tree *t, const Node *dir, int show_hidden)
{
    if (show_hidden) return dir->nfiles;
    uint32_t k = 0;
    for (uint32_t c = dir->first; c != NONE; c = t->n[c].next)
        if (t->n[c].kind != K_DIR && !t->n[c].hidden) k++;
    return k;
}

/* pass 1: platform sizes and how wide each subtree is */
static void measure(Tree *t, uint32_t i, int show_hidden)
{
    Node *n = &t->n[i];
    uint32_t f = files_shown(t, n, show_hidden);
    uint32_t cols = f ? (uint32_t)ceilf(sqrtf((float)f)) : 1;
    uint32_t rows = f ? (f + cols - 1) / cols : 1;
    n->w = cols * CELL + 2 * MARGIN;
    n->d = rows * CELL + 2 * MARGIN;
    if (n->w < 2.2f) n->w = 2.2f;
    if (n->d < 2.2f) n->d = 2.2f;
    float sum = 0;
    int kids = 0;
    if (!n->collapsed)
        for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
            Node *k = &t->n[c];
            if (k->kind != K_DIR || !shown(k, show_hidden)) continue;
            measure(t, c, show_hidden);
            sum += k->span;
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

float file_height(uint64_t size) { return 0.15f + 0.42f * log10f(1.0f + (float)size); }

/* pass 2: positions, boxes and connecting lines */
static void place(Tree *t, Scene *s, uint32_t i, float x, float z, int show_hidden)
{
    Node *n = &t->n[i];
    n->x = x; n->z = z; n->h = PLATFORM_H;
    uint8_t rgb[3];
    layout_colour(n, rgb);
    add_box(s, x, 0, z, n->w, PLATFORM_H, n->d, rgb, 128, i);
    grow((void **)&s->dirs, &s->cap_dirs, s->ndirs + 1, sizeof(uint32_t));
    s->dirs[s->ndirs++] = i;
    if (x - n->span / 2 < s->minx) s->minx = x - n->span / 2;
    if (x + n->span / 2 > s->maxx) s->maxx = x + n->span / 2;
    if (z + n->d / 2 > s->maxz) s->maxz = z + n->d / 2;
    if (z - n->d / 2 < s->minz) s->minz = z - n->d / 2;

    /* files: a grid on the platform, front-left first */
    uint32_t f = files_shown(t, n, show_hidden);
    uint32_t cols = f ? (uint32_t)ceilf(sqrtf((float)f)) : 1, k = 0;
    float x0 = x - (cols * CELL) / 2 + CELL / 2;
    float z0 = z + n->d / 2 - MARGIN - CELL / 2;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *fn = &t->n[c];
        if (fn->kind == K_DIR || !shown(fn, show_hidden)) continue;
        fn->x = x0 + (k % cols) * CELL;
        fn->z = z0 - (k / cols) * CELL;
        fn->w = fn->d = FOOT;
        fn->h = file_height(fn->size);
        layout_colour(fn, rgb);
        add_box(s, fn->x, PLATFORM_H, fn->z, FOOT, fn->h, FOOT, rgb, 255, c);
        k++;
    }

    if (n->collapsed) return;
    float total = 0;
    int kids = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *kn = &t->n[c];
        if (kn->kind != K_DIR || !shown(kn, show_hidden)) continue;
        total += kn->span;
        kids++;
    }
    if (!kids) return;
    total += SIB_GAP * (kids - 1);
    float cx = x - total / 2;
    float back = z - n->d / 2, mid = back - LEVEL_GAP / 2;
    add_line(s, x, back, x, mid);
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        Node *kn = &t->n[c];
        if (kn->kind != K_DIR || !shown(kn, show_hidden)) continue;
        float kx = cx + kn->span / 2;
        float kz = back - LEVEL_GAP - kn->d / 2;
        add_line(s, x, mid, kx, mid);
        add_line(s, kx, mid, kx, kz + kn->d / 2);
        place(t, s, c, kx, kz, show_hidden);
        cx += kn->span + SIB_GAP;
    }
}

void layout_build(Tree *t, Scene *s, int show_hidden)
{
    s->nboxes = s->nlines = s->ndirs = 0;
    s->minx = s->minz = 1e30f;
    s->maxx = s->maxz = -1e30f;
    if (!t->count) return;
    measure(t, 0, show_hidden);
    place(t, s, 0, 0, 0, show_hidden);
}

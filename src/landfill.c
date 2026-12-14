/* Atlas: the Landfill. What's in the Trash (home's, and any drive's) as a
 * square lot of its own, off to the right of the map with no road to it, the
 * things thrown out lying on it in a heap. The Trash button flies there.
 * Whatever the layout: it's added after the layout's done. */
#include "app.h"
#include <math.h>
#include <stdlib.h>

#define LF_GAP   14.0f                  /* clear of the map */
#define LF_CELL  2.1f                   /* a piece of rubbish, and room round it */
#define LF_EDGE  1.6f                   /* round the heap, on the lot */
#define LF_MIN   8.0f                   /* an empty landfill is still a lot */

static float lf_x, lf_z, lf_side;
static int lf_on;

/* the same every time for the same thing: where it lies and which way it's turned */
static float jiggle(uint32_t id, uint32_t salt)
{
    uint32_t h = id * 2654435761u ^ salt * 2246822519u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (float)(h & 0xffff) / 65535.0f;      /* 0..1 */
}

static float file_foot(uint64_t size) { return 0.45f + 0.32f * log10f(1.0f + (float)size / 1000.0f); }
static float file_height(uint64_t size) { return 0.25f + 0.06f * log10f(1.0f + (float)size); }

static Box *add(Scene *s, Box b)
{
    if (s->nboxes == s->cap_boxes) {
        uint32_t cap = s->cap_boxes ? s->cap_boxes * 2 : 256;
        Box *q = realloc(s->boxes, cap * sizeof *q);
        if (!q) return NULL;
        s->boxes = q; s->cap_boxes = cap;
    }
    s->boxes[s->nboxes] = b;
    return &s->boxes[s->nboxes++];
}

static int shown(const Node *n) { return show_hidden || !n->hidden; }

void landfill_build(Scene *s)
{
    lf_on = 0;
    if (desk_mode || s->minx > s->maxx || !trashes.nparts || trashes.root[0] >= tree.count) return;
    uint32_t n = 0;
    for (int p = 0; p < trashes.nparts; p++) {
        uint32_t r = trashes.root[p];
        if (r >= tree.count) continue;
        for (uint32_t c = tree.n[r].first; c != NONE; c = tree.n[c].next) if (shown(&tree.n[c])) n++;
    }
    int cols = n ? (int)ceilf(sqrtf((float)n)) : 0;
    lf_side = fmaxf(LF_MIN, cols * LF_CELL + 2 * LF_EDGE);
    lf_x = s->maxx + LF_GAP + lf_side / 2;
    lf_z = (s->minz + s->maxz) / 2;

    /* the lot: home's Trash folder, so clicking it is clicking the Trash */
    uint32_t home = trashes.root[0];
    Node *hn = &tree.n[home];
    hn->x = lf_x; hn->z = lf_z; hn->w = hn->d = lf_side; hn->h = PLATFORM_H; hn->arm = 0;
    if (!add(s, (Box){lf_x, 0, lf_z, lf_side, PLATFORM_H, lf_side, 96, 84, 64, 128, home, 0, 0})) return;
    for (int p = 1; p < trashes.nparts; p++)          /* the other drives' Trash: the same lot */
        if (trashes.root[p] < tree.count) { Node *o = &tree.n[trashes.root[p]]; o->x = lf_x; o->z = lf_z; o->w = o->d = lf_side; o->h = PLATFORM_H; }

    /* the heap: a grid shaken up, each piece turned any which way */
    uint32_t k = 0;
    for (int p = 0; p < trashes.nparts; p++) {
        uint32_t r = trashes.root[p];
        if (r >= tree.count) continue;
        for (uint32_t c = tree.n[r].first; c != NONE; c = tree.n[c].next) {
            Node *f = &tree.n[c];
            if (!shown(f)) continue;
            int col = (int)(k % (uint32_t)cols), row = (int)(k / (uint32_t)cols);
            k++;
            float foot = f->kind == K_DIR ? 1.5f : file_foot(f->size);
            float h = f->kind == K_DIR ? 0.9f : file_height(f->size);
            if (foot > LF_CELL - 0.4f) foot = LF_CELL - 0.4f;
            float room = (LF_CELL - foot) / 2;
            float x = lf_x - lf_side / 2 + LF_EDGE + LF_CELL * (col + 0.5f) + (jiggle(c, 1) - 0.5f) * room;
            float z = lf_z - lf_side / 2 + LF_EDGE + LF_CELL * (row + 0.5f) + (jiggle(c, 2) - 0.5f) * room;
            float yaw = (jiggle(c, 3) - 0.5f) * 1.6f;
            uint8_t rgb[3];
            layout_colour(f, rgb);
            f->x = x; f->z = z; f->w = f->d = foot; f->h = h; f->arm = 0;
            if (!add(s, (Box){x, PLATFORM_H, z, foot, h, foot, rgb[0], rgb[1], rgb[2], 255, c, yaw, 0})) return;
        }
    }
    lf_on = 1;
    float x0 = lf_x - lf_side / 2, x1 = lf_x + lf_side / 2, z0 = lf_z - lf_side / 2, z1 = lf_z + lf_side / 2 + 3;
    if (x1 > s->maxx) s->maxx = x1;
    if (x0 < s->minx) s->minx = x0;
    if (z0 < s->minz) s->minz = z0;
    if (z1 > s->maxz) s->maxz = z1;
}

int landfill_where(float *x, float *z, float *side)
{
    if (!lf_on) return 0;
    *x = lf_x; *z = lf_z; *side = lf_side;
    return 1;
}

void landfill_fly(void)
{
    float x, z, side;
    if (landfill_where(&x, &z, &side)) fly_to(x, z, side * 1.1f + 10);
}

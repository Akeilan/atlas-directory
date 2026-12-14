/* Atlas: the network underground (see bury.h). */
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "bury.h"
#include "look.h"

extern int desk_mode;

#define MAX_DIGS 64
#define SHAFT_W  1.8f
#define ROPE_Y   0.12f                  /* over the ground, as the roads are (LINE_Y) */
static const float RING_OUT[3] = {2.0f, 3.25f, 4.5f};          /* each terrace's edge, out from the island's */
static const float RING_TOP[3] = {-4.0f, -2.0f, DIG_RIM};      /* inmost first */
static const float RING_BOT[3] = {DIG_FLOOR, -4.0f, -2.0f};

static int under;
static float laid_y = SKY_Y;                     /* the network's height, as the layout put it */
static Box digs[MAX_DIGS * 3 + 1];
static uint32_t ndigs;
static float path[MAX_DIGS][6][3];
static int npath[MAX_DIGS];

int   bury_on(void) { return under; }
float net_y(void)   { return under ? DIG_NET : laid_y; }
const Box *bury_digs(uint32_t *n) { *n = ndigs; return digs; }

int bury_path(int k, float P[][3])
{
    if (!under || k < 0 || k >= MAX_DIGS || !npath[k]) return 0;
    memcpy(P, path[k], (size_t)npath[k] * sizeof path[k][0]);
    return npath[k];
}

static void grow(void **p, uint32_t *cap, uint32_t need, size_t sz)
{
    if (need <= *cap) return;
    uint32_t c = *cap ? *cap : 256;
    while (c < need) c *= 2;
    void *q = realloc(*p, c * sz);
    if (!q) abort();
    *p = q; *cap = c;
}

/* a rope, dashed like the beams were */
static void rope(Scene *s, Vec3 a, Vec3 b, int offline)
{
    float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z, len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (len < 1e-4f) return;
    const float DASH = 1.2f, SPACE = 0.8f;
    Vec3 **arr = offline ? &s->dbeams : &s->beams;
    uint32_t *cnt = offline ? &s->ndbeams : &s->nbeams, *cap = offline ? &s->cap_dbeams : &s->cap_beams;
    for (float u = 0; u < len; u += DASH + SPACE) {
        float u1 = u + DASH < len ? u + DASH : len;
        grow((void **)arr, cap, *cnt + 2, sizeof(Vec3));
        (*arr)[(*cnt)++] = (Vec3){a.x + dx * u / len, a.y + dy * u / len, a.z + dz * u / len};
        (*arr)[(*cnt)++] = (Vec3){a.x + dx * u1 / len, a.y + dy * u1 / len, a.z + dz * u1 / len};
    }
}

static Box dig(float x0, float z0, float x1, float z1, float y0, float y1, uint8_t what, uint8_t at)
{
    return (Box){(x0 + x1) / 2, y0, (z0 + z1) / 2, x1 - x0, y1 - y0, z1 - z0, what, at, 0, 248, NONE, 0, 0};
}

void bury(Scene *s, Island *isl, int nisl)
{
    ndigs = 0;
    memset(npath, 0, sizeof npath);
    int any = 0;
    for (int k = 0; k < nisl; k++) if (isl[k].sky) any = 1;
    laid_y = s->net_y;
    under = !desk_mode && look_network_underground() && s->net_y >= SKY_Y;   /* only from up in the sky */
    if (!under || !any) return;

    const float dy = DIG_NET - SKY_Y, high = SKY_Y / 2;   /* what's over that went up with the network */
    /* each island's rock: under all that went up with it (its folders spread
     * past its ground, up there), so the whole of it stands on the rock */
    float R[MAX_DIGS][4];
    for (int k = 0; k < nisl && k < MAX_DIGS; k++) { R[k][0] = isl[k].x0; R[k][1] = isl[k].z0; R[k][2] = isl[k].x1; R[k][3] = isl[k].z1; }
    for (uint32_t b = 0; b < s->nboxes; b++) {
        const Box *x = &s->boxes[b];
        if (x->y < high || x->a == 251) continue;
        int best = -1; float bd = 1e30f;
        for (int k = 0; k < nisl && k < MAX_DIGS; k++) {
            if (!isl[k].sky) continue;
            float ex = fmaxf(fmaxf(isl[k].x0 - x->x, x->x - isl[k].x1), 0), ez = fmaxf(fmaxf(isl[k].z0 - x->z, x->z - isl[k].z1), 0);
            if (ex * ex + ez * ez < bd) { bd = ex * ex + ez * ez; best = k; }
        }
        if (best < 0) continue;
        float *r = R[best];
        r[0] = fminf(r[0], x->x - x->w / 2); r[2] = fmaxf(r[2], x->x + x->w / 2);
        r[1] = fminf(r[1], x->z - x->d / 2); r[3] = fmaxf(r[3], x->z + x->d / 2);
    }
    for (int k = 0; k < nisl && k < MAX_DIGS; k++) { R[k][0] -= 0.8f; R[k][1] -= 0.8f; R[k][2] += 0.8f; R[k][3] += 0.8f; }
    for (uint32_t b = 0; b < s->nboxes; b++) {
        Box *x = &s->boxes[b];
        if (x->y < high) continue;
        x->y += dy;
        if (x->a != 251) continue;
        float top = x->y + x->h;                         /* its ground: the rock, as wide as all on it */
        for (int k = 0; k < nisl && k < MAX_DIGS; k++)
            if (isl[k].sky && x->x >= isl[k].x0 - 0.01f && x->x <= isl[k].x1 + 0.01f && x->z >= isl[k].z0 - 0.01f && x->z <= isl[k].z1 + 0.01f) {
                x->x = (R[k][0] + R[k][2]) / 2; x->z = (R[k][1] + R[k][3]) / 2;
                x->w = R[k][2] - R[k][0]; x->d = R[k][3] - R[k][1];
                break;
            }
        x->y = DIG_FLOOR; x->h = top - DIG_FLOOR;
    }
    for (uint32_t l = 0; l < s->nlines; l++) if (s->lines[l].y > high) s->lines[l].y += dy;
    s->nbeams = s->ndbeams = 0;                        /* the beams were all to the sky */

    /* the shaft: behind the computer's desk, under its tower */
    float sx = s->hubx + 3.0f, sz = s->hubz - 3.5f - 0.4f - SHAFT_W / 2;
    digs[ndigs++] = dig(sx - SHAFT_W / 2, sz - SHAFT_W / 2, sx + SHAFT_W / 2, sz + SHAFT_W / 2, DIG_FLOOR, DIG_RIM, 1, 0);

    for (int k = 0; k < nisl && k < MAX_DIGS; k++) {
        const Island *is = &isl[k];
        if (!is->sky) continue;
        float cx = (R[k][0] + R[k][2]) / 2, cz = (R[k][1] + R[k][3]) / 2, hw = (R[k][2] - R[k][0]) / 2, hd = (R[k][3] - R[k][1]) / 2;
        /* the tunnel comes out in the inmost terrace's wall that faces the shaft */
        float tx = sx - cx, tz = sz - cz;
        float iw = hw + RING_OUT[0], id = hd + RING_OUT[0];
        int wall; float along, mx, mz;
        if (fabsf(tx) / iw > fabsf(tz) / id) {
            wall = tx < 0 ? 0 : 1;
            mz = cz + fmaxf(-id * 0.7f, fminf(id * 0.7f, tz * iw / fabsf(tx)));
            mx = cx + (tx < 0 ? -iw : iw);
            along = (mz - (cz - id)) / (2 * id);
        } else {
            wall = tz < 0 ? 2 : 3;
            mx = cx + fmaxf(-iw * 0.7f, fminf(iw * 0.7f, tx * id / fabsf(tz)));
            mz = cz + (tz < 0 ? -id : id);
            along = (mx - (cx - iw)) / (2 * iw);
        }
        if (wall == 3) {                         /* the front wall's inside is seen from behind it: */
            wall = tx < 0 ? 0 : 1;               /* out of the side nearer the shaft, at its front */
            mx = cx + (tx < 0 ? -iw : iw);
            mz = cz + id * 0.7f;
            along = 0.85f;
        }
        for (int r = 0; r < 3; r++) {
            float o = RING_OUT[r], top = RING_TOP[r] + (r < 2 ? 0.02f : 0);   /* a touch over the floor it opens in */
            digs[ndigs++] = dig(cx - hw - o, cz - hd - o, cx + hw + o, cz + hd + o, RING_BOT[r], top,
                                r == 0 ? (uint8_t)(2 + wall) : 0, r == 0 ? (uint8_t)lroundf(along * 255) : 0);
        }
        /* the rope: from the tower to the shaft, down it, and out of the tunnel to the road */
        float bx = is->sky_bx, bz = is->road_z, y0 = DIG_FLOOR + 0.12f;
        for (int ln = 0; ln < 3; ln++) {
            float o = (ln - 1) * 0.12f;
            Vec3 tower = {s->hubx + 3.0f + o, 4.0f, s->hubz - 0.6f}, top = {sx + o, DIG_RIM + 0.02f, sz},
                 bottom = {sx + o, y0, sz}, mouth = {mx + (wall < 2 ? 0 : o), y0, mz + (wall < 2 ? o : 0)},
                 road = {bx + o, DIG_NET + ROPE_Y, bz};
            rope(s, tower, top, is->offline);
            rope(s, top, bottom, is->offline);
            rope(s, mouth, road, is->offline);
        }
        /* the way, at the height routes keep over the ground (a folder's top) */
        float deck = PLATFORM_H - look_sink();
        float P[5][3] = {{bx, DIG_NET + deck, bz}, {mx, DIG_FLOOR + deck, mz}, {sx, DIG_FLOOR + deck, sz}, {sx, deck, sz},
                         {s->hubx, deck, s->hubz}};
        memcpy(path[k], P, sizeof P);
        npath[k] = 5;
    }
}

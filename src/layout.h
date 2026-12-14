/* Atlas: where everything stands in the landscape, and what gets drawn. */
#ifndef FS_LAYOUT_H
#define FS_LAYOUT_H
#include "tree.h"

#define PLATFORM_H 0.35f
#define LEVEL_GAP 5.0f    /* distance between a platform and its subfolders */
#define SKY_Y     60.0f   /* how high the network's islands float: well over the heads of the roads */

static inline float node_y(const Node *n) { return n->net ? SKY_Y : 0; }   /* what's on the network is up in the sky */

typedef struct {            /* one box, as the graphics card reads it */
    float x, y, z;          /* bottom centre */
    float w, h, d;
    uint8_t r, g, b, a;     /* a: 255 file, 128 folder platform */
    uint32_t id;
    float yaw;              /* turned: radians from +z towards +x (0: square to the world) */
    float bend;             /* bent round a circle: 1 / its radius, the circle's middle on the box's +z side
                             * (its w along the circle, d across it); 0: straight */
} Box;

typedef struct { float x, y, z; } Vec3;
typedef struct { float x, z, w; uint32_t first, count; } Group;   /* files of one type: front middle, width, one of them, how many */
typedef struct { float x, z, w, d, h; } Spot;     /* where a search result stands */

#define SEARCH_BASE 0xfffffffeu                    /* id of the search neighbourhood's base */
#define HUB_ID      0xfffffffdu                    /* the computer at the hub: just to look at */
#define DESK_IDS    0xfe000000u                    /* the desktop's own icons (Computer, Home, Trash...): DESK_IDS + k */

/* The drives: each one an island, its partitions bases on it. What's drawn for
 * them (that isn't a folder) has ids of its own: */
#define DRV_IDS 0xff000000u
#define DRV_ID(island, part, what) (DRV_IDS + (uint32_t)(island) * 256u + (uint32_t)(part) * 8u + (uint32_t)(what))
enum { DW_BASE, DW_GAUGE, DW_SLAB, DW_EJECT, DW_LOCK, DW_RO, DW_BIN };   /* a base not mounted, ..., the symbols */
#define DRV_ISLAND(id) (((id) - DRV_IDS) / 256u)
#define DRV_PART(id)   ((((id) - DRV_IDS) % 256u) / 8u)
#define DRV_WHAT(id)   (((id) - DRV_IDS) % 8u)
#define SLAB_PART 31
#define ISLAND_PARTS 12

typedef struct {
    int      nparts;
    uint32_t root[ISLAND_PARTS];        /* its folder in the tree, or NONE: not mounted */
    float    full[ISLAND_PARTS];        /* 0..1 for the gauge; < 0: no gauge */
    uint8_t  mark[ISLAND_PARTS];        /* 0, or DW_LOCK / DW_RO */
    int      eject;                     /* which base wears the eject button; -1: none */
    float    part_x[ISLAND_PARTS];      /* where each stood: they only ever move right */
    /* out: where things ended up */
    float    base_x[ISLAND_PARTS], base_w[ISLAND_PARTS], base_d[ISLAND_PARTS];
    float    base_z[ISLAND_PARTS];      /* front to back; Atlas sets it to 0 before each build (City's bases stand on z = 0) */
    float    x0, x1, z0, z1;            /* the island's ground */
    int      arm;                       /* the arm it's on; all of the above is in that arm's own frame */
    float    road_z;                    /* its road across the front, to the hub */
    int      sky;                       /* on the network: up in the sky, in sight of the computer */
    int      offline;                   /* sky: didn't answer: drawn dim */
    float    sky_dz;                    /* sky: how far it was moved from where it was laid out, front to back */
    float    sky_bx;                    /* sky: where its beam meets its road (across) */
} Island;

/* The drives stand in a plus around the computer: each arm is laid out as if it
 * grew straight ahead (x across, z towards you), then turned to face out from
 * the hub. world = o + x * r - z * f */
typedef struct { float ox, oz, fx, fz, rx, rz, yaw, lo, hi, front, D; int used; } Arm;

/* which link in the tree a road piece is part of: the two folders it joins
 * (a, b: a parent and its child; a ring lane round a folder, to its children:
 * that folder twice; NONE: the computer). Two roads meet only if they have a
 * folder in common; where any others cross, one goes over the other. */
typedef struct { uint32_t a, b; } RoadOf;

typedef struct {
    Box      *boxes;  uint32_t nboxes, cap_boxes;
    Vec3     *lines;  uint32_t nlines, cap_lines;     /* pairs of points */
    RoadOf   *road_of; uint32_t nroad_of, cap_road_of;   /* by piece (line pair): its link; Atlas sets the count to 0 before each build */
    Vec3     *beams;  uint32_t nbeams, cap_beams;     /* up to the network: pairs too, dashed, neon blue */
    Vec3     *dbeams; uint32_t ndbeams, cap_dbeams;   /* the same, to places that are offline: faded */
    uint32_t *dirs;   uint32_t ndirs, cap_dirs;       /* folders on screen, for labels */
    Group    *groups; uint32_t ngroups, cap_groups;   /* on platforms arranged by type */
    float minx, maxx, minz, maxz;
    Arm   arm[4];
    float hubx, hubz;
    float net_y;                        /* how high the network's places stand: Atlas sets SKY_Y before each build */
} Scene;

static inline void arm_world(const Scene *s, int a, float lx, float lz, float *wx, float *wz)
{
    const Arm *m = &s->arm[a & 3];
    *wx = m->ox + lx * m->rx - lz * m->fx;
    *wz = m->oz + lx * m->rz - lz * m->fz;
}
static inline void arm_local(const Scene *s, int a, float wx, float wz, float *lx, float *lz)
{
    const Arm *m = &s->arm[a & 3];
    float dx = wx - m->ox, dz = wz - m->oz;
    *lx = dx * m->rx + dz * m->rz;
    *lz = -(dx * m->fx + dz * m->fz);
}
/* a node's size across its arm, and from front to back */
static inline float node_across(const Node *n) { return n->arm & 1 ? n->d : n->w; }
static inline float node_depth(const Node *n)  { return n->arm & 1 ? n->w : n->d; }
/* the middle of its front edge: the side facing the hub */
static inline void node_front(const Scene *s, const Node *n, float *x, float *z)
{
    const Arm *m = &s->arm[n->arm];
    float half = node_depth(n) / 2;
    *x = n->x - m->fx * half;
    *z = n->z - m->fz * half;
}

void layout_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl);   /* isl[0]: the start folder's */
extern int (*layout_spot_get)(uint32_t id, float *ox, float *oz);   /* where it stood last run, if known */
extern int layout_spots_moved;                                      /* set when a folder gets a new spot */
/* the layout's own way by road from folder `from` to `to` inside it, or from
 * the computer (from = NONE) to a place's top folder: x, y, z, from first (y:
 * the ground's height under it). 0: the layout has none (Atlas finds City's way) */
int layout_way(const Tree *t, const Scene *s, const Island *isl, int nisl, uint32_t from, uint32_t to, float *xyz, int max);
uint32_t *layout_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n);   /* in the folder's order; valid until the next call */
void layout_colour(const Node *n, uint8_t rgb[3]);
void  layout_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base);

#endif

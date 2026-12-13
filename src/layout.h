/* Filescape: where everything stands in the landscape, and what gets drawn. */
#ifndef FS_LAYOUT_H
#define FS_LAYOUT_H
#include "tree.h"

#define PLATFORM_H 0.35f

typedef struct {            /* one box, as the graphics card reads it */
    float x, y, z;          /* bottom centre */
    float w, h, d;
    uint8_t r, g, b, a;     /* a: 255 file, 128 folder platform */
    uint32_t id;
} Box;

typedef struct { float x, y, z; } Vec3;
typedef struct { float x, z, w; uint32_t first, count; } Group;   /* files of one type: front middle, width, one of them, how many */
typedef struct { float x, z, w, d, h; } Spot;     /* where a search result stands */

#define SEARCH_BASE 0xfffffffeu                    /* id of the search neighbourhood's base */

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
    int      left;                      /* stands left of the start folder (the Trash), and only ever moves left */
    float    part_x[ISLAND_PARTS];      /* where each stood: they only ever move right */
    /* out: where things ended up */
    float    base_x[ISLAND_PARTS], base_w[ISLAND_PARTS], base_d[ISLAND_PARTS];
    float    x0, x1, z0, z1;            /* the island's ground */
} Island;

typedef struct {
    Box      *boxes;  uint32_t nboxes, cap_boxes;
    Vec3     *lines;  uint32_t nlines, cap_lines;     /* pairs of points */
    uint32_t *dirs;   uint32_t ndirs, cap_dirs;       /* folders on screen, for labels */
    Group    *groups; uint32_t ngroups, cap_groups;   /* on platforms arranged by type */
    float minx, maxx, minz, maxz;
} Scene;

void layout_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl);   /* isl[0]: the start folder's */
uint32_t *layout_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n);   /* in the folder's order; valid until the next call */
void layout_colour(const Node *n, uint8_t rgb[3]);
float file_height(uint64_t size);
float file_foot(uint64_t size);
void  layout_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base);

#endif

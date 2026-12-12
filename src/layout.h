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

typedef struct {
    Box      *boxes;  uint32_t nboxes, cap_boxes;
    Vec3     *lines;  uint32_t nlines, cap_lines;     /* pairs of points */
    uint32_t *dirs;   uint32_t ndirs, cap_dirs;       /* folders on screen, for labels */
    Group    *groups; uint32_t ngroups, cap_groups;   /* on platforms arranged by type */
    float minx, maxx, minz, maxz;
} Scene;

void layout_build(Tree *t, Scene *s, int show_hidden);
uint32_t *layout_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n);   /* in the folder's order; valid until the next call */
void layout_colour(const Node *n, uint8_t rgb[3]);
float file_height(uint64_t size);
float file_foot(uint64_t size);
void  layout_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base);

#endif

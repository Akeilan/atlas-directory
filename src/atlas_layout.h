/* Atlas layouts: version 1 of the interface between Atlas and a layout.
 *
 * A layout decides where everything stands in the landscape. It's a shared
 * library in ~/.local/lib/atlas/layouts/<id>.so (or /usr/local/lib/atlas/layouts,
 * /usr/lib/atlas/layouts) exporting one function, atlas_layout_v1, which gets what
 * Atlas offers it (AtlasHost) and gives back what the layout does (AtlasLayout).
 * City, the layout Atlas has always had, is built in and is one of these too
 * (src/layout.c); build a layout the same way as layouts/city.so in the Makefile.
 *
 * What a layout is given and must fill in:
 *
 *   In the Tree (tree.h), read: every node's links, name, kind, cat, size, mtime,
 *   scanned, collapsed, hidden, order, ghost, island, net, opened. Fill in, for
 *   every node that's drawn: x, z (the middle of its foot, on the ground), w, d
 *   (its size across and front to back), h, and arm. Folders: also span, area,
 *   ox, oz (and has_spot, see spot_get).
 *
 *   In the Scene (layout.h): boxes (what's drawn, in the order given; Box.a says
 *   what a box is: 255 a file, 128 a folder's platform, and see layout.h for the
 *   drives' own), lines (roads: pairs of points), road_of (optional: by
 *   road piece, the link in the tree it's part of; with it Atlas knows which
 *   roads meet and which only cross, and a look can bridge those), beams and dbeams (to the
 *   network, and to places that are offline), dirs (the folders on screen, for
 *   their labels), groups (files of one kind on a platform arranged by type),
 *   minx..maxz (the extent of it all), arm[] (the frames the arms stand in, see
 *   arm_world), hubx, hubz (the computer), net_y (how high the network's places
 *   stand: SKY_Y unless the layout says). The arrays are grown with realloc and
 *   kept between calls; set the counts.
 *
 *   The islands (Island in layout.h): the drives' and network places' bases.
 *   Fill in the "out" part of each.
 *
 * Atlas reads all of that back to draw labels, pick things under the mouse,
 * aim the camera and draw the copy arc, so a layout's positions must agree with
 * its boxes. Colours come from the look (host->colour, host->kind_colour).
 *
 * The version number goes up whenever any of these structures change; a layout
 * built for another one isn't loaded (Atlas says so, and uses City).
 */
#ifndef ATLAS_LAYOUT_H
#define ATLAS_LAYOUT_H
#include "layout.h"
#include "look.h"

#define ATLAS_LAYOUT_VERSION 3

typedef struct {
    int    version;                   /* ATLAS_LAYOUT_VERSION */
    size_t node_size, tree_size, scene_size, island_size, box_size;   /* sizeof each, as Atlas has them */
    /* the tree */
    const char *(*name)(const Tree *t, uint32_t i);
    const char *(*type)(const Tree *t, uint32_t i);              /* ".jpg", or "" */
    int         (*same_type)(const Tree *t, uint32_t a, uint32_t b);
    /* the look: a colour by its key in look.h (LK_...), and a node's colour */
    const uint8_t *(*colour)(int key);
    void        (*kind_colour)(const Node *n, uint8_t rgb[3]);
    /* where a folder stood last time, relative to its parent's (ox, oz): 1 if known */
    int         (*spot_get)(uint32_t id, float *ox, float *oz);
    void        (*spots_moved)(void);                            /* a folder got a new spot: keep them */
} AtlasHost;

typedef struct {
    int         version;              /* ATLAS_LAYOUT_VERSION */
    const char *id, *name, *about;    /* "city", "City", one line about it */
    /* everything, for the tree as it is: the islands are the drives', network's */
    void      (*build)(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl);
    /* the search results, on a base of their own; spots: where each stands */
    void      (*search)(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base);
    /* a folder's files in the order they stand; valid until the next call */
    uint32_t *(*files)(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n);
    /* optional (NULL: City's way): the way by road, for copies and moves, from
     * folder `from` to folder `to` inside it, or from the computer (from = NONE)
     * to a place's top folder. x, y, z into xyz, `from` first, `to` last, y the
     * ground's height there (Atlas stands things on it); how many points, or 0 */
    int       (*way)(const Tree *t, const Scene *s, const Island *isl, int nisl, uint32_t from, uint32_t to, float *xyz, int max);
} AtlasLayout;

/* what a layout's library exports */
typedef const AtlasLayout *(*AtlasLayoutEntry)(const AtlasHost *host);
#define ATLAS_LAYOUT_ENTRY "atlas_layout_v1"

#endif

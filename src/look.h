/* Atlas: looks. Everything about how Atlas looks that isn't the layout: the
 * colours, the shaders, the roof symbols and the fonts, read from a look's
 * folder (looks/solar/ is the one built in, and what anything left out of
 * another look falls back to). */
#ifndef FS_LOOK_H
#define FS_LOOK_H
#include <stddef.h>
#include <stdint.h>

enum {
    /* [files]: by kind, in the order of C_DIR..C_OTHER */
    LK_FOLDER, LK_IMAGE, LK_VIDEO, LK_AUDIO, LK_DOCUMENT, LK_CODE, LK_ARCHIVE, LK_PROGRAM, LK_OTHER,
    /* [scene] */
    LK_BACKGROUND, LK_GRID, LK_PLATFORM, LK_ISLAND, LK_CHOSEN, LK_FOCUS, LK_SAVING, LK_ROAD, LK_BEAM,
    LK_BEAM_OFFLINE, LK_DRIVE, LK_DRIVE_OFFLINE, LK_ALERT, LK_HUB_DESK, LK_ARC, LK_ARC_TARGET,
    LK_PIN_FLAG, LK_PIN_POLE, LK_PIN_LIGHT,
    /* [panels] */
    LK_TEXT, LK_TEXT_DIM, LK_FILE_TEXT, LK_ACCENT, LK_ACCENT2, LK_PANEL, LK_SURFACE, LK_CARD, LK_BUTTON,
    LK_BUTTON_HOT, LK_BUTTON_ON, LK_TRACK, LK_MARK, LK_NEW_TEXT, LK_NEW_BG, LK_PREVIEW_PAPER, LK_PREVIEW_INK, LK_CHOSEN_TEXT,
    /* [desktop]: by kind of icon, in the order of DS_COMPUTER..DS_VOLUME */
    LK_DESK_COMPUTER, LK_DESK_HOME, LK_DESK_TRASH, LK_DESK_NETWORK, LK_DESK_DRIVE,
    LK_COUNT
};

typedef struct { float f[3]; uint8_t b[3]; } LookColour;   /* 0..1 for the graphics card, 0..255 for the rest */
extern LookColour look_colour[LK_COUNT];

#define LF(k) ((const float *)look_colour[k].f)
#define LB(k) ((const uint8_t *)look_colour[k].b)
#define LB4(k, alpha) ((const uint8_t[4]){look_colour[k].b[0], look_colour[k].b[1], look_colour[k].b[2], (alpha)})
#define LC(k) look_colour[k].b[0], look_colour[k].b[1], look_colour[k].b[2]   /* in a {..., alpha} */

/* the look chosen last time (~/.config/atlas/look), or ATLAS_LOOK, or Solar */
void        look_init(void);
int         look_use(const char *id);          /* 0: done; -1: no such look (Solar stays) */
const char *look_id(void);                     /* its folder's name: "solar" */
void        look_remember(const char *id);     /* for next time */
int         look_elsewhere(char *id, size_t n);   /* another Atlas chose a look since: 1, and which */
/* the looks there are: their folder names and their names; free with look_list_free */
int         look_list(char ***ids, char ***names);
void        look_list_free(char **ids, char **names, int n);

char       *look_shader(const char *file, int previews, int solar);   /* "box.frag": its text, ready to compile (solar: Solar's); free it */
char       *look_own_shader(const char *file);   /* the same, only if the look has one of its own (none built in); NULL: none */
int         look_ink_lines(void);                 /* [look] lines = ink: glows and rays darken, as ink on paper */
/* [shapes]: the model a kind of file is drawn as, the path of the look's
 * meshes/<name>.obj, or NULL for a block. kind: LK_FOLDER + the file's cat
 * (only files: folders stay platforms). g_free it. */
char       *look_mesh(int kind);
float       look_road_width(void);                /* [look] road_width: roads as ground strips this wide (road.frag) */
float       look_building_height(void);           /* [look] building_height: a building at least this tall for its width; 0: as laid out */
float       look_sink(void);                      /* [look] sink: folders sunk this far into the ground, in pits; 0: not */
int         look_network_underground(void);       /* [look] network = underground (else: sky) */
int         look_pin_spotlight(void);             /* [look] pin = spotlight (else: flag) */
/* [carriers] copy / move / download: the model carrying it along the roads,
 * meshes/carriers/<name>.obj, or NULL (Solar's blocks). g_free it. */
enum { CARRY_COPY, CARRY_MOVE, CARRY_DOWNLOAD, CARRIES };
char       *look_carrier(int which);
/* [scenery] <name> = density, smallest, largest[, where]: models
 * (meshes/scenery/<name>.obj) scattered over the open ground, density of them
 * per 1000 square units, each between smallest and largest wide; where:
 * anywhere (0, the default), groves (1: together, with clearings between) or
 * open (2: in the clearings). Fills paths (g_free each) and spec, at most max;
 * how many. */
int         look_scenery(char **paths, float (*spec)[4], int max);
/* [look] bridge = <name>: where two roads cross, one goes over the other on
 * this model (meshes/scenery/<name>.obj: its length along z, the road under it
 * along x), or NULL: they just cross. g_free it. */
char       *look_bridge(void);
const char *look_font(void);                   /* a font file, or a fontconfig name */
const char *look_symbol_font(int *bold);       /* a font family, for cairo */
char       *look_symbol(const char *shape);    /* the look's own svg for a shape, or NULL; free it */

#endif

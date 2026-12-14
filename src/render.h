/* Atlas: drawing the landscape on the graphics card. */
#ifndef FS_RENDER_H
#define FS_RENDER_H
#include "layout.h"
#include "math3d.h"

void     render_init(void);
void     render_look(void);                           /* the look changed: its shaders again */
int  render_kind_shaped(int cat);            /* 1: files of this kind stand as one of the look's buildings */
int      render_carrier(int which);                    /* the look's model carrying a CARRY_COPY, _MOVE, _DOWNLOAD, or 0 */
void     render_carriers(Mat4 vp, const Box *b, int n, int m);
int      render_trail(Mat4 vp, const float *P, int n, float base, float from, float to, float inked);   /* 0: the look has none */
void     render_digs(const Box *d, uint32_t n);         /* the network's digs (bury.c), kept till the next */
void     render_desktop(int on);                       /* drawn over the wallpaper: see-through, no ground */
void     render_upload(const Scene *s);
/* which kind of file a box is (its cat), for the look's [shapes]; -1: drawn as
 * a block. Set by Atlas; NULL: everything is a block. */
extern int (*render_kind_of)(const Box *b);
/* glowing lines in the world: nseg segments of two points (6 floats), px wide on screen */
void     render_glow(Mat4 vp, int w, int h, const float *seg, int nseg, const float rgb[3], float alpha, float px);
void     render_rays(Mat4 vp, float x, float y, float z, float w, float d);
/* a round spotlight from H above (x, y, z) down to a pool of radius R there */
void     render_spot(Mat4 vp, float x, float y, float z, float R, float H, const float rgb[3]);
void     render_scene(Mat4 vp, const float eye[3], float dist, uint32_t hover, uint32_t focus, int w, int h);
uint32_t render_pick(Mat4 vp, int w, int h, int mx, int my);   /* node under the mouse, or NONE */

/* previews on the roofs, and one flat picture for the pane */
void     render_layers(const int16_t *layer, uint32_t n);      /* per box: which tile, or -1 */
void     render_tile(int layer, const uint16_t *levels);       /* previews first, then symbols */
void     render_set_picture(const uint8_t *rgb, int w, int h);
void     render_picture(float x, float y, int win_w, int win_h);

#endif

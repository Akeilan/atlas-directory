/* Filescape: drawing the landscape on the graphics card. */
#ifndef FS_RENDER_H
#define FS_RENDER_H
#include "layout.h"
#include "math3d.h"

void     render_init(void);
void     render_upload(const Scene *s);
void     render_scene(Mat4 vp, const float eye[3], float dist, uint32_t hover, uint32_t focus, int w, int h);
uint32_t render_pick(Mat4 vp, int w, int h, int mx, int my);   /* node under the mouse, or NONE */

#endif

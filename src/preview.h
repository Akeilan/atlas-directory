/* Atlas: what the blocks wear (a preview, or a symbol), and the preview in the pane. */
#ifndef FS_PREVIEW_H
#define FS_PREVIEW_H
#include "layout.h"
#include "math3d.h"
#include "tree.h"

#define PREVIEWS 320                     /* roofs that can wear a preview at once */

enum { PV_NONE, PV_WAIT, PV_READY };

void preview_init(Tree *t, unsigned wake_event);
void preview_stop(void);
void preview_update(const Scene *s, Mat4 vp, int w, int h);  /* pick the blocks worth a preview from here */
void preview_assign(const Scene *s);                         /* after the boxes were rebuilt */
int  preview_take(const Scene *s);                           /* finished ones; 1 if something changed */
int  preview_pane(uint32_t i, int maxw, int maxh, int *w, int *h);   /* for the card: PV_... */

extern int (*preview_desk_mark)(uint32_t id);              /* the desktop: which mark its own icons wear */
extern const char *(*preview_alias)(uint32_t id);           /* a picture to show for it instead (a launcher's icon) */

#endif

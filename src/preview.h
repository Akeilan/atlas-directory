/* Filescape: which blocks wear a preview, and the one in the pane. */
#ifndef FS_PREVIEW_H
#define FS_PREVIEW_H
#include "layout.h"
#include "math3d.h"
#include "tree.h"

enum { PV_NONE, PV_WAIT, PV_READY };

void preview_init(Tree *t, unsigned wake_event);
void preview_stop(void);
void preview_update(const Scene *s, Mat4 vp, int w, int h);  /* pick the blocks worth a preview from here */
void preview_assign(const Scene *s);                         /* after the boxes were rebuilt */
int  preview_take(const Scene *s);                           /* finished ones; 1 if something changed */
int  preview_has(uint32_t i);                                /* this block wears one */
int  preview_pane(uint32_t i, int maxw, int maxh, int *w, int *h);   /* for the card: PV_... */

#endif

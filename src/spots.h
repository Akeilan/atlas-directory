/* Filescape: where every folder stands, kept between runs, so the map is the
 * same each time it opens. */
#ifndef FS_SPOTS_H
#define FS_SPOTS_H
#include "tree.h"

void spots_load(void);
int  spots_get(const Tree *t, uint32_t i, float *ox, float *oz);   /* where it stood, from its folder */
void spots_save(const Tree *t);                                    /* everything that has a spot now */
#endif

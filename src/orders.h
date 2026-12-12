/* Filescape: remembering how each folder is arranged. */
#ifndef FS_ORDERS_H
#define FS_ORDERS_H
#include "tree.h"

void orders_load(void);
void orders_apply(Tree *t);                                  /* before a layout: folders that have turned up, or moved */
void orders_set(Tree *t, const uint32_t *ids, uint32_t n);   /* these were just arranged by hand: save it */

#endif

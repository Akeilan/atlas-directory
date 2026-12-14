/* Atlas: noticing changes on disk in the folders you can see. */
#ifndef FS_WATCH_H
#define FS_WATCH_H
#include "tree.h"

int  watch_init(unsigned wake_event);                       /* 0 if it works */
void watch_set(Tree *t, const uint32_t *dirs, uint32_t n);  /* watch exactly these folders */
int  watch_waiting(void);                                   /* changes not taken yet */
int  watch_take(uint32_t *out, int max);                    /* folders that changed since last time */

#endif

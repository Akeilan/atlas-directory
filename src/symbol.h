/* Filescape: the file type symbols on the roofs. */
#ifndef FS_SYMBOL_H
#define FS_SYMBOL_H
#include "tree.h"

#define SYMBOLS 96                       /* how many different ones can be up at once */

int symbol_for(const Tree *t, uint32_t i);   /* 0..SYMBOLS-1; drawn the first time it's needed */

#endif

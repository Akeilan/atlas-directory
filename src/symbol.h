/* Atlas: the file type symbols on the roofs. */
#ifndef FS_SYMBOL_H
#define FS_SYMBOL_H
#include "tree.h"

#define SYMBOLS 96                       /* how many different ones can be up at once */

int symbol_for(const Tree *t, uint32_t i);
int symbol_mark(int which);   /* marks: 0 eject, 1 lock, 2 read-only, 3 Trash, 4 computer, 5 home, 6 network, 7 drive, 8 full Trash, 9 disc */
void symbol_look(void);       /* the look changed: draw them all again */

#endif

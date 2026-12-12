/* Filescape: things you do to files (move, copy, rename, new folder, Trash),
 * each undoable, and re-reading a folder when it changes on disk. */
#ifndef FS_OPS_H
#define FS_OPS_H
#include "scan.h"
#include "tree.h"

typedef void (*SayFn)(const char *msg);

void     ops_init(Tree *t, Scanner *s, SayFn say);
/* each returns 1 if the picture changed */
int      ops_move(const uint32_t *ids, int n, uint32_t to);
int      ops_trash(const uint32_t *ids, int n);
int      ops_rename(uint32_t id, const char *name);
uint32_t ops_new_folder(uint32_t parent);            /* the new folder, or NONE */
void     ops_copy(const uint32_t *ids, int n, uint32_t to);   /* runs in the background */
int      ops_copying(void);
int      ops_poll(void);                              /* copies finishing */
int      ops_undo(void);
int      ops_resync(uint32_t dir);                    /* re-read one folder from disk */

#endif

/* Filescape: background folder scanning.
 *
 * The scan thread reads folders; the main thread owns the tree. The thread hands
 * over one folder's entries at a time, and the main thread adds them to the tree
 * and gives back the new subfolders to read next. */
#ifndef FS_SCAN_H
#define FS_SCAN_H
#include "tree.h"

typedef struct Scanner Scanner;

Scanner *scan_start(Tree *t, const char *root, unsigned wake_event);
/* add what the thread found so far to the tree; returns entries added */
uint32_t scan_merge(Scanner *s, Tree *t);
int      scan_busy(Scanner *s);
void     scan_stop(Scanner *s);
void     scan_folder(Scanner *s, uint32_t dir, const char *path);
uint32_t scan_add_root(Scanner *s, Tree *t, const char *path);   /* another top folder (a drive), read in the background */

#endif

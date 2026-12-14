/* Atlas: things you do to files (move, copy, rename, new folder, Trash),
 * each undoable, and re-reading a folder when it changes on disk. */
#ifndef FS_OPS_H
#define FS_OPS_H
#include "scan.h"
#include "tree.h"

typedef void (*SayFn)(const char *msg);

void     ops_init(Tree *t, Scanner *s, SayFn say, unsigned wake);   /* wake: background jobs report */
/* each returns 1 if the picture changed */
int      ops_move(const uint32_t *ids, int n, uint32_t to);
int      ops_trash(const uint32_t *ids, int n);
int      ops_rename(uint32_t id, const char *name);
uint32_t ops_new_folder(uint32_t parent);            /* the new folder, or NONE */
uint32_t ops_make_folder(uint32_t parent, const char *base);
int ops_resync_poll(void);   /* network folders read in the background: fit in what came; 1 if anything changed */
int ops_resyncing(void);     /* still reading some */
int ops_rename_many(const uint32_t *ids, char *const *names, int n);   /* all or none; undoable */
int ops_make_links(const uint32_t *ids, int n, uint32_t dir);   /* symlinks to them, in dir */
uint32_t ops_new_file(uint32_t parent, const char *tmpl, const char *base);   /* tmpl NULL: empty; NONE if not */
void     ops_copy(const uint32_t *ids, int n, uint32_t to);   /* runs in the background */
void     ops_paths(char *const *src, int n, uint32_t to, int move);   /* from other programs */
void     ops_to_path(char *const *src, int n, const char *dst, int move);   /* into a folder not on the map */
int      ops_restore(const uint32_t *ids, int n);     /* out of the Trash, back where they were */
void     ops_purge(const uint32_t *ids, int n);       /* delete for good, in the background */
void     ops_purge_paths(char *const *src, int n);
int      ops_copying(void);
int      ops_poll(void);                              /* background jobs finishing */
extern int ops_hush, ops_hushed;                         /* a clean finish says nothing; how many did */
int      ops_undo(void);
int      ops_redo(void);                              /* again what undo took back */
int      ops_resync(uint32_t dir);                    /* re-read one folder from disk */
void ops_refresh(uint32_t root);           /* a drive back: all of it Atlas has read, read again in the background */

#endif

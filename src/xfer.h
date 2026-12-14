/* Atlas: copying, moving and deleting for good, in the background: with
 * progress, a way to stop, and a question when a name is already taken. A move
 * to another drive copies, then removes the original once its copy is whole. */
#ifndef FS_XFER_H
#define FS_XFER_H
#include <limits.h>
#include <stdint.h>
#include <sys/stat.h>

enum { X_COPY, X_MOVE, X_PURGE };
enum { ANS_NONE, ANS_REPLACE, ANS_SKIP, ANS_BOTH, ANS_CANCEL };   /* REPLACE on two folders: merge */

typedef struct {
    int      busy, kind, measuring, queued, paused;
    uint64_t bytes_done, bytes_total;
    uint32_t files_done, files_total;
    double   rate;                      /* bytes a second, lately */
    char     now[NAME_MAX + 1];         /* what it's on */
    char     into[PATH_MAX];            /* the folder it's going to */
    char     from[PATH_MAX];            /* and the one it's coming from */
    char     at[PATH_MAX];              /* the folder the file now being copied goes into, however deep */
    /* a question: this name is taken in ask_dir */
    int      asking, ask_folders;       /* ask_folders: both are folders (merge, not replace) */
    char     ask_name[NAME_MAX + 1], ask_dir[PATH_MAX];
    struct stat ask_new, ask_old;
} XferState;

typedef struct {                        /* one job, finished */
    int    kind, undo, cancelled, failed, skipped, done;
    unsigned id;                        /* as xfer_start gave it */
    char   err[512];
    int    n;  char **made, **orig;     /* what it made at the destination, and where each came from */
    int    nrep; char **rep_name, **rep_path;   /* replaced: their names in the Trash, and where they were */
    int    ndirs; char **dirs;          /* folders to read again */
} XferDone;

void xfer_init(unsigned wake);
/* dst[k]: the folder each goes into (one for all if ndst == 1); name[k]: a new
 * name, or NULL to keep it. undo: putting things back (nothing asked; not undoable).
 * restore: Trash names to take back to rpath once it's done. */
unsigned xfer_start(int kind, char *const *src, int n, char *const *dst, int ndst, char *const *name, int undo,
                    char *const *rname, char *const *rpath, int nr);   /* the job's number (never 0), or 0: nothing to do */
void xfer_state(XferState *out);
void xfer_answer(int ans, int for_all);
void xfer_cancel(void);
void xfer_pause(int on);               /* 1: hold where it is; 0: go on */
int  xfer_busy(void);
XferDone *xfer_take(void);              /* a finished job, or NULL */
void xfer_free(XferDone *d);
#endif

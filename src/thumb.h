/* Filescape: making previews in the background. */
#ifndef FS_THUMB_H
#define FS_THUMB_H
#include <stdint.h>

#define TILE 256                     /* a roof picture is TILE x TILE */
#define TILE_LEVELS 5                /* 256, 128, 64, 32, 16 */
#define TILE_TEXELS (256 * 256 + 128 * 128 + 64 * 64 + 32 * 32 + 16 * 16)

typedef struct {
    uint32_t id;                     /* which node */
    int64_t  mtime;                  /* as the tree knew them when asked */
    uint64_t size;
    int      maxw, maxh;             /* 0: a roof tile; else a picture for the pane, at most this big */
    char    *path;
} ThumbJob;

typedef struct {
    uint32_t id;
    int64_t  mtime;
    uint64_t size;
    int      pane, ok, w, h;
    uint16_t *tile;                  /* roof: RGB565, every level one after another */
    uint8_t  *rgb;                   /* pane: w*h*3 */
} ThumbDone;

int  thumb_init(unsigned wake_event);
void thumb_stop(void);
int  thumb_can(const char *name);                /* is there a way to preview a file called this? */
void thumb_queue(ThumbJob *jobs, int n);         /* replaces the waiting roof jobs; takes the paths */
void thumb_pane(ThumbJob job);                   /* goes first; replaces a waiting pane job */
int  thumb_busy(uint32_t id);                    /* being made right now (roof) */
int  thumb_take(ThumbDone *out);                 /* 1 while there are finished ones */
void thumb_done_free(ThumbDone *d);
uint16_t *thumb_tile_levels(uint8_t *rgb);        /* TILE x TILE picture (used up) -> what render_tile takes */

#endif

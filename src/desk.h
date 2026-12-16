/* Atlas: the desktop. `atlas --desktop` draws what's in the Desktop folder on the
 * wallpaper, the way Atlas draws any folder, in place of nemo-desktop. This part
 * is what doesn't need the landscape: the see-through window, the screens and
 * their free room, where every icon stands, and the desktop settings Nemo kept
 * (org.nemo.desktop), which Cinnamon's own Desktop settings still change; in an
 * Orrery session Orrery's own copy of them (org.orrery.desktop.icons). */
#ifndef FS_DESK_H
#define FS_DESK_H
#include <SDL2/SDL.h>
#include <limits.h>
#include <stdint.h>

#define DESK_MONS 8

typedef struct { int x, y, w, h; int icons; } DeskMon;   /* the room left by panels, in window pixels; icons: shown here */

typedef struct {
    int   computer, home, trash, network, volumes;   /* the special icons to show */
    int   grid;                                      /* keep them lined up on the grid */
    int   orphans;                                   /* icons whose screen is gone: show them elsewhere */
    int   lines;                                     /* lines of a name before it's cut short */
    float hadj, vadj;                                /* the grid's spacing, across and down */
    int   trash_full;
    unsigned gen;                                    /* goes up when any of it changes */
} DeskPrefs;

/* ours, kept in ~/.local/state/atlas/desktop */
enum { DA_FREE, DA_NAME, DA_SIZE, DA_TYPE, DA_DATE };
typedef struct { int arrange, reverse; float scale; int hidden; } DeskArrange;

int   desk_prepare(void);                         /* before the window: its kind, a see-through look; 0 if ok */
void  desk_window(SDL_Window *w);                 /* after: on every workspace, under everything */
int   desk_single(void);                          /* 0: no other desktop is running (this one holds the lock) */
int   desk_stop(void);                            /* atlas --desktop-quit: 1 stopped it, 0 none running, -1 couldn't */
const char *desk_schema(void);                   /* where the desktop's settings are kept */
void  desk_watch(unsigned wake);                  /* settings and the Trash: a wake when they change */
void  desk_prefs(DeskPrefs *out);
int   desk_mons(DeskMon *out, int max, int *screen_w, int *screen_h);   /* the screens, primary first */
int   desk_layout_on(int primary);              /* Nemo's desktop-layout: icons on the primary / the others */
int   desk_over_other(unsigned long our_win, int gx, int gy);   /* another program's window is at this point */

DeskArrange *desk_arrange(void);
void  desk_arrange_save(void);

/* where each icon stands: the middle of its spot on the screen, by name */
int   desk_pos_get(const char *key, unsigned long long ino, char *const *present, int npresent, int *x, int *y);
void  desk_pos_set(const char *key, unsigned long long ino, int x, int y);
void  desk_pos_forget(const char *key);
void  desk_pos_keep_only(char *const *keys, int n);   /* the others are gone from the desktop */
void  desk_pos_save(void);
int   desk_pos_dirty(void);
int   desk_nemo_pos(const char *path, int *x, int *y);   /* where nemo-desktop had it, if it kept that */

#endif

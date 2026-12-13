/* Filescape: network places, through the system's own network layer (gvfs).
 *
 * Each computer on the network is a "drive" of its own: its shared folders are
 * its partitions. Connected ones are read through gvfs's folder at
 * $XDG_RUNTIME_DIR/gvfs like any other folder. A thread looks round every few
 * seconds and wakes the main thread when anything changed. Passwords are typed
 * into the system's own box (zenity), and go from there to gvfs: Filescape
 * never holds them. */
#ifndef FS_NETWORK_H
#define FS_NETWORK_H
#include "drives.h"

int  network_init(unsigned wake_event, const char *self);   /* self: this program, for the helper */
int  network_get(Drive *out, int max);                     /* computers, as drives (Drive.net set) */
int  network_note(char *out, size_t len);                  /* 1 if there's something to tell */
int  network_path(const char *path);                       /* 1 if this folder is on the network */
void network_connect(const char *uri);                     /* a place or one of its shares */
void network_add(const char *uri);                         /* remember a place someone typed in */
void network_disconnect(const Drive *d);
void network_forget(const Drive *d);                       /* disconnect, and stop remembering it */

/* the helper side: run as `filescape --net-mount URI` / `--net-shares URI` */
int  network_helper(int argc, char **argv);

#endif

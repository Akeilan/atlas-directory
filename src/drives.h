/* Atlas: the drives on this computer, and what's mounted where.
 *
 * A thread sleeps until a disk comes or goes, a disc goes in, or something is
 * mounted or unmounted; then it reads lsblk again and wakes the main thread. */
#ifndef FS_DRIVES_H
#define FS_DRIVES_H
#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_DRIVES 16
#define MAX_PARTS  12

typedef struct {
    char     dev[512];           /* /dev/sdb3: what mounting is asked for (on the network: its address) */
    char     name[128];          /* its label, or "partition 3" */
    char     fstype[24];
    char     mount[PATH_MAX];    /* "" when not mounted */
    uint64_t size, used, avail;  /* used/avail: mounted ones only */
    uint8_t  mounted, ro, locked, nodisc;
} Part;

typedef struct {
    char     dev[64];            /* /dev/sdb */
    char     model[96];
    uint64_t size;
    uint8_t  removable, rom;
    uint8_t  net;                /* a computer on the network: its parts are shared folders, dev their address */
    uint8_t  offline;            /* net: didn't answer when last knocked on */
    int      nparts;
    Part     parts[MAX_PARTS];
} Drive;

int  drives_init(unsigned wake_event);              /* 0 if it works; reads them once straight away */
int  drives_get(Drive *out, int max);               /* the latest list (call after the wake event) */
int  drives_note(char *out, size_t len);
long long drives_mount_id(const char *path);       /* the mount path is on: a new number each time something is mounted (-1: unknown). Local paths only: it asks the drive */            /* 1 if something went wrong, to tell the user */

/* asked of the system; done in the background, the list catches up by itself.
 * Any password is asked for by the system's own password box. */
void drives_mount(const char *dev);
void drives_unlock(const char *dev, const char *name);
void drives_eject(const Drive *d);

#endif

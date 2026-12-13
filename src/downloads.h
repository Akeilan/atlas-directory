/* Filescape: the browser's downloads under way (Firefox keeps a list of them in
 * its profile, with each one's full size and the .part file it's growing) */
#ifndef FS_DOWNLOADS_H
#define FS_DOWNLOADS_H
#include <limits.h>
#include <stdint.h>

typedef struct {
    char    target[PATH_MAX];     /* where it will be */
    int64_t total;                /* its full size, or -1: not known */
    int64_t have;                 /* how much has arrived */
} Download;

void dl_init(void);
int  dl_scan(Download *out, int max);   /* what's downloading now (reads the lists when they change) */
#endif

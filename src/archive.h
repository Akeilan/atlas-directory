/* Filescape: archives. Opened in place through gvfs (read-only), and made. */
#ifndef FS_ARCHIVE_H
#define FS_ARCHIVE_H
#include <stddef.h>
#include <stdint.h>

enum { AR_ZIP, AR_TXZ, AR_7Z };
enum { AJ_MOUNTED, AJ_MADE };

typedef struct {
    int      kind, ok;
    uint32_t id;                   /* AJ_MOUNTED: the archive's node */
    char     path[4096];           /* AJ_MOUNTED: where its insides are; AJ_MADE: the new archive */
    char     err[512];
} ArchiveJob;

void        archive_init(unsigned wake);
int         archive_can_open(const char *name);              /* by its name: one gvfs can open */
const char *archive_ext(int fmt);                            /* ".zip", ".tar.xz", ".7z" */
void        archive_stem(const char *name, char *out, size_t n);   /* "photos.tar.gz" -> "photos" */
void        archive_mount(uint32_t id, const char *path);    /* in the background: an AJ_MOUNTED job follows */
void        archive_unmount(const char *path);               /* the archive file's own path */
void        archive_compress(char *const *names, int n, const char *dir, const char *out, int fmt);   /* AJ_MADE */
int         archive_poll(ArchiveJob *j);                      /* 1: one finished job, 0: none */

#endif

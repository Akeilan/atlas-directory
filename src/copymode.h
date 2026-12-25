/* Atlas: the permissions a copy gets. On drives where every file is marked
 * runnable (FAT, exFAT, NTFS: they have no such mark of their own) the mark
 * means nothing, so a file copied off one isn't marked runnable where it lands:
 * a launcher or script from a USB stick then asks before it runs, as it would
 * have to if it had been downloaded. */
#ifndef ATLAS_COPYMODE_H
#define ATLAS_COPYMODE_H
#include <sys/types.h>

/* a filesystem of this type (statfs f_type; fstype as /proc/self/mountinfo has it, or NULL) marks every file runnable */
int    fs_type_all_runnable(unsigned long f_type, const char *fstype);
/* the drive path is on marks every file runnable (0 if it can't be read) */
int    fs_all_runnable(const char *path);
/* the permissions for a copy of something with mode m. from_archive: read out of
 * a gvfs archive (read-only for you alone: the usual ones instead); all_runnable:
 * from a drive where every file looks runnable; mask: the umask. A file's copy is
 * never set-user-ID or set-group-ID. */
mode_t copy_mode(mode_t m, int from_archive, int all_runnable, mode_t mask);
#endif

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
 * a gvfs archive (ARCHIVE_PLAIN, or ARCHIVE_RUNNABLE for a file it records as
 * runnable: the usual ones instead of what gvfs shows); all_runnable:
 * from a drive where every file looks runnable; mask: the umask. A file's copy is
 * never set-user-ID or set-group-ID. */
mode_t copy_mode(mode_t m, int from_archive, int all_runnable, mode_t mask);
enum { ARCHIVE_NO = 0, ARCHIVE_PLAIN = 1, ARCHIVE_RUNNABLE = 2 };   /* from_archive: not from one; from one; a file it records runnable */

/* Out of an archive gvfs has opened: is src a regular file the archive records as
 * runnable? Read from a zip's own records (its Unix mode); any other kind of
 * archive, a zip made elsewhere, or a .desktop launcher: 0. */
int archive_runnable(const char *src);
/* the archive file and the path inside it, for a path in gvfs's folder for an archive (0 ok) */
int archive_split(const char *src, char *archive, size_t alen, char *inner, size_t ilen);
/* the Unix mode a zip records for inner (a file, or a folder without its /): 1, mode set;
 * 0: it's there but made where there are no such modes; -1: not there, or not a zip read here */
int zip_entry_mode(const char *zip, const char *inner, mode_t *mode);
#endif

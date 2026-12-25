/* Atlas: the permissions a copy gets (see copymode.h) */
#define _GNU_SOURCE
#include "copymode.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/sysmacros.h>

#define MSDOS_MAGIC 0x4d44
#define EXFAT_MAGIC 0x2011BAB0
#define NTFS_MAGIC  0x5346544e          /* the old ntfs driver */
#define NTFS3_MAGIC 0x7366746e
#define FUSE_MAGIC  0x65735546

int fs_type_all_runnable(unsigned long f_type, const char *fstype)
{
    if (f_type == MSDOS_MAGIC || f_type == EXFAT_MAGIC || f_type == NTFS_MAGIC || f_type == NTFS3_MAGIC) return 1;
    /* FUSE: ntfs-3g and exfat-fuse are "fuseblk" (a drive of its own); sshfs, gvfs and the like keep the marks they're given */
    if (f_type == FUSE_MAGIC) return fstype && (!strncmp(fstype, "fuseblk", 7) || strstr(fstype, "ntfs") || strstr(fstype, "exfat") || strstr(fstype, "vfat"));
    return 0;
}

/* the filesystem type of the mount with this device number, as mountinfo says */
static int fstype_of(dev_t dev, char *out, size_t len)
{
    FILE *f = fopen("/proc/self/mountinfo", "re");
    if (!f) return -1;
    char line[4096];
    int r = -1;
    while (r && fgets(line, sizeof line, f)) {
        unsigned ma, mi;
        if (sscanf(line, "%*u %*u %u:%u", &ma, &mi) != 2 || makedev(ma, mi) != dev) continue;
        char *sep = strstr(line, " - ");         /* after the optional fields: fstype source options */
        if (!sep || sscanf(sep + 3, "%255s", line) != 1) continue;
        snprintf(out, len, "%s", line);
        r = 0;
    }
    fclose(f);
    return r;
}

int fs_all_runnable(const char *path)
{
    struct stat st;
    struct statfs sf;
    if (lstat(path, &st) || statfs(path, &sf)) return 0;
    char fstype[256];
    if ((unsigned long)sf.f_type != FUSE_MAGIC) return fs_type_all_runnable((unsigned long)sf.f_type, NULL);
    return fs_type_all_runnable(FUSE_MAGIC, fstype_of(st.st_dev, fstype, sizeof fstype) ? NULL : fstype);   /* FUSE: which kind */
}

mode_t copy_mode(mode_t m, int from_archive, int all_runnable, mode_t mask)
{
    if (from_archive) return (S_ISDIR(m) || (m & 0111) ? 0777 : 0666) & ~mask;
    if (all_runnable && !S_ISDIR(m)) return m & 0666;   /* the mark (and set-id bits) meant nothing there */
    /* a copy is a new file: never set-user-ID or set-group-ID (as cp without -p); a
       folder keeps its set-group-ID (new files there get its group: no one's rights) and sticky bit */
    if (S_ISDIR(m)) return m & (07777 & ~S_ISUID);
    return m & 01777;
}

/* copymode.c: what a copy's permissions are. Off a drive that marks every file
 * runnable (FAT, exFAT, NTFS) a copy isn't runnable, so a launcher or script
 * from a USB stick asks before it runs; elsewhere the mark is kept. No drive is
 * mounted: the drive types are given, and the temp folder is a local drive. */
#define _GNU_SOURCE
#include "../src/copymode.h"
#include "check.h"
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void)
{
    /* the drive types */
    CHECK(fs_type_all_runnable(0x4d44, NULL));                 /* FAT */
    CHECK(fs_type_all_runnable(0x2011BAB0, NULL));             /* exFAT */
    CHECK(fs_type_all_runnable(0x5346544e, NULL));             /* NTFS (old driver) */
    CHECK(fs_type_all_runnable(0x7366746e, NULL));             /* ntfs3 */
    CHECK(fs_type_all_runnable(0x65735546, "fuseblk"));        /* ntfs-3g, exfat-fuse */
    CHECK(fs_type_all_runnable(0x65735546, "fuse.exfat"));
    CHECK(!fs_type_all_runnable(0x65735546, "fuse.sshfs"));    /* sshfs keeps real marks */
    CHECK(!fs_type_all_runnable(0x65735546, "fuse.gvfsd-fuse"));
    CHECK(!fs_type_all_runnable(0x65735546, NULL));            /* FUSE of a kind not known: as it says */
    CHECK(!fs_type_all_runnable(0xEF53, NULL));                /* ext4 */
    CHECK(!fs_type_all_runnable(0x01021994, NULL));            /* tmpfs */
    CHECK(!fs_type_all_runnable(0x9123683E, NULL));            /* btrfs */

    /* from such a drive: a file loses the run mark (and set-id bits), a folder keeps it (it's how it's entered) */
    CHECK_EQ(copy_mode(S_IFREG | 0755, 0, 1, 022), 0644);
    CHECK_EQ(copy_mode(S_IFREG | 0777, 0, 1, 022), 0666);
    CHECK_EQ(copy_mode(S_IFREG | 04755, 0, 1, 022), 0644);
    CHECK_EQ(copy_mode(S_IFREG | 0700, 0, 1, 022), 0600);
    CHECK_EQ(copy_mode(S_IFDIR | 0755, 0, 1, 022), 0755);
    /* from anywhere else: as it was */
    CHECK_EQ(copy_mode(S_IFREG | 0755, 0, 0, 022), 0755);
    CHECK_EQ(copy_mode(S_IFREG | 0644, 0, 0, 022), 0644);
    CHECK_EQ(copy_mode(S_IFDIR | 0700, 0, 0, 022), 0700);
    /* but never set-user-ID or set-group-ID (SR-66): a folder keeps set-group-ID and sticky */
    CHECK_EQ(copy_mode(S_IFREG | 04755, 0, 0, 022), 0755);
    CHECK_EQ(copy_mode(S_IFREG | 02755, 0, 0, 022), 0755);
    CHECK_EQ(copy_mode(S_IFREG | 06711, 0, 0, 022), 0711);
    CHECK_EQ(copy_mode(S_IFREG | 01755, 0, 0, 022), 01755);
    CHECK_EQ(copy_mode(S_IFDIR | 02775, 0, 0, 022), 02775);
    CHECK_EQ(copy_mode(S_IFDIR | 05777, 0, 0, 022), 01777);
    /* out of an archive: the usual ones, programs kept runnable (as before) */
    CHECK_EQ(copy_mode(S_IFREG | 0500, 1, 0, 022), 0755);
    CHECK_EQ(copy_mode(S_IFREG | 0400, 1, 0, 022), 0644);
    CHECK_EQ(copy_mode(S_IFDIR | 0500, 1, 0, 077), 0700);

    /* a folder on this computer's own drive keeps its marks */
    char dir[PATH_MAX], f[PATH_MAX];
    CHECK(check_tmpdir(dir, sizeof dir) != NULL);
    snprintf(f, sizeof f, "%s/run.desktop", dir);
    FILE *fp = fopen(f, "w");
    CHECK(fp != NULL);
    if (fp) { fputs("[Desktop Entry]\n", fp); fclose(fp); }
    chmod(f, 0755);
    CHECK(!fs_all_runnable(dir));
    CHECK(!fs_all_runnable(f));
    CHECK(!fs_all_runnable("/proc/self"));
    CHECK(!fs_all_runnable("/not/there/at/all"));
    check_rmtree(dir);
    return check_done("copymode");
}

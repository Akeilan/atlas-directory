/* copymode.c: what a copy's permissions are. Off a drive that marks every file
 * runnable (FAT, exFAT, NTFS) a copy isn't runnable, so a launcher or script
 * from a USB stick asks before it runs; elsewhere the mark is kept. No drive is
 * mounted: the drive types are given, and the temp folder is a local drive. */
#define _GNU_SOURCE
#include "../src/copymode.h"
#include "check.h"
#include "zip.h"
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
    /* out of an archive: the usual ones; runnable only if the archive records it (SR-82),
       whatever gvfs shows */
    CHECK_EQ(copy_mode(S_IFREG | 0500, ARCHIVE_PLAIN, 0, 022), 0644);
    CHECK_EQ(copy_mode(S_IFREG | 0400, ARCHIVE_PLAIN, 0, 022), 0644);
    CHECK_EQ(copy_mode(S_IFREG | 0400, ARCHIVE_RUNNABLE, 0, 022), 0755);
    CHECK_EQ(copy_mode(S_IFREG | 04500, ARCHIVE_RUNNABLE, 0, 077), 0700);
    CHECK_EQ(copy_mode(S_IFDIR | 0500, ARCHIVE_PLAIN, 0, 077), 0700);
    CHECK_EQ(copy_mode(S_IFIFO | 0500, ARCHIVE_RUNNABLE, 0, 022), 0644);   /* only a regular file */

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

    /* what an archive records (SR-82): a zip made on Unix gives each file's mode */
    char zip[PATH_MAX], mnt[PATH_MAX * 2], p[PATH_MAX * 3];
    snprintf(zip, sizeof zip, "%s/my programs.zip", dir);
    ZEnt ents[] = {
        {"run.sh", 3, S_IFREG | 0755}, {"notes.txt", 3, S_IFREG | 0644}, {"bin/", 3, S_IFDIR | 0755},
        {"bin/tool", 3, S_IFREG | 0700}, {"go.desktop", 3, S_IFREG | 0755}, {"link", 3, S_IFLNK | 0777},
        {"dos.exe", 0, 0x20}, {"plain", 3, 0755},
    };
    make_zip(zip, ents, (int)(sizeof ents / sizeof *ents));
    archive_mount(dir, zip, mnt, sizeof mnt);
    char a[PATH_MAX], in[PATH_MAX];
    snprintf(p, sizeof p, "%s/bin/tool", mnt);
    CHECK_EQ(archive_split(p, a, sizeof a, in, sizeof in), 0);
    CHECK_STR(a, zip);
    CHECK_STR(in, "bin/tool");
    mode_t m = 0;
    CHECK_EQ(zip_entry_mode(zip, "run.sh", &m), 1);
    CHECK_EQ(m, S_IFREG | 0755);
    CHECK_EQ(zip_entry_mode(zip, "bin", &m), 1);  /* a folder, named without its / */
    CHECK_EQ(zip_entry_mode(zip, "dos.exe", &m), 0);
    CHECK_EQ(zip_entry_mode(zip, "not-there", &m), -1);
    const struct { const char *in; int want; } runs[] = {
        {"run.sh", 1}, {"notes.txt", 0}, {"bin/tool", 1}, {"bin", 0}, {"go.desktop", 0},   /* a launcher: never */
        {"link", 0}, {"dos.exe", 0}, {"plain", 1}, {"not-there", 0},
    };
    for (size_t k = 0; k < sizeof runs / sizeof *runs; k++) {
        snprintf(p, sizeof p, "%s/%s", mnt, runs[k].in);
        int got = archive_runnable(p);
        CHECK_EQ(got, runs[k].want);
        if (got != runs[k].want) fprintf(stderr, "  %s\n", runs[k].in);
    }
    /* another kind of archive (a tar): Atlas can't tell, so not runnable */
    char tar[PATH_MAX];
    snprintf(tar, sizeof tar, "%s/t.tar", dir);
    fp = fopen(tar, "w");
    if (fp) { for (int k = 0; k < 1024; k++) fputc(0, fp); fclose(fp); }
    snprintf(p, sizeof p, "%s/gvfs/archive:host=file%%253A%%252F%%252F%s/run.sh", dir, "x");
    CHECK_EQ(archive_runnable(p), 0);
    CHECK_EQ(zip_entry_mode(tar, "run.sh", &m), -1);
    /* not an archive's path at all */
    CHECK_EQ(archive_runnable(zip), 0);
    CHECK(archive_split("/home/x/gvfs/archive:host=http%253A%252F%252Fx/y", a, sizeof a, in, sizeof in) != 0);   /* not a file here */
    CHECK(archive_split("/home/x/gvfs/archive:host=file%25253A%2500/y", a, sizeof a, in, sizeof in) != 0);

    check_rmtree(dir);
    return check_done("copymode");
}

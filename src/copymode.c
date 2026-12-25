/* Atlas: the permissions a copy gets (see copymode.h) */
#define _GNU_SOURCE
#include "copymode.h"
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/sysmacros.h>
#include <unistd.h>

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
    /* what gvfs shows of an archive's marks means nothing (read-only for you alone, or
       anything): a file is runnable only if the archive itself records it so */
    if (from_archive) return (S_ISDIR(m) || (from_archive == ARCHIVE_RUNNABLE && S_ISREG(m)) ? 0777 : 0666) & ~mask;
    if (all_runnable && !S_ISDIR(m)) return m & 0666;   /* the mark (and set-id bits) meant nothing there */
    /* a copy is a new file: never set-user-ID or set-group-ID (as cp without -p); a
       folder keeps its set-group-ID (new files there get its group: no one's rights) and sticky bit */
    if (S_ISDIR(m)) return m & (07777 & ~S_ISUID);
    return m & 01777;
}

/* ---- what an archive records: is this file in it runnable? -----------------------------
 * gvfs shows an opened archive at $XDG_RUNTIME_DIR/gvfs/archive:host=<its file's
 * URI, escaped twice>/<the path inside>. A zip records each file's Unix mode in
 * its central directory (when it was made on Unix); that is read here. Other
 * kinds (tar, 7z, rar, ...) aren't read: Atlas can't tell, so nothing out of them
 * is runnable (Extract keeps their marks). */

static int unhex(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static int unescape(char *s)                      /* %XX in place; -1 if it'd make a NUL */
{
    char *o = s;
    for (; *s; s++) {
        if (*s == '%' && unhex(s[1]) >= 0 && unhex(s[2]) >= 0) {
            int c = unhex(s[1]) * 16 + unhex(s[2]);
            if (!c) return -1;
            *o++ = (char)c; s += 2;
        } else *o++ = *s;
    }
    *o = 0;
    return 0;
}

int archive_split(const char *src, char *archive, size_t alen, char *inner, size_t ilen)
{
    const char *m = strstr(src, "/gvfs/archive:host=");
    if (!m) return -1;
    const char *h = m + 19, *end = h + strcspn(h, ",/");
    const char *slash = strchr(h, '/');
    char buf[PATH_MAX * 3];
    if ((size_t)(end - h) >= sizeof buf) return -1;
    memcpy(buf, h, (size_t)(end - h)); buf[end - h] = 0;
    if (unescape(buf) || unescape(buf) || strncmp(buf, "file://", 7)) return -1;   /* twice: the file's URI (on this computer only) */
    char *p = buf + 7;
    if (*p != '/') return -1;
    if (unescape(p) || snprintf(archive, alen, "%s", p) >= (int)alen) return -1;
    if (snprintf(inner, ilen, "%s", slash ? slash + 1 : "") >= (int)ilen) return -1;
    return 0;
}

static uint16_t le16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* the last zip read: its central directory, kept while it's unchanged */
static pthread_mutex_t zmu = PTHREAD_MUTEX_INITIALIZER;
static char zpath[PATH_MAX];
static struct stat zst;
static unsigned char *zcd;
static size_t zlen;
static int zok;                                   /* 1: zcd is its central directory; 0: not a zip Atlas can read */

static int zip_load(const char *zip)
{
    struct stat st;
    if (stat(zip, &st) || !S_ISREG(st.st_mode)) return 0;
    if (!strcmp(zpath, zip) && st.st_ino == zst.st_ino && st.st_dev == zst.st_dev && st.st_size == zst.st_size &&
        st.st_mtim.tv_sec == zst.st_mtim.tv_sec && st.st_mtim.tv_nsec == zst.st_mtim.tv_nsec) return zok;
    free(zcd); zcd = NULL; zlen = 0; zok = 0;
    snprintf(zpath, sizeof zpath, "%s", zip); zst = st;
    int fd = open(zip, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    size_t tail = st.st_size < 65557 ? (size_t)st.st_size : 65557;   /* the end record, and a comment at most 64 KB */
    unsigned char *t = malloc(tail ? tail : 1);
    if (!t || pread(fd, t, tail, st.st_size - (off_t)tail) != (ssize_t)tail) { free(t); close(fd); return 0; }
    long e = -1;
    for (long k = (long)tail - 22; k >= 0 && e < 0; k--) if (le32(t + k) == 0x06054b50) e = k;
    if (e >= 0) {
        uint32_t size = le32(t + e + 12), off = le32(t + e + 16);
        uint16_t count = le16(t + e + 10);
        /* zip64 (the fields full): not read */
        if (count != 0xFFFF && size != 0xFFFFFFFF && off != 0xFFFFFFFF && size <= (64u << 20) &&
            (off_t)off + size <= st.st_size && (zcd = malloc(size ? size : 1)) && pread(fd, zcd, size, off) == (ssize_t)size) {
            zlen = size; zok = 1;
        }
    }
    free(t);
    close(fd);
    return zok;
}

int zip_entry_mode(const char *zip, const char *inner, mode_t *mode)
{
    pthread_mutex_lock(&zmu);
    int r = -1;
    size_t il = strlen(inner);
    if (il && zip_load(zip)) {
        for (size_t k = 0; k + 46 <= zlen && le32(zcd + k) == 0x02014b50;) {
            size_t nl = le16(zcd + k + 28), xl = le16(zcd + k + 30), cl = le16(zcd + k + 32);
            if (k + 46 + nl > zlen) break;
            const char *nm = (const char *)zcd + k + 46;
            if ((nl == il || (nl == il + 1 && nm[il] == '/')) && !memcmp(nm, inner, il)) {
                unsigned host = zcd[k + 5];
                uint32_t ext = le32(zcd + k + 38);
                if ((host == 3 || host == 19) && (ext >> 16)) { *mode = (mode_t)(ext >> 16); r = 1; }   /* Unix (or macOS): its mode */
                else { *mode = 0; r = 0; }                /* made elsewhere (DOS, Windows): no run marks recorded */
                break;
            }
            k += 46 + nl + xl + cl;
        }
    }
    pthread_mutex_unlock(&zmu);
    return r;
}

int archive_runnable(const char *src)
{
    char zip[PATH_MAX], inner[PATH_MAX];
    if (archive_split(src, zip, sizeof zip, inner, sizeof inner)) return 0;
    size_t l = strlen(inner);
    if (l >= 8 && !strcmp(inner + l - 8, ".desktop")) return 0;   /* a launcher out of an archive is never trusted */
    mode_t m;
    if (zip_entry_mode(zip, inner, &m) != 1) return 0;
    /* a regular file marked runnable (a mode with no type given: as a file) */
    return ((m & S_IFMT) == S_IFREG || !(m & S_IFMT)) && (m & 0111);
}

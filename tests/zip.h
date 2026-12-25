/* Atlas tests: a zip made by hand, and gvfs's folder name for it opened
 * (nothing is mounted: the folder is an ordinary one of the test's own) */
#ifndef ATLAS_TEST_ZIP_H
#define ATLAS_TEST_ZIP_H
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* a zip, made here: stored files, each with the system it says it was made on and
 * its external attributes (the Unix mode in the top 16 bits) */
typedef struct { const char *name; unsigned host; unsigned mode; } ZEnt;

__attribute__((unused)) static void w16(FILE *f, unsigned v) { fputc(v & 255, f); fputc(v >> 8 & 255, f); }
__attribute__((unused)) static void w32(FILE *f, unsigned long v) { w16(f, v & 0xffff); w16(f, v >> 16 & 0xffff); }

__attribute__((unused)) static void make_zip(const char *path, const ZEnt *e, int n)
{
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (!f) return;
    long off[16];
    for (int k = 0; k < n; k++) {                 /* local headers, no data */
        off[k] = ftell(f);
        w32(f, 0x04034b50); w16(f, 20); w16(f, 0); w16(f, 0); w16(f, 0); w16(f, 0);
        w32(f, 0); w32(f, 0); w32(f, 0); w16(f, (unsigned)strlen(e[k].name)); w16(f, 0);
        fputs(e[k].name, f);
    }
    long cd = ftell(f);
    for (int k = 0; k < n; k++) {
        w32(f, 0x02014b50); w16(f, e[k].host << 8 | 30); w16(f, 20); w16(f, 0); w16(f, 0); w16(f, 0); w16(f, 0);
        w32(f, 0); w32(f, 0); w32(f, 0); w16(f, (unsigned)strlen(e[k].name)); w16(f, 0); w16(f, 0);
        w16(f, 0); w16(f, 0); w32(f, (unsigned long)e[k].mode << 16); w32(f, (unsigned long)off[k]);
        fputs(e[k].name, f);
    }
    long end = ftell(f);
    w32(f, 0x06054b50); w16(f, 0); w16(f, 0); w16(f, (unsigned)n); w16(f, (unsigned)n);
    w32(f, (unsigned long)(end - cd)); w32(f, (unsigned long)cd); w16(f, 0);
    fclose(f);
}

/* gvfs's name for an opened archive: its file's URI, escaped twice */
__attribute__((unused)) static void escape(const char *in, char *out, size_t len)
{
    size_t o = 0;
    for (; *in && o + 4 < len; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-._~", c)) out[o++] = (char)c;
        else o += (size_t)snprintf(out + o, len - o, "%%%02X", c);
    }
    out[o] = 0;
}

/* where gvfs would show zip opened: base/gvfs/archive:host=<its URI, escaped twice> (made) */
__attribute__((unused)) static void archive_mount(const char *base, const char *zip, char *mnt, size_t len)
{
    char p[PATH_MAX * 3], uri[PATH_MAX * 3], once[PATH_MAX * 4], twice[PATH_MAX * 8];
    escape(zip, p, sizeof p);                     /* the file's own URI: file:// and its path, escaped */
    snprintf(uri, sizeof uri, "file://%s", p);
    for (char *c = uri + 7; *c; c++) if (!strncmp(c, "%2F", 3)) { *c = '/'; memmove(c + 1, c + 3, strlen(c + 3) + 1); }
    escape(uri, once, sizeof once);
    escape(once, twice, sizeof twice);
    snprintf(p, sizeof p, "%s/gvfs", base);
    mkdir(p, 0755);
    snprintf(mnt, len, "%s/gvfs/archive:host=%s", base, twice);
    mkdir(mnt, 0755);
}
#endif

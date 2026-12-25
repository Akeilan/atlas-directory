/* runkind.c: which files are programs to run. Told by what's in them, so a
 * program without an extension is one too (SR-66). The files are made in a temp
 * folder (a built program is a copy of /bin/true); none of them is run. */
#define _GNU_SOURCE
#include "../src/runkind.h"
#include "../src/slow.h"
#include "check.h"
#include <glib.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

void log_error(const char *what, const char *fmt, ...) { (void)what; (void)fmt; }

static char dir[PATH_MAX];

static const char *make(const char *name, const void *data, size_t len, mode_t mode)
{
    static char p[PATH_MAX];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb");
    CHECK(f != NULL);
    if (f) { fwrite(data, 1, len, f); fclose(f); }
    chmod(p, mode);
    return p;
}

int main(void)
{
    CHECK(check_tmpdir(dir, sizeof dir) != NULL);
    slow_init(0);
    gchar *elf = NULL;
    gsize elen = 0;
    CHECK(g_file_get_contents("/bin/true", &elf, &elen, NULL));
    if (elen > 65536) elen = 65536;              /* the start is what tells */

    CHECK_EQ(run_kind(make("myprog", elf, elen, 0755)), RUN_PROGRAM);        /* no extension: still a program */
    CHECK_EQ(run_kind(make("myprog.bin", elf, elen, 0755)), RUN_PROGRAM);
    CHECK_EQ(run_kind(make("game.x86_64", elf, elen, 0755)), RUN_PROGRAM);
    CHECK_EQ(run_kind(make("notmarked", elf, elen, 0644)), RUN_NOT);         /* not marked runnable */
    const char sh[] = "#!/bin/sh\necho hi\n", txt[] = "echo hi\n";
    CHECK_EQ(run_kind(make("script", sh, sizeof sh - 1, 0755)), RUN_SCRIPT);
    CHECK_EQ(run_kind(make("script.sh", sh, sizeof sh - 1, 0755)), RUN_SCRIPT);
    CHECK_EQ(run_kind(make("noshebang", txt, sizeof txt - 1, 0755)), RUN_SCRIPT);   /* runnable text: asks first */
    CHECK_EQ(run_kind(make("run.py", "print(1)\n", 9, 0755)), RUN_SCRIPT);
    const unsigned char png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0};
    CHECK_EQ(run_kind(make("photo", png, sizeof png, 0755)), RUN_NOT);       /* marked, but a picture (a USB stick's way) */
    CHECK_EQ(run_kind(make("photo.png", png, sizeof png, 0755)), RUN_NOT);
    CHECK_EQ(run_kind(make("empty", "", 0, 0755)), RUN_NOT);
    CHECK_EQ(run_kind(dir), RUN_NOT);                                         /* a folder */
    char gone[PATH_MAX];
    snprintf(gone, sizeof gone, "%s/not-there", dir);
    CHECK_EQ(run_kind(gone), RUN_NOT);
    g_free(elf);
    check_rmtree(dir);
    return check_done("runkind");
}

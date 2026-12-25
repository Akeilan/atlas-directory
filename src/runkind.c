/* Atlas: is a file a program to run? (runkind.h) */
#define _GNU_SOURCE
#include "runkind.h"
#include "slow.h"
#include <gio/gio.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

int run_kind(const char *path)
{
    struct stat st;
    if (safe_stat(path, &st) || !S_ISREG(st.st_mode) || !(st.st_mode & S_IXUSR)) return RUN_NOT;
    if (!slow_ok(path)) return RUN_NOT;           /* a network drive that isn't answering */
    unsigned char head[4096];
    ssize_t n = -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd >= 0) { n = read(fd, head, sizeof head); close(fd); }
    if (n < 0) n = 0;
    if (n >= 2 && head[0] == '#' && head[1] == '!') return RUN_SCRIPT;
    char *ct = g_content_type_guess(path, n ? head : NULL, (gsize)n, NULL);
    int r = RUN_NOT;
    if (ct && g_content_type_is_a(ct, "text/plain")) r = RUN_SCRIPT;
    else if (ct && (g_content_type_is_a(ct, "application/x-executable") || g_content_type_is_a(ct, "application/x-sharedlib") ||
                    g_content_type_is_a(ct, "application/vnd.appimage") || g_content_type_is_a(ct, "application/x-iso9660-appimage")))
        r = RUN_PROGRAM;
    g_free(ct);
    return r;
}

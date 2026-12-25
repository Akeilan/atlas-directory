#define _GNU_SOURCE
#include "rmtree.h"
#include "trash.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int rm_at(int dfd, const char *name, void (*each)(const char *name))
{
    struct stat s;
    if (fstatat(dfd, name, &s, AT_SYMLINK_NOFOLLOW) != 0) return errno == ENOENT ? 0 : -1;
    int bad = 0;
    if (S_ISDIR(s.st_mode)) {
        int fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) {
            if (errno != ELOOP && errno != ENOTDIR) return -1;
            if (unlinkat(dfd, name, 0) != 0) return -1;   /* made a link (or a file) since the look: remove that */
            if (each) each(name);
            return 0;
        }
        DIR *d = fdopendir(fd);
        if (!d) { close(fd); return -1; }
        struct dirent *e;
        while ((e = readdir(d)))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && rm_at(fd, e->d_name, each)) bad = 1;
        closedir(d);
        if (!bad && unlinkat(dfd, name, AT_REMOVEDIR) != 0) bad = 1;
    } else if (unlinkat(dfd, name, 0) != 0) bad = 1;
    if (each) each(name);
    return bad ? -1 : 0;
}

int rm_path(const char *path, void (*each)(const char *name))
{
    if (path[0] != '/' || !path[1]) return -1;   /* never the root */
    char dir[PATH_MAX];
    if (snprintf(dir, sizeof dir, "%s", path) >= (int)sizeof dir) return -1;
    char *sl = strrchr(dir, '/');
    const char *name = path + (sl - dir) + 1;
    if (!*name || !strcmp(name, ".") || !strcmp(name, "..")) return -1;
    if (sl == dir) sl[1] = 0; else *sl = 0;
    int fd = trash_is_files_dir(dir) ? trash_open_files(dir)
                                     : open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    int r = rm_at(fd, name, each);
    close(fd);
    return r;
}

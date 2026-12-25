#define _GNU_SOURCE
#include "trash.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

void trash_home(char *out, size_t len)
{
    const char *x = getenv("XDG_DATA_HOME");
    if (x && *x) snprintf(out, len, "%s/Trash", x);
    else snprintf(out, len, "%s/.local/share/Trash", getenv("HOME") ? getenv("HOME") : "");
}

static int exists(const char *path) { struct stat st; return lstat(path, &st) == 0; }

static void make_dirs(const char *dir)
{
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", dir);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; }
    mkdir(p, 0755);
}

void trash_ready(void)
{
    char td[PATH_MAX], f[PATH_MAX];
    trash_home(td, sizeof td);
    make_dirs(td);
    chmod(td, 0700);
    snprintf(f, sizeof f, "%s/files", td); mkdir(f, 0700);
    snprintf(f, sizeof f, "%s/info", td); mkdir(f, 0700);
}

static void uri_escape(const char *in, char *out, size_t len)
{
    size_t o = 0;
    for (const unsigned char *c = (const unsigned char *)in; *c && o + 4 < len; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') ||
            strchr("/-._~", *c)) out[o++] = (char)*c;
        else o += (size_t)snprintf(out + o, len - o, "%%%02X", *c);
    }
    out[o] = 0;
}

static void uri_unescape(char *s)
{
    char *o = s;
    for (; *s; s++) {
        unsigned v;
        if (*s == '%' && s[1] && s[2] && sscanf(s + 1, "%2x", &v) == 1) { *o++ = (char)v; s += 2; }
        else *o++ = *s;
    }
    *o = 0;
}

char *trash_put(const char *path)
{
    char td[PATH_MAX], files[PATH_MAX], info[PATH_MAX], target[PATH_MAX], esc[PATH_MAX * 3];
    trash_home(td, sizeof td);
    snprintf(files, sizeof files, "%s/files", td);
    snprintf(info, sizeof info, "%s/info", td);
    trash_ready();

    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char name[NAME_MAX + 16], ipath[PATH_MAX];
    int fd = -1;
    for (int k = 1; k < 10000 && fd < 0; k++) {          /* claim a name: the info file */
        if (k == 1) snprintf(name, sizeof name, "%s", base);
        else snprintf(name, sizeof name, "%s.%d", base, k);
        if (snprintf(ipath, sizeof ipath, "%s/%s.trashinfo", info, name) >= (int)sizeof ipath) return NULL;
        snprintf(target, sizeof target, "%s/%s", files, name);
        if (exists(target)) continue;
        fd = open(ipath, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST) return NULL;
    }
    if (fd < 0) return NULL;
    char when[32];
    time_t now = time(NULL);
    struct tm tm;
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", localtime_r(&now, &tm));
    uri_escape(path, esc, sizeof esc);
    dprintf(fd, "[Trash Info]\nPath=%s\nDeletionDate=%s\n", esc, when);
    close(fd);

    if (rename(path, target) == 0) return strdup(name);
    int err = errno;
    unlink(ipath);
    if (err == EXDEV) {                       /* on another drive: let gio use that drive's Trash */
        pid_t pid;
        char *argv[] = {"gio", "trash", "--", (char *)path, NULL};
        int st = 0;
        if (posix_spawnp(&pid, "gio", NULL, NULL, argv, environ) == 0 && waitpid(pid, &st, 0) > 0 &&
            WIFEXITED(st) && WEXITSTATUS(st) == 0) return strdup("");
    }
    errno = err;
    return NULL;
}

int trash_take_back(const char *name, const char *to)
{
    char td[PATH_MAX], from[PATH_MAX];
    trash_home(td, sizeof td);
    if (!name[0] || exists(to)) return -1;
    snprintf(from, sizeof from, "%s/files/%s", td, name);
    if (rename(from, to) != 0) return -1;
    snprintf(from, sizeof from, "%s/info/%s.trashinfo", td, name);
    unlink(from);
    return 0;
}

int trash_is_files_dir(const char *dir)
{
    size_t l = strlen(dir);
    if (l < 7 || strcmp(dir + l - 6, "/files")) return 0;
    char td[PATH_MAX];
    trash_home(td, sizeof td);
    if (!strncmp(dir, td, strlen(td)) && l == strlen(td) + 6) return 1;
    const char *p = dir + l - 6;                /* …/.Trash-UID/files or …/.Trash/UID/files */
    while (p > dir && p[-1] != '/') p--;
    char uid[16];
    snprintf(uid, sizeof uid, "%u", (unsigned)getuid());
    if (!strncmp(p, ".Trash-", 7) && !strncmp(p + 7, uid, strlen(uid)) && p[7 + strlen(uid)] == '/') return 1;
    if (!strncmp(p, uid, strlen(uid)) && p[strlen(uid)] == '/' && p - dir >= 8 && !strncmp(p - 8, "/.Trash/", 8)) return 1;
    return 0;
}

/* one step down from dfd, not through a link: a real folder, owned by you
 * (or, for a drive's shared .Trash, with the sticky bit); its fd or -1 */
static int step(int dfd, const char *name, int shared)
{
    int fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode) ||
        (shared ? !(st.st_mode & S_ISVTX) : st.st_uid != getuid())) { close(fd); return -1; }
    return fd;
}

int trash_open_files(const char *dir)
{
    if (!trash_is_files_dir(dir)) return -1;
    char top[PATH_MAX], uid[16];
    snprintf(uid, sizeof uid, "%u", (unsigned)getuid());
    snprintf(top, sizeof top, "%s", dir);
    top[strlen(top) - 6] = 0;                    /* …/Trash, …/.Trash-UID or …/.Trash/UID */
    char *sl = strrchr(top, '/');
    if (!sl) return -1;
    char last[NAME_MAX + 1];
    snprintf(last, sizeof last, "%s", sl + 1);
    *sl = 0;
    int shared = !strcmp(last, uid) && strlen(top) >= 7 && !strcmp(top + strlen(top) - 7, "/.Trash");
    if (shared) top[strlen(top) - 7] = 0;        /* the drive's top */
    int fd = open(top[0] ? top : "/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return -1;
    int next;
    if (shared) {
        next = step(fd, ".Trash", 1);
        close(fd);
        if ((fd = next) < 0) return -1;
    }
    next = step(fd, last, 0);
    close(fd);
    if ((fd = next) < 0) return -1;
    next = step(fd, "files", 0);
    close(fd);
    return next;
}

int trash_drive_files(const char *mount, char *out, size_t len)
{
    for (int form = 0; form < 2; form++) {
        if (form == 0) snprintf(out, len, "%s/.Trash-%u/files", strcmp(mount, "/") ? mount : "", (unsigned)getuid());
        else snprintf(out, len, "%s/.Trash/%u/files", strcmp(mount, "/") ? mount : "", (unsigned)getuid());
        int fd = trash_open_files(out);
        if (fd >= 0) { close(fd); return 0; }
    }
    out[0] = 0;
    return -1;
}

/* the info file for a path directly in a Trash's files folder; the Trash's own folder in top */
static int info_for(const char *path, char *info, size_t len, char *top, size_t tlen)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/');
    if (!sl) return -1;
    *sl = 0;
    if (!trash_is_files_dir(dir)) return -1;
    const char *name = sl + 1;
    dir[strlen(dir) - 6] = 0;                    /* the Trash folder */
    if (snprintf(info, len, "%s/info/%s.trashinfo", dir, name) >= (int)len) return -1;
    if (top) snprintf(top, tlen, "%s", dir);
    return 0;
}

int trash_origin(const char *path, char *from, size_t len, time_t *when)
{
    char info[PATH_MAX], td[PATH_MAX];
    if (info_for(path, info, sizeof info, td, sizeof td)) return -1;
    FILE *f = fopen(info, "re");
    if (!f) return -1;
    char line[PATH_MAX * 3], got[PATH_MAX * 3] = "";
    *when = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "Path=", 5)) snprintf(got, sizeof got, "%s", line + 5);
        else if (!strncmp(line, "DeletionDate=", 13)) {
            struct tm tm = {0};
            if (strptime(line + 13, "%Y-%m-%dT%H:%M:%S", &tm)) { tm.tm_isdst = -1; *when = mktime(&tm); }
        }
    }
    fclose(f);
    if (!got[0]) return -1;
    uri_unescape(got);
    if (got[0] == '/') snprintf(from, len, "%s", got);
    else {                                       /* a drive's own Trash: relative to the drive's top */
        char top[PATH_MAX];
        snprintf(top, sizeof top, "%s", td);
        char *sl = strrchr(top, '/');            /* …/.Trash-1000 → … */
        if (sl) *sl = 0;
        if (strstr(td, "/.Trash/") && (sl = strrchr(top, '/'))) *sl = 0;   /* …/.Trash/1000 */
        snprintf(from, len, "%s/%s", top, got);
    }
    return 0;
}

int trash_restore(const char *path, char *out, size_t len)
{
    char from[PATH_MAX], info[PATH_MAX];
    time_t when;
    if (trash_origin(path, from, sizeof from, &when) || info_for(path, info, sizeof info, NULL, 0)) return -1;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", from);
    char *sl = strrchr(dir, '/');
    if (!sl || sl == dir) return -1;
    *sl = 0;
    make_dirs(dir);
    snprintf(out, len, "%s", from);
    if (exists(out)) {                           /* taken: "name (2).ext" */
        const char *base = sl + 1, *dot = strrchr(base, '.');
        struct stat st;
        if (dot == base || (lstat(path, &st) == 0 && S_ISDIR(st.st_mode))) dot = NULL;
        int stem = dot ? (int)(dot - base) : (int)strlen(base);
        for (int k = 2; k < 1000 && exists(out); k++)
            snprintf(out, len, "%s/%.*s (%d)%s", dir, stem, base, k, dot ? dot : "");
        if (exists(out)) return -1;
    }
    if (rename(path, out) != 0) return -1;
    unlink(info);
    return 0;
}

void trash_forget(const char *path)
{
    char info[PATH_MAX];
    if (!info_for(path, info, sizeof info, NULL, 0)) unlink(info);
}

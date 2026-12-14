/* slow.c on this computer's own drives: the safe_* and slow_* calls give the
 * same answers as the plain calls, and slow_ok says a local path is fine. */
#define _GNU_SOURCE
#include "../src/slow.h"
#include "check.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

/* slow.c reports a drive that stops answering; none does here, and the real
 * report file is left alone */
void log_error(const char *what, const char *fmt, ...) { (void)what; (void)fmt; }

static int same_stat(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_mode == b->st_mode &&
           a->st_size == b->st_size && a->st_mtim.tv_sec == b->st_mtim.tv_sec;
}

static int add_one(void *blob) { int *v = blob; *v += 1; return 42; }

int main(void)
{
    char dir[PATH_MAX], file[PATH_MAX], sub[PATH_MAX], link[PATH_MAX], gone[PATH_MAX], moved[PATH_MAX];
    CHECK(check_tmpdir(dir, sizeof dir) != NULL);
    slow_init(0);
    snprintf(file, sizeof file, "%s/file.txt", dir);
    snprintf(sub, sizeof sub, "%s/sub", dir);
    snprintf(link, sizeof link, "%s/link", dir);
    snprintf(gone, sizeof gone, "%s/not-there", dir);
    snprintf(moved, sizeof moved, "%s/sub/moved.txt", dir);
    FILE *f = fopen(file, "w");
    CHECK(f != NULL);
    if (f) { fputs("hello\n", f); fclose(f); }

    const char *paths[] = {dir, file, gone, "/", "/proc/self", "/etc/hostname"};
    for (size_t k = 0; k < sizeof paths / sizeof *paths; k++) {
        const char *p = paths[k];
        struct stat a, b;
        int ra = stat(p, &a), ea = errno, rb = safe_stat(p, &b), eb = errno;
        CHECK_EQ(rb, ra);
        if (ra) CHECK_EQ(eb, ea); else CHECK(same_stat(&a, &b));
        ra = lstat(p, &a); ea = errno; rb = safe_lstat(p, &b); eb = errno;
        CHECK_EQ(rb, ra);
        if (ra) CHECK_EQ(eb, ea); else CHECK(same_stat(&a, &b));
        for (int mode = 0; mode < 8; mode++) {
            int mo = mode == 0 ? F_OK : ((mode & 1 ? R_OK : 0) | (mode & 2 ? W_OK : 0) | (mode & 4 ? X_OK : 0));
            ra = access(p, mo); ea = errno; rb = safe_access(p, mo); eb = errno;
            CHECK_EQ(rb, ra);
            if (ra) CHECK_EQ(eb, ea);
        }
        char r1[PATH_MAX], r2[PATH_MAX];
        char *x = realpath(p, r1), *y = safe_realpath(p, r2);
        CHECK((x == NULL) == (y == NULL));
        if (x && y) { CHECK_STR(r2, r1); CHECK(y == r2); }
        CHECK_EQ(safe_exists(p), stat(p, &a) == 0);
        CHECK_EQ(safe_is_dir(p), stat(p, &a) == 0 && S_ISDIR(a.st_mode));
        CHECK_EQ(slow_net(p), 0);
        CHECK_EQ(slow_ok(p), 1);
    }
    CHECK_EQ(slow_ok(NULL), 1);
    CHECK_EQ(slow_net(NULL), 0);

    /* changes */
    CHECK_EQ(slow_mkdir(sub, 0755), 0);
    struct stat st;
    CHECK(stat(sub, &st) == 0 && S_ISDIR(st.st_mode));
    CHECK_EQ(slow_mkdir(sub, 0755), -1);
    CHECK_EQ(errno, EEXIST);
    CHECK_EQ(slow_symlink("file.txt", link), 0);
    char buf[PATH_MAX];
    CHECK_EQ(slow_readlink(link, buf, sizeof buf), 8);
    CHECK_STR(buf, "file.txt");
    CHECK_EQ(slow_readlink(file, buf, sizeof buf), -1);
    CHECK_EQ(errno, EINVAL);
    struct stat a, b;
    CHECK(lstat(link, &a) == 0 && safe_lstat(link, &b) == 0 && same_stat(&a, &b) && S_ISLNK(b.st_mode));
    CHECK(safe_stat(link, &b) == 0 && S_ISREG(b.st_mode));
    CHECK_EQ(slow_rename(file, moved), 0);
    CHECK(access(moved, F_OK) == 0 && access(file, F_OK) != 0);
    CHECK_EQ(slow_rename(file, moved), -1);
    CHECK_EQ(errno, ENOENT);
    CHECK_EQ(slow_rmdir(sub), -1);                   /* not empty */
    CHECK_EQ(errno, ENOTEMPTY);
    CHECK_EQ(slow_unlink(moved), 0);
    CHECK_EQ(slow_unlink(moved), -1);
    CHECK_EQ(errno, ENOENT);
    CHECK_EQ(slow_rmdir(sub), 0);
    CHECK_EQ(slow_unlink(link), 0);

    /* a call of its own on the helper: the blob comes back changed */
    int v = 41;
    CHECK_EQ(slow_call(dir, add_one, &v, sizeof v), 42);
    CHECK_EQ(v, 42);

    char note[256];
    CHECK_EQ(slow_note(note, sizeof note), 0);       /* nothing stopped answering */

    CHECK_EQ(rmdir(dir), 0);                          /* all that was made is gone again */
    check_rmtree(dir);
    return check_done("slow");
}

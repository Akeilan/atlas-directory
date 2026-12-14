/* trash.c against a Trash of its own: XDG_DATA_HOME points into a temp folder,
 * so the real Trash is never touched. */
#define _GNU_SOURCE
#include "../src/trash.h"
#include "check.h"
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int exists(const char *p) { struct stat st; return lstat(p, &st) == 0; }

static void touch(const char *p, const char *text)
{
    FILE *f = fopen(p, "w");
    CHECK(f != NULL);
    if (f) { fputs(text, f); fclose(f); }
}

static int slurp_has(const char *p, const char *what)
{
    char buf[4096] = "";
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
    return strstr(buf, what) != NULL;
}

int main(void)
{
    char tmp[PATH_MAX], data[PATH_MAX], home[PATH_MAX], td[PATH_MAX], p[PATH_MAX], q[PATH_MAX], out[PATH_MAX];
    if (!check_tmpdir(tmp, sizeof tmp)) { fprintf(stderr, "no temp folder\n"); return 1; }
    snprintf(data, sizeof data, "%s/data", tmp);
    snprintf(home, sizeof home, "%s/home", tmp);
    setenv("XDG_DATA_HOME", data, 1);
    setenv("HOME", home, 1);
    mkdir(home, 0755);

    trash_home(td, sizeof td);
    snprintf(p, sizeof p, "%s/Trash", data);
    CHECK_STR(td, p);
    CHECK(!exists(td));
    trash_ready();
    snprintf(p, sizeof p, "%s/files", td);
    CHECK(exists(p));
    CHECK(trash_is_files_dir(p));
    snprintf(p, sizeof p, "%s/info", td);
    CHECK(exists(p));
    struct stat st;
    CHECK(stat(td, &st) == 0 && (st.st_mode & 0777) == 0700);

    /* without XDG_DATA_HOME: under HOME */
    unsetenv("XDG_DATA_HOME");
    trash_home(q, sizeof q);
    snprintf(p, sizeof p, "%s/.local/share/Trash", home);
    CHECK_STR(q, p);
    setenv("XDG_DATA_HOME", data, 1);

    /* put a file in, with a name that needs escaping in its record */
    snprintf(p, sizeof p, "%s/my notes%%.txt", home);
    touch(p, "one");
    time_t before = time(NULL);
    char *name = trash_put(p);
    CHECK(name != NULL);
    CHECK_STR(name, "my notes%.txt");
    CHECK(!exists(p));
    snprintf(q, sizeof q, "%s/files/my notes%%.txt", td);
    CHECK(exists(q));
    snprintf(out, sizeof out, "%s/info/my notes%%.txt.trashinfo", td);
    CHECK(slurp_has(out, "[Trash Info]\n"));
    CHECK(slurp_has(out, "/my%20notes%25.txt\n"));
    CHECK(slurp_has(out, "DeletionDate="));

    char from[PATH_MAX];
    time_t when = 0;
    CHECK_EQ(trash_origin(q, from, sizeof from, &when), 0);
    CHECK_STR(from, p);
    CHECK(when >= before - 1 && when <= time(NULL) + 1);

    /* a second one by the same name gets a name of its own */
    touch(p, "two");
    char *name2 = trash_put(p);
    CHECK_STR(name2, "my notes%.txt.2");

    /* take the first back by its name; the place must be free */
    touch(p, "in the way");
    CHECK_EQ(trash_take_back(name, p), -1);
    unlink(p);
    CHECK_EQ(trash_take_back(name, p), 0);
    CHECK(exists(p) && slurp_has(p, "one"));
    CHECK(!exists(q));
    CHECK(!exists(out));
    CHECK_EQ(trash_take_back("", p), -1);

    /* restore the second: its place is taken now, so it comes back as "name (2).ext" */
    snprintf(q, sizeof q, "%s/files/my notes%%.txt.2", td);
    CHECK_EQ(trash_restore(q, out, sizeof out), 0);
    snprintf(from, sizeof from, "%s/my notes%% (2).txt", home);
    CHECK_STR(out, from);
    CHECK(exists(out) && slurp_has(out, "two"));
    CHECK(!exists(q));
    snprintf(q, sizeof q, "%s/info/my notes%%.txt.2.trashinfo", td);
    CHECK(!exists(q));

    /* a folder, from a folder that's gone by the time it's restored */
    char d[PATH_MAX], dd[PATH_MAX];
    snprintf(d, sizeof d, "%s/deep", home);
    snprintf(dd, sizeof dd, "%s/deep/box", home);
    mkdir(d, 0755); mkdir(dd, 0755);
    snprintf(q, sizeof q, "%s/inside", dd);
    touch(q, "x");
    char *nb = trash_put(dd);
    CHECK_STR(nb, "box");
    CHECK_EQ(rmdir(d), 0);
    snprintf(q, sizeof q, "%s/files/box", td);
    CHECK_EQ(trash_restore(q, out, sizeof out), 0);
    CHECK_STR(out, dd);
    snprintf(q, sizeof q, "%s/inside", dd);
    CHECK(exists(q));

    /* forget: the record goes, what's in the Trash stays */
    snprintf(p, sizeof p, "%s/f.txt", home);
    touch(p, "f");
    char *nf = trash_put(p);
    snprintf(q, sizeof q, "%s/files/f.txt", td);
    snprintf(out, sizeof out, "%s/info/f.txt.trashinfo", td);
    CHECK(exists(out));
    trash_forget(q);
    CHECK(!exists(out));
    CHECK(exists(q));
    CHECK_EQ(trash_origin(q, from, sizeof from, &when), -1);
    CHECK_EQ(trash_restore(q, from, sizeof from), -1);

    /* not in a Trash */
    CHECK_EQ(trash_origin(p, from, sizeof from, &when), -1);
    CHECK(trash_put(p) == NULL);                   /* gone already */

    /* which folders are a Trash's files */
    char uid[16];
    snprintf(uid, sizeof uid, "%u", (unsigned)getuid());
    snprintf(p, sizeof p, "/media/usb/.Trash-%s/files", uid);
    CHECK(trash_is_files_dir(p));
    snprintf(p, sizeof p, "/media/usb/.Trash/%s/files", uid);
    CHECK(trash_is_files_dir(p));
    snprintf(p, sizeof p, "/media/usb/.Trash-%s9/files", uid);
    CHECK(!trash_is_files_dir(p));
    CHECK(!trash_is_files_dir("/media/usb/files"));
    CHECK(!trash_is_files_dir("/files"));
    snprintf(p, sizeof p, "%s/files/sub", td);
    CHECK(!trash_is_files_dir(p));

    /* a drive's own Trash: the record's path is from the drive's top */
    char drv[PATH_MAX], dt[PATH_MAX];
    snprintf(drv, sizeof drv, "%s/drive", tmp);
    snprintf(dt, sizeof dt, "%s/.Trash-%s", drv, uid);
    mkdir(drv, 0755); mkdir(dt, 0700);
    snprintf(p, sizeof p, "%s/files", dt); mkdir(p, 0700);
    snprintf(p, sizeof p, "%s/info", dt); mkdir(p, 0700);
    snprintf(p, sizeof p, "%s/files/song.mp3", dt);
    touch(p, "la");
    snprintf(q, sizeof q, "%s/info/song.mp3.trashinfo", dt);
    touch(q, "[Trash Info]\nPath=music/song.mp3\nDeletionDate=2024-03-05T10:20:30\n");
    CHECK_EQ(trash_origin(p, from, sizeof from, &when), 0);
    snprintf(out, sizeof out, "%s/music/song.mp3", drv);
    CHECK_STR(from, out);
    struct tm tm;
    localtime_r(&when, &tm);
    CHECK(tm.tm_year == 124 && tm.tm_mon == 2 && tm.tm_mday == 5 && tm.tm_hour == 10 && tm.tm_min == 20);
    CHECK_EQ(trash_restore(p, out, sizeof out), 0);
    CHECK_STR(out, from);
    CHECK(exists(from) && !exists(p) && !exists(q));

    free(name); free(name2); free(nb); free(nf);
    check_rmtree(tmp);
    CHECK(!exists(tmp));
    return check_done("trash");
}

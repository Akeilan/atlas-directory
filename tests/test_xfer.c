/* xfer.c: copying and moving in the background, through the real worker thread.
 * Everything is in a temp folder of the test's own (XDG_DATA_HOME too, so no Trash
 * but its own is touched); a move "to another drive" is made one by the test hook
 * (XFER_TEST), as the temp folder is a single drive. Nothing is opened or run. */
#define _GNU_SOURCE
#define XFER_TEST
#include "../src/xfer.c"
#include "check.h"
#include "zip.h"
#include <limits.h>
#include <sys/resource.h>

static char dir[PATH_MAX];

static void put(const char *rel, const char *text, mode_t mode)
{
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s/%s", dir, rel);
    FILE *f = fopen(p, "w");
    CHECK(f != NULL);
    if (f) { fputs(text, f); fclose(f); }
    chmod(p, mode);
}

static void md(const char *rel)
{
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s/%s", dir, rel);
    CHECK(mkdir(p, 0755) == 0);
}

static int there(const char *rel)
{
    char p[PATH_MAX];
    struct stat s;
    snprintf(p, sizeof p, "%s/%s", dir, rel);
    return lstat(p, &s) == 0;
}

static mode_t mode_of(const char *rel)
{
    char p[PATH_MAX];
    struct stat s;
    snprintf(p, sizeof p, "%s/%s", dir, rel);
    return lstat(p, &s) ? (mode_t)-1 : s.st_mode & 07777;
}

/* one job through the worker, to the end */
static XferDone *job(int kind, const char *src_rel, const char *dst_rel)
{
    char s[PATH_MAX], d[PATH_MAX];
    snprintf(s, sizeof s, "%s/%s", dir, src_rel);
    snprintf(d, sizeof d, "%s/%s", dir, dst_rel);
    char *sv[] = {s}, *dv[] = {d};
    unsigned id = xfer_start(kind, sv, 1, dv, 1, NULL, 0, NULL, NULL, 0);
    CHECK(id != 0);
    XferDone *r = NULL;
    for (int t = 0; t < 6000 && !r; t++) {     /* a minute at most */
        XferState x;
        xfer_state(&x);
        if (x.asking) xfer_answer(x.ask_folders ? ANS_REPLACE : ANS_SKIP, 0);   /* a folder already there: into it */
        r = xfer_take();
        if (!r) usleep(10000);
    }
    CHECK(r != NULL);
    if (!r) { xfer_cancel(); fprintf(stderr, "  the job didn't finish: stopped\n"); }
    return r;
}

int main(void)
{
    CHECK(check_tmpdir(dir, sizeof dir) != NULL);
    char data[PATH_MAX];
    snprintf(data, sizeof data, "%s/data", dir);
    setenv("XDG_DATA_HOME", data, 1);
    mkdir(data, 0700);
    xfer_init(0);

    /* set-user-ID and set-group-ID don't come along (SR-66) */
    md("a"); md("b");
    put("a/suid", "x\n", 04755);
    put("a/sgid", "x\n", 02755);
    put("a/plain", "x\n", 0644);
    md("a/shared"); chmod((snprintf(data, sizeof data, "%s/a/shared", dir), data), 02775);
    XferDone *r = job(X_COPY, "a", "b");
    if (r) { CHECK_EQ(r->failed, 0); xfer_free(r); }
    CHECK_EQ(mode_of("b/a/suid"), 0755);
    CHECK_EQ(mode_of("b/a/sgid"), 0755);
    CHECK_EQ(mode_of("b/a/plain"), 0644);
    CHECK_EQ(mode_of("b/a/shared"), 02775);
    CHECK_EQ(mode_of("a/suid"), 04755);          /* the original as it was */

    /* out of an opened archive (SR-82): runnable only if the zip records it, never a
     * launcher; gvfs shows them all read-only for you alone (0500 here, as it may) */
    {
        char zip[PATH_MAX], mnt[PATH_MAX * 2], p[PATH_MAX * 3];
        snprintf(zip, sizeof zip, "%s/stuff.zip", dir);
        ZEnt ents[] = {{"z/run.sh", 3, S_IFREG | 0755}, {"z/notes.txt", 3, S_IFREG | 0644}, {"z/go.desktop", 3, S_IFREG | 0755},
                       {"z/win.exe", 0, 0x20}, {"z/", 3, S_IFDIR | 0755}};
        make_zip(zip, ents, 5);
        archive_mount(dir, zip, mnt, sizeof mnt);
        snprintf(p, sizeof p, "%s/z", mnt);
        mkdir(p, 0755);
        const char *files[] = {"run.sh", "notes.txt", "go.desktop", "win.exe"};
        for (int k = 0; k < 4; k++) {
            snprintf(p, sizeof p, "%s/z/%s", mnt, files[k]);
            FILE *f = fopen(p, "w");
            if (f) { fputs("x\n", f); fclose(f); }
            chmod(p, 0500);
        }
        snprintf(p, sizeof p, "%s/z", mnt);
        chmod(p, 0500);
        md("out");
        char rel[PATH_MAX * 3];
        snprintf(rel, sizeof rel, "%s/z", mnt + strlen(dir) + 1);
        mode_t um = umask(022); umask(um);
        XferDone *z = job(X_COPY, rel, "out");
        if (z) { CHECK_EQ(z->failed, 0); xfer_free(z); }
        CHECK_EQ(mode_of("out/z/run.sh"), 0777 & ~um);
        CHECK_EQ(mode_of("out/z/notes.txt"), 0666 & ~um);
        CHECK_EQ(mode_of("out/z/go.desktop"), 0666 & ~um);
        CHECK_EQ(mode_of("out/z/win.exe"), 0666 & ~um);
        CHECK_EQ(mode_of("out/z"), 0777 & ~um);
        snprintf(p, sizeof p, "%s/z", mnt);
        chmod(p, 0755);
    }

    /* a move to another drive that stops partway loses no empty folder (SR-66):
     * every one is where it was or where it went */
    xfer_test_across = 1;
    md("m"); md("m/src"); md("m/to");
    char rel[64];
    for (int k = 0; k < 12; k++) {
        snprintf(rel, sizeof rel, "m/src/empty%02d", k);
        md(rel);
        if (k == 6) put("m/src/unreadable", "secret\n", 0000);   /* this one can't be copied: the move stops */
    }
    r = job(X_MOVE, "m/src", "m/to");
    if (r) { CHECK(r->failed > 0); xfer_free(r); }
    int lost = 0, went = 0;
    for (int k = 0; k < 12; k++) {
        char a[64], b[64];
        snprintf(a, sizeof a, "m/src/empty%02d", k);
        snprintf(b, sizeof b, "m/to/src/empty%02d", k);
        if (!there(a) && !there(b)) lost++;
        if (there(b)) went++;
    }
    CHECK_EQ(lost, 0);
    CHECK(there("m/src/unreadable"));             /* what couldn't go stays */
    if (getuid() == 0) printf("xfer: (running as root: the unreadable file was readable)\n");
    printf("xfer: %d of 12 empty folders had moved before it stopped\n", went);
    /* and the whole move, once it can be read */
    snprintf(data, sizeof data, "%s/m/src/unreadable", dir);
    chmod(data, 0644);
    r = job(X_MOVE, "m/src", "m/to");
    if (r) { CHECK_EQ(r->failed, 0); xfer_free(r); }
    lost = 0;
    for (int k = 0; k < 12; k++) {
        snprintf(rel, sizeof rel, "m/to/src/empty%02d", k);
        if (!there(rel)) lost++;
    }
    CHECK_EQ(lost, 0);
    CHECK(there("m/to/src/unreadable"));
    CHECK(!there("m/src"));
    xfer_test_across = 0;

    /* a very deep tree (5,000 folders, one in the next) neither crashes the
     * copy's thread nor leaves half a copy: it stops where a path can't go on (SR-66) */
    /* the file limit raised (if it can be) so the folders it holds open on the way down aren't what stops it */
    struct rlimit rl;
    if (!getrlimit(RLIMIT_NOFILE, &rl) && rl.rlim_max > 4096) { rl.rlim_cur = 4096; setrlimit(RLIMIT_NOFILE, &rl); }
    md("deep"); md("deep/to");
    snprintf(data, sizeof data, "%s/deep", dir);
    int fd = open(data, O_RDONLY | O_DIRECTORY);
    CHECK(fd >= 0);
    int depth = 0;
    for (; fd >= 0 && depth < 5000; depth++) {
        if (mkdirat(fd, "d", 0755)) break;
        int nfd = openat(fd, "d", O_RDONLY | O_DIRECTORY);
        close(fd);
        fd = nfd;
    }
    if (fd >= 0) close(fd);
    CHECK_EQ(depth, 5000);
    r = job(X_COPY, "deep/d", "deep/to");
    if (r) { CHECK(r->failed > 0); xfer_free(r); }   /* too deep for a path: it says so */
    CHECK(!there("deep/to/d"));                   /* and nothing half-made stays */
    /* as deep as a path can go: copied whole */
    md("mid"); md("mid/to");
    snprintf(data, sizeof data, "%s/mid", dir);
    fd = open(data, O_RDONLY | O_DIRECTORY);
    int mid = (int)((PATH_MAX - strlen(dir) - 32) / 2);
    for (depth = 0; fd >= 0 && depth < mid; depth++) {
        if (mkdirat(fd, "d", 0755)) break;
        int nfd = openat(fd, "d", O_RDONLY | O_DIRECTORY);
        close(fd);
        fd = nfd;
    }
    if (fd >= 0) close(fd);
    CHECK_EQ(depth, mid);
    r = job(X_COPY, "mid/d", "mid/to");
    if (r) {
        int cap = !getrlimit(RLIMIT_NOFILE, &rl) && rl.rlim_cur >= 4096;
        if (cap) CHECK_EQ(r->failed, 0);
        else printf("xfer: (the open-file limit is %llu: the %d-deep copy may stop early)\n", (unsigned long long)rl.rlim_cur, mid);
        xfer_free(r);
    }
    printf("xfer: copied a tree %d folders deep\n", mid);

    /* removing the 5,000-deep one: a folder at a time from the top (deeper than
       a path or the open-file limit can reach from here) */
    char a[PATH_MAX], b[PATH_MAX], t[PATH_MAX];
    snprintf(a, sizeof a, "%s/deep/d", dir);
    snprintf(b, sizeof b, "%s/deep/d/d", dir);
    snprintf(t, sizeof t, "%s/deep/t", dir);
    int bad = 0;
    for (int k = 0; k < 6000 && !bad && there("deep/d/d"); k++) bad = rename(b, t) || rmdir(a) || rename(t, a);
    CHECK(!bad);
    snprintf(data, sizeof data, "%s/deep", dir);
    CHECK(rm_path(data, NULL) == 0);
    snprintf(data, sizeof data, "%s/mid", dir);
    CHECK(rm_path(data, NULL) == 0);
    check_rmtree(dir);
    return check_done("xfer");
}

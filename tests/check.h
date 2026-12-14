/* Atlas tests: a tiny checker. Each test program counts its failures and
 * returns non-zero if there were any. */
#ifndef ATLAS_CHECK_H
#define ATLAS_CHECK_H
#include <stdio.h>
#include <string.h>

static int check_failed, check_run;

#define CHECK(cond) do { check_run++; if (!(cond)) { check_failed++; \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); check_run++; \
    if (_a != _b) { check_failed++; fprintf(stderr, "%s:%d: %s == %s failed: %lld != %lld\n", \
    __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)
#define CHECK_STR(a, b) do { const char *_a = (a), *_b = (b); check_run++; \
    if (!_a || !_b || strcmp(_a, _b)) { check_failed++; fprintf(stderr, "%s:%d: %s == \"%s\" failed: got \"%s\"\n", \
    __FILE__, __LINE__, #a, _b ? _b : "(null)", _a ? _a : "(null)"); } } while (0)

__attribute__((unused)) static int check_done(const char *name)
{
    printf("%-12s %d checks, %d failed\n", name, check_run, check_failed);
    return check_failed != 0;
}

/* a temp folder of the test's own, under $TMPDIR (or /tmp); removed by check_rmtree */
#include <stdlib.h>
#include <ftw.h>
#include <unistd.h>
__attribute__((unused)) static char *check_tmpdir(char *buf, size_t len)
{
    const char *t = getenv("TMPDIR");
    snprintf(buf, len, "%s/atlas-test-XXXXXX", t && *t ? t : "/tmp");
    return mkdtemp(buf);
}
__attribute__((unused)) static int check_rm1(const char *p, const struct stat *st, int flag, struct FTW *f)
{
    (void)st; (void)flag; (void)f;
    return remove(p);
}
__attribute__((unused)) static void check_rmtree(const char *dir)
{
    if (dir && strstr(dir, "/atlas-test-")) nftw(dir, check_rm1, 16, FTW_DEPTH | FTW_PHYS);
}
#endif

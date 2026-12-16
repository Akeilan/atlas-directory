/* Atlas: a record of what went wrong and of what was asked for that Atlas doesn't do (see log.h). */
#define _GNU_SOURCE
#include "log.h"
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>

#define KEEP_MAX  (512 * 1024)        /* past this the oldest half goes */

static int fd = -1;
static char who_[24] = "atlas";
static char dir_[PATH_MAX], file_[PATH_MAX], seen_[PATH_MAX], told_[PATH_MAX], exe_[PATH_MAX];
static unsigned long exe_made;            /* the program's time when it started: a rebuilt one has other places */
static GMutex lock;
static GHashTable *said;              /* kind, what and detail already written this run */

/* ---- crashes: only what's safe inside a signal handler ----------------------------- */

static char crash_dir[PATH_MAX];      /* where the crash's own file goes */

static size_t put(char *out, size_t at, size_t cap, const char *s)
{
    while (*s && at + 1 < cap) out[at++] = *s++;
    return at;
}

static size_t put_num(char *out, size_t at, size_t cap, unsigned long v)
{
    char d[24];
    int n = 0;
    do { d[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 23);
    while (n && at + 1 < cap) out[at++] = d[--n];
    return at;
}

static void on_crash(int sig)
{
    char line[PATH_MAX + 200], name[PATH_MAX + 40];
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);             /* safe in a signal handler, time() is too */
    unsigned long t = (unsigned long)now.tv_sec, ms = (unsigned long)(now.tv_nsec / 1000000);
    size_t n = 0;
    n = put(name, n, sizeof name, crash_dir);
    n = put(name, n, sizeof name, "/crash-");
    n = put_num(name, n, sizeof name, t);
    n = put(name, n, sizeof name, ".txt");
    name[n] = 0;
    int cf = open(name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (cf >= 0) {                     /* where it was: the program, then the calls */
        size_t m = put(line, 0, sizeof line, exe_);
        m = put(line, m, sizeof line, "\t");             /* then when it was made */
        m = put_num(line, m, sizeof line, exe_made);
        line[m++] = '\n';
        if (write(cf, line, m) < 0) { /* nothing to do about it here */ }
        void *pc[64];
        int depth = backtrace(pc, 64);
        backtrace_symbols_fd(pc, depth, cf);
        close(cf);
    }
    if (fd >= 0) {
        n = 0;
        n = put_num(line, n, sizeof line, t);
        n = put(line, n, sizeof line, ".");          /* milliseconds, three digits */
        n = put_num(line, n, sizeof line, ms / 100);
        n = put_num(line, n, sizeof line, ms / 10 % 10);
        n = put_num(line, n, sizeof line, ms % 10);
        n = put(line, n, sizeof line, "\t");
        n = put(line, n, sizeof line, who_);
        n = put(line, n, sizeof line, "\tCRASH\t");
        n = put(line, n, sizeof line, sig == SIGSEGV ? "a bad memory read or write (SIGSEGV)"
                                    : sig == SIGABRT ? "it gave up on itself (SIGABRT)"
                                    : sig == SIGBUS ? "a bad memory access (SIGBUS)"
                                    : sig == SIGFPE ? "a sum that can't be done (SIGFPE)" : "a bad instruction (SIGILL)");
        n = put(line, n, sizeof line, "\t");
        n = put(line, n, sizeof line, name);
        n = put(line, n, sizeof line, "\n");
        if (write(fd, line, n) < 0) { /* nothing to do about it here */ }
    }
    signal(sig, SIG_DFL);              /* then end as it would have: the system's own record too */
    raise(sig);
}

/* ---- the file ------------------------------------------------------------------------ */

static void trim(void)                 /* keep it small: the newest half */
{
    struct stat st;
    if (stat(file_, &st) || st.st_size <= KEEP_MAX) return;
    gchar *all = NULL;
    gsize len = 0;
    if (!g_file_get_contents(file_, &all, &len, NULL)) return;
    const char *from = all + len - KEEP_MAX / 2, *nl = strchr(from, '\n');
    if (nl) {
        char tmp[PATH_MAX + 8];
        snprintf(tmp, sizeof tmp, "%s.new", file_);
        if (g_file_set_contents(tmp, nl + 1, (gssize)(all + len - nl - 1), NULL)) g_rename(tmp, file_);
    }
    g_free(all);
}

/* The X server went away: the session is ending (logout, restart, shutdown).
 * Xlib's own handler calls exit(), and the graphics driver's and SDL's clean-ups
 * then crash on the dead connection, which reads as a crash at the next start.
 * Nothing is lost by leaving now (where folders stand is saved as they move). */
static int x_gone(Display *d)
{
    (void)d;
    static const char m[] = "atlas: the display has gone (the session is ending)\n";
    if (write(2, m, sizeof m - 1) < 0) { /* nowhere to say it */ }
    _exit(0);
}

void log_init(const char *who)
{
    if (fd >= 0) return;
    if (who) snprintf(who_, sizeof who_, "%s", who);
    snprintf(dir_, sizeof dir_, "%s/atlas", g_get_user_state_dir());
    g_mkdir_with_parents(dir_, 0700);
    snprintf(file_, sizeof file_, "%s/report", dir_);
    snprintf(seen_, sizeof seen_, "%s/report-seen", dir_);
    snprintf(told_, sizeof told_, "%s/report-told", dir_);
    snprintf(crash_dir, sizeof crash_dir, "%s", dir_);
    ssize_t l = readlink("/proc/self/exe", exe_, sizeof exe_ - 1);
    exe_[l > 0 ? l : 0] = 0;
    struct stat xs;
    if (!stat(exe_, &xs)) exe_made = (unsigned long)xs.st_mtime;
    trim();
    fd = open(file_, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    said = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    void *warm[1];
    backtrace(warm, 1);                /* loads what backtrace needs now, not in the handler */
    struct sigaction sa = {0};
    sa.sa_handler = on_crash;
    sa.sa_flags = SA_RESETHAND | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    int sigs[] = {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL};
    for (size_t k = 0; k < sizeof sigs / sizeof *sigs; k++) sigaction(sigs[k], &sa, NULL);
    XSetIOErrorHandler(x_gone);          /* for every X connection, SDL's and our own */
}

static void clean(char *s)             /* one line, no tabs */
{
    for (; *s; s++) if (*s == '\t' || *s == '\n' || *s == '\r') *s = ' ';
}

static void note(const char *kind, const char *what, const char *fmt, va_list ap)
{
    char detail[600], w[160];
    vsnprintf(detail, sizeof detail, fmt, ap);
    snprintf(w, sizeof w, "%s", what);
    clean(detail); clean(w);
    char *key = g_strdup_printf("%s\t%s\t%s", kind, w, detail);
    g_mutex_lock(&lock);
    int fresh = said && !g_hash_table_contains(said, key);
    if (fresh) g_hash_table_add(said, key); else g_free(key);
    g_mutex_unlock(&lock);
    if (!fresh) return;
    if (getenv("ATLAS_LOG_STDERR")) fprintf(stderr, "atlas %s: %s: %s\n", kind, w, detail);
    if (fd < 0) return;
    char line[900];
    gint64 ms = g_get_real_time() / 1000;
    int n = snprintf(line, sizeof line, "%" G_GINT64_FORMAT ".%03d\t%s\t%s\t%s\t%s\n", ms / 1000, (int)(ms % 1000), who_, kind, w, detail);
    if (n > (int)sizeof line - 1) { n = (int)sizeof line - 1; line[n - 1] = '\n'; }
    if (write(fd, line, (size_t)n) < 0) { /* the record is only a help: carry on */ }
}

void log_gap(const char *what, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    note("GAP", what, fmt, ap);
    va_end(ap);
}

void log_error(const char *what, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    note("ERROR", what, fmt, ap);
    va_end(ap);
}

/* ---- reading it back ------------------------------------------------------------------- */

typedef struct { long long first, last; int count; char *who, *kind, *what, *detail; } Entry;

/* times in the record and the marks: seconds, with milliseconds after a dot (older ones without) */
static long long ms_of(const char *s) { return (long long)(g_ascii_strtod(s, NULL) * 1000.0 + 0.5); }

static long long time_in(const char *path)
{
    gchar *s = NULL;
    long long t = 0;
    if (g_file_get_contents(path, &s, NULL, NULL)) t = ms_of(s);
    g_free(s);
    return t;
}
static long long seen_time(void) { return time_in(seen_); }

static void mark(const char *path)
{
    char s[32];
    gint64 ms = g_get_real_time() / 1000;
    snprintf(s, sizeof s, "%" G_GINT64_FORMAT ".%03d\n", ms / 1000, (int)(ms % 1000));
    g_file_set_contents(path, s, -1, NULL);
}
void log_mark_told(void) { mark(told_); }

static char **read_lines(void)
{
    gchar *all = NULL;
    if (!g_file_get_contents(file_, &all, NULL, NULL)) return NULL;
    char **lines = g_strsplit(all, "\n", -1);
    g_free(all);
    return lines;
}

int log_unseen(int *crashes)
{
    long long seen = seen_time(), told = time_in(told_);
    if (told > seen) seen = told;
    int n = 0, c = 0;
    char **lines = read_lines();
    for (int k = 0; lines && lines[k]; k++) {
        char **f = g_strsplit(lines[k], "\t", 5);
        if (g_strv_length(f) == 5 && ms_of(f[0]) > seen) { n++; if (!strcmp(f[2], "CRASH")) c++; }
        g_strfreev(f);
    }
    g_strfreev(lines);
    if (crashes) *crashes = c;
    return n;
}

static gint by_last(gconstpointer a, gconstpointer b)
{
    const Entry *x = *(Entry *const *)a, *y = *(Entry *const *)b;
    return x->last < y->last ? 1 : x->last > y->last ? -1 : 0;
}

static void when(long t, char *out, size_t len)
{
    time_t tt = (time_t)t;
    struct tm tm;
    localtime_r(&tt, &tm);
    strftime(out, len, "%Y-%m-%d %H:%M", &tm);
}

/* a crash's calls, as places in the source, if this is still the program that crashed */
static void print_crash(FILE *out, const char *path)
{
    gchar *txt = NULL;
    if (!g_file_get_contents(path, &txt, NULL, NULL)) { fprintf(out, "      (its details are gone: %s)\n", path); return; }
    char **l = g_strsplit(txt, "\n", -1);
    g_free(txt);
    char *tab = l[0] ? strchr(l[0], '\t') : NULL;   /* the program, a tab, when it was made */
    unsigned long made = 0;
    if (tab) { *tab = 0; made = strtoul(tab + 1, NULL, 10); }
    const char *prog = l[0] && *l[0] ? l[0] : exe_;
    struct stat ps;
    int same = made && !stat(prog, &ps) && (unsigned long)ps.st_mtime == made;   /* not rebuilt since: its places hold */
    /* lines look like  /path/lib(symbol+0x1a)[0x...]  or  /path/atlas(+0x1a2b3)[0x...]: Atlas's own
     * bare offsets get their function and line from addr2line, all at once */
    GString *addrs = g_string_new(NULL);
    int nown = 0;
    for (int k = 1; l[k] && *l[k]; k++) {
        char *p = strstr(l[k], "(+0x"), *e = p ? strchr(p, ')') : NULL;
        if (same && p && e && !strncmp(l[k], prog, strlen(prog))) { g_string_append_printf(addrs, " %.*s", (int)(e - p - 2), p + 2); nown++; }
    }
    char **res_l = NULL;
    if (nown && g_file_test("/usr/bin/addr2line", G_FILE_TEST_IS_EXECUTABLE)) {
        char *q = g_shell_quote(prog);
        char *cmd = g_strdup_printf("/usr/bin/addr2line -f -s -e %s%s", q, addrs->str);
        gchar *res = NULL;
        if (g_spawn_command_line_sync(cmd, &res, NULL, NULL, NULL) && res) res_l = g_strsplit(res, "\n", -1);
        g_free(res); g_free(cmd); g_free(q);
    }
    int own = 0, shown = 0, past_handler = 0;
    for (int k = 1; l[k] && *l[k] && shown < 14; k++) {
        const char *ln = l[k], *op = strchr(ln, '('), *cp = op ? strchr(op, ')') : NULL;
        const char *slash = op ? g_strrstr_len(ln, op - ln, "/") : NULL;
        char *lib = op ? g_strndup(slash ? slash + 1 : ln, (gsize)(op - (slash ? slash + 1 : ln))) : g_strdup(ln);
        char *fn = NULL, *where = NULL;
        int mine = !strncmp(ln, prog, strlen(prog));
        if (op && cp && op[1] == '+') {                  /* a bare offset */
            if (mine && same) {
                if (res_l && res_l[2 * own] && res_l[2 * own + 1] && strcmp(res_l[2 * own], "??")) {
                    fn = g_strdup(res_l[2 * own]); where = g_strdup(res_l[2 * own + 1]);
                }
                own++;
            }
        } else if (op && cp && cp > op + 1) {            /* a named function */
            const char *plus = memchr(op + 1, '+', (size_t)(cp - op - 1));
            fn = g_strndup(op + 1, (gsize)((plus ? plus : cp) - op - 1));
        }
        (void)past_handler;
        if (k >= 3) {                                    /* 1, 2: the record's own writing and the signal's return */
            if (fn && where && strncmp(where, "??", 2)) fprintf(out, "      in %s  (%s)\n", fn, where);
            else if (fn) fprintf(out, "      in %s  (%s)\n", fn, mine ? "Atlas" : lib);
            else fprintf(out, "      somewhere in %s\n", mine ? "Atlas" : lib);
            shown++;
        }
        g_free(lib); g_free(fn); g_free(where);
    }
    if (!shown) for (int k = 1; l[k] && *l[k] && k < 14; k++) fprintf(out, "      %s\n", l[k]);
    if (!same) fprintf(out, "      (Atlas was rebuilt since, so its own places in it can't be named now)\n");
    fprintf(out, "      (the full record: %s)\n", path);
    g_strfreev(res_l);
    g_string_free(addrs, TRUE);
    g_strfreev(l);
}

int log_report(FILE *out, int all)
{
    long long seen = seen_time();
    char **lines = read_lines();
    GHashTable *groups = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GPtrArray *list = g_ptr_array_new();
    for (int k = 0; lines && lines[k]; k++) {
        char **f = g_strsplit(lines[k], "\t", 5);
        if (g_strv_length(f) != 5) { g_strfreev(f); continue; }
        long long t = ms_of(f[0]);
        int crash = !strcmp(f[2], "CRASH");
        char *key = crash ? g_strdup_printf("%s", lines[k]) : g_strdup_printf("%s\t%s\t%s\t%s", f[1], f[2], f[3], f[4]);
        Entry *e = g_hash_table_lookup(groups, key);
        if (!e) {
            e = g_new0(Entry, 1);
            e->first = t; e->who = g_strdup(f[1]); e->kind = g_strdup(f[2]); e->what = g_strdup(f[3]); e->detail = g_strdup(f[4]);
            g_hash_table_insert(groups, key, e);
            g_ptr_array_add(list, e);
        } else g_free(key);
        e->count++;
        if (t > e->last) e->last = t;
        g_strfreev(f);
    }
    g_strfreev(lines);
    g_ptr_array_sort(list, by_last);
    static const char *kinds[] = {"CRASH", "ERROR", "GAP"};
    static const char *heads[] = {"Atlas stopped unexpectedly", "Things that went wrong", "Things asked for that Atlas doesn't do (yet)"};
    int shown = 0, older = 0;
    for (int s = 0; s < 3; s++) {
        int head = 0;
        for (guint k = 0; k < list->len; k++) {
            Entry *e = list->pdata[k];
            if (strcmp(e->kind, kinds[s])) continue;
            if (!all && e->last <= seen) { older++; continue; }
            if (!head) { fprintf(out, "\n%s\n", heads[s]); head = 1; }
            char a[32], b[32];
            when((long)(e->first / 1000), a, sizeof a); when((long)(e->last / 1000), b, sizeof b);
            if (e->count > 1) fprintf(out, "  %s · %d times, %s to %s · %s\n", e->what, e->count, a, b, e->who);
            else fprintf(out, "  %s · %s · %s\n", e->what, b, e->who);
            if (s == 0) print_crash(out, e->detail);
            else if (*e->detail) fprintf(out, "      %s\n", e->detail);
            shown++;
        }
    }
    if (!shown) fprintf(out, "Nothing new to report%s.\n", older ? "" : ": nothing has gone wrong, and nothing was missing");
    if (older) fprintf(out, "\n(%d older ones you've seen before: atlas --report all)\n", older);
    fprintf(out, "\nThe record: %s\n", file_);
    for (guint k = 0; k < list->len; k++) { Entry *e = list->pdata[k]; g_free(e->who); g_free(e->kind); g_free(e->what); g_free(e->detail); g_free(e); }
    g_ptr_array_free(list, TRUE);
    g_hash_table_destroy(groups);
    if (out == stdout) mark(seen_);
    return 0;
}

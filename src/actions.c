/* Nemo actions, read and run the way Nemo does (see /usr/share/nemo/actions/sample.nemo_action).
 *
 * Which ones show depends on the selection (Selection, Extensions, Mimetypes,
 * Files, Locations, UriScheme) and on the machine (Dependencies, Conditions).
 * "exec" and "dbus" conditions are checked by a thread, now and then, so a slow
 * check never holds up the menu. "desktop" ones show only on the desktop (atlas --desktop). */
#define _GNU_SOURCE
#include "actions.h"
#include <signal.h>
#include <sys/wait.h>
#include "log.h"
#include "slow.h"
#include <gio/gio.h>
#include <limits.h>
#include <gio/gunixmounts.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

enum { SEL_S, SEL_M, SEL_ANY, SEL_NONE, SEL_NOTNONE, SEL_NUM };

typedef struct {
    char *file, *dir;                 /* the .nemo_action's name, and the folder it's in */
    char *name, *comment, *exec, *quote, *sep, *scheme;
    int sel, selnum, terminal, desktop;     /* desktop: only on the desktop */
    char **ext, **mime, **cond, **files, **locs;
} Action;

static Action *acts;
static int nacts;
static int on_desktop;                   /* this is the desktop (atlas --desktop) */
void actions_desktop(int on) { on_desktop = on; }
static unsigned long win_xid;

/* ---- conditions checked in the background: "exec <prog>", "dbus <name>" ---- */
typedef struct { char *cond, *dir; int ok; } Check;
static Check *checks;
static int nchecks;
static pthread_mutex_t cmu = PTHREAD_MUTEX_INITIALIZER;
static gint64 checked_at;
static int checking;

static char *in_dir(const char *dir, const char *s)   /* "<prog>": the action's own folder */
{
    size_t l = strlen(s);
    if (l >= 2 && s[0] == '<' && s[l - 1] == '>') return g_strdup_printf("%s/%.*s", dir, (int)(l - 2), s + 1);
    return g_strdup(s);
}

static int check_one(const char *cond, const char *dir)
{
    if (!strncmp(cond, "exec ", 5)) {
        char *prog = in_dir(dir, g_strstrip(g_strdup(cond + 5))), **argv = NULL;
        int st = -1;
        GPid pid = 0;
        if (g_shell_parse_argv(prog, NULL, &argv, NULL) &&
            g_spawn_async(dir, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL |
                          G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pid, NULL)) {
            int w = 0;                               /* 3 s at most: a check that hangs counts as "no" */
            for (int t = 0; t < 300 && (w = waitpid(pid, &st, WNOHANG)) == 0; t++) g_usleep(10000);
            if (w == 0) {
                kill(pid, SIGKILL);
                waitpid(pid, &st, 0);
                st = -1;
                log_error("a Nemo action", "its check \"%s\" took over 3 seconds; counted as not met", cond);
            } else if (w < 0) st = -1;
            else st = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
            g_spawn_close_pid(pid);
        }
        g_strfreev(argv); g_free(prog);
        return st == 0;
    }
    if (!strncmp(cond, "dbus ", 5)) {
        GDBusConnection *c = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
        if (!c) return 0;
        GVariant *r = g_dbus_connection_call_sync(c, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                                  "NameHasOwner", g_variant_new("(s)", cond + 5), G_VARIANT_TYPE("(b)"),
                                                  G_DBUS_CALL_FLAGS_NONE, 2000, NULL, NULL);
        gboolean has = FALSE;
        if (r) { g_variant_get(r, "(b)", &has); g_variant_unref(r); }
        g_object_unref(c);
        return has;
    }
    return 0;
}

static void *checker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&cmu);
    int n = nchecks;
    pthread_mutex_unlock(&cmu);
    for (int k = 0; k < n; k++) {
        pthread_mutex_lock(&cmu);                  /* copies: the list may grow (and move) meanwhile */
        char *cond = k < nchecks ? g_strdup(checks[k].cond) : NULL, *dir = k < nchecks ? g_strdup(checks[k].dir) : NULL;
        pthread_mutex_unlock(&cmu);
        if (!cond) break;
        int ok = check_one(cond, dir);
        pthread_mutex_lock(&cmu);
        if (k < nchecks && !strcmp(checks[k].cond, cond)) checks[k].ok = ok;
        pthread_mutex_unlock(&cmu);
        g_free(cond); g_free(dir);
    }
    pthread_mutex_lock(&cmu);
    checking = 0;
    checked_at = g_get_monotonic_time();
    pthread_mutex_unlock(&cmu);
    return NULL;
}

void actions_refresh(void)
{
    pthread_mutex_lock(&cmu);
    int go = !checking && nchecks && g_get_monotonic_time() - checked_at > 10 * G_USEC_PER_SEC;
    if (go) checking = 1;
    pthread_mutex_unlock(&cmu);
    if (!go) return;
    pthread_t th;
    if (pthread_create(&th, NULL, checker, NULL) == 0) pthread_detach(th);
    else { pthread_mutex_lock(&cmu); checking = 0; pthread_mutex_unlock(&cmu); }
}

static int checked(const char *cond)          /* not known yet: no */
{
    int ok = 0;
    pthread_mutex_lock(&cmu);
    for (int k = 0; k < nchecks; k++) if (!strcmp(checks[k].cond, cond)) { ok = checks[k].ok; break; }
    pthread_mutex_unlock(&cmu);
    return ok;
}

/* ---- reading them -------------------------------------------------------------- */

static int deps_ok(const Action *a, char **deps)
{
    for (int k = 0; deps && deps[k]; k++) {
        const char *d = g_strstrip(deps[k]);
        if (!d[0]) continue;
        int neg = d[0] == '!';
        if (neg) d++;
        char *p = in_dir(a->dir, d);
        int have = p[0] == '/' ? safe_access(p, F_OK) == 0 : ({ char *w = g_find_program_in_path(p); int h = w != NULL; g_free(w); h; });
        g_free(p);
        if (have == neg) return 0;
    }
    return 1;
}

static int disabled(char **off, const char *file)
{
    for (int k = 0; off && off[k]; k++) if (!strcmp(off[k], file)) return 1;
    return 0;
}

static void load_dir(const char *dir, char **off)
{
    GDir *d = g_dir_open(dir, 0, NULL);
    if (!d) return;
    const char *f;
    while ((f = g_dir_read_name(d))) {
        if (!g_str_has_suffix(f, ".nemo_action") || disabled(off, f)) continue;
        int dup = 0;                               /* the user's own copy wins over the system's */
        for (int k = 0; k < nacts; k++) if (!strcmp(acts[k].file, f)) dup = 1;
        if (dup) continue;
        char *path = g_build_filename(dir, f, NULL);
        GKeyFile *kf = g_key_file_new();
        const char *G = "Nemo Action";
        if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL) || !g_key_file_has_group(kf, G)) goto next;
        {                                          /* parts Atlas doesn't follow: kept in the record */
            static const char *known[] = {"Active", "Name", "Comment", "Exec", "Selection", "Dependencies", "Extensions",
                "Mimetypes", "Conditions", "Quote", "Separator", "UriScheme", "Files", "Locations", "Terminal",
                "Icon-Name", "Stock-Id", NULL};
            char **keys = g_key_file_get_keys(kf, G, NULL, NULL);
            for (int k = 0; keys && keys[k]; k++) {
                char *base = g_strdup(keys[k]), *br = strchr(base, '[');
                if (br) *br = 0;                   /* Name[fr] and the like */
                int ok = 0;
                for (int q = 0; known[q]; q++) if (!strcmp(base, known[q])) ok = 1;
                if (!ok) log_gap("a Nemo action", "%s has %s=, which Atlas doesn't follow", f, base);
                g_free(base);
            }
            g_strfreev(keys);
            char **cs = g_key_file_get_string_list(kf, G, "Conditions", NULL, NULL);
            for (int k = 0; cs && cs[k]; k++) {
                const char *c = g_strstrip(cs[k]);
                if (*c && strcmp(c, "desktop") && strcmp(c, "removable") && strncmp(c, "gsettings ", 10) &&
                    strncmp(c, "exec ", 5) && strncmp(c, "dbus ", 5))
                    log_gap("a Nemo action", "%s has the condition \"%s\", which Atlas doesn't know (the action never shows)", f, c);
            }
            g_strfreev(cs);
        }
        GError *e = NULL;
        gboolean active = g_key_file_get_boolean(kf, G, "Active", &e);
        if (e) { active = TRUE; g_clear_error(&e); }
        char *name = g_key_file_get_locale_string(kf, G, "Name", NULL, NULL), *exec = g_key_file_get_string(kf, G, "Exec", NULL),
             *sel = g_key_file_get_string(kf, G, "Selection", NULL);
        Action a = {0};
        a.file = g_strdup(f); a.dir = g_strdup(dir);
        char **deps = g_key_file_get_string_list(kf, G, "Dependencies", NULL, NULL);
        char **ext = g_key_file_get_string_list(kf, G, "Extensions", NULL, NULL), **mime = g_key_file_get_string_list(kf, G, "Mimetypes", NULL, NULL);
        char **cond = g_key_file_get_string_list(kf, G, "Conditions", NULL, NULL);
        int desktop = 0;
        for (int k = 0; cond && cond[k]; k++) if (!strcmp(g_strstrip(cond[k]), "desktop")) desktop = 1;
        if (!active || !name || !exec || !sel || (!ext && !mime) || !deps_ok(&a, deps)) {
            g_free(name); g_free(exec); g_free(sel); g_strfreev(deps); g_strfreev(ext); g_strfreev(mime); g_strfreev(cond);
            g_free(a.file); g_free(a.dir);
            goto next;
        }
        g_strfreev(deps);
        a.name = name; a.exec = exec; a.ext = ext; a.mime = mime; a.cond = cond;
        a.comment = g_key_file_get_locale_string(kf, G, "Comment", NULL, NULL);
        a.quote = g_key_file_get_string(kf, G, "Quote", NULL);
        a.sep = g_key_file_get_value(kf, G, "Separator", NULL);
        a.scheme = g_key_file_get_string(kf, G, "UriScheme", NULL);
        a.files = g_key_file_get_string_list(kf, G, "Files", NULL, NULL);
        a.locs = g_key_file_get_string_list(kf, G, "Locations", NULL, NULL);
        a.terminal = g_key_file_get_boolean(kf, G, "Terminal", NULL);
        a.desktop = desktop;
        g_strstrip(sel);
        if (!g_ascii_strcasecmp(sel, "s")) a.sel = SEL_S;
        else if (!g_ascii_strcasecmp(sel, "m")) a.sel = SEL_M;
        else if (!g_ascii_strcasecmp(sel, "any")) a.sel = SEL_ANY;
        else if (!g_ascii_strcasecmp(sel, "none")) a.sel = SEL_NONE;
        else if (!g_ascii_strcasecmp(sel, "notnone")) a.sel = SEL_NOTNONE;
        else { a.sel = SEL_NUM; a.selnum = atoi(sel); }
        g_free(sel);
        for (int k = 0; cond && cond[k]; k++)       /* the slow kinds go to the checker */
            if (!strncmp(cond[k], "exec ", 5) || !strncmp(cond[k], "dbus ", 5)) {
                int have = 0;
                for (int q = 0; q < nchecks; q++) if (!strcmp(checks[q].cond, cond[k]) && !strcmp(checks[q].dir, dir)) have = 1;
                if (!have) {
                    pthread_mutex_lock(&cmu);       /* the checker may be reading it */
                    checks = realloc(checks, (size_t)(nchecks + 1) * sizeof *checks);
                    checks[nchecks].cond = g_strdup(cond[k]); checks[nchecks].dir = g_strdup(dir); checks[nchecks].ok = 0;
                    nchecks++;
                    pthread_mutex_unlock(&cmu);
                }
            }
        acts = realloc(acts, (size_t)(nacts + 1) * sizeof *acts);
        acts[nacts++] = a;
    next:
        g_key_file_free(kf);
        g_free(path);
    }
    g_dir_close(d);
}

static int cmp_act(const void *a, const void *b) { return strcmp(((const Action *)a)->file, ((const Action *)b)->file); }

void actions_init(unsigned long xid)
{
    win_xid = xid;
    char **off = NULL;                            /* the ones switched off in Nemo's settings */
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *sc = src ? g_settings_schema_source_lookup(src, "org.nemo.plugins", TRUE) : NULL;
    if (sc && g_settings_schema_has_key(sc, "disabled-actions")) {
        GSettings *s = g_settings_new("org.nemo.plugins");
        off = g_settings_get_strv(s, "disabled-actions");
        g_object_unref(s);
    }
    if (sc) g_settings_schema_unref(sc);
    char *mine = g_build_filename(g_get_user_data_dir(), "nemo", "actions", NULL);
    load_dir(mine, off);
    g_free(mine);
    for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
        char *p = g_build_filename(*d, "nemo", "actions", NULL);
        load_dir(p, off);
        g_free(p);
    }
    g_strfreev(off);
    if (nacts) qsort(acts, (size_t)nacts, sizeof *acts, cmp_act);
    actions_refresh();
}

/* ---- which ones fit -------------------------------------------------------------- */

static int glob_list(char **pats, const char *path)   /* Files / Locations */
{
    if (!pats || !pats[0]) return 1;
    const char *base = strrchr(path, '/');
    base = base && base[1] ? base + 1 : path;
    int any_allowed = 0, allowed = 0;
    for (int k = 0; pats[k]; k++) {
        const char *p = g_strstrip(pats[k]);
        if (!p[0]) continue;
        int neg = p[0] == '!';
        if (neg) p++;
        char *pat = p[0] == '~' ? g_strconcat(g_get_home_dir(), p + 1, NULL) : g_strdup(p);
        int hit = g_pattern_match_simple(pat, pat[0] == '/' || pat[0] == '*' ? path : base);
        g_free(pat);
        if (neg && hit) return 0;                 /* forbidden wins */
        if (!neg) { any_allowed = 1; if (hit) allowed = 1; }
    }
    return !any_allowed || allowed;
}

static int file_fits(const Action *a, const char *path, int isdir)
{
    int ok = 0;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    for (int k = 0; a->ext && a->ext[k] && !ok; k++) {
        const char *e = g_strstrip(a->ext[k]);
        if (!e[0]) continue;
        if (!g_ascii_strcasecmp(e, "any")) ok = 1;
        else if (!g_ascii_strcasecmp(e, "dir")) ok = isdir;
        else if (!g_ascii_strcasecmp(e, "nodirs")) ok = !isdir;
        else if (!g_ascii_strcasecmp(e, "none")) ok = !isdir && !strchr(base, '.');
        else if (!isdir) {
            size_t bl = strlen(base), el = strlen(e);
            ok = bl > el && !g_ascii_strcasecmp(base + bl - el, e);
        }
    }
    if (!ok && a->mime && a->mime[0]) {
        char *ct = isdir ? g_strdup("inode/directory") : g_content_type_guess(path, NULL, 0, NULL);
        char *mt = ct ? g_content_type_get_mime_type(ct) : NULL;
        for (int k = 0; a->mime[k] && !ok && mt; k++) {
            const char *m = g_strstrip(a->mime[k]);
            size_t ml = strlen(m);
            if (ml > 2 && !strcmp(m + ml - 2, "/*")) ok = !strncmp(mt, m, ml - 1);
            else if (m[0]) { char *want = g_content_type_from_mime_type(m); ok = want && g_content_type_is_a(ct, want); g_free(want); }
        }
        g_free(ct); g_free(mt);
    }
    return ok && glob_list(a->files, path);
}

static char *scheme_of(const char *path)           /* a gvfs path says what it's reached by */
{
    const char *g = strstr(path, "/gvfs/");
    if (g) { g += 6; const char *c = strchr(g, ':'); if (c) return g_strndup(g, (gsize)(c - g)); }
    return g_strdup("file");
}

static int removable(const char *path)
{
    if (!slow_ok(path)) return 0;                 /* a network drive: not removable, and not to be waited on */
    GFile *f = g_file_new_for_path(path);
    GMount *m = g_file_find_enclosing_mount(f, NULL, NULL);
    int r = 0;
    if (m) {
        GDrive *d = g_mount_get_drive(m);
        if (d) { r = g_drive_is_removable(d) || g_drive_is_media_removable(d); g_object_unref(d); }
        g_object_unref(m);
    }
    g_object_unref(f);
    return r;
}

static int gsettings_ok(const char *cond)          /* gsettings <schema> <key> [<type> <eq|ne|gt|lt> <value>] */
{
    char **w = g_strsplit_set(cond, " ", 0), *v[8] = {0};
    int n = 0, ok = 0;
    for (int k = 0; w[k] && n < 8; k++) if (w[k][0]) v[n++] = w[k];
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *sc = n >= 3 && src ? g_settings_schema_source_lookup(src, v[1], TRUE) : NULL;
    if (sc && g_settings_schema_has_key(sc, v[2])) {
        GSettings *s = g_settings_new(v[1]);
        GVariant *have = g_settings_get_value(s, v[2]);
        if (n == 3) ok = g_variant_is_of_type(have, G_VARIANT_TYPE_BOOLEAN) && g_variant_get_boolean(have);
        else if (n >= 6 && g_variant_type_string_is_valid(v[3])) {
            GVariantType *t = g_variant_type_new(v[3]);
            GVariant *want = g_variant_parse(t, v[5], NULL, NULL, NULL);
            if (want && g_variant_is_of_type(have, t)) {
                int c = g_variant_classify(have) == G_VARIANT_CLASS_STRING ? strcmp(g_variant_get_string(have, NULL), g_variant_get_string(want, NULL))
                                                                            : g_variant_compare(have, want);
                ok = !strcmp(v[4], "eq") ? c == 0 : !strcmp(v[4], "ne") ? c != 0 : !strcmp(v[4], "gt") ? c > 0 : !strcmp(v[4], "lt") ? c < 0 : 0;
            }
            if (want) g_variant_unref(want);
            g_variant_type_free(t);
        }
        g_variant_unref(have);
        g_object_unref(s);
    }
    if (sc) g_settings_schema_unref(sc);
    g_strfreev(w);
    return ok;
}

int actions_match(char *const *paths, const int *isdir, int n, const char *parent, int *idx, int max)
{
    int got = 0;
    for (int k = 0; k < nacts && got < max; k++) {
        const Action *a = &acts[k];
        if (a->desktop && !on_desktop) continue;   /* the desktop's own: only there */
        int s = a->sel;
        if ((s == SEL_S && n != 1) || (s == SEL_M && n < 2) || (s == SEL_NONE && n) || (s == SEL_NOTNONE && !n) ||
            (s == SEL_NUM && n != a->selnum)) continue;
        int fits = 1;
        for (int q = 0; q < n && fits; q++) fits = file_fits(a, paths[q], isdir[q]);
        if (!fits || !glob_list(a->locs, parent)) continue;
        if (a->scheme) { char *sc = scheme_of(parent); fits = !g_ascii_strcasecmp(sc, a->scheme); g_free(sc); if (!fits) continue; }
        for (int c = 0; a->cond && a->cond[c] && fits; c++) {
            const char *cd = a->cond[c];
            if (!cd[0] || !strcmp(cd, "desktop")) continue;
            if (!strcmp(cd, "removable")) fits = removable(n ? paths[0] : parent);
            else if (!strncmp(cd, "gsettings ", 10)) fits = gsettings_ok(cd);
            else if (!strncmp(cd, "exec ", 5) || !strncmp(cd, "dbus ", 5)) fits = checked(cd);
            else fits = 0;                         /* a kind not known here */
        }
        if (fits) idx[got++] = k;
    }
    return got;
}

/* ---- filling in the %s --------------------------------------------------------- */

/* q: how the text around it is quoted (0 not, '\'' or '"'): a path goes in so the
 * shell reads it back as itself */
static void put(GString *g, const char *s, int q)
{
    if (q < 0) { g_string_append(g, s); return; }        /* plain text: a label */
    if (q == '\'') { for (; *s; s++) if (*s == '\'') g_string_append(g, "'\\''"); else g_string_append_c(g, *s); return; }
    if (q == '"') { for (; *s; s++) { if (strchr("\"\\$`", *s)) g_string_append_c(g, '\\'); g_string_append_c(g, *s); } return; }
    char *x = g_shell_quote(s);
    g_string_append(g, x);
    g_free(x);
}

static char *display(const char *path)
{
    const char *b = strrchr(path, '/');
    b = b && b[1] ? b + 1 : path;
    char *d = g_filename_display_name(b);
    return d;
}

static char *device_of(const char *path)
{
    if (!slow_ok(path)) return g_strdup("");
    GUnixMountEntry *m = g_unix_mount_for(path, NULL);
    char *d = g_strdup(m ? g_unix_mount_get_device_path(m) : "");
    if (m) g_unix_mount_free(m);
    return d;
}

/* Exec="sh -c '... %F ...'": the shell reads that word a second time, so a value going into
 * it is quoted for that shell too, for where it falls there (outside quotes, in '...' or in
 * "..."). Otherwise a file called $(something) would run something.
 *
 * Two levels are followed as the line is filled in: the outer one, how g_shell_parse_argv
 * splits the line into words (q), and the inner one, how the shell given -c reads its
 * script word (iq). script_word: which word that is; -1 none, -2 can't tell (all, the careful way). */
static int script_word = -1;

static int is_shell(const char *arg)
{
    const char *b = strrchr(arg, '/');
    b = b ? b + 1 : arg;
    static const char *shells[] = {"sh", "bash", "dash", "zsh", "ksh", "mksh", "fish", "busybox", NULL};
    for (int k = 0; shells[k]; k++) if (!strcmp(b, shells[k])) return 1;
    return 0;
}

/* the word a shell runs as its script ("sh -c SCRIPT", "env bash -lc SCRIPT", "xterm -e sh -c SCRIPT") */
static int find_script_word(const char *exec)
{
    char **v = NULL;
    if (!g_shell_parse_argv(exec, NULL, &v, NULL)) return -2;
    int r = -1, sh = 0;
    for (int k = 0; v[k] && r < 0; k++) {
        if (is_shell(v[k])) sh = 1;
        else if (sh && v[k][0] == '-' && v[k][1] != '-' && strchr(v[k], 'c')) r = v[k + 1] ? k + 1 : -1;
    }
    g_strfreev(v);
    return r;
}

typedef struct {
    int q;                    /* outer: 0, '\'' or '"' */
    int word, inword;         /* which word (as g_shell_parse_argv counts them), and whether it's begun */
    int iq, iesc;             /* inner, in the script word: its quoting, and a backslash waiting for the next character */
} Fill;

static int in_script(const Fill *f) { return script_word == -2 || (script_word >= 0 && f->word == script_word); }

static void inner_char(Fill *f, char d)       /* d: a character of the word, as the outer level leaves it */
{
    if (!in_script(f)) return;
    if (f->iesc) { f->iesc = 0; return; }
    if (d == '\\' && f->iq != '\'') f->iesc = 1;
    else if (f->iq == 0 && (d == '\'' || d == '"')) f->iq = d;
    else if (f->iq && d == f->iq) f->iq = 0;
}

/* one or two characters of the line itself, followed at both levels; how many were used */
static int line_chars(Fill *f, GString *g, const char *s)
{
    char c = s[0];
    if (f->q == 0) {
        if (c == ' ' || c == '\t' || c == '\n') {
            if (f->inword) { f->word++; f->inword = 0; }
            f->iq = f->iesc = 0;
            g_string_append_c(g, c);
            return 1;
        }
        f->inword = 1;
        if (c == '\\' && s[1]) { g_string_append_len(g, s, 2); if (s[1] != '\n') inner_char(f, s[1]); return 2; }
        if (c == '\'' || c == '"') { f->q = c; g_string_append_c(g, c); return 1; }
        g_string_append_c(g, c); inner_char(f, c);
        return 1;
    }
    if (c == f->q) { f->q = 0; g_string_append_c(g, c); return 1; }
    if (f->q == '"' && c == '\\' && s[1]) {      /* escaped, so not a %-code; the outer level drops the \ before these */
        g_string_append_len(g, s, 2);
        if (!strchr("\"\\$`\n", s[1])) inner_char(f, '\\');
        if (s[1] != '\n') inner_char(f, s[1]);
        return 2;
    }
    g_string_append_c(g, c); inner_char(f, c);
    return 1;
}

/* a value (a path, a name...) where the line has got to. how: the outer quoting it goes in
 * (-1: plain text, a label). 0 done, -1 it can't go there safely */
static int put_value(Fill *f, GString *g, const char *v, int how)
{
    if (how < 0) { g_string_append(g, v); return 0; }
    if (f->q == 0) f->inword = 1;
    if (!in_script(f)) { put(g, v, how); return 0; }
    if (f->iesc) return -1;                       /* "\%f": a backslash in the script would take the value's first character */
    GString *x = g_string_new(NULL);
    if (f->iq == '"') { for (const char *s = v; *s; s++) { if (strchr("\"\\$`", *s)) g_string_append_c(x, '\\'); g_string_append_c(x, *s); } }
    else {
        char *sq = g_shell_quote(v);              /* '...', each ' as '\'' */
        if (f->iq == '\'') g_string_append_c(x, '\'');   /* out of the script's own '...' and back in */
        g_string_append(x, sq);
        if (f->iq == '\'') g_string_append_c(x, '\'');
        g_free(sq);
    }
    put(g, x->str, how);
    g_string_free(x, TRUE);
    return 0;
}

/* the line with its %-codes filled in; NULL if a value can't go where it's asked for safely */
static char *expand(const Action *a, const char *src, char *const *paths, int n, const char *parent, int label)
{
    GString *g = g_string_new(NULL);
    Fill f = {0};
    const char *sep = a->sep && a->sep[0] ? a->sep : " ";
    int wrap = !label && a->quote && a->quote[0];  /* Quote=: each one in quotes of its own */
    int bad = 0;
    for (const char *s = src; *s && !bad;) {
        if (*s != '%' || !s[1]) {
            if (label) g_string_append_c(g, *s++);
            else s += line_chars(&f, g, s);
            continue;
        }
        char t = s[1];
        s += 2;
        int how = label ? -1 : f.q ? f.q : wrap ? '"' : 0;   /* Quote= adds quotes only where there are none */
        int wrapped = wrap && !f.q;
        if (t == '%') { g_string_append_c(g, '%'); if (!label) { if (!f.q) f.inword = 1; inner_char(&f, '%'); } continue; }
        if (t == 'U' || t == 'F') {
            for (int k = 0; k < n && !bad; k++) {
                if (k) { if (label) g_string_append(g, sep); else for (const char *p = sep; *p;) p += line_chars(&f, g, p); }
                how = label ? -1 : f.q ? f.q : wrap ? '"' : 0;
                wrapped = wrap && !f.q;
                char *u = t == 'U' ? g_filename_to_uri(paths[k], NULL, NULL) : g_strdup(paths[k]);
                if (wrapped) g_string_append_c(g, '"');
                bad = put_value(&f, g, u ? u : paths[k], how);
                if (wrapped) g_string_append_c(g, '"');
                g_free(u);
            }
            continue;
        }
        char *v = NULL;
        const char *first = n ? paths[0] : parent;
        switch (t) {
        case 'P': v = g_strdup(parent); break;
        case 'p': v = display(parent); break;
        case 'f': case 'N': v = display(first); break;
        case 'e': { v = display(first); char *dot = strrchr(v, '.'); if (dot && dot != v) *dot = 0; break; }
        case 'D': v = device_of(first); break;
        case 'X': v = g_strdup_printf("%lu", win_xid); break;
        default:
            g_string_append_c(g, '%');
            if (label) g_string_append_c(g, t);
            else { if (!f.q) f.inword = 1; inner_char(&f, '%'); s--; }    /* not a code: the next character is the line's own */
            continue;
        }
        if (t == 'X') { g_string_append(g, v); if (!label) { if (!f.q) f.inword = 1; for (const char *p = v; *p; p++) inner_char(&f, *p); } }
        else {
            if (wrapped) g_string_append_c(g, '"');
            bad = put_value(&f, g, v, how);
            if (wrapped) g_string_append_c(g, '"');
        }
        g_free(v);
    }
    if (bad) { g_string_free(g, TRUE); return NULL; }
    return g_string_free(g, FALSE);
}

void actions_label(int k, char *const *paths, int n, const char *parent, char *out, size_t len)
{
    if (k < 0 || k >= nacts) { snprintf(out, len, "?"); return; }
    char *e = expand(&acts[k], acts[k].name, paths, n, parent, 1);
    size_t o = 0;
    for (const char *s = e; *s && o + 1 < len; s++) {   /* "_" marks a menu key in Nemo: not shown */
        if (*s == '_') { if (s[1] == '_') out[o++] = *s++; continue; }
        out[o++] = *s;
    }
    out[o] = 0;
    g_free(e);
}

/* the desktop's own settings: Orrery's in an Orrery session, else Cinnamon's */
static const char *desktop_schema(const char *rest)
{
    static char buf[2][128]; static int t;
    const char *d = getenv("XDG_CURRENT_DESKTOP");
    t ^= 1;
    snprintf(buf[t], sizeof buf[t], "%s.%s", d && strstr(d, "Orrery") ? "org.orrery" : "org.cinnamon", rest);
    return buf[t];
}

/* How each terminal is told "run this program with these arguments, as they are".
 * Many take -e and hand what follows to a shell again (gnome-terminal's old -e,
 * Debian's x-terminal-emulator and xterm with a single word, xfce4-terminal,
 * lxterminal), which would undo the quoting of names (SR-45); these forms don't. */
static const struct { const char *name, *a1, *a2; int one_word_shell; } term_forms[] = {
    {"gnome-terminal", "--", NULL, 0}, {"kgx", "--", NULL, 0}, {"gnome-console", "--", NULL, 0}, {"ptyxis", "--", NULL, 0},
    {"mate-terminal", "-x", NULL, 0}, {"xfce4-terminal", "-x", NULL, 0}, {"terminator", "-x", NULL, 0}, {"tilix", "-x", NULL, 0},
    {"wezterm", "start", "--", 0}, {"kitty", NULL, NULL, 0}, {"foot", NULL, NULL, 0},
    /* -e and the words after it, as they are: but one word alone may go to a shell */
    {"x-terminal-emulator", "-e", NULL, 1}, {"xterm", "-e", NULL, 1}, {"uxterm", "-e", NULL, 1}, {"konsole", "-e", NULL, 1},
    {"urxvt", "-e", NULL, 1}, {"urxvtc", "-e", NULL, 1}, {"rxvt", "-e", NULL, 1}, {"st", "-e", NULL, 1},
    {"alacritty", "-e", NULL, 1}, {"cool-retro-term", "-e", NULL, 1},
};

static int term_form(const char *exec)
{
    const char *b = strrchr(exec, '/');
    b = b ? b + 1 : exec;
    for (size_t k = 0; k < sizeof term_forms / sizeof *term_forms; k++) if (!strcmp(b, term_forms[k].name)) return (int)k;
    return -1;
}

/* the terminal exec (told how by arg, the desktop's setting) running inner as it is */
char **actions_terminal_wrap(const char *exec, const char *arg, char *const *inner)
{
    int f = term_form(exec);
    if (f < 0) {                                  /* a link to one (by another name): go by what it really is */
        char *found = strchr(exec, '/') ? g_strdup(exec) : g_find_program_in_path(exec), real[PATH_MAX];
        if (found && realpath(found, real)) {
            size_t l = strlen(real);
            /* Debian's wrappers (gnome-terminal.wrapper and the like) take x-terminal-emulator's -e */
            f = l > 8 && !strcmp(real + l - 8, ".wrapper") ? term_form("x-terminal-emulator") : term_form(real);
        }
        g_free(found);
    }
    GPtrArray *v = g_ptr_array_new();
    g_ptr_array_add(v, g_strdup(exec));
    int ninner = 0;
    while (inner[ninner]) ninner++;
    if (f >= 0) {
        if (term_forms[f].a1) g_ptr_array_add(v, g_strdup(term_forms[f].a1));
        if (term_forms[f].a2) g_ptr_array_add(v, g_strdup(term_forms[f].a2));
        if (term_forms[f].one_word_shell && ninner == 1) { g_ptr_array_add(v, g_strdup("env")); g_ptr_array_add(v, g_strdup("--")); }
        for (int k = 0; k < ninner; k++) g_ptr_array_add(v, g_strdup(inner[k]));
    } else if (arg && arg[0]) {
        /* a terminal not known: its option, and the command as one word quoted for a shell.
           Read again by a shell or split as one would, it comes back as it is; a terminal
           that wanted separate words just can't start it (nothing else is run) */
        g_ptr_array_add(v, g_strdup(arg));
        GString *line = g_string_new(NULL);
        for (int k = 0; k < ninner; k++) {
            char *q = g_shell_quote(inner[k]);
            if (k) g_string_append_c(line, ' ');
            g_string_append(line, q);
            g_free(q);
        }
        g_ptr_array_add(v, g_string_free(line, FALSE));
    } else for (int k = 0; k < ninner; k++) g_ptr_array_add(v, g_strdup(inner[k]));   /* it takes the words themselves */
    g_ptr_array_add(v, NULL);
    return (char **)g_ptr_array_free(v, FALSE);
}

char **actions_terminal_argv(char *const *inner)    /* the desktop's terminal running this */
{
    char *exec = NULL, *arg = NULL;
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    const char *schemas[] = {desktop_schema("desktop.default-applications.terminal"), "org.gnome.desktop.default-applications.terminal"};
    for (int k = 0; k < 2 && !exec && src; k++) {
        GSettingsSchema *sc = g_settings_schema_source_lookup(src, schemas[k], TRUE);
        if (!sc) continue;
        GSettings *s = g_settings_new(schemas[k]);
        exec = g_settings_get_string(s, "exec");
        if (g_settings_schema_has_key(sc, "exec-arg")) arg = g_settings_get_string(s, "exec-arg");
        char *f = exec && exec[0] ? g_find_program_in_path(exec) : NULL;
        if (!f) { g_free(exec); exec = NULL; g_free(arg); arg = NULL; }   /* not installed: the next, or the system's */
        g_free(f);
        g_object_unref(s);
        g_settings_schema_unref(sc);
    }
    if (!exec) { exec = g_strdup("x-terminal-emulator"); g_free(arg); arg = g_strdup("-e"); }
    char **r = actions_terminal_wrap(exec, arg, inner);
    g_free(exec); g_free(arg);
    return r;
}

int actions_run(int k, char *const *paths, int n, const char *parent, char *msg, size_t len)
{
    if (k < 0 || k >= nacts) return -1;
    const Action *a = &acts[k];
    char label[256];
    actions_label(k, paths, n, parent, label, sizeof label);
    const char *ex = a->exec;
    size_t el = strlen(ex);
    int local = el >= 2 && ex[0] == '<' && ex[el - 1] == '>';   /* <prog args>: prog is in the action's folder */
    char *body = local ? g_strndup(ex + 1, el - 2) : g_strdup(ex);
    script_word = find_script_word(body);
    char *cmd = expand(a, body, paths, n, parent, 0), **argv = NULL;
    script_word = -1;
    GError *err = NULL;
    int r = -1;
    if (!cmd) err = g_error_new_literal(G_SHELL_ERROR, G_SHELL_ERROR_FAILED, "a file name can't be put safely where its command line asks");
    else if (g_shell_parse_argv(cmd, NULL, &argv, &err)) {
        if (local && argv[0][0] != '/') { char *p = g_build_filename(a->dir, argv[0], NULL); g_free(argv[0]); argv[0] = p; }
        char **run = argv;
        if (a->terminal) run = actions_terminal_argv(argv);
        if (g_spawn_async(parent, run, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &err)) {
            snprintf(msg, len, "Running \u201c%s\u201d", label);
            r = 0;
        }
        if (run != argv) g_strfreev(run);
    }
    if (r) snprintf(msg, len, "%s didn't start: %s", label, err ? err->message : "?");
    if (err) g_error_free(err);
    g_strfreev(argv); g_free(cmd); g_free(body);
    return r;
}

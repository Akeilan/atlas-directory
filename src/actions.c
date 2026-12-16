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

/* Exec="sh -c '... %F ...'": the shell reads what's in its quotes a second time, so a name there
 * is quoted for it too. Otherwise a file called $(something) would run something. */
static int inner_shell;

static int runs_shell(const char *exec)
{
    char **v = NULL;
    if (!g_shell_parse_argv(exec, NULL, &v, NULL)) return 1;   /* can't tell: the careful way */
    const char *b = strrchr(v[0], '/');
    b = b ? b + 1 : v[0];
    int sh = 0, c = 0;
    static const char *shells[] = {"sh", "bash", "dash", "zsh", "ksh", "mksh", "fish", "busybox", NULL};
    for (int k = 0; shells[k]; k++) if (!strcmp(b, shells[k])) sh = 1;
    if (!strcmp(b, "env") || !strcmp(b, "pkexec") || !strcmp(b, "sudo")) sh = 1;   /* "env bash -c ..." and the like */
    for (int k = 1; v[k]; k++) if (v[k][0] == '-' && v[k][1] != '-' && strchr(v[k], 'c')) c = 1;
    g_strfreev(v);
    return sh && c;
}

static void put_value(GString *g, const char *s, int how, int quoted)
{
    if (quoted && inner_shell && how >= 0) {
        char *x = g_shell_quote(s);
        put(g, x, how);
        g_free(x);
    } else put(g, s, how);
}

static char *expand(const Action *a, const char *src, char *const *paths, int n, const char *parent, int label)
{
    GString *g = g_string_new(NULL);
    int q = 0;                                    /* the quoting we're in */
    const char *sep = a->sep && a->sep[0] ? a->sep : " ";
    int wrap = !label && a->quote && a->quote[0];  /* Quote=: each one in quotes of its own */
    for (const char *s = src; *s; s++) {
        if (!label) {
            if (q == 0 && (*s == '\'' || *s == '"')) q = *s;
            else if (q && *s == q) q = 0;
            else if (q == '"' && *s == '\\' && s[1]) { g_string_append_c(g, *s++); g_string_append_c(g, *s); continue; }
        }
        if (*s != '%' || !s[1]) { g_string_append_c(g, *s); continue; }
        char t = *++s;
        int how = label ? -1 : wrap ? '"' : q;
        if (t == '%') { g_string_append_c(g, '%'); continue; }
        if (t == 'U' || t == 'F') {
            for (int k = 0; k < n; k++) {
                if (k) g_string_append(g, sep);
                char *u = t == 'U' ? g_filename_to_uri(paths[k], NULL, NULL) : g_strdup(paths[k]);
                if (wrap && !q) g_string_append_c(g, '"');
                put_value(g, u ? u : paths[k], how, q != 0);
                if (wrap && !q) g_string_append_c(g, '"');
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
        default:  g_string_append_c(g, '%'); g_string_append_c(g, t); continue;
        }
        if (wrap && !q && t != 'X') g_string_append_c(g, '"');
        put_value(g, v, t == 'X' ? -1 : how, q != 0);
        if (wrap && !q && t != 'X') g_string_append_c(g, '"');
        g_free(v);
    }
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

static char **terminal_argv(char **inner)          /* the desktop's terminal running this */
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
        if (exec && !exec[0]) { g_free(exec); exec = NULL; }
        g_object_unref(s);
        g_settings_schema_unref(sc);
    }
    if (!exec) { exec = g_strdup("x-terminal-emulator"); g_free(arg); arg = g_strdup("-e"); }
    GPtrArray *v = g_ptr_array_new();
    g_ptr_array_add(v, exec);
    if (arg && arg[0]) g_ptr_array_add(v, arg); else g_free(arg);
    for (int k = 0; inner[k]; k++) g_ptr_array_add(v, g_strdup(inner[k]));
    g_ptr_array_add(v, NULL);
    return (char **)g_ptr_array_free(v, FALSE);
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
    inner_shell = runs_shell(body);
    char *cmd = expand(a, body, paths, n, parent, 0), **argv = NULL;
    inner_shell = 0;
    GError *err = NULL;
    int r = -1;
    if (g_shell_parse_argv(cmd, NULL, &argv, &err)) {
        if (local && argv[0][0] != '/') { char *p = g_build_filename(a->dir, argv[0], NULL); g_free(argv[0]); argv[0] = p; }
        char **run = argv;
        if (a->terminal) run = terminal_argv(argv);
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

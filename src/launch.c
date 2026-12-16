/* Atlas: Recent (the files opened lately), and opening things: launchers,
 * programs and scripts, other windows, a terminal. Split from main.c. */
#define _GNU_SOURCE
#include "app.h"

/* ---- Recent: the desktop's own list of files opened lately (what Nemo's Recent
 * and every GTK app read and write), ~/.local/share/recently-used.xbel ---- */
static char *recent_file(void) { return g_build_filename(g_get_user_data_dir(), "recently-used.xbel", NULL); }

void recent_add(const char *path)          /* a file Atlas opened goes on the list */
{
    char *xb = recent_file(), *uri = g_filename_to_uri(path, NULL, NULL);
    if (uri) {
        GBookmarkFile *bf = g_bookmark_file_new();
        g_bookmark_file_load_from_file(bf, xb, NULL);    /* none yet: a new list */
        char *ct = g_content_type_guess(path, NULL, 0, NULL), *mt = ct ? g_content_type_get_mime_type(ct) : NULL;
        g_bookmark_file_set_mime_type(bf, uri, mt ? mt : "application/octet-stream");
        g_bookmark_file_add_application(bf, uri, "Atlas", "atlas %u");
        GDateTime *t = g_date_time_new_now_utc();
        g_bookmark_file_set_visited_date_time(bf, uri, t);
        g_date_time_unref(t);
        g_bookmark_file_to_file(bf, xb, NULL);
        g_bookmark_file_free(bf);
        g_free(ct); g_free(mt);
    }
    g_free(uri); g_free(xb);
}

uint32_t find_any(const char *path)       /* a file or a folder, if it's on the map */
{
    uint32_t d = tree_find(&tree, path);
    if (d != NONE) return d;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/');
    if (!sl || !sl[1]) return NONE;
    *sl = 0;
    uint32_t p = tree_find(&tree, dir[0] ? dir : "/");
    if (p == NONE) return NONE;
    for (uint32_t c = tree.n[p].first; c != NONE; c = tree.n[c].next)
        if (!strcmp(tree_name(&tree, c), sl + 1)) return c;
    return NONE;
}

typedef struct { uint32_t id; gint64 when; } RecentHit;
static int cmp_recent(const void *a, const void *b)
{
    gint64 x = ((const RecentHit *)a)->when, y = ((const RecentHit *)b)->when;
    return x < y ? 1 : x > y ? -1 : 0;           /* newest first */
}

void show_recent(void)
{
    char *xb = recent_file();
    GBookmarkFile *bf = g_bookmark_file_new();
    gsize n = 0;
    char **uris = g_bookmark_file_load_from_file(bf, xb, NULL) ? g_bookmark_file_get_uris(bf, &n) : NULL;
    RecentHit *hit = calloc(n + 1, sizeof *hit);
    uint32_t nh = 0;
    recent_away = 0;
    for (gsize k = 0; k < n; k++) {
        char *path = g_str_has_prefix(uris[k], "file://") ? g_filename_from_uri(uris[k], NULL, NULL) : NULL;
        uint32_t i = path ? find_any(path) : NONE;
        if (i != NONE && tree_alive(&tree, i) && !top(i)) {
            GDateTime *v = g_bookmark_file_get_visited_date_time(bf, uris[k], NULL),
                      *m = g_bookmark_file_get_modified_date_time(bf, uris[k], NULL);
            gint64 tv = v ? g_date_time_to_unix(v) : 0, tm = m ? g_date_time_to_unix(m) : 0;
            hit[nh].id = i; hit[nh].when = tv > tm ? tv : tm; nh++;
        } else if (path && safe_access(path, F_OK) == 0) recent_away++;   /* still there, outside what's mapped */
        g_free(path);
    }
    g_strfreev(uris);
    g_bookmark_file_free(bf);
    g_free(xb);
    qsort(hit, nh, sizeof *hit, cmp_recent);
    clear_search();
    nresults = 0;
    for (uint32_t k = 0; k < nh && nresults < 200; k++) results[nresults++] = hit[k].id;
    free(hit);
    total_matches = nresults;
    nshown_scope = 0;
    recent_on = 1;
    trash_on = 0;
    relayout_soon();
    if (nresults) pending_fly = SEARCH_BASE;
    else say("Nothing on the Recent list yet (it fills as files are opened)");
}

void spawn(char *const argv[])
{
    ow_spawn(argv);
}

/* ---- launchers (.desktop files) and programs: run, as Nemo does, after asking when it should ---- */

/* drives where every file looks runnable (FAT, exFAT, NTFS, most USB sticks): there the mark means nothing */
static int marks_all_runnable(const char *path)
{
    struct statfs sf;
    if (!slow_ok(path) || statfs(path, &sf)) return 1;
    unsigned long t = (unsigned long)sf.f_type;
    return t == 0x4d44 || t == 0x2011BAB0 || t == 0x5346544e || t == 0x7366746e || t == 0x65735546;
}

int launcher_trusted(const char *path)   /* marked runnable (and not marked untrusted by Nemo), as Nemo does */
{
    struct stat st;
    if (safe_stat(path, &st) || !(st.st_mode & S_IXUSR)) return 0;
    GFile *f = g_file_new_for_path(path);
    GFileInfo *fi = g_file_query_info(f, "metadata::trusted", G_FILE_QUERY_INFO_NONE, NULL, NULL);
    int ok = !marks_all_runnable(path);            /* on such a drive only "Allow launching" counts */
    if (fi && g_file_info_has_attribute(fi, "metadata::trusted"))
        ok = !g_strcmp0(g_file_info_get_attribute_string(fi, "metadata::trusted"), "true");
    if (fi) g_object_unref(fi);
    g_object_unref(f);
    return ok;
}

void launcher_trust(const char *path)
{
    struct stat st;
    if (!safe_stat(path, &st)) chmod(path, st.st_mode | S_IXUSR);
    GFile *f = g_file_new_for_path(path);
    g_file_set_attribute_string(f, "metadata::trusted", "true", G_FILE_QUERY_INFO_NONE, NULL, NULL);
    g_object_unref(f);
}

static int is_launcher_path(const char *path) { const char *d = strrchr(path, '.'); return d && !strcmp(d, ".desktop"); }

void launch_desktop_file(const char *path)
{
    GDesktopAppInfo *ai = g_desktop_app_info_new_from_filename(path);
    if (!ai) { sayf("%s isn't a launcher that can be read", strrchr(path, '/') + 1); return; }
    GError *err = NULL;
    if (!g_app_info_launch(G_APP_INFO(ai), NULL, NULL, &err)) { sayf("Couldn't start it: %s", err->message); g_error_free(err); }
    else sayf("Starting %s…", g_app_info_get_display_name(G_APP_INFO(ai)));
    g_object_unref(ai);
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

static char *term_exec(char **arg)                 /* the desktop's terminal, and how it's told what to run */
{
    const char *schemas[] = {desktop_schema("desktop.default-applications.terminal"), "org.gnome.desktop.default-applications.terminal"};
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    *arg = NULL;
    for (int k = 0; k < 2 && src; k++) {
        GSettingsSchema *sc = g_settings_schema_source_lookup(src, schemas[k], TRUE);
        if (!sc) continue;
        GSettings *gs = g_settings_new(schemas[k]);
        char *t = g_settings_get_string(gs, "exec");
        *arg = g_settings_schema_has_key(sc, "exec-arg") ? g_settings_get_string(gs, "exec-arg") : NULL;
        g_object_unref(gs);
        g_settings_schema_unref(sc);
        char *f = t && *t ? g_find_program_in_path(t) : NULL;
        if (f) { g_free(f); return t; }
        g_free(t); g_free(*arg); *arg = NULL;
    }
    *arg = g_strdup("-e");
    return g_strdup("x-terminal-emulator");
}

void run_program(const char *path, int in_term)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/');
    if (sl && sl != dir) *sl = 0;
    char *targ = NULL, *term = in_term ? term_exec(&targ) : NULL;
    char *argv[5];
    int n = 0;
    if (term) { argv[n++] = term; if (targ && *targ) argv[n++] = targ; }
    argv[n++] = (char *)path; argv[n] = NULL;
    GError *err = NULL;
    if (!g_spawn_async(dir, argv, NULL, (in_term ? G_SPAWN_SEARCH_PATH : 0) | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, NULL, &err)) {
        sayf("Couldn't run it: %s", err->message);
        g_error_free(err);
    } else sayf("Running %s%s", strrchr(path, '/') + 1, in_term ? " in a terminal" : "");
    g_free(term); g_free(targ);
}

static int is_script(const char *path)            /* runnable text (a script), not a built program */
{
    char head[2] = {0};
    if (!slow_ok(path)) return 0;                 /* a network drive that isn't answering */
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t r = read(fd, head, 2);
    close(fd);
    if (r == 2 && head[0] == '#' && head[1] == '!') return 1;
    char *ct = g_content_type_guess(path, NULL, 0, NULL);
    int text = ct && g_content_type_is_a(ct, "text/plain");
    g_free(ct);
    return text;
}

static char *nemo_pref(const char *key)            /* Nemo's own setting, if it's there */
{
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *sc = src ? g_settings_schema_source_lookup(src, "org.nemo.preferences", TRUE) : NULL;
    if (!sc) return NULL;
    char *v = NULL;
    if (g_settings_schema_has_key(sc, key)) { GSettings *g = g_settings_new("org.nemo.preferences"); v = g_settings_get_string(g, key); g_object_unref(g); }
    g_settings_schema_unref(sc);
    return v;
}

/* 1: it was a launcher or a program, and is taken care of */
static int open_runnable(uint32_t i, const char *path)
{
    if (tree.n[i].kind == K_DIR || tree.n[i].inarch) return 0;
    if (is_launcher_path(path)) {
        if (launcher_trusted(path)) launch_desktop_file(path);
        else { snprintf(confirm_path, sizeof confirm_path, "%s", path); confirm = Q_LAUNCH; }
        return 1;
    }
    struct stat st;
    if (safe_stat(path, &st) || !S_ISREG(st.st_mode) || !(st.st_mode & S_IXUSR)) return 0;
    if (!is_script(path)) {                         /* a built program (or an AppImage): it runs */
        char *ct = g_content_type_guess(path, NULL, 0, NULL);
        int prog = ct && (g_content_type_is_a(ct, "application/x-executable") || g_content_type_is_a(ct, "application/x-sharedlib") ||
                          g_content_type_is_a(ct, "application/vnd.appimage") || g_content_type_is_a(ct, "application/x-iso9660-appimage"));
        g_free(ct);
        if (!prog) return 0;
        run_program(path, 0);
        return 1;
    }
    char *how = nemo_pref("executable-text-activation");
    int r = 1;
    if (how && !strcmp(how, "launch")) run_program(path, 0);
    else if (how && !strcmp(how, "display")) r = 0;
    else { snprintf(confirm_path, sizeof confirm_path, "%s", path); confirm = Q_RUN; }
    g_free(how);
    return r;
}

/* a file opens in its usual app; a folder opens here */
void open_node(uint32_t i)
{
    char path[PATH_MAX];
    if (i == NONE || i >= tree.count || tree_path(&tree, i, path, sizeof path)) return;
    if (tree.n[i].kind == K_DIR) { fly_to_node(i); return; }
    if (is_archive(i)) { arch_open(i, 0); return; }   /* opens in place, like a folder */
    struct stat st;
    if (tree.n[i].kind == K_LINK && !safe_stat(path, &st) && S_ISDIR(st.st_mode)) {   /* a link to a folder: go there */
        char real[PATH_MAX];
        if (safe_realpath(path, real)) { go_path(real); return; }
    }
    if (open_runnable(i, path)) return;
    char *argv[] = {"xdg-open", path, NULL};
    spawn(argv);
    recent_add(path);
}

void show_as_text(const char *path)          /* a script: what's in it, in the usual text editor */
{
    GAppInfo *ai = g_app_info_get_default_for_type("text/plain", FALSE);
    GList *l = g_list_prepend(NULL, g_file_new_for_path(path));
    GError *err = NULL;
    if (!ai || !g_app_info_launch(ai, l, NULL, &err)) { sayf("No program to show text with%s%s", err ? ": " : "", err ? err->message : ""); if (err) g_error_free(err); }
    else recent_add(path);
    g_list_free_full(l, g_object_unref);
    if (ai) g_object_unref(ai);
}

int self_exe(char *out, size_t n)          /* this program, to start another window of it */
{
    ssize_t l = readlink("/proc/self/exe", out, n - 1);
    if (l <= 0) return -1;
    out[l] = 0;
    return 0;
}

/* another Atlas window: on a folder, or on a file's folder with the file picked out */
void open_in_window(uint32_t i)
{
    char path[PATH_MAX], self[PATH_MAX];
    if (i == NONE || tree_path(&tree, i, path, sizeof path)) return;
    if (self_exe(self, sizeof self)) { say("Couldn't open a new window"); return; }
    char *argv[] = {self, path, NULL};
    spawn(argv);
}

/* the terminal the desktop is set to use (Cinnamon's setting, as Nemo reads it),
 * opened in a folder */
void open_in_terminal(uint32_t i)
{
    char path[PATH_MAX];
    if (i == NONE || tree_path(&tree, i, path, sizeof path)) return;
    if (tree.n[i].kind != K_DIR) { char *sl = strrchr(path, '/'); if (sl && sl != path) *sl = 0; }   /* a file: its folder */
    char *term = NULL;
    const char *schemas[] = {desktop_schema("desktop.default-applications.terminal"),
                                    "org.gnome.desktop.default-applications.terminal"};
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    for (int k = 0; k < 2 && !term && src; k++) {
        GSettingsSchema *sc = g_settings_schema_source_lookup(src, schemas[k], TRUE);
        if (!sc) continue;
        GSettings *gs = g_settings_new(schemas[k]);
        term = g_settings_get_string(gs, "exec");
        g_object_unref(gs);
        g_settings_schema_unref(sc);
        char *found = term && *term ? g_find_program_in_path(term) : NULL;
        if (!found) { g_free(term); term = NULL; }
        g_free(found);
    }
    static const char *usual[] = {"x-terminal-emulator", "gnome-terminal", "mate-terminal", "xfce4-terminal",
                                  "konsole", "tilix", "kitty", "alacritty", "xterm"};
    for (size_t k = 0; !term && k < sizeof usual / sizeof *usual; k++) {
        char *f = g_find_program_in_path(usual[k]);
        if (f) { g_free(f); term = g_strdup(usual[k]); }
    }
    if (!term) { say("No terminal program found"); return; }
    char *argv[] = {term, NULL};                /* it starts where it's started from */
    GError *err = NULL;
    if (!g_spawn_async(path, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, NULL, &err)) {
        sayf("Couldn't open %s: %s", term, err->message);
        g_error_free(err);
    }
    g_free(term);
}

/* ---- selection ----------------------------------------------------------------- */

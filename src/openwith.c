/* "Open with…": which programs can open some files (the same lists Nemo uses:
 * the desktop's MIME associations), and starting one on them */
#include "openwith.h"
#include "slow.h"

#include <gio/gio.h>
#include <gio/gdesktopappinfo.h>
#include <stdio.h>
#include <string.h>

#define MAX_APPS 64
static GAppInfo *apps[MAX_APPS];
static int napps;
static char *type;                        /* the files' one content type, or NULL */
static char kind[96];
static char *usual_id;

static void clear(void)
{
    for (int k = 0; k < napps; k++) g_object_unref(apps[k]);
    napps = 0;
}

static int have(GAppInfo *a)
{
    for (int k = 0; k < napps; k++) if (g_app_info_equal(apps[k], a)) return 1;
    return 0;
}

static int is_us(GAppInfo *a)            /* Atlas itself opens folders: no point listing it for files */
{
    const char *id = g_app_info_get_id(a);
    return id && !strcmp(id, "atlas.desktop") && type && strcmp(type, "inode/directory");
}

static char **types;
static int ntypes;

static char *type_of(const char *path)
{
    if (!slow_ok(path)) { gboolean unsure; return g_content_type_guess(path, NULL, 0, &unsure); }   /* by its name only */
    GFile *f = g_file_new_for_path(path);
    GFileInfo *i = g_file_query_info(f, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE, G_FILE_QUERY_INFO_NONE, NULL, NULL);
    char *t = i ? g_strdup(g_file_info_get_content_type(i)) : NULL;
    if (i) g_object_unref(i);
    g_object_unref(f);
    if (!t) { gboolean unsure; t = g_content_type_guess(path, NULL, 0, &unsure); }
    return t;
}

/* can it open every one of the files? */
static int fits_all(GAppInfo *a)
{
    for (int t = 1; t < ntypes; t++) {
        if (!strcmp(types[t], types[0])) continue;
        GList *l = g_app_info_get_all_for_type(types[t]);
        int ok = 0;
        for (GList *p = l; p && !ok; p = p->next) ok = g_app_info_equal(p->data, a);
        g_list_free_full(l, g_object_unref);
        if (!ok) return 0;
    }
    return 1;
}

static void add_list(GList *l)
{
    for (GList *p = l; p && napps < MAX_APPS; p = p->next) {
        GAppInfo *a = p->data;
        if (have(a) || is_us(a) || !fits_all(a)) continue;
        apps[napps++] = g_object_ref(a);
    }
    g_list_free_full(l, g_object_unref);
}

int ow_load(char **paths, int n)
{
    clear();
    for (int t = 0; t < ntypes; t++) g_free(types[t]);
    g_free(types);
    g_free(type); type = NULL;
    g_free(usual_id); usual_id = NULL;
    kind[0] = 0;
    types = g_new0(char *, n > 0 ? n : 1);
    ntypes = 0;
    for (int k = 0; k < n; k++) { char *t = type_of(paths[k]); if (t) types[ntypes++] = t; }
    if (!ntypes) return 0;
    int same = 1;
    for (int t = 1; t < ntypes; t++) if (strcmp(types[t], types[0])) same = 0;
    if (same) {
        type = g_strdup(types[0]);
        char *d = g_content_type_get_description(type);
        snprintf(kind, sizeof kind, "%s", d ? d : type);
        g_free(d);
    }
    GAppInfo *u = g_app_info_get_default_for_type(types[0], FALSE);
    if (u && fits_all(u)) { usual_id = g_strdup(g_app_info_get_id(u)); if (!is_us(u)) apps[napps++] = g_object_ref(u); }
    if (u) g_object_unref(u);
    add_list(g_app_info_get_recommended_for_type(types[0]));
    add_list(g_app_info_get_fallback_for_type(types[0]));
    return napps;
}

static int score[MAX_APPS];

int ow_find(const char *words)
{
    clear();
    char *want = g_utf8_casefold(words, -1);
    GList *all = g_app_info_get_all();
    for (int pass = 0; pass < 2 && !napps; pass++)        /* names first; what they do only if no name fits */
        for (GList *p = all; p; p = p->next) {
            GAppInfo *a = p->data;
            if (!g_app_info_should_show(a) || is_us(a) || have(a) || napps >= MAX_APPS) continue;
            const char *nm = g_app_info_get_display_name(a), *ds = g_app_info_get_description(a);
            const char *ex = g_app_info_get_executable(a);
            char *n1 = g_utf8_casefold(pass ? (ds ? ds : "") : (nm ? nm : ""), -1);
            char *at = strstr(n1, want);
            int sc = -1;
            if (at) sc = at == n1 ? 0 : at[-1] == ' ' || at[-1] == '-' ? 1 : 2;   /* starts the name, starts a word, inside */
            else if (!pass && ex && strstr(ex, words)) sc = 2;
            if (pass && strlen(want) < 3) sc = -1;
            if (sc >= 0) { score[napps] = sc; apps[napps++] = g_object_ref(a); }
            g_free(n1);
        }
    g_list_free_full(all, g_object_unref);
    g_free(want);
    for (int i = 1; i < napps; i++)                       /* best first, then by name */
        for (int k = i; k > 0; k--) {
            int c = score[k - 1] - score[k];
            if (!c) c = g_utf8_collate(g_app_info_get_display_name(apps[k - 1]), g_app_info_get_display_name(apps[k]));
            if (c <= 0) break;
            GAppInfo *t = apps[k]; apps[k] = apps[k - 1]; apps[k - 1] = t;
            int u = score[k]; score[k] = score[k - 1]; score[k - 1] = u;
        }
    return napps;
}

int ow_count(void) { return napps; }
const char *ow_name(int k) { return k >= 0 && k < napps ? g_app_info_get_display_name(apps[k]) : ""; }
int ow_usual(int k) { return k >= 0 && k < napps && usual_id && !g_strcmp0(g_app_info_get_id(apps[k]), usual_id); }
const char *ow_kind(void) { return type ? kind : NULL; }

int ow_launch(int k, char **paths, int n, int usual, char *msg, size_t len)
{
    if (k < 0 || k >= napps) return -1;
    GAppInfo *a = apps[k];
    GList *files = NULL;
    for (int i = n - 1; i >= 0; i--) files = g_list_prepend(files, g_file_new_for_path(paths[i]));
    GError *err = NULL;
    int ok;
    if (G_IS_DESKTOP_APP_INFO(a)) {
        GList *uris = NULL;
        for (GList *f = files; f; f = f->next) uris = g_list_append(uris, g_file_get_uri(f->data));
        /* no G_SPAWN_DO_NOT_REAP_CHILD: glib leaves no child of ours behind */
        ok = g_desktop_app_info_launch_uris_as_manager(G_DESKTOP_APP_INFO(a), uris, NULL, G_SPAWN_SEARCH_PATH,
                                                      NULL, NULL, NULL, NULL, &err);
        g_list_free_full(uris, g_free);
    } else ok = g_app_info_launch(a, files, NULL, &err);
    g_list_free_full(files, g_object_unref);
    const char *name = g_app_info_get_display_name(a);
    if (!ok) {
        snprintf(msg, len, "%s didn't start: %s", name, err ? err->message : "no reason given");
        g_clear_error(&err);
        return -1;
    }
    char base[256];
    const char *sl = strrchr(paths[0], '/');
    snprintf(base, sizeof base, "%s", sl ? sl + 1 : paths[0]);
    if (n > 1) snprintf(base, sizeof base, "%d files", n);
    if (usual && type) {
        if (g_app_info_set_as_default_for_type(a, type, &err))
            snprintf(msg, len, "Opening %s with %s, now the usual one for “%s”", base, name, kind);
        else {
            snprintf(msg, len, "Opening %s with %s (couldn't make it the usual one: %s)", base, name, err ? err->message : "?");
            g_clear_error(&err);
        }
        g_free(usual_id); usual_id = g_strdup(g_app_info_get_id(a));
    } else snprintf(msg, len, "Opening %s with %s", base, name);
    return 0;
}

void ow_spawn(char *const argv[])
{
    g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                  NULL, NULL, NULL, NULL);
}

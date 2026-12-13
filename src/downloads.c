#define _GNU_SOURCE
/* Filescape: the browser's downloads under way. Firefox writes downloads.json
 * into its profile when a download starts or stops: for each one under way, the
 * file it will be, its full size, and the .part file it's filling. How much has
 * arrived is the .part file's size. */
#include "downloads.h"

#include <glib.h>
#include <json-glib/json-glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_PROFILES 16
#define MAX_DL 32
typedef struct {
    char   file[PATH_MAX];        /* its downloads.json */
    struct timespec seen;         /* when we last read it */
    int    n;
    char   target[MAX_DL][PATH_MAX], part[MAX_DL][PATH_MAX];
    int64_t total[MAX_DL];
} Profile;
static Profile prof[MAX_PROFILES];
static int nprof;

static void add_profile(const char *dir)
{
    if (nprof >= MAX_PROFILES) return;
    struct stat s;
    if (stat(dir, &s) || !S_ISDIR(s.st_mode)) return;
    for (int k = 0; k < nprof; k++) {
        char d[PATH_MAX];
        snprintf(d, sizeof d, "%s", prof[k].file);
        char *sl = strrchr(d, '/');
        if (sl) *sl = 0;
        if (!strcmp(d, dir)) return;
    }
    memset(&prof[nprof], 0, sizeof prof[nprof]);
    snprintf(prof[nprof].file, sizeof prof[nprof].file, "%s/downloads.json", dir);
    nprof++;
}

static void add_profiles_in(const char *dir)          /* every profile folder in a Firefox folder */
{
    GDir *d = g_dir_open(dir, 0, NULL);
    if (!d) return;
    const char *e;
    while ((e = g_dir_read_name(d))) {
        char p[PATH_MAX], t[PATH_MAX];
        snprintf(p, sizeof p, "%s/%s", dir, e);
        snprintf(t, sizeof t, "%s/prefs.js", p);
        if (g_file_test(t, G_FILE_TEST_EXISTS)) add_profile(p);
    }
    g_dir_close(d);
}

void dl_init(void)
{
    const char *home = g_get_home_dir();
    char p[PATH_MAX];
    const char *extra = getenv("FILESCAPE_FIREFOX_PROFILES");   /* more, ':'-separated */
    if (extra) {
        char **v = g_strsplit(extra, ":", -1);
        for (char **q = v; *q; q++) if (**q) add_profile(*q);
        g_strfreev(v);
    }
    snprintf(p, sizeof p, "%s/.local/share/mint-vision-firefox/profile", home);   /* Firefox Glass */
    add_profile(p);
    snprintf(p, sizeof p, "%s/.mozilla/firefox", home);
    add_profiles_in(p);
    snprintf(p, sizeof p, "%s/snap/firefox/common/.mozilla/firefox", home);
    add_profiles_in(p);
}

static const char *str_at(JsonObject *o, const char *a, const char *b)
{
    if (!json_object_has_member(o, a)) return NULL;
    JsonNode *n = json_object_get_member(o, a);
    if (!JSON_NODE_HOLDS_OBJECT(n)) return NULL;
    JsonObject *in = json_node_get_object(n);
    if (!json_object_has_member(in, b)) return NULL;
    JsonNode *v = json_object_get_member(in, b);
    return JSON_NODE_HOLDS_VALUE(v) && json_node_get_value_type(v) == G_TYPE_STRING ? json_node_get_string(v) : NULL;
}

static void read_list(Profile *p)
{
    p->n = 0;
    JsonParser *jp = json_parser_new();
    if (json_parser_load_from_file(jp, p->file, NULL)) {
        JsonNode *root = json_parser_get_root(jp);
        if (root && JSON_NODE_HOLDS_OBJECT(root)) {
            JsonObject *o = json_node_get_object(root);
            JsonArray *a = json_object_has_member(o, "list") ? json_object_get_array_member(o, "list") : NULL;
            for (guint k = 0; a && k < json_array_get_length(a) && p->n < MAX_DL; k++) {
                JsonNode *en = json_array_get_element(a, k);
                if (!JSON_NODE_HOLDS_OBJECT(en)) continue;
                JsonObject *e = json_node_get_object(en);
                const char *t = str_at(e, "target", "path"), *pf = str_at(e, "target", "partFilePath");
                if (!t || !pf) continue;                    /* finished, or not filling a file */
                if (json_object_has_member(e, "succeeded") && json_object_get_boolean_member(e, "succeeded")) continue;
                if (json_object_has_member(e, "stopped") && json_object_get_boolean_member(e, "stopped")) continue;
                snprintf(p->target[p->n], PATH_MAX, "%s", t);
                snprintf(p->part[p->n], PATH_MAX, "%s", pf);
                p->total[p->n] = json_object_has_member(e, "totalBytes") ? json_object_get_int_member(e, "totalBytes") : -1;
                if (p->total[p->n] <= 0) p->total[p->n] = -1;
                p->n++;
            }
        }
    }
    g_object_unref(jp);
}

int dl_scan(Download *out, int max)
{
    int n = 0;
    for (int k = 0; k < nprof; k++) {
        Profile *p = &prof[k];
        struct stat s;
        if (stat(p->file, &s)) { p->n = 0; memset(&p->seen, 0, sizeof p->seen); continue; }   /* none under way */
        if (s.st_mtim.tv_sec != p->seen.tv_sec || s.st_mtim.tv_nsec != p->seen.tv_nsec) {
            p->seen = s.st_mtim;
            read_list(p);
        }
        for (int d = 0; d < p->n && n < max; d++) {
            struct stat ps;
            if (stat(p->part[d], &ps)) continue;           /* the .part is gone: it's done (or given up) */
            Download *o = &out[n++];
            snprintf(o->target, sizeof o->target, "%s", p->target[d]);
            o->total = p->total[d];
            o->have = ps.st_size;
        }
    }
    return n;
}

#define _GNU_SOURCE
/* Atlas: layouts. Which layout is in use, City (built in) or one from a
 * library (atlas_layout.h), and the layout_* calls the rest of Atlas makes,
 * passed on to it. */
#include "layouts.h"
#include "atlas_layout.h"
#include <dlfcn.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int (*layout_spot_get)(uint32_t id, float *ox, float *oz);
int layout_spots_moved;

/* ---- what Atlas offers a layout ---- */

static int host_spot_get(uint32_t id, float *ox, float *oz) { return layout_spot_get && layout_spot_get(id, ox, oz); }
static void host_spots_moved(void) { layout_spots_moved = 1; }
static const uint8_t *host_colour(int k) { return look_colour[k >= 0 && k < LK_COUNT ? k : LK_OTHER].b; }

/* each kind's colour comes from the look: [files] in look.ini, in the order of C_DIR..C_OTHER */
void layout_colour(const Node *n, uint8_t rgb[3])
{
    const uint8_t *c = LB(LK_FOLDER + (n->cat < C_COUNT ? n->cat : C_OTHER));
    float k = n->hidden ? 0.55f : 1.0f;
    for (int i = 0; i < 3; i++) rgb[i] = (uint8_t)(c[i] * k);
}

static const AtlasHost HOST = {
    ATLAS_LAYOUT_VERSION, sizeof(Node), sizeof(Tree), sizeof(Scene), sizeof(Island), sizeof(Box),
    tree_name, tree_type, tree_same_type,
    host_colour, layout_colour,
    host_spot_get, host_spots_moved,
};

/* ---- which one ---- */

const AtlasLayout *city_layout(const AtlasHost *host);   /* layout.c, built in */

static const AtlasLayout *cur;
static void *lib;                                         /* cur's library; NULL: City, built in */
static char cur_id[256] = "city";                         /* as chosen: its library's name */

static const AtlasLayout *city(void)
{
    static const AtlasLayout *c;
    if (!c) c = city_layout(&HOST);
    return c;
}

static const AtlasLayout *L(void) { return cur ? cur : city(); }

/* the folders layouts are looked for in, the user's first */
static int roots(char **out, int max)
{
    int n = 0;
    out[n++] = g_build_filename(g_get_home_dir(), ".local", "lib", "atlas", "layouts", NULL);
    const char *sys[] = {"/usr/local/lib/atlas/layouts", "/usr/lib/atlas/layouts"};
    for (size_t k = 0; k < 2 && n < max; k++) out[n++] = g_strdup(sys[k]);
    return n;
}

/* a layout's library: a path, or an id looked for in the folders */
static char *find(const char *id)
{
    if (strchr(id, '/')) return g_file_test(id, G_FILE_TEST_IS_REGULAR) ? g_strdup(id) : NULL;
    if (id[0] == '.' || !id[0]) return NULL;
    char *r[8], *found = NULL;
    int n = roots(r, 8);
    for (int k = 0; k < n; k++) {
        char *so = g_strdup_printf("%s.so", id), *p = g_build_filename(r[k], so, NULL);
        if (!found && g_file_test(p, G_FILE_TEST_IS_REGULAR)) found = p; else g_free(p);
        g_free(so); g_free(r[k]);
    }
    return found;
}

/* open a layout's library: its table, or NULL (and why, on stderr) */
static const AtlasLayout *open_lib(const char *path, void **handle)
{
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "atlas: layout %s: %s\n", path, dlerror()); return NULL; }
    AtlasLayoutEntry entry = (AtlasLayoutEntry)dlsym(h, ATLAS_LAYOUT_ENTRY);
    const AtlasLayout *l = entry ? entry(&HOST) : NULL;
    if (!l || l->version != ATLAS_LAYOUT_VERSION || !l->id || !l->name || !l->build || !l->search || !l->files) {
        fprintf(stderr, "atlas: layout %s: %s\n", path, !entry ? "no " ATLAS_LAYOUT_ENTRY " in it"
                                                             : "made for another version of Atlas");
        dlclose(h);
        return NULL;
    }
    *handle = h;
    return l;
}

int layout_use(const char *id)
{
    if (!strcmp(id, "city")) {                  /* City is always the built-in one */
        if (lib) dlclose(lib);
        cur = NULL; lib = NULL;
        snprintf(cur_id, sizeof cur_id, "city");
        return 0;
    }
    char *path = find(id);
    if (!path) { fprintf(stderr, "atlas: no layout called %s\n", id); return -1; }
    void *h;
    const AtlasLayout *l = open_lib(path, &h);
    g_free(path);
    if (!l) return -1;
    void *old = lib;
    cur = l; lib = h;
    if (old) dlclose(old);
    const char *slash = strrchr(id, '/');
    snprintf(cur_id, sizeof cur_id, "%s", slash ? slash + 1 : id);
    if (g_str_has_suffix(cur_id, ".so")) cur_id[strlen(cur_id) - 3] = 0;
    return 0;
}

const char *layout_id(void) { return cur_id; }
const char *layout_name(void) { return L()->name; }

static char *remembered_path(void) { return g_build_filename(g_get_user_config_dir(), "atlas", "layout", NULL); }

/* what the computer's theme chose, when the user hasn't: $XDG_CONFIG_DIRS/atlas/%s (/etc/xdg) */
static char *system_default(const char *what)
{
    for (const char * const *d = g_get_system_config_dirs(); *d; d++) {
        char *p = g_build_filename(*d, "atlas", what, NULL), *text = NULL;
        int ok = g_file_get_contents(p, &text, NULL, NULL);
        g_free(p);
        if (ok) { g_strstrip(text); if (text[0]) return text; }
        g_free(text);
    }
    return NULL;
}

void layout_init(void)
{
    const char *env = getenv("ATLAS_LAYOUT");
    char *saved = NULL;
    if (!env || !env[0]) {
        char *p = remembered_path();
        if (g_file_get_contents(p, &saved, NULL, NULL)) g_strstrip(saved);
        g_free(p);
        if (!saved || !saved[0]) { g_free(saved); saved = system_default("layout"); }
    }
    const char *want = env && env[0] ? env : saved && saved[0] ? saved : "city";
    if (layout_use(want)) fprintf(stderr, "atlas: so the layout is City\n");
    g_free(saved);
}

void layout_remember(const char *id)
{
    char *p = remembered_path(), *d = g_path_get_dirname(p);
    g_mkdir_with_parents(d, 0700);
    char *line = g_strdup_printf("%s\n", id);
    if (!g_file_set_contents(p, line, -1, NULL)) fprintf(stderr, "atlas: couldn't save the layout in %s\n", p);
    g_free(line); g_free(d); g_free(p);
}

int layout_list(char ***idsp, char ***namesp)
{
    int n = 0, cap = 8;
    char **ids = malloc(cap * sizeof *ids), **names = malloc(cap * sizeof *names);
    ids[n] = strdup("city"); names[n] = strdup(city()->name); n++;
    char *r[8];
    int nr = roots(r, 8);
    for (int k = 0; k < nr; k++) {
        GDir *d = g_dir_open(r[k], 0, NULL);
        const char *e;
        while (d && (e = g_dir_read_name(d))) {
            if (!g_str_has_suffix(e, ".so") || e[0] == '.') continue;
            char *id = g_strndup(e, strlen(e) - 3);
            int dup = 0;
            for (int j = 0; j < n; j++) if (!strcmp(ids[j], id)) dup = 1;
            if (dup) { g_free(id); continue; }
            char *p = g_build_filename(r[k], e, NULL);
            void *h;
            const AtlasLayout *l = lib && !strcmp(cur_id, id) ? cur : open_lib(p, &h);
            if (l) {
                if (n == cap) { cap *= 2; ids = realloc(ids, cap * sizeof *ids); names = realloc(names, cap * sizeof *names); }
                ids[n] = strdup(id); names[n] = strdup(l->name); n++;
                if (l != cur) dlclose(h);
            }
            g_free(p); g_free(id);
        }
        if (d) g_dir_close(d);
        g_free(r[k]);
    }
    *idsp = ids; *namesp = names;
    return n;
}

/* ---- the calls, passed on ---- */

void layout_build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl)
{
    for (int k = 0; k < nisl; k++) memset(isl[k].base_z, 0, sizeof isl[k].base_z);   /* a layout that doesn't say: on z = 0 */
    s->net_y = SKY_Y;                                                                    /* ...and the network up in the sky */
    s->nroad_of = 0;
    L()->build(t, s, show_hidden, isl, nisl);
}
void layout_search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base) { L()->search(t, s, ids, n, spots, base); }
uint32_t *layout_files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n) { return L()->files(t, dir, show_hidden, n); }
int layout_way(const Tree *t, const Scene *s, const Island *isl, int nisl, uint32_t from, uint32_t to, float *xyz, int max)
{
    return L()->way ? L()->way(t, s, isl, nisl, from, to, xyz, max) : 0;
}

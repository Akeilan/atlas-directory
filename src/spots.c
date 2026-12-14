#define _GNU_SOURCE
/* Atlas: where every folder stands, from the folder it's in.
 *
 * One line per folder, "ox oz file:///...", in ~/.local/state/atlas/places.
 * Folders not in the picture right now (a drive that's out, say) keep theirs. */
#include "spots.h"
#include "layouts.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float ox, oz; } Spot2;
static GHashTable *known;                       /* path -> Spot2 */

/* each layout keeps its own: City's in "places", another's in "places-<its id>" */
static char *file_path(void)
{
    if (!strcmp(layout_id(), "city")) return g_build_filename(g_get_user_state_dir(), "atlas", "places", NULL);
    char *name = g_strdup_printf("places-%s", layout_id());
    char *p = g_build_filename(g_get_user_state_dir(), "atlas", name, NULL);
    g_free(name);
    return p;
}

void spots_load(void)
{
    if (!known) known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    g_hash_table_remove_all(known);              /* another layout's, after a change of layout */
    char *f = file_path(), *text = NULL;
    if (g_file_get_contents(f, &text, NULL, NULL)) {
        char **lines = g_strsplit(text, "\n", -1);
        for (char **l = lines; *l; l++) {
            float ox, oz;
            int used = 0;
            if (sscanf(*l, "%f %f %n", &ox, &oz, &used) != 2 || !used) continue;
            char *p = g_filename_from_uri(*l + used, NULL, NULL);
            if (!p) continue;
            Spot2 *v = g_new(Spot2, 1);
            v->ox = ox; v->oz = oz;
            g_hash_table_replace(known, p, v);
        }
        g_strfreev(lines);
        g_free(text);
    }
    g_free(f);
}

int spots_get(const Tree *t, uint32_t i, float *ox, float *oz)
{
    if (!known) return 0;
    char p[PATH_MAX];
    if (tree_path(t, i, p, sizeof p) < 0) return 0;
    const Spot2 *v = g_hash_table_lookup(known, p);
    if (!v) return 0;
    *ox = v->ox; *oz = v->oz;
    return 1;
}

void spots_save(const Tree *t)
{
    if (!known) known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    char p[PATH_MAX];
    for (uint32_t i = 0; i < t->count; i++) {
        const Node *n = &t->n[i];
        if (n->kind != K_DIR || !n->has_spot || !tree_alive(t, i) || tree_path(t, i, p, sizeof p) < 0) continue;
        Spot2 *v = g_new(Spot2, 1);
        v->ox = n->ox; v->oz = n->oz;
        g_hash_table_replace(known, g_strdup(p), v);
    }
    GString *out = g_string_new(NULL);
    GHashTableIter it;
    gpointer k, val;
    g_hash_table_iter_init(&it, known);
    while (g_hash_table_iter_next(&it, &k, &val)) {
        char *uri = g_filename_to_uri(k, NULL, NULL);
        if (!uri) continue;
        const Spot2 *v = val;
        g_string_append_printf(out, "%.4f %.4f %s\n", v->ox, v->oz, uri);
        g_free(uri);
    }
    char *f = file_path(), *dir = g_path_get_dirname(f);
    g_mkdir_with_parents(dir, 0700);
    g_file_set_contents(f, out->str, (gssize)out->len, NULL);
    g_free(dir); g_free(f);
    g_string_free(out, TRUE);
}

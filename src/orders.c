#define _GNU_SOURCE
/* Filescape: remembering how each folder is arranged.
 *
 * One line per folder that isn't in name order, "newest file:///..." or
 * "type file:///...", in ~/.local/state/filescape/arrangements. */
#include "orders.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *path; uint8_t order; uint32_t id; } Known;   /* id: its node, once the scan has found it */

static Known *known;
static uint32_t nknown, capknown;
static const char *WORD[O_COUNT] = {"name", "newest", "type"};

static char *file_path(void) { return g_build_filename(g_get_user_state_dir(), "filescape", "arrangements", NULL); }

static GHashTable *read_file(void)               /* path -> order */
{
    GHashTable *h = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    char *f = file_path(), *text = NULL;
    if (g_file_get_contents(f, &text, NULL, NULL)) {
        char **lines = g_strsplit(text, "\n", -1);
        for (char **l = lines; *l; l++)
            for (int o = 1; o < O_COUNT; o++) {
                size_t w = strlen(WORD[o]);
                if (strncmp(*l, WORD[o], w) || (*l)[w] != ' ') continue;
                char *p = g_filename_from_uri(*l + w + 1, NULL, NULL);
                if (p) g_hash_table_replace(h, p, GINT_TO_POINTER(o));
            }
        g_strfreev(lines);
        g_free(text);
    }
    g_free(f);
    return h;
}

/* Read again before writing, so two Filescapes open at once keep each other's. */
static void change_file(char **gone, uint32_t ngone, const Known **now, uint32_t n)
{
    GHashTable *h = read_file();
    for (uint32_t k = 0; k < ngone; k++) g_hash_table_remove(h, gone[k]);
    for (uint32_t k = 0; k < n; k++)
        if (now[k]->order == O_NAME) g_hash_table_remove(h, now[k]->path);
        else g_hash_table_replace(h, g_strdup(now[k]->path), GINT_TO_POINTER((int)now[k]->order));
    GString *s = g_string_new(NULL);
    GHashTableIter it;
    gpointer p, o;
    g_hash_table_iter_init(&it, h);
    while (g_hash_table_iter_next(&it, &p, &o)) {
        char *uri = g_filename_to_uri(p, NULL, NULL);
        if (uri) g_string_append_printf(s, "%s %s\n", WORD[GPOINTER_TO_INT(o)], uri);
        g_free(uri);
    }
    char *f = file_path(), *dir = g_path_get_dirname(f);
    g_mkdir_with_parents(dir, 0700);
    GError *e = NULL;
    if (!g_file_set_contents_full(f, s->str, (gssize)s->len, G_FILE_SET_CONTENTS_CONSISTENT, 0600, &e)) {
        g_printerr("filescape: can't save the arrangements: %s\n", e->message);
        g_error_free(e);
    }
    g_free(dir); g_free(f);
    g_string_free(s, TRUE);
    g_hash_table_destroy(h);
}

static Known *add(const char *path, uint8_t order, uint32_t id)
{
    if (nknown == capknown) { capknown = capknown ? capknown * 2 : 32; known = realloc(known, capknown * sizeof *known); }
    known[nknown] = (Known){g_strdup(path), order, id};
    return &known[nknown++];
}

void orders_load(void)
{
    GHashTable *h = read_file();
    GHashTableIter it;
    gpointer p, o;
    g_hash_table_iter_init(&it, h);
    while (g_hash_table_iter_next(&it, &p, &o)) add(p, (uint8_t)GPOINTER_TO_INT(o), NONE);
    g_hash_table_destroy(h);
}

static uint32_t find_node(const Tree *t, const char *path)
{
    char root[PATH_MAX];
    if (!t->count || tree_path(t, 0, root, sizeof root)) return NONE;
    size_t l = strlen(root);
    if (l == 1) l = 0;                               /* "/" */
    if (strncmp(path, root, l) || (path[l] && path[l] != '/')) return NONE;
    uint32_t at = 0;
    for (const char *s = path + l; *s;) {
        while (*s == '/') s++;
        size_t n = strcspn(s, "/");
        if (!n) break;
        uint32_t c = t->n[at].first;
        for (; c != NONE; c = t->n[c].next) {
            const char *nm = tree_name(t, c);
            if (t->n[c].kind == K_DIR && !strncmp(nm, s, n) && !nm[n]) break;
        }
        if (c == NONE) return NONE;
        at = c;
        s += n;
    }
    return at;
}

void orders_apply(Tree *t)
{
    char **gone = NULL;
    const Known **now = NULL;
    uint32_t moved = 0;
    for (uint32_t k = 0; k < nknown; k++) {
        Known *a = &known[k];
        if (a->id == NONE || !tree_alive(t, a->id)) {
            uint32_t id = find_node(t, a->path);
            if (id == NONE) continue;
            a->id = id;
            t->n[id].order = a->order;
            continue;
        }
        char path[PATH_MAX];                         /* renamed or moved here: the memory goes along */
        if (tree_path(t, a->id, path, sizeof path) || !strcmp(path, a->path)) continue;
        gone = realloc(gone, (moved + 1) * sizeof *gone);
        now = realloc(now, (moved + 1) * sizeof *now);
        gone[moved] = a->path; now[moved++] = a;
        a->path = g_strdup(path);
    }
    if (moved) change_file(gone, moved, now, moved);
    for (uint32_t k = 0; k < moved; k++) g_free(gone[k]);
    free(gone);
    free(now);
}

void orders_set(Tree *t, const uint32_t *ids, uint32_t n)
{
    uint32_t *at = malloc((n + 1) * sizeof *at), m = 0;
    char path[PATH_MAX];
    for (uint32_t k = 0; k < n; k++) {
        if (tree_path(t, ids[k], path, sizeof path)) continue;
        uint32_t j = 0;
        while (j < nknown && strcmp(known[j].path, path)) j++;
        if (j == nknown) add(path, 0, ids[k]);
        known[j].order = t->n[ids[k]].order;
        known[j].id = ids[k];
        at[m++] = j;
    }
    const Known **now = malloc((m + 1) * sizeof *now);
    for (uint32_t k = 0; k < m; k++) now[k] = &known[at[k]];
    change_file(NULL, 0, now, m);
    free(now);
    free(at);
}

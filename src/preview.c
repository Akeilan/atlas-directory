#define _GNU_SOURCE
/* Atlas: which blocks wear a preview, and the one in the pane.
 *
 * Pictures, video and music with album art get a preview on their roof; every
 * other file wears the symbol for its type. Only blocks that are on screen and big enough to see get one, biggest first,
 * and at most PREVIEWS at a time: those furthest from being useful give up theirs. */
#include "preview.h"
#include "slow.h"
#include "render.h"
#include "symbol.h"
#include "thumb.h"
#include <glib.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MIN_PX 18.0f                     /* smaller on screen than this: not worth it */

typedef struct {
    int64_t  mtime;                      /* the file as it was when this was made */
    uint64_t size;
    int      layer;                      /* -1: couldn't be made */
    uint32_t wanted;                     /* the last round that wanted it */
} Entry;

typedef struct { uint32_t id; float px; } Want;

static Tree *T;
int (*preview_desk_mark)(uint32_t id);
const char *(*preview_alias)(uint32_t id);
static GHashTable *entries;              /* node -> Entry */
static uint32_t owner[PREVIEWS];           /* layer -> node */
static uint32_t round_no = 0;
static int16_t *layers;
static uint32_t caplayers;

/* the pane's picture */
static uint32_t pane_id = NONE;
static int64_t pane_mtime;
static uint64_t pane_size;
static int pane_state = PV_NONE, pane_w, pane_h, pane_maxw, pane_maxh;

static Entry *find(uint32_t i) { return g_hash_table_lookup(entries, GUINT_TO_POINTER(i)); }

static int fresh(const Entry *e, uint32_t i) { return e && e->mtime == T->n[i].mtime && e->size == T->n[i].size; }

void preview_init(Tree *t, unsigned wake_event)
{
    T = t;
    entries = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
    for (int i = 0; i < PREVIEWS; i++) owner[i] = NONE;
    thumb_init(wake_event);
}

void preview_stop(void) { thumb_stop(); }

void preview_assign(const Scene *s)
{
    if (s->nboxes > caplayers) { caplayers = s->nboxes + s->nboxes / 4 + 64; layers = realloc(layers, caplayers * sizeof *layers); }
    int any = g_hash_table_size(entries) > 0;
    for (uint32_t k = 0; k < s->nboxes; k++) {
        const Box *b = &s->boxes[k];
        layers[k] = -1;
        if (b->id >= DRV_IDS && b->id < SEARCH_BASE && DRV_WHAT(b->id) >= DW_EJECT) {   /* a drive's mark */
            layers[k] = (int16_t)(PREVIEWS + symbol_mark((int)DRV_WHAT(b->id) - DW_EJECT));
            continue;
        }
        if (b->id >= DESK_IDS && b->id < DRV_IDS) {         /* the desktop's own icons */
            if (preview_desk_mark) layers[k] = (int16_t)(PREVIEWS + symbol_mark(preview_desk_mark(b->id)));
            continue;
        }
        if (b->a < 200 || b->id >= T->count) continue;       /* a platform */
        Entry *e = any ? find(b->id) : NULL;
        layers[k] = (int16_t)(e && e->layer >= 0 ? e->layer : PREVIEWS + symbol_for(T, b->id));
    }
    render_layers(layers, s->nboxes);
}

static int cmp_want(const void *a, const void *b)
{
    float x = ((const Want *)a)->px, y = ((const Want *)b)->px;
    return x < y ? 1 : x > y ? -1 : 0;
}

void preview_update(const Scene *s, Mat4 vp, int w, int h)
{
    static Want *want;
    static uint32_t cap;
    uint32_t n = 0;
    for (uint32_t k = 0; k < s->nboxes; k++) {
        const Box *b = &s->boxes[k];
        if (b->a < 200 || b->id >= T->count) continue;
        float sx, sy, depth;
        if (!project(vp, b->x, b->y + b->h, b->z, w, h, &sx, &sy, &depth)) continue;
        float px = b->w / depth * (float)h * 1.035f;       /* 1 / (2 tan(fov/2)) */
        if (px < MIN_PX || sx < -px || sy < -px || sx > w + px || sy > h + px) continue;
        const Node *f = &T->n[b->id];
        const char *alias = preview_alias ? preview_alias(b->id) : NULL;   /* a launcher: its program's icon */
        if (alias) { if (!thumb_can(alias)) continue; }
        else {
            if (f->net || f->kind != K_FILE || !f->size || (f->cat != C_IMAGE && f->cat != C_VIDEO && f->cat != C_AUDIO)) continue;
            if (!thumb_can(tree_name(T, b->id))) continue;
        }
        if (n == cap) { cap = cap ? cap * 2 : 1024; want = realloc(want, cap * sizeof *want); }
        want[n++] = (Want){b->id, px};
    }
    if (n) qsort(want, n, sizeof *want, cmp_want);
    if (n > PREVIEWS) n = PREVIEWS;
    round_no++;
    ThumbJob *jobs = n ? malloc(n * sizeof *jobs) : NULL;
    int nj = 0;
    char path[PATH_MAX];
    for (uint32_t k = 0; k < n; k++) {
        uint32_t i = want[k].id;
        Entry *e = find(i);
        if (e) e->wanted = round_no;
        if (fresh(e, i) || thumb_busy(i) || tree_path(T, i, path, sizeof path)) continue;
        const char *alias = preview_alias ? preview_alias(i) : NULL;
        if (alias) {                                       /* the icon's own file, as it is */
            struct stat st;
            if (safe_stat(alias, &st)) continue;
            jobs[nj++] = (ThumbJob){.id = i, .mtime = st.st_mtime, .size = (uint64_t)st.st_size, .path = strdup(alias)};
            continue;
        }
        jobs[nj++] = (ThumbJob){.id = i, .mtime = T->n[i].mtime, .size = T->n[i].size, .path = strdup(path)};
    }
    thumb_queue(jobs, nj);
}

static int free_layer(void)
{
    int best = -1;
    uint32_t oldest = UINT32_MAX;
    for (int l = 0; l < PREVIEWS; l++) {
        Entry *e = owner[l] == NONE ? NULL : find(owner[l]);
        if (!e) return l;
        if (e->wanted < oldest) { oldest = e->wanted; best = l; }
    }
    if (oldest == round_no) return -1;                     /* every one of them is on screen */
    g_hash_table_remove(entries, GUINT_TO_POINTER(owner[best]));
    owner[best] = NONE;
    return best;
}

int preview_take(const Scene *s)
{
    ThumbDone d;
    int changed = 0, roofs = 0;
    while (thumb_take(&d)) {
        if (d.pane) {
            if (d.id == pane_id && d.mtime == pane_mtime && d.size == pane_size) {
                pane_state = d.ok ? PV_READY : PV_NONE;
                if (d.ok) { pane_w = d.w; pane_h = d.h; render_set_picture(d.rgb, d.w, d.h); }
                changed = 1;
            }
        } else {
            Entry *e = find(d.id);
            int layer = e ? e->layer : -1;
            if (d.ok && layer < 0) layer = free_layer();
            if (!d.ok && layer >= 0) { owner[layer] = NONE; layer = -1; }
            if (!d.ok || layer >= 0) {
                if (!e) { e = g_new0(Entry, 1); g_hash_table_insert(entries, GUINT_TO_POINTER(d.id), e); }
                e->mtime = d.mtime; e->size = d.size; e->layer = layer; e->wanted = round_no;
                if (preview_alias && preview_alias(d.id) && d.id < T->count) { e->mtime = T->n[d.id].mtime; e->size = T->n[d.id].size; }
            }
            if (layer >= 0) { owner[layer] = d.id; render_tile(layer, d.tile); }
            changed = roofs = 1;
        }
        thumb_done_free(&d);
    }
    if (roofs) preview_assign(s);
    return changed;
}

int preview_pane(uint32_t i, int maxw, int maxh, int *w, int *h)
{
    const Node *n = &T->n[i];
    if (n->kind != K_FILE || !n->size || !thumb_can(tree_name(T, i))) { pane_id = NONE; return PV_NONE; }
    if (i != pane_id || n->mtime != pane_mtime || n->size != pane_size || maxw != pane_maxw || maxh != pane_maxh) {
        char path[PATH_MAX];
        if (tree_path(T, i, path, sizeof path)) return PV_NONE;
        pane_id = i; pane_mtime = n->mtime; pane_size = n->size; pane_maxw = maxw; pane_maxh = maxh;
        pane_state = PV_WAIT;
        thumb_pane((ThumbJob){.id = i, .mtime = n->mtime, .size = n->size, .maxw = maxw, .maxh = maxh, .path = strdup(path)});
    }
    *w = pane_w; *h = pane_h;
    return pane_state;
}

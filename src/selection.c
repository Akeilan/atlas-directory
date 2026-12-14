/* Atlas: the selection, and search. Split from main.c. */
#define _GNU_SOURCE
#include "app.h"

static uint32_t capsel;
static uint8_t *selmark;
static uint32_t capmark;

int is_sel(uint32_t i) { return i < capmark && selmark[i]; }

static void sel_mark(uint32_t i, int on)
{
    if (i >= capmark) {
        uint32_t c = capmark ? capmark : 1024;
        while (c <= i) c *= 2;
        selmark = realloc(selmark, c);
        memset(selmark + capmark, 0, c - capmark);
        capmark = c;
    }
    selmark[i] = (uint8_t)on;
}

void sel_clear(void)
{
    for (uint32_t k = 0; k < nsel; k++) sel_mark(sel[k], 0);
    if (nsel) marks_changed = 1;
    nsel = 0;
}

void sel_add(uint32_t i)
{
    if (i == NONE || i >= tree.count || top(i) || is_sel(i)) return;
    if (nsel == capsel) { capsel = capsel ? capsel * 2 : 64; sel = realloc(sel, capsel * sizeof *sel); }
    sel[nsel++] = i;
    sel_mark(i, 1);
    marks_changed = 1;
}

void sel_toggle(uint32_t i)
{
    if (i == NONE || i >= tree.count || top(i)) return;
    if (!is_sel(i)) { sel_add(i); return; }
    sel_mark(i, 0);
    for (uint32_t k = 0; k < nsel; k++) if (sel[k] == i) { sel[k] = sel[--nsel]; break; }
    marks_changed = 1;
}

/* add to the selection; the first time, what was just clicked plainly comes along */
void select_also(uint32_t i)
{
    if (!nsel && last_plain != NONE && last_plain != i && tree_alive(&tree, last_plain) &&
        !tree_within(&tree, i, last_plain) && !tree_within(&tree, last_plain, i)) sel_add(last_plain);
    last_plain = NONE;
    sel_add(i);
}

/* add every file of the same type in the same folder (not in its subfolders) */
void select_type(uint32_t i)
{
    const char *type = tree_type(&tree, i);
    int count = 0;
    last_plain = NONE;
    for (uint32_t c = tree.n[tree.n[i].parent].first; c != NONE; c = tree.n[c].next) {
        const Node *n = &tree.n[c];
        if (n->kind == K_DIR || (n->hidden && !show_hidden && c != i) || !tree_same_type(&tree, c, i)) continue;
        sel_add(c);
        count++;
    }
    char msg[PATH_MAX];
    snprintf(msg, sizeof msg, "%d %s%s%s in %s", count, *type ? type : "", *type ? " file" : "file", count == 1 ? "" : "s",
             short_name(tree.n[i].parent));
    say(msg);
}

/* Shift+Tab: the next way of arranging a folder: by name, newest first, by type.
 * Acts on the folders selected, or the one clicked, or else the one you're at. */
uint32_t keep_still = NONE;           /* stays where it is on screen when its size changes */
float still_x, still_z;

void next_order(void)
{
    static const char *what[O_COUNT] = {"by name", "newest first", "grouped by type"};
    uint32_t first = NONE, *dirs = malloc((nsel + 1) * sizeof *dirs);
    int n = 0;
    for (uint32_t k = 0; k < nsel; k++) {
        Node *d = &tree.n[sel[k]];
        if (d->kind != K_DIR) continue;
        if (first == NONE) { first = sel[k]; d->order = (uint8_t)((d->order + 1) % O_COUNT); }
        else d->order = tree.n[first].order;
        dirs[n++] = sel[k];
    }
    if (first == NONE) {
        first = inspected != NONE && tree_alive(&tree, inspected) ? folder_of(inspected) : here();
        tree.n[first].order = (uint8_t)((tree.n[first].order + 1) % O_COUNT);
        dirs[0] = first;
        n = 1;
    }
    orders_set(&tree, dirs, (uint32_t)n);
    free(dirs);
    keep_still = first; still_x = tree.n[first].x; still_z = tree.n[first].z;
    char msg[PATH_MAX];
    if (n > 1) snprintf(msg, sizeof msg, "%d folders: %s", n, what[tree.n[first].order]);
    else snprintf(msg, sizeof msg, "%s: %s", short_name(first), what[tree.n[first].order]);
    say(msg);
    relayout_soon();
}

void sel_prune(void)                  /* drop what's no longer there */
{
    for (uint32_t k = 0; k < nsel;)
        if (!tree_alive(&tree, sel[k])) { sel_mark(sel[k], 0); sel[k] = sel[--nsel]; marks_changed = 1; }
        else k++;
    for (uint32_t k = 0; k < nclip;)
        if (!tree_alive(&tree, clip[k])) clip[k] = clip[--nclip]; else k++;
    if (focus != NONE && !tree_alive(&tree, focus)) focus = 0;
}

/* what an action applies to: the selection if `i` is in it, else just `i` */
uint32_t *targets_for(uint32_t i, int *n)
{
    static uint32_t one;
    if (i != NONE && is_sel(i)) { *n = (int)nsel; return sel; }
    if (i == NONE && nsel) { *n = (int)nsel; return sel; }
    one = i; *n = i == NONE ? 0 : 1;
    return &one;
}

void apply_marks(void)                /* selected boxes glow pink */
{
    for (uint32_t k = 0; k < scene.nboxes; k++) {
        Box *b = &scene.boxes[k];
        int file = b->a >= 200, on = b->id < tree.count && is_sel(b->id);
        if (b->a == 253) continue;               /* the file about to be saved keeps its glow */
        if (b->id >= DRV_IDS && b->id < SEARCH_BASE) continue;   /* the drives' own things */
        if (b->id >= DESK_IDS && b->id < DRV_IDS) { b->a = desk_spec_on(b->id) ? 254 : 255; continue; }
        b->a = file ? (on ? 254 : 255) : (on ? 127 : 128);
    }
}

/* ---- search -------------------------------------------------------------------- */

uint32_t layout_gen = 0;              /* counts layouts */

/* which kind of file a box is, for a look's [shapes]: files only (folders'
 * platforms, drives, a file being saved and the desktop stay blocks) */
static int box_kind(const Box *b)
{
    if (desk_mode || b->id >= tree.count || (b->a != 255 && b->a != 254)) return -1;
    const Node *n = &tree.n[b->id];
    return n->kind == K_DIR ? -1 : n->cat;
}

/* a look whose buildings want their proportions ([look] building_height):
 * each file that stands as one is made at least that tall for its width, so
 * a cottage isn't squashed flat; its node too, for its label and the camera */
static void stand_up(Scene *s)
{
    float r = look_building_height();
    if (r <= 0) return;
    for (uint32_t k = 0; k < s->nboxes; k++) {
        Box *b = &s->boxes[k];
        int c = box_kind(b);
        if (c < 0 || !render_kind_shaped(c)) continue;
        float h = r * fminf(b->w, b->d);
        if (h > b->h) { b->h = h; tree.n[b->id].h = h; }
    }
}

void relayout(void)
{
    render_kind_of = box_kind;
    if (desk_mode) { desk_relayout(); return; }
    layout_gen++;
    orders_apply(&tree);
    layout_build(&tree, &scene, show_hidden, isl, nisl);
    bury(&scene, isl, nisl);                     /* the network underground, if the look says so */
    landfill_build(&scene);                      /* the Trash: the Landfill, off to the right */
    { uint32_t nd; const Box *d = bury_digs(&nd); render_digs(d, nd); }
    if (nresults) layout_search(&tree, &scene, results, nresults, spots, &sbase);
    stand_up(&scene);
    apply_marks();
    render_upload(&scene);
    preview_assign(&scene);
    want_previews = 1;
    watch_set(&tree, scene.dirs, scene.ndirs);
    marks_changed = 0;
}

static int cmp_result(const void *a, const void *b)
{
    const Node *x = &tree.n[*(const uint32_t *)a], *y = &tree.n[*(const uint32_t *)b];
    if ((x->kind == K_DIR) != (y->kind == K_DIR)) return x->kind == K_DIR ? -1 : 1;
    return x->size < y->size ? 1 : x->size > y->size ? -1 : 0;     /* biggest first */
}

void fly_to_results(void)
{
    if (!nresults) return;
    float size = sbase.w * 0.62f > sbase.d * 1.1f ? sbase.w * 0.62f : sbase.d * 1.1f;
    focus = NONE;
    fly_to(sbase.x, sbase.z, size + 8);
}

static int in_scope(const uint32_t *sc, uint32_t n, uint32_t i)
{
    if (!n) return 1;
    for (uint32_t k = 0; k < n; k++) if (tree_within(&tree, i, sc[k]) && i != sc[k]) return 1;
    return 0;
}

/* Where a search will look: the folders Ctrl-selected, or else the folder whose
 * card is showing, or else everywhere. */
void pick_scope(void)
{
    nscope = 0;
    for (uint32_t k = 0; k < nsel && nscope < MAX_SCOPE; k++)
        if (tree_alive(&tree, sel[k]) && tree.n[sel[k]].kind == K_DIR && !top(sel[k])) scope[nscope++] = sel[k];
    if (!nsel && inspected != NONE && inspected != 0 && tree_alive(&tree, inspected) && tree.n[inspected].kind == K_DIR)
        scope[nscope++] = inspected;
    for (uint32_t a = 0; a < nscope;) {          /* a folder inside another one chosen adds nothing */
        int inside = 0;
        for (uint32_t b = 0; b < nscope; b++) if (a != b && tree_within(&tree, scope[a], scope[b])) inside = 1;
        if (inside) scope[a] = scope[--nscope]; else a++;
    }
}

void scope_words(const uint32_t *sc, uint32_t n, char *out, size_t cap)   /* "in Documents" */
{
    if (!n) { snprintf(out, cap, "everywhere"); return; }
    if (n == 1) {                                /* long names shortened */
        const char *nm = tree_name(&tree, sc[0]);
        if (strlen(nm) > 32) snprintf(out, cap, "in %.29s…", nm); else snprintf(out, cap, "in %s", nm);
        return;
    }
    snprintf(out, cap, "in %u folders", n);
}

void run_search(const char *q)
{
    nresults = total_matches = 0;
    recent_on = 0;
    for (uint32_t k = 0; k < nscope; k++) {
        if (!tree_alive(&tree, scope[k])) { scope[k--] = scope[--nscope]; continue; }
    }
    memcpy(shown_scope, scope, nscope * sizeof *scope);
    nshown_scope = nscope;
    snprintf(shown_query, sizeof shown_query, "%s", q);
    if (q[0])
        for (uint32_t i = 1; i < tree.count; i++) {
            Node *n = &tree.n[i];
            if (!show_hidden && n->hidden) continue;
            if (!strcasestr(tree_name(&tree, i), q) || !tree_alive(&tree, i) || !in_scope(scope, nscope, i)) continue;
            total_matches++;
            if (nresults < MAX_RESULTS) results[nresults++] = i;
        }
    qsort(results, nresults, sizeof *results, cmp_result);
    relayout_soon();
    if (nresults) pending_fly = SEARCH_BASE;
}

void clear_search(void)
{
    if (!nresults && !shown_query[0] && !recent_on) return;
    nresults = total_matches = 0;
    recent_on = 0;
    shown_query[0] = 0;
    if (focus == NONE) focus = 0;
    relayout_soon();
}

void prune_results(void)
{
    uint32_t k = 0;
    for (uint32_t r = 0; r < nresults; r++) if (tree_alive(&tree, results[r])) results[k++] = results[r];
    nresults = k;
}

/* open every folder on the way down to i, then fly to it there */
void go_to_location(uint32_t i)
{
    if (i == NONE || i >= tree.count || !tree_alive(&tree, i)) return;
    uint32_t chain[512]; int nc = 0;       /* top down, so each road ends behind the one before */
    for (uint32_t p = tree.n[i].parent; p != NONE && nc < 512; p = tree.n[p].parent) chain[nc++] = p;
    while (nc) open_dir(chain[--nc]);
    if (show_hidden == 0)
        for (uint32_t p = i; p != NONE; p = tree.n[p].parent)
            if (tree.n[p].hidden) { show_hidden = 1; break; }
    marked = i;
    relayout_soon();
    pending_fly = i;
}

/* ---- the drives -------------------------------------------------------------------- */

/* Filescape: fly over your folders.
 *
 *   filescape [FOLDER]        (default: your home folder)
 *
 * Folders are platforms, files are blocks on them (wider = bigger), and the tree
 * of folders runs away from you. Scanning happens in the background; the
 * landscape grows as folders are read. Nothing is drawn unless something moved. */
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <ctype.h>
#include <epoxy/gl.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "layout.h"
#include "math3d.h"
#include "render.h"
#include "scan.h"
#include "text.h"
#include "tree.h"

extern char **environ;

typedef struct { float tx, tz, yaw, pitch, dist; } Cam;

static Tree tree;
static Scene scene;
static Scanner *scanner;
static Cam cam = {0, 0, 0, 0.62f, 30}, cam_from, cam_to;
static double anim_t = 1;                 /* 0..1 while flying */
static uint32_t hover = NONE, focus = 0;
static int show_hidden = 0, win_w = 1280, win_h = 800;
static int mouse_x, mouse_y, need_pick = 0;

static const uint8_t WHITE[4] = {255, 255, 255, 255}, DIM[4] = {178, 171, 230, 255},
                     CYAN[4] = {79, 227, 255, 255}, PINK[4] = {255, 79, 216, 255},
                     PANEL[4] = {11, 8, 32, 200}, LABEL_BG[4] = {11, 8, 32, 150};

/* search: results gathered into one neighbourhood in front of the tree */
#define MAX_RESULTS 2000
static int typing = 0, swallow_slash = 0;
static char query[256], shown_query[256];
static uint32_t results[MAX_RESULTS], nresults = 0, total_matches = 0;
static Spot spots[MAX_RESULTS], sbase;
static uint32_t marked = NONE;               /* glows after "go to its location" */

/* right-click menu */
enum { M_GOTO, M_OPEN, M_SHOW, M_COPY, M_COUNT };
static int menu_open = 0, menu_x, menu_y, menu_sel = -1;
static uint32_t menu_target = NONE;
#define MENU_ROW 28

static double now(void) { return SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }

static void human(uint64_t b, char *out, size_t n)
{
    const char *u[] = {"bytes", "KB", "MB", "GB", "TB", "PB"};
    double v = (double)b;
    int i = 0;
    while (v >= 1000 && i < 5) { v /= 1000; i++; }
    if (i == 0) snprintf(out, n, "%llu bytes", (unsigned long long)b);
    else snprintf(out, n, v < 10 ? "%.1f %s" : "%.0f %s", v, u[i]);
}

static void group(uint64_t v, char *out, size_t n)       /* 1234567 -> 1,234,567 */
{
    char raw[32];
    snprintf(raw, sizeof raw, "%llu", (unsigned long long)v);
    size_t len = strlen(raw), o = 0;
    for (size_t i = 0; i < len && o + 2 < n; i++) {
        out[o++] = raw[i];
        if ((len - i - 1) % 3 == 0 && i + 1 < len) out[o++] = ',';
    }
    out[o] = 0;
}

static void eye_of(const Cam *c, float e[3])
{
    e[0] = c->tx + c->dist * sinf(c->yaw) * cosf(c->pitch);
    e[1] = c->dist * sinf(c->pitch);
    e[2] = c->tz + c->dist * cosf(c->yaw) * cosf(c->pitch);
}

static Mat4 view_proj(float eye[3])
{
    eye_of(&cam, eye);
    Mat4 p = mat_perspective(0.9f, (float)win_w / (float)win_h, 0.3f, 4000);
    Mat4 v = mat_lookat(eye[0], eye[1], eye[2], cam.tx, 0.6f, cam.tz);
    return mat_mul(p, v);
}

static void fly_to(float tx, float tz, float dist)
{
    cam_from = cam;
    cam_to = cam;
    cam_to.tx = tx; cam_to.tz = tz; cam_to.dist = dist;
    anim_t = 0;
}

static uint16_t open_count = 0;

static void open_dir(uint32_t i)            /* unfold a folder; its row goes to the back */
{
    Node *n = &tree.n[i];
    if (!n->collapsed) return;
    n->collapsed = 0;
    if (open_count < 65535) open_count++;
    n->opened = open_count;
}

/* fold a folder and everything opened inside it; rows behind move up */
static void close_dir(uint32_t i)
{
    static uint32_t *stack;
    static uint32_t cap;
    uint32_t sp = 0;
    if (!cap) { cap = 4096; stack = malloc(cap * sizeof *stack); }
    stack[sp++] = i;
    while (sp) {
        uint32_t d = stack[--sp];
        tree.n[d].collapsed = 1;
        for (uint32_t c = tree.n[d].first; c != NONE; c = tree.n[c].next) {
            if (tree.n[c].kind != K_DIR || tree.n[c].collapsed) continue;
            if (sp == cap) { cap *= 2; stack = realloc(stack, cap * sizeof *stack); }
            stack[sp++] = c;
        }
    }
    if (marked != NONE)                     /* the glow can't stay on something folded away */
        for (uint32_t p = tree.n[marked].parent; p != NONE; p = tree.n[p].parent)
            if (p == i) { marked = NONE; break; }
}

/* moving things: hold the left button on a file or folder and drag it */
static uint32_t pressed_on = NONE, carrying = NONE;
static uint32_t undo_node = NONE, undo_from = NONE;
static char notice[PATH_MAX * 2];
static double notice_at = 0;

static uint32_t pending_fly = NONE;     /* a folder just opened: fly once it is laid out */
static int tree_changed = 0;
static double last_layout = 0;

static void fly_to_node(uint32_t i)
{
    if (i == NONE || i >= tree.count) return;
    Node *n = &tree.n[i];
    if (n->kind == K_DIR && n->collapsed) {
        open_dir(i);
        tree_changed = 1; last_layout = 0;
        pending_fly = i;
        return;
    }
    if (n->kind == K_DIR) {
        /* frame the platform together with its row of subfolders, wherever that is */
        focus = i;
        float width = n->collapsed ? n->w : n->span;
        float nearz = n->z + n->d / 2, farz = n->z - n->d / 2;
        if (!n->collapsed)
            for (uint32_t c = n->first; c != NONE; c = tree.n[c].next) {
                Node *k = &tree.n[c];
                if (k->kind == K_DIR && (show_hidden || !k->hidden) && k->z - k->d / 2 < farz)
                    farz = k->z - k->d / 2;
            }
        float depth = nearz - farz;
        float size = width * 0.62f > depth * 1.1f ? width * 0.62f : depth * 1.1f;
        if (size > 3000) size = 3000;
        fly_to(n->x, (nearz + farz) / 2, size + 8);
    } else {
        focus = n->parent;
        fly_to(n->x, n->z, 7 + n->h);
    }
}

static void fit_all(void)
{
    if (scene.minx > scene.maxx) return;
    float wx = scene.maxx - scene.minx, wz = scene.maxz - scene.minz;
    float size = wx > wz ? wx : wz;
    focus = 0;
    fly_to((scene.minx + scene.maxx) / 2, (scene.minz + scene.maxz) / 2, size * 0.75f + 10);
}

static void open_node(uint32_t i)
{
    char path[PATH_MAX];
    if (i == NONE || tree_path(&tree, i, path, sizeof path)) return;
    pid_t pid;
    char *argv[] = {"xdg-open", path, NULL};
    posix_spawnp(&pid, "xdg-open", NULL, NULL, argv, environ);
}

static void relayout(void)
{
    layout_build(&tree, &scene, show_hidden);
    if (nresults) layout_search(&tree, &scene, results, nresults, spots, &sbase);
    render_upload(&scene);
}

/* ---- search -------------------------------------------------------------------- */

static int cmp_result(const void *a, const void *b)
{
    const Node *x = &tree.n[*(const uint32_t *)a], *y = &tree.n[*(const uint32_t *)b];
    if ((x->kind == K_DIR) != (y->kind == K_DIR)) return x->kind == K_DIR ? -1 : 1;
    return x->size < y->size ? 1 : x->size > y->size ? -1 : 0;     /* biggest first */
}

static void fly_to_results(void)
{
    if (!nresults) return;
    float size = sbase.w * 0.62f > sbase.d * 1.1f ? sbase.w * 0.62f : sbase.d * 1.1f;
    focus = NONE;
    fly_to(sbase.x, sbase.z, size + 8);
}

static void run_search(void)
{
    nresults = total_matches = 0;
    snprintf(shown_query, sizeof shown_query, "%s", query);
    if (query[0])
        for (uint32_t i = 1; i < tree.count; i++) {
            Node *n = &tree.n[i];
            if (!show_hidden && n->hidden) continue;
            if (!strcasestr(tree_name(&tree, i), query)) continue;
            total_matches++;
            if (nresults < MAX_RESULTS) results[nresults++] = i;
        }
    qsort(results, nresults, sizeof *results, cmp_result);
    tree_changed = 1; last_layout = 0;
    if (nresults) pending_fly = SEARCH_BASE;
}

static void clear_search(void)
{
    if (!nresults && !shown_query[0]) return;
    nresults = total_matches = 0;
    shown_query[0] = 0;
    tree_changed = 1; last_layout = 0;
}

/* open every folder on the way down to i, then fly to it there */
static void go_to_location(uint32_t i)
{
    if (i == NONE || i >= tree.count) return;
    {   /* top down, so each level's road ends behind the one before */
        uint32_t chain[512]; int nc = 0;
        for (uint32_t p = tree.n[i].parent; p != NONE && nc < 512; p = tree.n[p].parent) chain[nc++] = p;
        while (nc) open_dir(chain[--nc]);
    }
    if (show_hidden == 0)
        for (uint32_t p = i; p != NONE; p = tree.n[p].parent)
            if (tree.n[p].hidden) { show_hidden = 1; break; }
    marked = i;
    tree_changed = 1; last_layout = 0;
    pending_fly = i;
}

static void spawn(char *const argv[])
{
    pid_t pid;
    posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ);
}

static void say(const char *msg)
{
    snprintf(notice, sizeof notice, "%s", msg);
    notice_at = now();
}

static const char *short_name(uint32_t i)       /* the top folder shows its last part */
{
    const char *nm = tree_name(&tree, i);
    const char *sl = i == 0 ? strrchr(nm, '/') : NULL;
    return sl && sl[1] ? sl + 1 : nm;
}

/* where a drop at the pointer would go: a folder, or the folder a file is in */
static uint32_t drop_target(void)
{
    if (hover == NONE || hover >= tree.count) return NONE;
    return tree.n[hover].kind == K_DIR ? hover : tree.n[hover].parent;
}

/* move i into folder `to`, on disk and in the picture; returns 1 if it moved */
static int move_node(uint32_t i, uint32_t to, int is_undo)
{
    char msg[PATH_MAX * 2], src[PATH_MAX], dst[PATH_MAX];
    if (i == NONE || to == NONE || i == 0 || to == tree.n[i].parent) return 0;
    const char *nm = tree_name(&tree, i);
    if (scan_busy(scanner)) { say("Still scanning: wait for it to finish before moving things"); return 0; }
    if (tree_within(&tree, to, i)) { say("Can't move a folder into itself"); return 0; }
    if (tree.n[to].other_fs) {
        snprintf(msg, sizeof msg, "%s is on another drive: not moved", short_name(to)); say(msg); return 0;
    }
    if (tree_path(&tree, i, src, sizeof src) || tree_path(&tree, to, dst, sizeof dst)) return 0;
    size_t l = strlen(dst);
    if (l + strlen(nm) + 2 > sizeof dst) return 0;
    snprintf(dst + l, sizeof dst - l, "/%s", nm);
    struct stat st;
    if (lstat(dst, &st) == 0) {
        snprintf(msg, sizeof msg, "There's already a %s in %s: not moved", nm, short_name(to)); say(msg); return 0;
    }
    if (rename(src, dst) != 0) {
        if (errno == EXDEV) snprintf(msg, sizeof msg, "%s is on another drive: not moved", short_name(to));
        else snprintf(msg, sizeof msg, "Couldn't move %s: %s", nm, strerror(errno));
        say(msg);
        return 0;
    }
    uint32_t from = tree.n[i].parent;
    tree_move(&tree, i, to);
    if (is_undo) {
        undo_node = undo_from = NONE;
        snprintf(msg, sizeof msg, "Put %s back in %s", nm, short_name(to));
    } else {
        undo_node = i; undo_from = from;
        snprintf(msg, sizeof msg, "Moved %s into %s   Ctrl+Z: undo", nm, short_name(to));
    }
    say(msg);
    tree_changed = 1; last_layout = 0;
    return 1;
}

static void show_in_file_manager(uint32_t i)
{
    char path[PATH_MAX], uri[PATH_MAX * 3 + 16] = "array:string:file://", *o = uri + strlen(uri);
    if (i == NONE || tree_path(&tree, i, path, sizeof path)) return;
    for (const unsigned char *c = (const unsigned char *)path; *c; c++)
        if (isalnum(*c) || strchr("/-._~", *c)) *o++ = (char)*c;
        else o += sprintf(o, "%%%02X", *c);
    *o = 0;
    char *argv[] = {"dbus-send", "--session", "--type=method_call", "--dest=org.freedesktop.FileManager1",
                    "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1.ShowItems",
                    uri, "string:", NULL};
    spawn(argv);
}

static const char *menu_label(int k)
{
    int dir = menu_target != NONE && tree.n[menu_target].kind == K_DIR;
    switch (k) {
    case M_GOTO: return "Go to its location";
    case M_OPEN: return dir ? "Open in file manager" : "Open";
    case M_SHOW: return dir ? "Show in its parent folder" : "Show in file manager";
    default:     return "Copy path";
    }
}

static float menu_width(void)
{
    float w = 0;
    for (int k = 0; k < M_COUNT; k++) { float t = text_width(14, menu_label(k)); if (t > w) w = t; }
    return w + 32;
}

static int menu_item_at(int x, int y)
{
    if (!menu_open || x < menu_x || x > menu_x + menu_width()) return -1;
    int k = (y - menu_y - 30) / MENU_ROW;
    return y >= menu_y + 30 && k < M_COUNT ? k : -1;
}

static void menu_do(int k)
{
    uint32_t t = menu_target;
    menu_open = 0;
    if (t == NONE || t >= tree.count) return;
    char path[PATH_MAX];
    if (k == M_GOTO) go_to_location(t);
    else if (k == M_OPEN) open_node(t);
    else if (k == M_SHOW) show_in_file_manager(t);
    else if (k == M_COPY && !tree_path(&tree, t, path, sizeof path)) SDL_SetClipboardText(path);
}

static void draw_menu(void)
{
    if (!menu_open) return;
    float w = menu_width(), h = 30 + MENU_ROW * M_COUNT + 6;
    if (menu_x + w > win_w) menu_x = win_w - (int)w - 4;
    if (menu_y + h > win_h) menu_y = win_h - (int)h - 4;
    const uint8_t BG[4] = {18, 14, 44, 240}, EDGE[4] = {79, 227, 255, 255}, SEL[4] = {255, 79, 216, 110};
    text_rect(menu_x - 1, menu_y - 1, w + 2, h + 2, EDGE);
    text_rect(menu_x, menu_y, w, h, BG);
    char name[64];
    snprintf(name, sizeof name, "%s", tree_name(&tree, menu_target));
    text_draw(menu_x + 14, menu_y + 20, 12, name, DIM);
    for (int k = 0; k < M_COUNT; k++) {
        float y = menu_y + 30 + k * MENU_ROW;
        if (k == menu_sel) text_rect(menu_x + 3, y, w - 6, MENU_ROW, SEL);
        text_draw(menu_x + 14, y + 19, 14, menu_label(k), WHITE);
    }
}

/* ---- labels and the information bar ------------------------------------------ */

typedef struct { float x, y, depth; uint32_t id; } Cand;

static int cmp_cand(const void *a, const void *b)
{
    float d = ((const Cand *)a)->depth - ((const Cand *)b)->depth;
    return d < 0 ? -1 : d > 0;
}

#define OCC_CELL 8
static uint8_t *occ;
static int occ_w, occ_h;

static int occupy(float x0, float y0, float x1, float y1)
{
    int a = (int)(x0 / OCC_CELL), b = (int)(y0 / OCC_CELL), c = (int)(x1 / OCC_CELL), d = (int)(y1 / OCC_CELL);
    if (a < 0 || b < 0 || c >= occ_w || d >= occ_h) return 0;
    for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) if (occ[y * occ_w + x]) return 0;
    for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) occ[y * occ_w + x] = 1;
    return 1;
}

static void label(Mat4 vp, uint32_t id, float wx, float wy, float wz, int px, float maxd)
{
    float sx, sy, depth;
    if (!project(vp, wx, wy, wz, win_w, win_h, &sx, &sy, &depth) || depth > maxd) return;
    const char *nm = tree_name(&tree, id);
    char buf[96];
    if (id == 0) { const char *s = strrchr(nm, '/'); if (s && s[1]) nm = s + 1; }
    snprintf(buf, sizeof buf, "%s", nm);
    float w = text_width(px, buf);
    float x0 = sx - w / 2 - 4, y0 = sy + 4, x1 = sx + w / 2 + 4, y1 = sy + px + 10;
    if (!occupy(x0, y0, x1, y1)) return;
    float fade = depth < maxd * 0.6f ? 1 : 1 - (depth - maxd * 0.6f) / (maxd * 0.4f);
    uint8_t bg[4] = {LABEL_BG[0], LABEL_BG[1], LABEL_BG[2], (uint8_t)(LABEL_BG[3] * fade)};
    uint8_t fg[4] = {255, 255, 255, (uint8_t)(255 * fade)};
    if (tree.n[id].kind != K_DIR) { fg[0] = 216; fg[1] = 212; fg[2] = 240; }
    text_rect(x0, y0, x1 - x0, y1 - y0, bg);
    text_draw(sx - w / 2, y0 + px + 1, px, buf, fg);
}

static void draw_labels(Mat4 vp)
{
    int need_w = win_w / OCC_CELL + 1, need_h = win_h / OCC_CELL + 1;
    if (need_w != occ_w || need_h != occ_h) { occ_w = need_w; occ_h = need_h; occ = realloc(occ, (size_t)occ_w * occ_h); }
    memset(occ, 0, (size_t)occ_w * occ_h);
    /* keep the bars clear */
    for (int y = 0; y < 5; y++) memset(occ + y * occ_w, 1, (size_t)occ_w);
    for (int y = occ_h - 9; y < occ_h; y++) if (y >= 0) memset(occ + y * occ_w, 1, (size_t)occ_w);

    /* the search neighbourhood: its heading, then every result's name */
    if (nresults) {
        float sx, sy, depth;
        if (project(vp, sbase.x, PLATFORM_H, sbase.z + sbase.d / 2, win_w, win_h, &sx, &sy, &depth)) {
            char h[320];
            snprintf(h, sizeof h, "Search: \u201c%s\u201d", shown_query);
            float w = text_width(15, h);
            if (occupy(sx - w / 2 - 6, sy + 6, sx + w / 2 + 6, sy + 30)) {
                text_rect(sx - w / 2 - 6, sy + 6, w + 12, 24, LABEL_BG);
                text_draw(sx - w / 2, sy + 24, 15, h, PINK);
            }
        }
        for (uint32_t k = 0; k < nresults; k++)
            label(vp, results[k], spots[k].x, PLATFORM_H + spots[k].h, spots[k].z, 12, 140);
    }

    static Cand *cand;
    static uint32_t cap;
    uint32_t n = 0;
    if (scene.ndirs > cap) { cap = scene.ndirs; cand = realloc(cand, cap * sizeof *cand); }
    for (uint32_t k = 0; k < scene.ndirs; k++) {
        uint32_t id = scene.dirs[k];
        Node *d = &tree.n[id];
        float sx, sy, depth;
        if (!project(vp, d->x, PLATFORM_H, d->z + d->d / 2, win_w, win_h, &sx, &sy, &depth)) continue;
        if (sx < -200 || sx > win_w + 200 || sy < -50 || sy > win_h + 50 || depth > 320) continue;
        cand[n++] = (Cand){sx, sy, depth, id};
    }
    qsort(cand, n, sizeof *cand, cmp_cand);
    int shown = 0;
    for (uint32_t k = 0; k < n && shown < 400; k++) {
        Node *d = &tree.n[cand[k].id];
        label(vp, cand[k].id, d->x, PLATFORM_H, d->z + d->d / 2, cand[k].depth < 70 ? 14 : 12, 320);
        shown++;
        /* close up: name the files on this platform too */
        if (cand[k].depth < 26)
            for (uint32_t c = d->first; c != NONE; c = tree.n[c].next) {
                Node *f = &tree.n[c];
                if (f->kind == K_DIR || (!show_hidden && f->hidden)) continue;
                label(vp, c, f->x, PLATFORM_H + f->h, f->z, 11, 26);
            }
    }
}

static void draw_hud(void)
{
    char a[PATH_MAX], b[64], c[64], line[PATH_MAX + 128];
    /* top: where we are, and the scan */
    text_rect(0, 0, (float)win_w, 34, PANEL);
    float x = text_draw(14, 23, 15, "FILESCAPE", CYAN);
    if (focus != NONE && !tree_path(&tree, focus, a, sizeof a)) text_draw(x + 16, 23, 14, a, WHITE);
    else if (nresults || shown_query[0]) {
        char r[400], t1[32], t2[32];
        group(nresults, t1, sizeof t1); group(total_matches, t2, sizeof t2);
        if (!total_matches) snprintf(r, sizeof r, "Nothing found for \u201c%s\u201d   Esc: clear", shown_query);
        else if (total_matches > nresults)
            snprintf(r, sizeof r, "Biggest %s of %s results for \u201c%s\u201d   Esc: clear", t1, t2, shown_query);
        else snprintf(r, sizeof r, "%s result%s for \u201c%s\u201d   Esc: clear", t1, nresults == 1 ? "" : "s", shown_query);
        text_draw(x + 16, 23, 14, r, PINK);
    }
    if (typing) {                       /* the search box */
        float bw = 520, bx = (win_w - bw) / 2;
        const uint8_t EDGE[4] = {255, 79, 216, 255}, BG[4] = {18, 14, 44, 240};
        text_rect(bx - 1, 45, bw + 2, 46, EDGE);
        text_rect(bx, 46, bw, 44, BG);
        float qx = text_draw(bx + 14, 74, 16, "Search ", PINK);
        qx = text_draw(qx + 4, 74, 16, query, WHITE);
        if ((SDL_GetTicks() / 500) % 2 == 0) text_rect(qx + 2, 58, 2, 22, WHITE);
        text_draw(bx + bw - text_width(11, "Enter: find   Esc: cancel") - 12, 74, 11, "Enter: find   Esc: cancel", DIM);
    }
    group(tree.files, b, sizeof b);
    group(tree.dirs, c, sizeof c);
    char sz[32];
    human(tree.bytes, sz, sizeof sz);
    snprintf(line, sizeof line, "%s%s files · %s folders · %s", scan_busy(scanner) ? "Scanning… " : "", b, c, sz);
    text_draw(win_w - text_width(13, line) - 14, 22, 13, line, scan_busy(scanner) ? PINK : DIM);

    /* bottom: what's under the mouse, and the controls */
    text_rect(0, (float)win_h - 66, (float)win_w, 66, PANEL);
    if (hover != NONE && hover < tree.count) {
        Node *n = &tree.n[hover];
        human(n->size, sz, sizeof sz);
        char when[64] = "";
        time_t t = (time_t)n->mtime;
        strftime(when, sizeof when, "%-d %b %Y, %H:%M", localtime(&t));
        if (n->kind == K_DIR) {
            group(n->nfiles, b, sizeof b);
            group(n->ndirs, c, sizeof c);
            snprintf(line, sizeof line, "folder · %s file%s · %s subfolder%s · %s inside%s%s",
                     b, n->nfiles == 1 ? "" : "s", c, n->ndirs == 1 ? "" : "s", sz,
                     n->collapsed && n->ndirs ? " · double-click to open" : "",
                     n->other_fs ? " · on another drive (not scanned)" : "");
        } else {
            snprintf(line, sizeof line, "%s · modified %s", sz, when);
        }
        if (nresults && n->parent != NONE && !tree_path(&tree, n->parent, a, sizeof a)) {
            size_t l = strlen(line);
            snprintf(line + l, sizeof line - l, " · in %s", a);
        }
        float x2 = text_draw(14, (float)win_h - 42, 15, tree_name(&tree, hover), WHITE);
        text_draw(x2 + 14, (float)win_h - 42, 13, line, DIM);
    }
    text_draw(14, (float)win_h - 16, 12,
              "Double-click: open / close   Drag a file or folder: move it   Drag ground: slide   Right-drag: turn   Wheel: zoom   Right-click: menu   "
              "/: search   Ctrl+Z: undo move   Backspace: up   H: hidden   F: see all   Q: quit", DIM);
}

/* what's being carried, next to the pointer */
static void draw_carry(void)
{
    if (carrying == NONE) return;
    uint32_t to = drop_target();
    char line[PATH_MAX];
    const uint8_t *col = PINK;
    if (to == NONE) snprintf(line, sizeof line, "%s   (drop on a folder; Esc: cancel)", tree_name(&tree, carrying));
    else if (to == tree.n[carrying].parent) { snprintf(line, sizeof line, "%s   (already here)", tree_name(&tree, carrying)); col = DIM; }
    else if (tree_within(&tree, to, carrying)) { snprintf(line, sizeof line, "%s   (can't go inside itself)", tree_name(&tree, carrying)); col = DIM; }
    else snprintf(line, sizeof line, "Move %s into %s", tree_name(&tree, carrying), short_name(to));
    float w = text_width(14, line), x = mouse_x + 18, y = mouse_y + 10;
    if (x + w + 16 > win_w) x = win_w - w - 16;
    text_rect(x - 8, y, w + 16, 26, PANEL);
    text_draw(x, y + 18, 14, line, col);
}

static void draw_notice(void)
{
    if (!notice[0]) return;
    float w = text_width(14, notice), x = (win_w - w) / 2, y = win_h - 108;
    const uint8_t EDGE[4] = {255, 79, 216, 255}, BG[4] = {18, 14, 44, 235};
    text_rect(x - 15, y - 1, w + 30, 34, EDGE);
    text_rect(x - 14, y, w + 28, 32, BG);
    text_draw(x, y + 21, 14, notice, WHITE);
}

/* ---- main --------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    /* start at home unless given a folder that exists; given a file, its folder */
    char root[PATH_MAX];
    const char *home = getenv("HOME");
    if (!home || !*home) home = "/";
    const char *start = argc > 1 && argv[1][0] ? argv[1] : home;
    if (!realpath(start, root)) {
        fprintf(stderr, "filescape: can't open %s, showing your home folder\n", start);
        if (!realpath(home, root)) snprintf(root, sizeof root, "/");
    }
    struct stat st;
    if (stat(root, &st) == 0 && !S_ISDIR(st.st_mode)) {
        char *slash = strrchr(root, '/');
        if (slash && slash != root) *slash = 0; else snprintf(root, sizeof root, "/");
    }

    if (SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);
    char title[PATH_MAX + 16];
    snprintf(title, sizeof title, "Filescape - %s", root);
    SDL_Window *win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h,
                                       SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_GLContext gl = SDL_GL_CreateContext(win);
    if (!gl) { fprintf(stderr, "OpenGL 3.3: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetSwapInterval(1);
    SDL_StopTextInput();                    /* typed text only while searching */
    glEnable(GL_MULTISAMPLE);
    render_init();
    if (text_init()) return 1;

    unsigned wake = SDL_RegisterEvents(1);
    tree_init(&tree);
    scanner = scan_start(&tree, root, wake);

    int running = 1, dirty = 1, dragging = 0, button = 0, down_x = 0, down_y = 0, mouse_in = 0;
    double prev = now();
    int first_fit = 1;
    while (running) {
        SDL_Event ev;
        int animating = anim_t < 1;
        int have = animating || dirty ? SDL_PollEvent(&ev)
                 : SDL_WaitEventTimeout(&ev, tree_changed || typing ? 100 : notice[0] ? 250 : 1000);
        if (notice[0] && now() - notice_at > 6) { notice[0] = 0; dirty = 1; }
        if (typing) dirty = 1;
        for (; have; have = SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT: running = 0; break;
            case SDL_WINDOWEVENT:
                if (ev.window.event == SDL_WINDOWEVENT_LEAVE) { mouse_in = 0; need_pick = 1; }
                if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
                    SDL_GL_GetDrawableSize(win, &win_w, &win_h);
                dirty = 1;
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (menu_open) {            /* a click on the menu picks; anywhere else closes it */
                    int k = menu_item_at(ev.button.x, ev.button.y);
                    if (k >= 0 && ev.button.button == SDL_BUTTON_LEFT) menu_do(k);
                    menu_open = 0; dirty = 1; button = 0;
                    break;
                }
                button = ev.button.button; dragging = 0;
                down_x = ev.button.x; down_y = ev.button.y;
                pressed_on = button == SDL_BUTTON_LEFT && hover != NONE && hover != 0 ? hover : NONE;
                break;
            case SDL_MOUSEBUTTONUP:
                if (!button) break;     /* the press closed the menu */
                if (carrying != NONE) {             /* dropped: move it there */
                    move_node(carrying, drop_target(), 0);
                    carrying = NONE;
                } else if (!dragging && ev.button.button == SDL_BUTTON_LEFT && hover != NONE
                           && ev.button.clicks == 2) {
                    /* double-click: a file opens in its app; a folder opens or closes */
                    Node *hn = &tree.n[hover];
                    if (hn->kind != K_DIR) open_node(hover);
                    else if (hn->collapsed) fly_to_node(hover);
                    else if (hover != 0) { close_dir(hover); tree_changed = 1; last_layout = 0; focus = hover; }
                }
                pressed_on = NONE;
                dirty = 1; need_pick = 1;
                if (!dragging && ev.button.button == SDL_BUTTON_RIGHT && hover != NONE) {
                    menu_open = 1; menu_target = hover; menu_sel = -1;
                    menu_x = ev.button.x + 2; menu_y = ev.button.y + 2;
                    dirty = 1;
                }
                button = 0; dragging = 0;
                break;
            case SDL_MOUSEMOTION: {
                mouse_x = ev.motion.x; mouse_y = ev.motion.y; mouse_in = 1;
                if (menu_open) { menu_sel = menu_item_at(mouse_x, mouse_y); dirty = 1; break; }
                if (button && (abs(mouse_x - down_x) > 3 || abs(mouse_y - down_y) > 3)) dragging = 1;
                if (dragging && button == SDL_BUTTON_RIGHT) {      /* right-drag turns, left-drag moves */
                    cam.yaw -= ev.motion.xrel * 0.006f;
                    cam.pitch += ev.motion.yrel * 0.005f;
                    if (cam.pitch < 0.08f) cam.pitch = 0.08f;
                    if (cam.pitch > 1.5f) cam.pitch = 1.5f;
                    anim_t = 1;
                } else if (dragging && pressed_on != NONE) {
                    carrying = pressed_on;          /* carrying it to a new folder */
                } else if (dragging) {
                    float k = cam.dist * 0.0016f;
                    float rx = cosf(cam.yaw), rz = -sinf(cam.yaw), fx = -sinf(cam.yaw), fz = -cosf(cam.yaw);
                    cam.tx -= (rx * ev.motion.xrel - fx * ev.motion.yrel) * k;
                    cam.tz -= (rz * ev.motion.xrel - fz * ev.motion.yrel) * k;
                    anim_t = 1;
                }
                need_pick = 1; dirty = 1;
                break;
            }
            case SDL_MOUSEWHEEL:
                cam.dist *= powf(0.87f, (float)ev.wheel.y);
                if (cam.dist < 2) cam.dist = 2;
                if (cam.dist > 6000) cam.dist = 6000;
                anim_t = 1; need_pick = 1; dirty = 1;
                break;
            case SDL_TEXTINPUT:
                if (typing) {
                    if (swallow_slash && !strcmp(ev.text.text, "/")) { swallow_slash = 0; break; }
                    swallow_slash = 0;
                    size_t l = strlen(query);
                    if (l + strlen(ev.text.text) < sizeof query - 1) strcat(query, ev.text.text);
                    dirty = 1;
                }
                break;
            case SDL_KEYDOWN: {
                SDL_Keycode k = ev.key.keysym.sym;
                dirty = 1;
                if (menu_open) {
                    if (k == SDLK_ESCAPE) menu_open = 0;
                    else if (k == SDLK_DOWN) menu_sel = (menu_sel + 1) % M_COUNT;
                    else if (k == SDLK_UP) menu_sel = (menu_sel + M_COUNT - 1) % M_COUNT;
                    else if (k == SDLK_RETURN && menu_sel >= 0) menu_do(menu_sel);
                    break;
                }
                if (typing) {
                    if (k == SDLK_ESCAPE) { typing = 0; SDL_StopTextInput(); }
                    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) { typing = 0; SDL_StopTextInput(); run_search(); }
                    else if (k == SDLK_BACKSPACE && query[0]) {
                        size_t l = strlen(query);
                        do l--; while (l > 0 && ((unsigned char)query[l] & 0xC0) == 0x80);   /* whole UTF-8 letter */
                        query[l] = 0;
                    }
                    break;
                }
                if (k == SDLK_z && (ev.key.keysym.mod & KMOD_CTRL)) {
                    if (undo_node != NONE) move_node(undo_node, undo_from, 1);
                    else say("Nothing to undo");
                    break;
                }
                if (k == SDLK_ESCAPE && carrying != NONE) { carrying = NONE; pressed_on = NONE; dragging = 0; break; }
                if (k == SDLK_SLASH || (k == SDLK_f && (ev.key.keysym.mod & KMOD_CTRL))) {
                    typing = 1; swallow_slash = k == SDLK_SLASH; query[0] = 0;
                    SDL_StartTextInput();
                    break;
                }
                float step = cam.dist * 0.08f;
                float fx = -sinf(cam.yaw), fz = -cosf(cam.yaw), rx = cosf(cam.yaw), rz = -sinf(cam.yaw);
                if (k == SDLK_q) running = 0;
                else if (k == SDLK_ESCAPE) { clear_search(); marked = NONE; }
                else if (k == SDLK_TAB) fly_to_results();
                else if (k == SDLK_BACKSPACE && focus != NONE && tree.n[focus].parent != NONE) fly_to_node(tree.n[focus].parent);
                else if (k == SDLK_HOME) fly_to_node(0);
                else if (k == SDLK_f) fit_all();
                else if (k == SDLK_h) { show_hidden = !show_hidden; tree_changed = 1; last_layout = 0; }
                else if (k == SDLK_c) {
                    uint32_t t = hover != NONE && tree.n[hover].kind == K_DIR ? hover : focus;
                    if (t != NONE) { if (tree.n[t].collapsed) open_dir(t); else if (t != 0) close_dir(t); tree_changed = 1; last_layout = 0; }
                }
                else if (k == SDLK_e && focus != NONE) {
                    /* open every folder inside the focused one */
                    uint32_t stack[4096]; int sp = 0;
                    stack[sp++] = focus;
                    while (sp) {
                        uint32_t d = stack[--sp];
                        open_dir(d);
                        for (uint32_t c = tree.n[d].first; c != NONE; c = tree.n[c].next)
                            if (tree.n[c].kind == K_DIR && sp < 4096) stack[sp++] = c;
                    }
                    tree_changed = 1; last_layout = 0; pending_fly = focus;
                }
                else if (k == SDLK_RETURN) open_node(hover != NONE ? hover : focus);
                else if (k == SDLK_UP || k == SDLK_w) { cam.tx += fx * step; cam.tz += fz * step; }
                else if (k == SDLK_DOWN || k == SDLK_s) { cam.tx -= fx * step; cam.tz -= fz * step; }
                else if (k == SDLK_LEFT || k == SDLK_a) { cam.tx -= rx * step; cam.tz -= rz * step; }
                else if (k == SDLK_RIGHT || k == SDLK_d) { cam.tx += rx * step; cam.tz += rz * step; }
                else if (k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_KP_PLUS) cam.dist *= 0.8f;
                else if (k == SDLK_MINUS || k == SDLK_KP_MINUS) cam.dist *= 1.25f;
                need_pick = 1; dirty = 1;
                break;
            }
            default:
                if (ev.type == wake) { if (scan_merge(scanner, &tree)) tree_changed = 1; }
                break;
            }
        }
        /* new folders found: lay out again, at most a few times a second while scanning */
        double t = now();
        if (scan_busy(scanner) && scan_merge(scanner, &tree)) tree_changed = 1;
        if (tree_changed && (t - last_layout > 0.4 || !scan_busy(scanner))) {
            relayout();
            last_layout = t;
            tree_changed = 0;
            dirty = 1; need_pick = 1;
            if (pending_fly == SEARCH_BASE) { pending_fly = NONE; fly_to_results(); }
            else if (pending_fly != NONE) { uint32_t f = pending_fly; pending_fly = NONE; fly_to_node(f); }
            else if (first_fit) fly_to_node(0);
            if (first_fit && !scan_busy(scanner)) first_fit = 0;
        }
        if (anim_t < 1) {
            anim_t += (t - prev) / 0.7;
            if (anim_t > 1) anim_t = 1;
            float e = (float)(anim_t < 0.5 ? 4 * anim_t * anim_t * anim_t : 1 - pow(-2 * anim_t + 2, 3) / 2);
            cam.tx = cam_from.tx + (cam_to.tx - cam_from.tx) * e;
            cam.tz = cam_from.tz + (cam_to.tz - cam_from.tz) * e;
            cam.dist = cam_from.dist * powf(cam_to.dist / cam_from.dist, e);
            dirty = 1; need_pick = 1;
        }
        prev = t;
        if (!dirty) continue;

        float eye[3];
        Mat4 vp = view_proj(eye);
        if (need_pick) {          /* not over the bars, and only once the mouse has been in */
            int over_bar = mouse_y < 34 || mouse_y > win_h - 66;
            hover = mouse_in && !over_bar && !menu_open ? render_pick(vp, win_w, win_h, mouse_x, mouse_y) : NONE;
            if (hover == SEARCH_BASE) hover = NONE;
            need_pick = 0;
        }
        uint32_t lit = carrying != NONE ? drop_target() : hover != NONE ? hover : marked;
        render_scene(vp, eye, cam.dist, lit, focus, win_w, win_h);
        draw_labels(vp);
        draw_hud();
        draw_menu();
        draw_carry();
        draw_notice();
        text_flush(win_w, win_h);
        SDL_GL_SwapWindow(win);
        dirty = 0;
    }
    scan_stop(scanner);
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

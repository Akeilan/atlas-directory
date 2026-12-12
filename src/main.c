/* Filescape: fly over your folders.
 *
 *   filescape [FOLDER]        (default: your home folder)
 *
 * Folders are platforms, files are blocks on them (taller = bigger), and the tree
 * of folders runs away from you. Scanning happens in the background; the
 * landscape grows as folders are read. Nothing is drawn unless something moved. */
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <epoxy/gl.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

static uint32_t pending_fly = NONE;     /* a folder just opened: fly once it is laid out */
static int tree_changed = 0;
static double last_layout = 0;

static void fly_to_node(uint32_t i)
{
    if (i == NONE || i >= tree.count) return;
    Node *n = &tree.n[i];
    if (n->kind == K_DIR && n->collapsed) {
        n->collapsed = 0;
        tree_changed = 1; last_layout = 0;
        pending_fly = i;
        return;
    }
    if (n->kind == K_DIR) {
        /* frame the platform together with the row of subfolders behind it */
        focus = i;
        float width = n->collapsed ? n->w : n->span, depth = n->d, back = 0;
        if (!n->collapsed)
            for (uint32_t c = n->first; c != NONE; c = tree.n[c].next)
                if (tree.n[c].kind == K_DIR && tree.n[c].d > back && (show_hidden || !tree.n[c].hidden))
                    back = tree.n[c].d;
        if (back > 0) depth += 5.0f + back;
        float size = width * 0.62f > depth * 1.1f ? width * 0.62f : depth * 1.1f;
        if (size > 3000) size = 3000;
        fly_to(n->x, n->z + n->d / 2 - depth / 2, size + 8);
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
    render_upload(&scene);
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
                     n->collapsed && n->ndirs ? " · click to open" : "",
                     n->other_fs ? " · on another drive (not scanned)" : "");
        } else {
            snprintf(line, sizeof line, "%s · modified %s", sz, when);
        }
        float x2 = text_draw(14, (float)win_h - 42, 15, tree_name(&tree, hover), WHITE);
        text_draw(x2 + 14, (float)win_h - 42, 13, line, DIM);
    }
    text_draw(14, (float)win_h - 16, 12,
              "Drag: turn   Right-drag: move   Wheel: zoom   Click: fly to   Double-click / Enter: open   "
              "Backspace: up   C: fold   E: open all inside   H: hidden files   F: see all   Esc: quit", DIM);
}

/* ---- main --------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    char root[PATH_MAX];
    const char *start = argc > 1 ? argv[1] : getenv("HOME");
    if (!start || !realpath(start, root)) { fprintf(stderr, "filescape: can't open %s\n", start ? start : "?"); return 1; }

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
                 : SDL_WaitEventTimeout(&ev, tree_changed ? 100 : 1000);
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
                button = ev.button.button; dragging = 0;
                down_x = ev.button.x; down_y = ev.button.y;
                break;
            case SDL_MOUSEBUTTONUP:
                if (!dragging && ev.button.button == SDL_BUTTON_LEFT && hover != NONE) {
                    if (ev.button.clicks >= 2) open_node(hover);
                    else fly_to_node(hover);
                }
                button = 0; dragging = 0;
                break;
            case SDL_MOUSEMOTION: {
                mouse_x = ev.motion.x; mouse_y = ev.motion.y; mouse_in = 1;
                if (button && (abs(mouse_x - down_x) > 3 || abs(mouse_y - down_y) > 3)) dragging = 1;
                if (dragging && button == SDL_BUTTON_LEFT) {
                    cam.yaw -= ev.motion.xrel * 0.006f;
                    cam.pitch += ev.motion.yrel * 0.005f;
                    if (cam.pitch < 0.08f) cam.pitch = 0.08f;
                    if (cam.pitch > 1.5f) cam.pitch = 1.5f;
                    anim_t = 1;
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
            case SDL_KEYDOWN: {
                SDL_Keycode k = ev.key.keysym.sym;
                float step = cam.dist * 0.08f;
                float fx = -sinf(cam.yaw), fz = -cosf(cam.yaw), rx = cosf(cam.yaw), rz = -sinf(cam.yaw);
                if (k == SDLK_ESCAPE || k == SDLK_q) running = 0;
                else if (k == SDLK_BACKSPACE && focus != NONE && tree.n[focus].parent != NONE) fly_to_node(tree.n[focus].parent);
                else if (k == SDLK_HOME) fly_to_node(0);
                else if (k == SDLK_f) fit_all();
                else if (k == SDLK_h) { show_hidden = !show_hidden; tree_changed = 1; last_layout = 0; }
                else if (k == SDLK_c) {
                    uint32_t t = hover != NONE && tree.n[hover].kind == K_DIR ? hover : focus;
                    if (t != NONE) { tree.n[t].collapsed = !tree.n[t].collapsed; tree_changed = 1; last_layout = 0; }
                }
                else if (k == SDLK_e && focus != NONE) {
                    /* open every folder inside the focused one */
                    uint32_t stack[4096]; int sp = 0;
                    stack[sp++] = focus;
                    while (sp) {
                        uint32_t d = stack[--sp];
                        tree.n[d].collapsed = 0;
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
            if (pending_fly != NONE) { uint32_t f = pending_fly; pending_fly = NONE; fly_to_node(f); }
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
            hover = mouse_in && !over_bar ? render_pick(vp, win_w, win_h, mouse_x, mouse_y) : NONE;
            need_pick = 0;
        }
        render_scene(vp, eye, cam.dist, hover, focus, win_w, win_h);
        draw_labels(vp);
        draw_hud();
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

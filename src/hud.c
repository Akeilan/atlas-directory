/* Atlas: labels, the information bar, the text box drawn, and the box at the
 * top (a copy going on, a name taken, delete for good?). Split from main.c. */
#define _GNU_SOURCE
#include "look.h"
#include "app.h"
#include "timetext.h"

static Btn btns[8];
static int nbtn;

typedef struct { float x, y, depth; uint32_t id; } Cand;

static int cmp_cand(const void *a, const void *b)
{
    float d = ((const Cand *)a)->depth - ((const Cand *)b)->depth;
    return d < 0 ? -1 : d > 0;
}

#define OCC_CELL 4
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

/* room for a strip from (x, y) along (dx, dy) (a unit step), len long and
 * half thick: taken if every cell under it is free */
static int occupy_strip(float x, float y, float dx, float dy, float len, float half)
{
    for (int pass = 0; pass < 2; pass++)
        for (float t = 0; t <= len; t += OCC_CELL / 2.0f) {
            float px = x + dx * t, py = y + dy * t;
            int a = (int)((px - half) / OCC_CELL), b = (int)((py - half) / OCC_CELL);
            int c = (int)((px + half) / OCC_CELL), d = (int)((py + half) / OCC_CELL);
            if (px - half < 0 || py - half < 0 || c >= occ_w || d >= occ_h) return 0;
            for (int yy = b; yy <= d; yy++)
                for (int xx = a; xx <= c; xx++) {
                    if (!pass && occ[yy * occ_w + xx]) return 0;
                    if (pass) occ[yy * occ_w + xx] = 1;
                }
        }
    return 1;
}

/* a name as a tag: turned 45 degrees to the right, its right-hand end on a
 * short stem from the file's top (or the folder's front edge), the rest
 * sticking up and away to the left, so its neighbours' tags stand beside it.
 * If blocked, try a slightly taller parallel stem, then up-right, then a
 * horizontal pill above. Past 60% of maxd it fades. */
#define TAG_TURN 0.78539816f
static void tag_draw(Mat4 vp, uint32_t id, float wx, float wy, float wz, int px, float maxd, float alpha_mul, int force)
{
    float sx, sy, depth;
    if (!project(vp, wx, wy, wz, view_w(), win_h, &sx, &sy, &depth) || depth > maxd) return;
    if (alpha_mul <= 0.02f) return;
    sy -= 2.0f;                                             /* clear the block roof slightly */
    char buf[96];
    snprintf(buf, sizeof buf, "%s", short_name(id));
    float w = text_width(px, buf), pad = 5, hh = (px + 8) / 2.0f;
    float half = hh - 6.0f;
    if (half < 3.0f) half = 3.0f;
    const float ux_l = -0.70710678f, uy_u = -0.70710678f;   /* up and left */
    const float ux_r =  0.70710678f;                        /* up and right */
    float stem = 7.0f;
    int mode = -1;                                          /* 0=up-left, 1=up-right, 2=horiz-above */
    if (occupy_strip(sx + ux_l * 7.0f, sy + uy_u * 7.0f, ux_l, uy_u, w + 2 * pad, half)) { mode = 0; stem = 7.0f; }
    else if (occupy_strip(sx + ux_l * 24.0f, sy + uy_u * 24.0f, ux_l, uy_u, w + 2 * pad, half)) { mode = 0; stem = 24.0f; }
    else if (occupy_strip(sx + ux_r * 7.0f, sy + uy_u * 7.0f, ux_r, uy_u, w + 2 * pad, half)) { mode = 1; stem = 7.0f; }
    else if (occupy_strip(sx + ux_r * 24.0f, sy + uy_u * 24.0f, ux_r, uy_u, w + 2 * pad, half)) { mode = 1; stem = 24.0f; }
    else if (occupy(sx - w / 2 - pad, sy - 2 * hh - 4, sx + w / 2 + pad, sy - 4)) mode = 2;
    else if (force) mode = 2;
    else return;
    float fade = (depth < maxd * 0.6f ? 1.0f : 1.0f - (depth - maxd * 0.6f) / (maxd * 0.4f)) * alpha_mul;
    uint8_t fg[4] = {LC(LK_TEXT), (uint8_t)(255 * fade)};
    if (tree.n[id].kind != K_DIR) memcpy(fg, LB(LK_FILE_TEXT), 3);
    if (is_sel(id)) memcpy(fg, LB(LK_CHOSEN_TEXT), 3);
    uint8_t bg[4] = {LABEL_BG[0], LABEL_BG[1], LABEL_BG[2], (uint8_t)((LABEL_BG[3] > 220 ? LABEL_BG[3] : 220) * fade)};
    if (mode == 0) {
        text_turn(sx, sy, TAG_TURN);
        float x0 = sx - stem - w - 2 * pad;                 /* laid out square, then turned round the file */
        text_rect(sx - stem, sy - 0.75f, stem, 1.5f, fg);   /* the stem */
        text_rect(x0, sy - hh, w + 2 * pad, 2 * hh, bg);    /* the tag */
        text_rect(sx - stem - 2, sy - hh, 2, 2 * hh, fg);   /* its edge on the stem's side */
        text_draw(x0 + pad - 1, sy + px * 0.36f, px, buf, fg);
        text_turn(0, 0, 0);
    } else if (mode == 1) {
        text_turn(sx, sy, -TAG_TURN);
        float x0 = sx + stem;                               /* up and right, reading left-to-right */
        text_rect(sx, sy - 0.75f, stem, 1.5f, fg);          /* the stem */
        text_rect(x0, sy - hh, w + 2 * pad, 2 * hh, bg);    /* the tag */
        text_rect(x0, sy - hh, 2, 2 * hh, fg);              /* its edge on the stem's side */
        text_draw(x0 + pad + 1, sy + px * 0.36f, px, buf, fg);
        text_turn(0, 0, 0);
    } else {
        float x0 = sx - w / 2 - pad, y0 = sy - 2 * hh - 4;
        if (force) occupy(x0, y0, x0 + w + 2 * pad, y0 + 2 * hh);
        text_rect(x0, y0, w + 2 * pad, 2 * hh, bg);
        text_rect(x0, y0 + 2 * hh - 2, w + 2 * pad, 2, fg);
        text_draw(x0 + pad, y0 + hh + px * 0.36f, px, buf, fg);
    }
}

static void tag(Mat4 vp, uint32_t id, float wx, float wy, float wz, int px, float maxd)
{
    tag_draw(vp, id, wx, wy, wz, px, maxd, 1.0f, 0);
}

/* a folder's name lying along the last stretch of road into it, reading the
 * way the road runs (kept the right way up), up against the folder's edge:
 * where the layout gives its roads
 * (its way). 0: it doesn't, or the name won't go there */
static int road_label(Mat4 vp, uint32_t id, int px, float maxd)
{
    const Node *n = &tree.n[id];
    uint32_t from = n->parent != NONE && tree.n[n->parent].kind == K_DIR ? n->parent : NONE;
    float P[64 * 3];
    int np = layout_way(&tree, &scene, isl, nisl, from, id, P, 64);
    if (np < 2) return 0;
    float *a = &P[(np - 2) * 3], *b = &P[(np - 1) * 3];   /* the last stretch: to the folder's middle */
    float dx = b[0] - a[0], dz = b[2] - a[2], l = sqrtf(dx * dx + dz * dz);
    if (l < 1e-3f) return 0;
    float in = n->d / 2 < l * 0.9f ? n->d / 2 : l * 0.9f;  /* stop at its edge */
    float ex = b[0] - dx / l * in, ez = b[2] - dz / l * in, y = deck_y(n) - n->h + 0.15f;
    float s0x, s0y, s1x, s1y, d0, d1;
    if (!project(vp, a[0], y, a[2], view_w(), win_h, &s0x, &s0y, &d0) ||
        !project(vp, ex, y, ez, view_w(), win_h, &s1x, &s1y, &d1)) return 0;
    float depth = (d0 + d1) / 2;
    if (depth > maxd) return 1;                           /* too far to name: no name at all, as before */
    float ux = s1x - s0x, uy = s1y - s0y, ul = sqrtf(ux * ux + uy * uy);
    if (ul < 1) return 0;                                 /* end on: the road's no use */
    ux /= ul; uy /= ul;
    float ox = ux, oy = uy;                               /* towards the folder */
    if (ux < 0 || (ux == 0 && uy > 0)) { ux = -ux; uy = -uy; }   /* the right way up */
    char buf[96];
    snprintf(buf, sizeof buf, "%s", short_name(id));
    float w = text_width(px, buf), pad = 4, hh = (px + 8) / 2.0f;
    float back = w / 2 + pad + 3;                         /* up against the folder's edge */
    float cx = s1x - ox * back, cy = s1y - oy * back;
    if (!occupy_strip(cx - ux * (w / 2 + pad), cy - uy * (w / 2 + pad), ux, uy, w + 2 * pad, hh - 5)) return 0;
    float fade = depth < maxd * 0.6f ? 1 : 1 - (depth - maxd * 0.6f) / (maxd * 0.4f);
    uint8_t fg[4] = {LC(LK_TEXT), (uint8_t)(255 * fade)};
    if (is_sel(id)) memcpy(fg, LB(LK_CHOSEN_TEXT), 3);
    uint8_t bg[4] = {LABEL_BG[0], LABEL_BG[1], LABEL_BG[2], (uint8_t)(LABEL_BG[3] * fade)};
    text_turn(cx, cy, atan2f(uy, ux));
    text_rect(cx - w / 2 - pad, cy - hh, w + 2 * pad, 2 * hh, bg);
    text_draw(cx - w / 2, cy + px * 0.36f, px, buf, fg);
    text_turn(0, 0, 0);
    return 1;
}

static void label_ex(Mat4 vp, uint32_t id, float wx, float wy, float wz, int px, float maxd, int force)
{
    float sx, sy, depth;
    if (!project(vp, wx, wy, wz, view_w(), win_h, &sx, &sy, &depth) || depth > maxd) return;
    char buf[96];
    snprintf(buf, sizeof buf, "%s", short_name(id));
    float w = text_width(px, buf);
    float x0 = sx - w / 2 - 4, y0 = sy + 4, x1 = sx + w / 2 + 4, y1 = sy + px + 10;
    if (!occupy(x0, y0, x1, y1)) {
        if (!force) return;
        /* force hovered/selected name to stay visible; still stamp cells if inside bounds */
    }
    float fade = depth < maxd * 0.6f ? 1 : 1 - (depth - maxd * 0.6f) / (maxd * 0.4f);
    uint8_t bg[4] = {LABEL_BG[0], LABEL_BG[1], LABEL_BG[2], (uint8_t)(LABEL_BG[3] * fade)};
    uint8_t fg[4] = {LC(LK_TEXT), (uint8_t)(255 * fade)};
    if (tree.n[id].kind != K_DIR) memcpy(fg, LB(LK_FILE_TEXT), 3);
    if (is_sel(id)) memcpy(fg, LB(LK_CHOSEN_TEXT), 3);
    text_rect(x0, y0, x1 - x0, y1 - y0, bg);
    text_draw(sx - w / 2, y0 + px + 1, px, buf, fg);
}

static void label(Mat4 vp, uint32_t id, float wx, float wy, float wz, int px, float maxd)
{
    label_ex(vp, id, wx, wy, wz, px, maxd, 0);
}

/* each island's drive on its front edge, and the bases not mounted. Far away
 * they go first; close up, after the folders (whose names matter more then) */
static void drive_labels(Mat4 vp, int far)
{
    for (int k = 0; k < nisl; k++) {
        const Island *is = &isl[k];
        const Drive *dv = isl_drive[k] >= 0 ? &drv[isl_drive[k]] : NULL;
        float sx, sy, depth;
        float lx, lz, ly = is->sky ? net_y() : 0;
        if (is->sky) { lx = (is->x0 + is->x1) / 2; lz = is->z1; }   /* the sky's are laid out where they float */
        else arm_world(&scene, is->arm, (is->x0 + is->x1) / 2, is->z1, &lx, &lz);
        if (dv && project(vp, lx, ly, lz, view_w(), win_h, &sx, &sy, &depth) && (far ? depth >= 140 : depth < 140) && depth < 400) {
            char h[160], sz[32], dn[128];
            human(dv->size, sz, sizeof sz);
            if (dv->net) snprintf(h, sizeof h, "%s%s", dv->model, dv->offline ? " · offline" : "");
            else snprintf(h, sizeof h, "%s · %s", drive_name(dv, dn, sizeof dn), sz);
            float w = text_width(13, h);
            for (int tries = 0; tries < 3; tries++, sy += 21)     /* just below the island's front edge, or lower */
                if (occupy(sx - w / 2 - 6, sy + 2, sx + w / 2 + 6, sy + 22)) {
                    text_rect(sx - w / 2 - 6, sy + 2, w + 12, 20, LABEL_BG);
                    text_draw(sx - w / 2, sy + 17, 13, h, dv->net && dv->offline ? DIM : CYAN);
                    break;
                }
        }
        for (int p = 0; p < is->nparts && dv && k > 0 && far; p++) {
            if (is->root[p] != NONE || p >= dv->nparts) continue;
            if (is->sky) { lx = is->base_x[p]; lz = is->base_z[p] + is->base_d[p] / 2 + is->sky_dz; }
            else arm_world(&scene, is->arm, is->base_x[p], is->base_z[p] + is->base_d[p] / 2, &lx, &lz);
            if (!project(vp, lx, ly + PLATFORM_H, lz, view_w(), win_h, &sx, &sy, &depth) || depth > 320) continue;
            const char *nm = dv->parts[p].name;
            float w = text_width(13, nm);
            if (!occupy(sx - w / 2 - 4, sy + 4, sx + w / 2 + 4, sy + 23)) continue;
            text_rect(sx - w / 2 - 4, sy + 4, w + 8, 19, LABEL_BG);
            text_draw(sx - w / 2, sy + 18, 13, nm, DIM);
        }
    }

}

#define FILE_NAMES_IN 32                  /* a folder this near: its files' names are at full opacity */
#define FILE_NAMES_FADE_OUT 44            /* fade file tags out over 32..44 instead of snapping */

static int is_priority_item(uint32_t id)
{
    if (id == NONE || id >= tree.count) return 0;
    if (ghost_shown() && id == ghost) return 0;
    if (id == hover) return 1;
    return nsel <= 16 && is_sel(id);
}

static void draw_priority_item(Mat4 vp, uint32_t id, int force)
{
    if (id == NONE || id >= tree.count || (ghost_shown() && id == ghost)) return;
    Node *n = &tree.n[id];
    if (n->kind == K_DIR) {
        float fx, fz;
        node_front(&scene, n, &fx, &fz);
        if (!road_label(vp, id, 14, 360))
            label_ex(vp, id, fx, deck_y(n), fz, 14, 360, force);
    } else {
        tag_draw(vp, id, n->x, deck_y(n) + n->h, n->z, 13, 360, 1.0f, force);
    }
}

/* the Landfill: its sign on its front edge, and close up, what's on it */
static void landfill_labels(Mat4 vp)
{
    float x, z, side, sx, sy, depth;
    if (!landfill_where(&x, &z, &side) || !project(vp, x, 0, z + side / 2, view_w(), win_h, &sx, &sy, &depth) || depth > 900) return;
    const char *h = "Landfill";
    float w = text_width(15, h);
    if (occupy(sx - w / 2 - 7, sy + 3, sx + w / 2 + 7, sy + 27)) {
        text_rect(sx - w / 2 - 7, sy + 3, w + 14, 24, LABEL_BG);
        text_draw(sx - w / 2, sy + 21, 15, h, PINK);
    }
    float cx, cy, cd;
    if (!project(vp, x, 0, z, view_w(), win_h, &cx, &cy, &cd) || cd - side / 2 > FILE_NAMES_IN) return;
    for (int p = 0; p < trashes.nparts; p++) {
        uint32_t r = trashes.root[p];
        if (r >= tree.count) continue;
        for (uint32_t c = tree.n[r].first; c != NONE; c = tree.n[c].next) {
            const Node *f = &tree.n[c];
            if (!show_hidden && f->hidden) continue;
            tag(vp, c, f->x, deck_y(&tree.n[r]) + f->h, f->z, 13, FILE_NAMES_IN * 2.5f + side);
        }
    }
}

void draw_labels(Mat4 vp)
{
    int need_w = win_w / OCC_CELL + 1, need_h = win_h / OCC_CELL + 1;
    if (need_w != occ_w || need_h != occ_h) { occ_w = need_w; occ_h = need_h; occ = realloc(occ, (size_t)occ_w * occ_h); }
    memset(occ, 0, (size_t)occ_w * occ_h);
    /* keep the bars and the list clear (top 40px, bottom 72px) */
    for (int y = 0; y < 40 / OCC_CELL; y++) memset(occ + y * occ_w, 1, (size_t)occ_w);
    for (int y = occ_h - 72 / OCC_CELL; y < occ_h; y++) if (y >= 0) memset(occ + y * occ_w, 1, (size_t)occ_w);
    if (panel_on)
        for (int y = 0; y < occ_h; y++)
            for (int x = panel_x() / OCC_CELL - 1; x < occ_w; x++) if (x >= 0) occ[y * occ_w + x] = 1;

    /* the file about to be saved: its name always shows, first */
    if (ghost_shown()) {
        const Node *g = &tree.n[ghost];
        float sx, sy, depth;
        float gx, gz;
        node_front(&scene, g, &gx, &gz);
        if (project(vp, gx, deck_y(g) + g->h, gz, view_w(), win_h, &sx, &sy, &depth)) {
            char h[PATH_MAX];
            fit_name(tree_name(&tree, ghost), 14, 420, h, sizeof h);
            float w = text_width(14, h);
            occupy(sx - w / 2 - 6, sy + 4, sx + w / 2 + 6, sy + 27);
            text_rect(sx - w / 2 - 6, sy + 4, w + 12, 23, (const uint8_t[4]){LC(LK_NEW_BG), 235});
            text_draw(sx - w / 2, sy + 21, 14, h, (const uint8_t[4]){LC(LK_NEW_TEXT), 255});
        }
    }

    /* the search neighbourhood: its heading, then every result's name */
    if (nresults) {
        float sx, sy, depth;
        if (project(vp, sbase.x, deck_base(), sbase.z + sbase.d / 2, view_w(), win_h, &sx, &sy, &depth)) {
            char h[320];
            if (recent_on) snprintf(h, sizeof h, "Recent");
            else snprintf(h, sizeof h, "Search: “%s”", shown_query);
            float w = text_width(15, h);
            if (occupy(sx - w / 2 - 6, sy + 6, sx + w / 2 + 6, sy + 30)) {
                text_rect(sx - w / 2 - 6, sy + 6, w + 12, 24, LABEL_BG);
                text_draw(sx - w / 2, sy + 24, 15, h, PINK);
            }
        }
        for (uint32_t k = 0; k < nresults; k++)
            label(vp, results[k], spots[k].x, deck_base() + spots[k].h, spots[k].z + spots[k].d / 2, 12, 140);
    }

    drive_labels(vp, 1);

    /* Pass 0: hovered and selected items keep their names ahead of crowding */
    if (hover != NONE && hover < tree.count && !(ghost_shown() && hover == ghost))
        draw_priority_item(vp, hover, 1);
    for (uint32_t k = 0; k < nsel && k < 16; k++) {
        uint32_t id = sel[k];
        if (id != hover) draw_priority_item(vp, id, nsel <= 4);
    }

    /* folders nearest first; test front edge as well as middle so zooming in
     * over a large platform keeps both its name and its files visible. */
    static Cand *cand;
    static uint32_t cap;
    uint32_t n = 0;
    if (scene.ndirs > cap) { cap = scene.ndirs; cand = realloc(cand, cap * sizeof *cand); }
    for (uint32_t k = 0; k < scene.ndirs; k++) {
        uint32_t id = scene.dirs[k];
        Node *d = &tree.n[id];
        float fx, fz;
        node_front(&scene, d, &fx, &fz);
        float csx, csy, cdepth, fsx, fsy, fdepth;
        int ok_c = project(vp, d->x, deck_y(d), d->z, view_w(), win_h, &csx, &csy, &cdepth);
        int ok_f = project(vp, fx, deck_y(d), fz, view_w(), win_h, &fsx, &fsy, &fdepth);
        if (!ok_c && !ok_f) continue;
        float reach = (d->w > d->d ? d->w : d->d) / 2;
        float sx = ok_f ? fsx : csx, sy = ok_f ? fsy : csy;
        float near_d = ok_c ? cdepth - reach : fdepth;
        if (near_d < 0) near_d = 0;
        if (near_d > 320) continue;
        int in_c = ok_c && csx >= -win_w && csx <= 2 * win_w && csy >= -win_h && csy <= 2 * win_h;
        int in_f = ok_f && fsx >= -win_w && fsx <= 2 * win_w && fsy >= -win_h && fsy <= 2 * win_h;
        if (!in_c && !in_f) continue;
        cand[n++] = (Cand){sx, sy, near_d, id};
    }
    qsort(cand, n, sizeof *cand, cmp_cand);

    /* Pass 1: all folder names first (nearest first) */
    int shown = 0;
    for (uint32_t k = 0; k < n && shown < 400; k++) {
        uint32_t id = cand[k].id;
        Node *d = &tree.n[id];
        float fx, fz;
        node_front(&scene, d, &fx, &fz);
        if (!is_priority_item(id)) {
            if (!road_label(vp, id, cand[k].depth < 70 ? 14 : 12, 320))   /* along the road in, where the layout says where that is */
                label(vp, id, fx, deck_y(d), fz, cand[k].depth < 70 ? 14 : 12, 320);
        }
        shown++;
    }

    /* Pass 2: file tags on near folders, after every folder name is placed,
     * fading smoothly over [FILE_NAMES_IN, FILE_NAMES_FADE_OUT] */
    for (uint32_t k = 0; k < n && k < 400; k++) {
        if (cand[k].depth >= FILE_NAMES_FADE_OUT) break;
        float a = cand[k].depth <= FILE_NAMES_IN
                      ? 1.0f
                      : 1.0f - (cand[k].depth - FILE_NAMES_IN) / (FILE_NAMES_FADE_OUT - FILE_NAMES_IN);
        Node *d = &tree.n[cand[k].id];
        for (uint32_t c = d->first; c != NONE; c = tree.n[c].next) {
            Node *f = &tree.n[c];
            if (f->kind == K_DIR || (!show_hidden && f->hidden) || is_priority_item(c)) continue;
            tag_draw(vp, c, f->x, deck_y(f) + f->h, f->z, 13, FILE_NAMES_FADE_OUT * 2.5f, a, 0);
        }
    }

    /* Pass 3: type-group headings last, so they never crowd out folder or file names */
    for (uint32_t k = 0; k < scene.ngroups; k++) {        /* headings of the type groups */
        const Group *g = &scene.groups[k];
        float sx, sy, depth;
        if (g->count < 2 || g->first >= tree.count ||
            !project(vp, g->x, deck_y(&tree.n[g->first]), g->z, view_w(), win_h, &sx, &sy, &depth) || depth > 45 + g->w * 5) continue;
        const char *type = tree_type(&tree, g->first);
        const Node *f = &tree.n[g->first];
        char h[64];
        snprintf(h, sizeof h, "%s", f->kind == K_LINK ? "links" : *type ? type + 1 : f->cat == C_EXEC ? "programs" : "no extension");
        if (f->kind != K_LINK && *type) for (char *c = h; *c; c++) *c = (char)toupper((unsigned char)*c);
        size_t l = strlen(h);
        snprintf(h + l, sizeof h - l, " · %u", g->count);
        float w = text_width(13, h);
        if (!occupy(sx - w / 2 - 5, sy + 3, sx + w / 2 + 5, sy + 21)) continue;
        uint8_t rgb[3];
        layout_colour(f, rgb);
        text_rect(sx - w / 2 - 5, sy + 3, w + 10, 18, LABEL_BG);
        text_draw(sx - w / 2, sy + 17, 13, h, (const uint8_t[4]){rgb[0], rgb[1], rgb[2], 255});
    }
    landfill_labels(vp);
    drive_labels(vp, 0);
}

static float draw_edit_text(float qx, float base_y, float caret_y, float caret_h, int px, float room);

/* the text box: searching, renaming, going to a path; bx: its left edge, oy: lower than the top by this much */
void draw_edit(float bx, float oy)
{
    char a[PATH_MAX];
    (void)a;
    float bw = 560;
    const uint8_t EDGE[4] = {LC(LK_ACCENT2), 255}, BG[4] = {LC(LK_SURFACE), 240};
    char where[300];
    scope_words(scope, nscope, where, sizeof where);
    char what[320];
    if (editing == E_SEARCH) snprintf(what, sizeof what, "Search %s ", where);
    else if (editing == E_SAVE) {
        uint32_t d = ghost != NONE ? tree.n[ghost].parent : NONE;
        char nm[PATH_MAX];
        if (d != NONE) fit_name(short_name(d), 16, 200, nm, sizeof nm);
        snprintf(what, sizeof what, d != NONE ? "Save in %s as " : "Save as ", d != NONE ? nm : "");
    } else if (editing == E_CONNECT) snprintf(what, sizeof what, "Connect to ");
    else if (editing == E_GOTO) snprintf(what, sizeof what, "Go to ");
    else if (editing == E_COPYTO || editing == E_MOVETO) snprintf(what, sizeof what, "%s %s to ", editing == E_COPYTO ? "Copy" : "Move", pick_n == 1 ? "it" : "them");
    else if (editing == E_BATCH) snprintf(what, sizeof what, "Rename %d as ", nbatch);
    else snprintf(what, sizeof what, "Name ");
    const char *hint = editing == E_SEARCH ? "Enter: find   Esc: cancel" : editing == E_SAVE ? "Enter: save   Esc: cancel"
                     : editing == E_CONNECT ? "e.g. 192.168.1.20, sftp://me@host   Enter: connect"
                     : editing == E_GOTO ? "Tab: finish it   End: add to it   Enter: go"
                     : editing == E_COPYTO || editing == E_MOVETO ? "Tab: finish it   Enter: there"
                     : editing == E_BATCH ? "#: number  *: its name  a/b: replace"
                     : "Enter: rename   Esc: cancel";
    text_rect(bx - 1, oy + 45, bw + 2, 46, EDGE);
    text_rect(bx, oy + 46, bw, 44, BG);
    float qx = text_draw(bx + 14, oy + 74, 16, what, PINK);
    float room = bx + bw - text_width(11, hint) - 24 - (qx + 4);
    draw_edit_text(qx + 4, oy + 74, oy + 58, 22, 16, room);
    if (editing == E_BATCH) {                /* what they'd be called: the first few */
        char why[200];
        char **names = batch_names(edit_buf, why, sizeof why);
        int show = nbatch < 6 ? nbatch : 5, rows = names ? show + (nbatch > show) : 1;
        text_rect(bx - 1, oy + 90, bw + 2, 10 + rows * 20.0f + 1, EDGE);
        text_rect(bx, oy + 90, bw, 10 + rows * 20.0f, BG);
        if (!names) text_draw(bx + 14, oy + 112, 13, why, DIM);
        for (int k = 0; names && k < show; k++) {
            char a[200], b[200];
            fit_name(tree_name(&tree, batch_ids[k]), 13, bw / 2 - 40, a, sizeof a);
            fit_name(names[k], 13, bw / 2 - 20, b, sizeof b);
            text_draw(bx + 14, oy + 112 + k * 20, 13, a, DIM);
            text_draw(bx + bw / 2 - 18, oy + 112 + k * 20, 13, "->", DIM);
            text_draw(bx + bw / 2 + 4, oy + 112 + k * 20, 13, b, strcmp(names[k], tree_name(&tree, batch_ids[k])) ? WHITE : DIM);
        }
        if (names && nbatch > show) {
            char more[48];
            snprintf(more, sizeof more, "and %d more", nbatch - show);
            text_draw(bx + 14, oy + 112 + show * 20, 13, more, DIM);
        }
        batch_free(names);
    }
    text_draw(bx + bw - text_width(11, hint) - 12, oy + 74, 11, hint, DIM);
}

static float draw_edit_text(float qx, float base_y, float caret_y, float caret_h, int px, float room)
{
    int len = (int)strlen(edit_buf);
    int cur = edit_cursor < 0 ? 0 : edit_cursor > len ? len : edit_cursor;
    float tail_w = edit_tail[0] ? text_width(px, edit_tail) + 6 : 0;
    float ell_w = text_width(px, "…");
    float avail = room - tail_w;
    if (avail < 40) avail = 40;

    int v0 = 0, v1 = len;
    if (text_width(px, edit_buf) > avail) {
        char tmp[1024];
        while (v0 < cur) {
            int n = cur - v0;
            if (n >= (int)sizeof tmp) n = (int)sizeof tmp - 1;
            memcpy(tmp, edit_buf + v0, (size_t)n);
            tmp[n] = 0;
            if (text_width(px, tmp) <= avail - (v0 > 0 ? ell_w : 0) - ell_w) break;
            v0 = utf8_next(edit_buf, v0);
        }
        v1 = cur;
        float left_ell = v0 > 0 ? ell_w : 0;
        while (v1 < len) {
            int nxt = utf8_next(edit_buf, v1);
            int n = nxt - v0;
            if (n >= (int)sizeof tmp) break;
            memcpy(tmp, edit_buf + v0, (size_t)n);
            tmp[n] = 0;
            float right_ell = nxt < len ? ell_w : 0;
            if (text_width(px, tmp) > avail - left_ell - right_ell) break;
            v1 = nxt;
        }
    }

    char shown[1024], before[1024];
    int sn = v1 - v0;
    if (sn >= (int)sizeof shown) sn = (int)sizeof shown - 1;
    memcpy(shown, edit_buf + v0, (size_t)sn);
    shown[sn] = 0;
    int bn = cur - v0;
    if (bn < 0) bn = 0;
    if (bn > sn) bn = sn;
    memcpy(before, edit_buf + v0, (size_t)bn);
    before[bn] = 0;

    if (v0 > 0) qx = text_draw(qx, base_y, px, "…", WHITE);
    float start_x = qx;
    float shown_w = text_width(px, shown);
    if (edit_fresh && sn > 0) {
        const uint8_t MARK[4] = {LC(LK_MARK), 255};
        text_rect(start_x - 2, caret_y - 1, shown_w + 4, caret_h + 2, MARK);
    }
    qx = text_draw(start_x, base_y, px, shown, WHITE);
    if (!edit_fresh && ((SDL_GetTicks() - edit_blink_at) / 500) % 2 == 0) {
        float cx = start_x + text_width(px, before);
        text_rect(cx - 1, caret_y, 2, caret_h, WHITE);
    }
    if (v1 < len) qx = text_draw(qx, base_y, px, "…", WHITE);
    if (edit_tail[0]) text_draw(qx + 4, base_y, px, edit_tail, DIM);
    return qx;
}

/* the address at the top: click it (or Ctrl+L) and type where to go, there */
float addr_x0, addr_x1;

static void draw_address_edit(void)
{
    const uint8_t EDGE[4] = {LC(LK_ACCENT2), 255}, BG[4] = {LC(LK_SURFACE), 255};
    const char *hint = "Tab: finish it   Enter: go   Esc: cancel";
    float x0 = addr_x0 - 6, w = addr_x1 - x0;
    text_rect(x0 - 1, 4, w + 2, 26, EDGE);
    text_rect(x0, 5, w, 24, BG);
    float hw = text_width(11, hint), room = w - 16 - (hw + 40 < w / 2 ? hw + 16 : 0);
    draw_edit_text(addr_x0, 23, 8, 18, 14, room);
    if (hw + 40 < w / 2) text_draw(x0 + w - hw - 10, 22, 11, hint, DIM);
}

void draw_hud(void)
{
    char a[PATH_MAX], b[64], c[64], line[PATH_MAX + 128];
    nbtn = 0;
    /* top: where we are, and the scan */
    text_rect(0, 0, (float)win_w, 34, PANEL);
    float x = text_draw(14, 23, 15, "ATLAS", CYAN);
    {                                        /* where the address may go: up to the buttons */
        char l2[160], b2[64], c2[64], s2[32];
        group(tree.files, b2, sizeof b2); group(tree.dirs, c2, sizeof c2); human(tree.bytes, s2, sizeof s2);
        snprintf(l2, sizeof l2, "%s%s%s files · %s folders · %s", ops_copying() ? "Copying… " : "",
                 scan_busy(scanner) ? "Scanning… " : "", b2, c2, s2);
        float r = win_w - text_width(13, l2) - 14 - 16;
        if (!save_mode) {
            uint64_t tb;
            int tn = trash_count(&tb);
            char tl[32];
            if (tn) snprintf(tl, sizeof tl, "Trash · %d", tn); else snprintf(tl, sizeof tl, "Trash");
            r -= button_w("", tl) + 8 + button_w("", "Recent") + 8 + button_w("", "Network");
        }
        addr_x0 = x + 16; addr_x1 = r - 12;
    }
    if (editing == E_GOTO) draw_address_edit();
    else if (focus != NONE && !tree_path(&tree, focus, a, sizeof a)) {
        if (!menu_open && mouse_y < 34 && mouse_x >= addr_x0 && mouse_x < addr_x1) {   /* it can be typed into */
            const uint8_t HOV[4] = {LC(LK_ACCENT), 40};
            text_rect(addr_x0 - 6, 5, addr_x1 - addr_x0 + 6, 24, HOV);
        }
        text_draw(x + 16, 23, 14, a, WHITE);
    }
    else if (recent_on) {
        char r[200], t1[32];
        group(nresults, t1, sizeof t1);
        int o = snprintf(r, sizeof r, "Recent: %s file%s opened lately", t1, nresults == 1 ? "" : "s");
        if (recent_away) snprintf(r + o, sizeof r - o, " (and %u not on this map)", recent_away);
        snprintf(r + strlen(r), sizeof r - strlen(r), "   Esc: clear");
        text_draw(x + 16, 23, 14, r, PINK);
    }
    else if (nresults || shown_query[0]) {
        char r[400], t1[32], t2[32];
        group(nresults, t1, sizeof t1); group(total_matches, t2, sizeof t2);
        char w[300] = "";
        if (nshown_scope) { w[0] = ' '; scope_words(shown_scope, nshown_scope, w + 1, sizeof w - 1); }
        if (!total_matches) snprintf(r, sizeof r, "Nothing found for “%s”%s   Esc: clear", shown_query, w);
        else if (total_matches > nresults)
            snprintf(r, sizeof r, "Biggest %s of %s results for “%s”%s   Esc: clear", t1, t2, shown_query, w);
        else snprintf(r, sizeof r, "%s result%s for “%s”%s   Esc: clear", t1, nresults == 1 ? "" : "s", shown_query, w);
        text_draw(x + 16, 23, 14, r, PINK);
    }
    group(tree.files, b, sizeof b);
    group(tree.dirs, c, sizeof c);
    char sz[32];
    human(tree.bytes, sz, sizeof sz);
    snprintf(line, sizeof line, "%s%s%s files · %s folders · %s", ops_copying() ? "Copying… " : "",
             scan_busy(scanner) ? "Scanning… " : "", b, c, sz);
    float sx = win_w - text_width(13, line) - 14;
    text_draw(sx, 22, 13, line, scan_busy(scanner) || ops_copying() ? PINK : DIM);
    if (!save_mode) {                    /* the Trash: a button, its contents in the list */
        uint64_t tb;
        int tn = trash_count(&tb);
        char tl[32];
        if (tn) snprintf(tl, sizeof tl, "Trash · %d", tn); else snprintf(tl, sizeof tl, "Trash");
        int drop = carrying != NONE && !ext_drag && mouse_y < 34 && mouse_x >= sx - button_w("", tl) - 16 && mouse_x < sx - 16;
        button_draw(sx - button_w("", tl) - 16, 3, "", tl, B_TRASH, trash_on || drop);
        float rx = sx - button_w("", tl) - 16 - button_w("", "Recent") - 8;
        button_draw(rx, 3, "", "Recent", B_RECENT, recent_on);
        button_draw(rx - button_w("", "Network") - 8, 3, "", "Network", B_NET, net_shown());   /* lit: the network's places on the map */
    }

    if (editing && editing != E_GOTO) draw_edit((win_w - (panel_on ? PANEL_W : 0) - 560) / 2.0f, 0);

    /* bottom: what's under the mouse, and the controls */
    text_rect(0, (float)win_h - 66, (float)win_w, 66, PANEL);
    if (hover == NONE && drv_hover != NONE) {
        char nm[256];
        drive_words(drv_hover, nm, sizeof nm, line, sizeof line);
        float x2 = text_draw(14, (float)win_h - 42, 15, nm, WHITE);
        text_draw(x2 + 14, (float)win_h - 42, 13, line, DIM);
    }
    if (hover != NONE && hover < tree.count) {
        Node *n = &tree.n[hover];
        human(n->size, sz, sizeof sz);
        char when[64] = "";
        time_t t = (time_t)n->mtime;
        time_text(t, "%-d %b %Y, %H:%M", when, sizeof when);
        if (n->arch) {                          /* an archive, open */
            group(n->nfiles, b, sizeof b);
            group(n->ndirs, c, sizeof c);
            snprintf(line, sizeof line, "archive, open (read-only) · %s file%s · %s folder%s at the top · %s · double-click to close",
                     b, n->nfiles == 1 ? "" : "s", c, n->ndirs == 1 ? "" : "s", sz);
        } else if (n->kind == K_DIR) {
            group(n->nfiles, b, sizeof b);
            group(n->ndirs, c, sizeof c);
            snprintf(line, sizeof line, "folder · %s file%s · %s subfolder%s · %s inside%s%s",
                     b, n->nfiles == 1 ? "" : "s", c, n->ndirs == 1 ? "" : "s", sz,
                     n->collapsed && n->ndirs ? " · double-click to open" : "",
                     n->other_fs ? " · on another drive (not scanned)" : "");
        } else if (n->ghost) {
            snprintf(line, sizeof line, "will be saved here");
        } else {
            snprintf(line, sizeof line, "%s · modified %s%s", sz, when, save_mode ? " · click to replace it"
                     : is_archive(hover) && !in_trash(hover) ? " · double-click to open it here" : "");
        }
        if (trash_top(hover) && !tree_path(&tree, hover, a, sizeof a)) {   /* where it came from */
            char from[PATH_MAX];
            time_t w;
            if (!trash_origin(a, from, sizeof from, &w)) {
                char *sl = strrchr(from, '/');
                if (sl && sl != from) *sl = 0;
                time_text(w, "%-d %b %Y, %H:%M", when, sizeof when);
                snprintf(line, sizeof line, "%s · was in %s · put in the Trash %s · right-click: Put back",
                         n->kind == K_DIR ? "folder" : sz, from, when);
            }
        }
        if (nresults && n->parent != NONE && !tree_path(&tree, n->parent, a, sizeof a)) {
            size_t l = strlen(line);
            snprintf(line + l, sizeof line - l, " · in %s", a);
        }
        float x2 = text_draw(14, (float)win_h - 42, 15, tree_name(&tree, hover), WHITE);
        text_draw(x2 + 14, (float)win_h - 42, 13, line, DIM);
    }
    if (nsel) {
        snprintf(line, sizeof line, "%u selected   Drag one to move them all · Right-click one for the menu · Ctrl+C copy · Ctrl+X cut · Delete: Trash · Esc: clear", nsel);
        text_rect(0, (float)win_h - 96, text_width(14, line) + 28, 30, PANEL);
        text_draw(14, (float)win_h - 76, 14, line, PINK);
    }
    if (save_mode)
        text_draw(14, (float)win_h - 16, 12,
                  "Type the name   Click a folder: save there   Double-click a folder: go in   Click a file: replace it   "
                  "Drag: look around   Wheel: zoom   Enter: save   Esc: cancel", DIM);
    else text_draw(14, (float)win_h - 16, 12,
              "Click: details   Double-click: open / close   Ctrl+click: select   Drag: move it   Right-click: menu   /: search   "
              "Ctrl+C/X/V: copy, cut, paste   F2: rename   Del: Trash   Ctrl+Z/Y: undo, redo   F9: list   Q: quit", DIM);
}

/* ---- the box at the top: a copy going on, a name taken, delete for good? ---------- */

static void span(double secs, char *out, size_t len)
{
    if (secs < 60) snprintf(out, len, "%d s", (int)secs + 1);
    else if (secs < 3600) snprintf(out, len, "%d min", (int)(secs / 60 + 0.5));
    else snprintf(out, len, "%d h %d min", (int)(secs / 3600), (int)(secs / 60) % 60);
}

float button_w(const char *key, const char *label)
{
    return text_width(13, label) + (key[0] ? text_width(11, key) + 8 : 0) + 24;
}

void button_draw(float x, float y, const char *key, const char *label, int act, int on)
{
    float w = button_w(key, label);
    int hot = mouse_x >= x && mouse_x <= x + w && mouse_y >= y && mouse_y <= y + 28;
    const uint8_t EDGE[4] = {LC(LK_ACCENT2), 255}, BG[4] = {LC(LK_BUTTON), 255}, HOT[4] = {LC(LK_BUTTON_HOT), 255}, ON[4] = {LC(LK_BUTTON_ON), 255};
    text_rect(x, y, w, 28, EDGE);
    text_rect(x + 1, y + 1, w - 2, 26, on ? ON : hot ? HOT : BG);
    float tx = x + 12;
    if (key[0]) tx = text_draw(tx, y + 19, 11, key, DIM) + 8;
    text_draw(tx, y + 19, 13, label, WHITE);
    if (nbtn < 8) btns[nbtn++] = (Btn){x, y, w, 28, act};
}

int button_at(int x, int y)
{
    for (int k = 0; k < nbtn; k++)
        if (x >= btns[k].x && x <= btns[k].x + btns[k].w && y >= btns[k].y && y <= btns[k].y + btns[k].h) return btns[k].act;
    return -1;
}

void answer(int ans) { xfer_answer(ans, ask_all); ask_all = 0; }

void button_press(int act)
{
    switch (act) {
    case B_STOP:    xfer_cancel(); say("Stopping…"); break;
    case B_REPLACE: answer(ANS_REPLACE); break;
    case B_SKIP:    answer(ANS_SKIP); break;
    case B_BOTH:    answer(ANS_BOTH); break;
    case B_ALL:     ask_all = !ask_all; break;
    case B_YES:     do_confirm(1); break;
    case B_NO:      do_confirm(0); break;
    case B_TERM:    confirm = Q_NONE; run_program(confirm_path, 1); break;
    case B_SHOW:    confirm = Q_NONE; show_as_text(confirm_path); break;
    case B_TRASH:   trash_on = !trash_on; if (trash_on) { panel_on = 1; inspect(NONE); panel_scroll = 0; landfill_fly(); } need_pick = 1; break;
    case B_EMPTY:   ask_empty(); break;
    case B_RECENT:  if (recent_on) clear_search(); else show_recent(); need_pick = 1; break;
    case B_NET:     net_show(!net_shown()); say(net_shown() ? "The network's places: on the map" : "The network's places: off the map"); need_pick = 1; break;
    }
}

static void when_words(const struct stat *st, char *out, size_t len)
{
    char sz[32], w[48];
    time_t t = st->st_mtime;
    time_text(t, "%-d %b %Y, %H:%M", w, sizeof w);
    if (S_ISDIR(st->st_mode)) snprintf(out, len, "a folder, %s", w);
    else { human((uint64_t)st->st_size, sz, sizeof sz); snprintf(out, len, "%s, %s", sz, w); }
}

void draw_box(void)
{
    box_x1 = -1;
    XferState xs;
    memset(&xs, 0, sizeof xs);
    if (ops_copying()) xfer_state(&xs);
    if (!confirm && !xs.busy && !xs.asking) return;
    if (!confirm && !xs.asking && arc_phase) return;     /* the arc shows it */
    int question = confirm || xs.asking;
    float bw = 760, bx = ui_x + (ui_w - bw) / 2, by = ui_y + (editing ? 100 : 45), bh = question ? 104 : 70;
    if (bx < ui_x + 8) bx = ui_x + 8;
    const uint8_t EDGE[4] = {LC(LK_ACCENT2), 255}, BG[4] = {LC(LK_SURFACE), 245}, TRACK[4] = {LC(LK_TRACK), 255};
    text_rect(bx - 1, by - 1, bw + 2, bh + 2, EDGE);
    text_rect(bx, by, bw, bh, BG);
    box_x0 = bx; box_y0 = by; box_x1 = bx + bw; box_y1 = by + bh;
    char l1[PATH_MAX + 128], l2[PATH_MAX + 256], a[48], b[48];
    float bx2 = bx + 14, row = by + bh - 40;
    if (confirm == Q_LAUNCH || confirm == Q_RUN) {      /* run something? */
        const char *nm = strrchr(confirm_path, '/') ? strrchr(confirm_path, '/') + 1 : confirm_path;
        if (confirm == Q_LAUNCH) {
            /* by its file name: the name it gives itself inside (Name=) could be anything, a document's included */
            snprintf(l1, sizeof l1, "“%s” is a launcher that isn't marked safe to start", nm);
            snprintf(l2, sizeof l2, "It runs: start it only if you trust where it came from. Starting it marks it trusted, as Nemo's Allow launching does.");
            text_draw(bx2, by + 26, 16, l1, PINK);
            text_draw(bx2, by + 48, 12, l2, DIM);
            button_draw(bx2, row, "Enter", "Trust it and start it", B_YES, 0);
            button_draw(bx2 + button_w("Enter", "Trust it and start it") + 10, row, "Esc", "Cancel", B_NO, 0);
        } else {
            snprintf(l1, sizeof l1, "“%s” is a program you can run (a script)", nm);
            snprintf(l2, sizeof l2, "Run it, or show what's in it? Run it only if you know what it does.");
            text_draw(bx2, by + 26, 16, l1, PINK);
            text_draw(bx2, by + 48, 12, l2, DIM);
            float x = bx2;
            button_draw(x, row, "Enter", "Run", B_YES, 0); x += button_w("Enter", "Run") + 8;
            button_draw(x, row, "T", "Run in a terminal", B_TERM, 0); x += button_w("T", "Run in a terminal") + 8;
            button_draw(x, row, "D", "Show it", B_SHOW, 0);
            button_draw(bx + bw - 14 - button_w("Esc", "Cancel"), row, "Esc", "Cancel", B_NO, 0);
        }
        return;
    }
    if (confirm) {
        if (confirm == Q_EMPTY) {
            uint64_t bytes;
            int n = trash_count(&bytes);
            human(bytes, a, sizeof a);
            snprintf(l1, sizeof l1, "Empty the Trash? %d item%s, %s", n, n == 1 ? "" : "s", a);
        } else if (nconfirm == 1) snprintf(l1, sizeof l1, "Delete “%s” for good?", tree_name(&tree, confirm_ids[0]));
        else snprintf(l1, sizeof l1, "Delete %d items for good?", nconfirm);
        snprintf(l2, sizeof l2, confirm == Q_PURGE && confirm_net ? "On the network there's no Trash: they can't be brought back, not even with Ctrl+Z."
                                                                   : "They can't be brought back after this, not even with Ctrl+Z.");
        text_draw(bx2, by + 26, 16, l1, PINK);
        text_draw(bx2, by + 48, 12, l2, DIM);
        button_draw(bx2, row, "Enter", confirm == Q_EMPTY ? "Empty it" : "Delete for good", B_YES, 0);
        button_draw(bx2 + button_w("Enter", confirm == Q_EMPTY ? "Empty it" : "Delete for good") + 10, row, "Esc", "Keep them", B_NO, 0);
        return;
    }
    if (xs.asking) {
        const char *in = strrchr(xs.ask_dir, '/');
        in = in && in[1] ? in + 1 : xs.ask_dir;
        snprintf(l1, sizeof l1, "There's already a “%s” in %s", xs.ask_name, in);
        if (xs.ask_folders)
            snprintf(l2, sizeof l2, "Both are folders. Merge puts what's in yours into it, and asks again about anything in both.");
        else {
            when_words(&xs.ask_new, a, sizeof a);
            when_words(&xs.ask_old, b, sizeof b);
            snprintf(l2, sizeof l2, "Yours: %s%s   ·   There: %s   ·   Replace puts the old one in the Trash", a,
                     xs.ask_new.st_mtime > xs.ask_old.st_mtime ? " (newer)" : xs.ask_new.st_mtime < xs.ask_old.st_mtime ? " (older)" : "", b);
        }
        text_draw(bx2, by + 26, 16, l1, PINK);
        text_draw(bx2, by + 48, 12, l2, DIM);
        float x = bx2;
        const char *rep = xs.ask_folders ? "Merge" : "Replace";
        button_draw(x, row, xs.ask_folders ? "M" : "R", rep, B_REPLACE, 0); x += button_w("R", rep) + 8;
        button_draw(x, row, "S", "Skip", B_SKIP, 0); x += button_w("S", "Skip") + 8;
        button_draw(x, row, "K", "Keep both", B_BOTH, 0); x += button_w("K", "Keep both") + 8;
        button_draw(x, row, "A", "Same for the rest", B_ALL, ask_all); x += button_w("A", "Same for the rest") + 8;
        button_draw(bx + bw - 14 - button_w("Esc", "Stop"), row, "Esc", "Stop", B_STOP, 0);
        return;
    }
    const char *verb = xs.kind == X_COPY ? "Copying" : xs.kind == X_MOVE ? "Moving" : "Deleting";
    const char *in = strrchr(xs.into, '/');
    in = in && in[1] ? in + 1 : xs.into;
    if (xs.measuring) {
        snprintf(l1, sizeof l1, "%s: seeing how much there is…", verb);
        l2[0] = 0;
    } else {
        if (xs.kind == X_PURGE) snprintf(l1, sizeof l1, "Deleting %u of %u for good", xs.files_done, xs.files_total);
        else snprintf(l1, sizeof l1, "%s %u of %u into %s", verb, xs.files_done < xs.files_total ? xs.files_done + 1 : xs.files_total, xs.files_total, in);
        size_t l = 0;
        l2[0] = 0;
        if (xs.now[0]) l += (size_t)snprintf(l2 + l, sizeof l2 - l, "%s", xs.now);
        if (xs.bytes_total) {
            human(xs.bytes_done, a, sizeof a); human(xs.bytes_total, b, sizeof b);
            l += (size_t)snprintf(l2 + l, sizeof l2 - l, "%s%s of %s", l ? "   ·   " : "", a, b);
            if (xs.rate > 1) {
                char r[32], left[32];
                human((uint64_t)xs.rate, r, sizeof r);
                span((double)(xs.bytes_total - xs.bytes_done) / xs.rate, left, sizeof left);
                l += (size_t)snprintf(l2 + l, sizeof l2 - l, "   ·   %s/s   ·   about %s left", r, left);
            }
        }
        if (xs.queued > 1) snprintf(l2 + l, sizeof l2 - l, "   ·   %d more waiting", xs.queued - 1);
    }
    text_draw(bx2, by + 24, 15, l1, PINK);
    text_draw(bx2, by + 44, 12, l2, DIM);
    float tw = bw - 28, f = 0;
    if (xs.bytes_total) f = (float)((double)xs.bytes_done / (double)xs.bytes_total);
    else if (xs.files_total) f = (float)xs.files_done / (float)xs.files_total;
    if (f > 1) f = 1;
    text_rect(bx2, by + 54, tw, 6, TRACK);
    if (f > 0) text_rect(bx2, by + 54, tw * f, 6, xs.kind == X_PURGE ? PINK : CYAN);
    button_draw(bx + bw - 14 - button_w("", "Stop"), by + 8, "", "Stop", B_STOP, 0);
}

/* carrying something: has the pointer left the window, onto another program?
 * (SDL keeps its own idea of the pointer inside the window: ask X where it is) */
SDL_Window *the_win;
void carry_check(void)
{
    if (carrying == NONE || save_mode || !the_win) return;
    int gx, gy, wx, wy, ww, wh;
    SDL_GetGlobalMouseState(&gx, &gy);
    SDL_GetWindowPosition(the_win, &wx, &wy);
    SDL_GetWindowSize(the_win, &ww, &wh);
    int out = desk_mode ? desk_over_other(desk_xwin, gx, gy)   /* the desktop is under everything: over another window is out */
                        : gx < wx || gy < wy || gx >= wx + ww || gy >= wy + wh;
    static int lx = -1, ly = -1;
    if (out && !ext_drag) {
        int n;
        uint32_t *t = targets_for(carrying, &n);
        char **paths = calloc((size_t)n + 1, sizeof *paths), p[PATH_MAX];
        int np = 0;
        for (int k = 0; k < n; k++) if (!tree_path(&tree, t[k], p, sizeof p)) paths[np++] = strdup(p);
        xshare_drag(paths, np);
        for (int k = 0; k < np; k++) free(paths[k]);
        free(paths);
        ext_drag = 1;
    } else if (out && (gx != lx || gy != ly)) xshare_drag_at(gx, gy);
    else if (!out && ext_drag) { xshare_drag_end(0); ext_drag = 0; }      /* back in */
    lx = gx; ly = gy;
    if (cur_yes) SDL_SetCursor(!ext_drag ? SDL_GetDefaultCursor() : xshare_drag_ok() ? cur_yes : cur_no);
}

/* ---- a copy or move under way: an arc from where it comes from to where it goes,
 * wire-frame blocks flying along it, and how far along it is at the top ---------- */

/* Atlas: a copy or move under way (the arc), downloads falling onto their
 * folder, what's carried, the notice. Split from main.c. */
#define _GNU_SOURCE
#include "look.h"
#include "app.h"

static float arc_top[3];                      /* the top of the arc, for the percentage */
static int arc_top_shown;

static float pct_x0, pct_y0, pct_x1 = -1, pct_y1;   /* where the percentage is, for right-clicks */

#define ARC_TRAVEL 2.4f                       /* seconds for a block to fly the arc */
#define ARC_GAP    (ARC_TRAVEL / 6)           /* one sets off this often */

/* the folder as it stands on screen: itself, or the closed (or shown) folder it's inside */
static uint32_t shown_folder(const char *path)
{
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", path);
    uint32_t i = NONE;
    while (p[0] && (i = tree_find(&tree, p)) == NONE) {   /* not read in: the nearest folder above it that is */
        char *sl = strrchr(p, '/');
        if (!sl) break;
        if (sl == p) { p[1] = 0; i = tree_find(&tree, p); break; }
        *sl = 0;
    }
    if (i == NONE) return NONE;
    uint32_t best = i;
    for (uint32_t a = i; a != NONE; a = tree.n[a].parent) {
        const Node *n = &tree.n[a];
        if (a != i && n->collapsed) best = a;
        if (!show_hidden && n->hidden && n->parent != NONE) best = n->parent;
    }
    return best;
}

/* the arc between u0 and u1, as segments */
/* on from the landing: the way along the streets from folder b down to folder g
 * inside it, as points: off the back of each platform, along the crossbar, up
 * the spur to the next one, to its middle */
static int street_path(uint32_t b, uint32_t g, float *P, int max)
{
    uint32_t chain[64];
    int nc = 0, n = 0;
    if (b == NONE || g == NONE || !tree_alive(&tree, b) || !tree_alive(&tree, g)) return 0;
    for (uint32_t a = g; a != b; a = tree.n[a].parent) {
        if (a == NONE || nc == 64) return 0;   /* not inside it */
        chain[nc++] = a;
    }
    if (!nc || max < 2 + 3 * nc) return 0;
    int m = layout_way(&tree, &scene, isl, nisl, b, g, P, max);
    if (m > 1) {                                    /* the layout's own roads: on the deck over its ground */
        for (int j = 0; j < m; j++) P[j * 3 + 1] += deck_base();
        return m;
    }
    const Node *p = &tree.n[b];
    int a = p->arm;                                 /* worked out in its arm's frame */
    float y = deck_y(p);               /* up in the sky, for the network */
    P[n * 3] = p->x; P[n * 3 + 1] = y; P[n * 3 + 2] = p->z; n++;
    for (int k = nc - 1; k >= 0; k--) {
        const Node *c = &tree.n[chain[k]];
        float px, pz, cx, cz;
        arm_local(&scene, a, p->x, p->z, &px, &pz);
        arm_local(&scene, a, c->x, c->z, &cx, &cz);
        float mid = cz + node_depth(c) / 2 + LEVEL_GAP / 2;   /* the crossbar of p's road */
        float pts[3][2] = {{px, mid}, {cx, mid}, {cx, cz}};
        for (int j = 0; j < 3; j++) {
            arm_world(&scene, a, pts[j][0], pts[j][1], &P[n * 3], &P[n * 3 + 2]);
            P[n * 3 + 1] = y; n++;
        }
        p = c;
    }
    return n;
}

/* from a drive's top folder out along its road to the hub */
static int road_to_hub(uint32_t r, float *P, int max)
{
    int n = 0;
    if (max < 4) return 0;
    const Node *nr = &tree.n[r];
    P[0] = nr->x; P[1] = deck_y(nr); P[2] = nr->z; n = 1;
    for (int k = 0; k < nisl; k++)
        for (int p = 0; p < isl[k].nparts; p++) {
            if (isl[k].root[p] != r) continue;
            const Island *is = &isl[k];
            if (is->sky && bury_on()) {             /* along its road, out through the tunnel and up the shaft */
                float Q[6][3];
                int m = bury_path(k, Q);
                if (max < 2 + m) return 0;
                P[n * 3] = is->base_x[p]; P[n * 3 + 1] = net_y() + deck_base(); P[n * 3 + 2] = is->road_z; n++;
                for (int j = 0; j < m; j++, n++) memcpy(P + n * 3, Q[j], sizeof Q[j]);
                return n;
            }
            static float W[3 * 200];
            int m = layout_way(&tree, &scene, isl, nisl, NONE, r, W, 200);
            if (m > 1 && max >= m) {                /* the layout's own road: it runs from the hub, so backwards */
                for (int j = 0; j < m; j++) {
                    memcpy(P + j * 3, W + (m - 1 - j) * 3, 3 * sizeof *P);
                    P[j * 3 + 1] += deck_base();
                }
                return m;
            }
            if (is->sky) {                          /* along its road to the beam, and down it to the computer */
                if (max < 6) return 0;
                float pts[4][3] = {{is->base_x[p], net_y() + deck_base(), is->road_z}, {is->sky_bx, net_y() + deck_base(), is->road_z},
                                   {scene.hubx + 3.0f, 4.0f, scene.hubz - 0.6f}, {scene.hubx, deck_base(), scene.hubz}};
                for (int j = 0; j < 4; j++, n++) memcpy(P + n * 3, pts[j], sizeof pts[j]);
                return n;
            }
            float pts[2][2] = {{is->base_x[p], is->road_z}, {0, is->road_z}};
            for (int j = 0; j < 2; j++) {
                arm_world(&scene, is->arm, pts[j][0], pts[j][1], &P[n * 3], &P[n * 3 + 2]);
                P[n * 3 + 1] = deck_base(); n++;
            }
            k = nisl; break;
        }
    P[n * 3] = scene.hubx; P[n * 3 + 1] = deck_base(); P[n * 3 + 2] = scene.hubz; n++;
    return n;
}

static uint32_t top_of(uint32_t i)
{
    while (tree.n[i].parent != NONE) i = tree.n[i].parent;
    return i;
}

/* the way by road from folder a to folder b: back down to where their roads
 * meet (or out to the hub and in again, for another drive), then up to b */
static int road_path(uint32_t a, uint32_t b, float *P, int max)
{
    static float T[3 * 200];
    int n = 0, m;
    #define ADD(Q, from, to, step) for (int j = (from); j != (to); j += (step)) { if (n >= max) return 0; memcpy(P + 3 * n, (Q) + 3 * j, 3 * sizeof *P); n++; }
    uint32_t c = NONE;                              /* their nearest common folder */
    for (uint32_t x = b; x != NONE && c == NONE; x = tree.n[x].parent)
        for (uint32_t y = a; y != NONE; y = tree.n[y].parent) if (y == x) { c = x; break; }
    uint32_t ra = top_of(a), rb = top_of(b);
    uint32_t down = c != NONE ? c : ra, up = c != NONE ? c : rb;
    if ((m = street_path(down, a, T, 200)) > 1) { ADD(T, m - 1, -1, -1) }        /* a back down to there */
    else { if (n >= max) return 0; P[0] = tree.n[a].x; P[1] = deck_y(&tree.n[a]); P[2] = tree.n[a].z; n = 1; }
    if (c == NONE) {
        if ((m = road_to_hub(ra, T, 200)) > 1) { ADD(T, 1, m, 1) }
        if ((m = road_to_hub(rb, T, 200)) > 1) { ADD(T, m - 2, -1, -1) }
    }
    if ((m = street_path(up, b, T, 200)) > 1) { ADD(T, 1, m, 1) }
    #undef ADD
    return n;
}

static float seg_len(const float *a, const float *b)   /* up and down count too: the beams to the sky */
{
    float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static float poly_len(const float *P, int n)
{
    float L = 0;
    for (int i = 1; i < n; i++) L += seg_len(P + i * 3 - 3, P + i * 3);
    return L;
}

static void poly_at(const float *P, int n, float s, float out[3])
{
    memcpy(out, P, 3 * sizeof *P);
    for (int i = 1; i < n; i++) {
        const float *a = P + (i - 1) * 3, *b = P + i * 3;
        float l = seg_len(a, b);
        if (s <= l || i == n - 1) {
            float f = l > 0 ? s / l : 1;
            if (f > 1) f = 1;
            if (f < 0) f = 0;
            for (int c = 0; c < 3; c++) out[c] = a[c] + (b[c] - a[c]) * f;
            return;
        }
        s -= l;
    }
}

/* the stretch between s0 and s1, as segments */
static int poly_piece(const float *P, int n, float s0, float s1, float *seg)
{
    int m = 0;
    float at = 0;
    for (int i = 1; i < n; i++) {
        const float *a = P + (i - 1) * 3, *b = P + i * 3;
        float l = seg_len(a, b), lo = s0 > at ? s0 : at, hi = s1 < at + l ? s1 : at + l;
        if (hi > lo && l > 0)
            for (int c = 0; c < 3; c++) {
                seg[m * 6 + c] = a[c] + (b[c] - a[c]) * (lo - at) / l;
                seg[m * 6 + 3 + c] = a[c] + (b[c] - a[c]) * (hi - at) / l;
            }
        if (hi > lo && l > 0) m++;
        at += l;
    }
    return m;
}

#define STREET_MAX 3.0f                        /* the longest a block spends on the streets, seconds */
#define WALK_PACE  0.9f                        /* carriers: heights a second, about a person's walk */
#define WALK_MAX   12.0f                       /* the longest a carrier takes over the way, seconds */

static void wire_cube(const float P[3], float half, float ang, float tilt, float *edges, int *ne)
{
    static const int E[12][2] = {{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7}};
    float ca = cosf(ang), sa = sinf(ang), ct = cosf(tilt), st = sinf(tilt), v[8][3];
    for (int q = 0; q < 8; q++) {
        float x = q & 1 ? half : -half, y = q & 2 ? half : -half, z = q & 4 ? half : -half;
        float y2 = y * ct - z * st, z2 = y * st + z * ct;             /* tipping forward over the top */
        v[q][0] = P[0] + x * ca - z2 * sa;
        v[q][1] = P[1] + y2;
        v[q][2] = P[2] + x * sa + z2 * ca;
    }
    for (int e = 0; e < 12; e++, (*ne)++) {
        memcpy(edges + *ne * 6, v[E[e][0]], 3 * sizeof(float));
        memcpy(edges + *ne * 6 + 3, v[E[e][1]], 3 * sizeof(float));
    }
}

/* a copy or move under way: the first block draws an arc from where it comes from
 * to where it goes, more follow it, and the last one wipes the arc away behind it */
/* a carrier at s along P (n points), facing the way it goes: feet on the ground */
static int carrier_at(const float *P, int n, float s, float size, float stride, Box *out)
{
    float a[3], b[3];
    poly_at(P, n, s, a);
    poly_at(P, n, s + 0.05f, b);
    float dx = b[0] - a[0], dz = b[2] - a[2];
    if (dx * dx + dz * dz < 1e-8f) { poly_at(P, n, s - 0.05f, b); dx = a[0] - b[0]; dz = a[2] - b[2]; }
    float yaw = dx * dx + dz * dz > 1e-8f ? atan2f(dx, dz) : 0;
    float step = s / (size * stride);            /* stride: a pace, in heights */
    *out = (Box){a[0], a[1] - deck_base(), a[2], size, size, size,   /* routes keep a folder's top over the ground */
                 (uint8_t)((int)lroundf(yaw / 6.2831853f * 256) & 255), (uint8_t)((int)(step * 256) & 255), 0, 247, NONE, 0, 0};
    return 1;
}

void draw_transfer(Mat4 vp, int w, int h)
{
    static uint32_t since, last_tick;
    static double clock, t_end;                /* seconds, standing still while paused */
    static float A[3], B[3], D, M[3 * 400], LM;   /* M: the way by road, LM long */
    static int nm;
    static uint32_t bnode = NONE, rk[32], rg[32], lit_g = NONE;   /* rk/rg: where each block heads on to */
    static char at_path[PATH_MAX];             /* the folder being filled, however deep */
    static float lit;                          /* how far along its street is lit */
    static int moving;                         /* a move (not a copy): kept for the last of it */
    uint32_t t = SDL_GetTicks();
    double dt = last_tick ? (t - last_tick) / 1000.0 : 0;
    if (dt > 0.25) dt = 0.25;                 /* a stall: don't jump */
    last_tick = t;
    arc_live = 0; arc_pct = -1; arc_top_shown = 0; pct_x1 = -1;

    XferState xs;
    memset(&xs, 0, sizeof xs);
    if (ops_copying()) xfer_state(&xs);
    int busy = xs.busy && xs.kind != X_PURGE;
    arc_paused = busy && xs.paused;

    if (busy && arc_phase != 1) {              /* under way: worth a picture once it lasts */
        if (!since) since = t;
        if (t - since >= 250) {
            arc_phase = 1; clock = 0; arc_cancelled = 0;
            at_path[0] = 0; lit_g = NONE; lit = 0;
            memset(rk, 0xff, sizeof rk);
        }
        else { arc_live = 1; return; }
    }
    if (!busy) since = 0;
    if (arc_phase == 1 && !busy) {             /* done: the last block sets off */
        arc_phase = 2; t_end = clock;
        if (arc_cancelled) arc_phase = 0;
    }
    ops_hush = arc_phase != 0;
    if (!arc_phase) return;
    if (busy && xs.from[0] && xs.into[0]) {    /* where from, where to (kept for the last block) */
        uint32_t a = shown_folder(xs.from), b = shown_folder(xs.into);
        if (a != NONE && b != NONE) {
            const Node *na = &tree.n[a], *nb = &tree.n[b];
            A[0] = na->x; A[1] = deck_y(na); A[2] = na->z;
            B[0] = nb->x; B[1] = deck_y(nb); B[2] = nb->z;
            D = hypotf(B[0] - A[0], B[2] - A[2]);
            nm = a != b ? road_path(a, b, M, 400) : 0;
            if (nm < 2) {                      /* into the same place: a little hop across it */
                float r = na->w / 3 > 2 ? na->w / 3 : 2;
                memcpy(M, A, sizeof A); memcpy(M + 3, B, sizeof B);
                M[0] -= r; M[3] += r; D = 2 * r; nm = 2;
            }
            LM = poly_len(M, nm);
            bnode = b;
        }
        if (xs.at[0]) snprintf(at_path, sizeof at_path, "%s", xs.at);
        moving = xs.kind == X_MOVE;
    }
    int walker = render_carrier(moving ? CARRY_MOVE : CARRY_COPY);   /* the look's: porters, say, for the blocks */
    if (nm < 2 || LM <= 0) return;
    if (!arc_paused) clock += dt;
    arc_live = 1;

    /* how long the way takes: the blocks fly it in ARC_TRAVEL; carriers walk it,
     * at a pace for their size, but not for longer than WALK_MAX */
    float sz = (D * 0.03f + 0.7f) / 2;      /* half what it was: the user's choice */
    if (sz > 2) sz = 2;                     /* on the roads, not up in the sky */
    float wsize = 1.5f + sz * 0.8f;           /* a carrier: a figure, so taller than the blocks were */
    if (wsize > 2.6f) wsize = 2.6f;
    float travel = ARC_TRAVEL, street_max = STREET_MAX;
    if (walker) {
        travel = LM / (wsize * WALK_PACE);
        if (travel < ARC_TRAVEL) travel = ARC_TRAVEL;
        if (travel > WALK_MAX) travel = WALK_MAX;
        street_max = WALK_MAX / 2;
    }
    float gap = travel / 6;                   /* one sets off this often: six on the way at once */
    float head = (float)(clock / travel), tail = arc_phase == 2 ? (float)((clock - t_end) / travel) : 0;
    if (head > 1) head = 1;

    /* the street on from the landing to the folder being filled now */
    float vs = walker || LM / travel > 6 ? LM / travel : 6;   /* street speed: about the road's */
    static float route[3 * 200], way[3 * 200];
    uint32_t gnow = at_path[0] ? shown_folder(at_path) : NONE;
    int nnow = street_path(bnode, gnow, route, 200);
    float Lnow = nnow > 1 ? poly_len(route, nnow) : 0, vnow = Lnow / vs > street_max ? Lnow / street_max : vs;
    if (gnow != lit_g) { lit_g = gnow; lit = 0; }      /* a new street: drawn afresh */
    float last_s = tail >= 1 ? (tail - 1) * travel * vnow : 0;   /* the last block, on it */

    if (tail >= 1 && last_s >= Lnow) {         /* the last block has landed */
        arc_phase = 0; arc_live = 0; ops_hush = 0;
        if (ops_hushed) say("Transfer complete");
        ops_hushed = 0;
        return;
    }
    float frac = arc_phase == 2 ? 1 : xs.measuring ? 0 : xs.bytes_total ? (float)xs.bytes_done / xs.bytes_total
               : xs.files_total ? (float)xs.files_done / xs.files_total : 0;
    if (frac > 1) frac = 1;
    arc_pct = (int)(frac * 100);
    poly_at(M, nm, LM / 2, arc_top);
    arc_top[1] += 1.5f;
    arc_top_shown = head >= 0.5f && tail <= 0.5f;

    /* the road lit as far as the first block has got; pink as far as the copy has */
    static float seg[512 * 6];
    const float *CYAN = LF(LK_ARC), *PINKF = LF(LK_ARC_TARGET);
    int n;
    if (!walker || !render_trail(vp, M, nm, deck_base(), tail * LM, head * LM, (frac < head ? frac : head) * LM)) {
        n = poly_piece(M, nm, tail * LM, head * LM, seg);
        render_glow(vp, w, h, seg, n, CYAN, 0.35f, 6);
        render_glow(vp, w, h, seg, n, CYAN, 0.8f, 1.5f);
        n = poly_piece(M, nm, tail * LM, (frac < head ? frac : head) * LM, seg);
        render_glow(vp, w, h, seg, n, PINKF, 0.35f, 10);
        render_glow(vp, w, h, seg, n, PINKF, 1.0f, 2.5f);
    }

    /* the blocks: one sets off every gap while it's under way, and one more at the end */
    static float edges[16 * 12 * 6];
    int ne = 0;
    static Box walkers[64];
    int nw = 0;
    double stop_at = arc_phase == 2 ? t_end : clock;
    int k0 = (int)((clock - travel - street_max - 0.5) / gap);   /* those long since in: skipped */
    for (int k = k0 > 0 ? k0 : 0; ; k++) {
        double s0 = k * gap;
        int last = 0;
        if (s0 > stop_at) {
            if (arc_phase != 2) break;
            s0 = t_end; last = 1;
        }
        double age = clock - s0;
        float u = (float)(age / travel);
        if (u < 0 || ne >= 15 * 12) { if (last) break; continue; }
        uint32_t g = gnow;                     /* where it goes on to: fixed when it sets off */
        if (!last) {
            if (rk[k % 32] != (uint32_t)k) { rk[k % 32] = (uint32_t)k; rg[k % 32] = gnow; }
            g = rg[k % 32];
        }
        int np = g == gnow ? nnow : street_path(bnode, g, way, 200);
        const float *R = g == gnow ? route : way;
        float P[3];
        if (u < 1) {
            float life = np < 2 && u > 0.92f ? (1 - u) / 0.08f : 1;   /* landing: shrinks into the folder */
            if (walker) { if (nw < 64) carrier_at(M, nm, u * LM, wsize * life, 0.7f, &walkers[nw++]); }
            else {
                poly_at(M, nm, u * LM, P);
                wire_cube(P, sz / 2 * life, u * 3.3f + k * 1.1f, -0.6f, edges, &ne);
            }
        } else if (np > 1) {                   /* on along the streets */
            float L = poly_len(R, np), v = L / vs > street_max ? L / street_max : vs;
            float s = (float)(age - travel) * v;
            if (g == gnow && (s < L ? s : L) > lit) lit = s < L ? s : L;
            if (s < L) {
                float fin = sz * 1.5f, life = L - s < fin ? (L - s) / fin : 1;
                if (walker) { if (nw < 64) carrier_at(R, np, s, wsize * life, 0.7f, &walkers[nw++]); }
                else {
                    poly_at(R, np, s, P);
                    wire_cube(P, sz / 2 * life, 3.3f + k * 1.1f + s * 0.3f, -0.6f, edges, &ne);
                }
            }
        }
        if (last) break;
    }
    if (walker) render_carriers(vp, walkers, nw, walker);
    render_glow(vp, w, h, edges, ne, CYAN, 0.3f, 7);
    render_glow(vp, w, h, edges, ne, CYAN, 1.0f, 1.6f);

    /* the street lit as far as the blocks have got; the last one wipes it */
    if (nnow > 1 && walker && render_trail(vp, route, nnow, deck_base(), last_s, lit, lit)) {}
    else if (nnow > 1) {
        n = poly_piece(route, nnow, last_s, lit, seg);
        render_glow(vp, w, h, seg, n, CYAN, 0.35f, 6);
        render_glow(vp, w, h, seg, n, CYAN, 0.8f, 1.5f);
    }
}

/* ---- downloads: blocks fall out of the sky onto the folder they're saved in, the
 * way a satellite comes down: flat and high at first, then steeper and steeper.
 * The first one draws the trail, the last one wipes it; how far along, by the base.
 * With the look's [carriers] download, runners bring it instead, across the
 * ground from the map's edge, leaving a trail of prints */

typedef struct {
    char    target[PATH_MAX];
    int     phase;                            /* 1 arriving, 2 the last block is on its way */
    double  clock, t_end;
    int64_t total, have;
    int     seen, ok;
} Flight;
#define MAX_FLIGHTS 8
static Flight flights[MAX_FLIGHTS];
static int nflights;
Download dls[16];
static int ndls;

static void fall_point(const float B[3], float R, float H, float u, float out[3])
{
    const float dx = -0.94f, dz = -0.34f;     /* in from the left, a little from beyond */
    out[0] = B[0] + dx * R * (1 - u);
    out[2] = B[2] + dz * R * (1 - u);
    out[1] = B[1] + H * (1 - u * u * u);      /* level at first, falling ever faster */
}

static int fall_piece(const float B[3], float R, float Hh, float u0, float u1, float *seg)
{
    enum { SEGS = 64 };
    int n = 0;
    for (int k = 0; k < SEGS; k++) {
        float a = (float)k / SEGS, b = (float)(k + 1) / SEGS;
        if (b <= u0 || a >= u1) continue;
        fall_point(B, R, Hh, a < u0 ? u0 : a, seg + n * 6);
        fall_point(B, R, Hh, b > u1 ? u1 : b, seg + n * 6 + 3);
        n++;
    }
    return n;
}

static void dl_update(double dt)
{
    static double last;
    double t = now();
    if (t - last >= 0.5) { ndls = dl_scan(dls, 16); last = t; }
    for (int f = 0; f < nflights; f++) flights[f].seen = 0;
    for (int d = 0; d < ndls; d++) {
        Flight *fl = NULL;
        for (int f = 0; f < nflights && !fl; f++) if (!strcmp(flights[f].target, dls[d].target)) fl = &flights[f];
        if (!fl && nflights < MAX_FLIGHTS) {
            fl = &flights[nflights++];
            memset(fl, 0, sizeof *fl);
            snprintf(fl->target, sizeof fl->target, "%s", dls[d].target);
            fl->phase = 1;
        }
        if (!fl) continue;
        fl->seen = 1; fl->total = dls[d].total; fl->have = dls[d].have;
        if (fl->phase == 2) { fl->phase = 1; }    /* going again */
    }
    for (int f = 0; f < nflights; f++) {
        Flight *fl = &flights[f];
        if (fl->phase == 1 && !fl->seen) {      /* no longer downloading: arrived, or given up */
            struct stat st;
            fl->ok = safe_stat(fl->target, &st) == 0 && st.st_size > 0;
            if (fl->ok) { fl->phase = 2; fl->t_end = fl->clock; fl->have = fl->total > 0 ? fl->total : st.st_size; }
            else fl->phase = 0;
        }
        if (fl->phase) fl->clock += dt;
        if (fl->phase == 2 && fl->clock - fl->t_end >= ARC_TRAVEL) {
            fl->phase = 0;
            say("Download complete");
        }
        if (!fl->phase) { flights[f] = flights[--nflights]; f--; }
    }
    dl_live = nflights > 0;
}

void draw_downloads(Mat4 vp, int w, int h)
{
    static uint32_t last_tick;
    uint32_t tk = SDL_GetTicks();
    double dt = last_tick ? (tk - last_tick) / 1000.0 : 0;
    if (dt > 0.25) dt = 0.25;
    last_tick = tk;
    dl_update(dt);
    const float *CYAN = LF(LK_ARC), *PINKF = LF(LK_ARC_TARGET);
    float R = cam.dist * 0.6f, H = cam.dist * 0.3f;
    for (int f = 0; f < nflights; f++) {
        Flight *fl = &flights[f];
        char dir[PATH_MAX];
        snprintf(dir, sizeof dir, "%s", fl->target);
        char *sl = strrchr(dir, '/');
        if (sl) *(sl == dir ? sl + 1 : sl) = 0;
        uint32_t b = shown_folder(dir);
        if (b == NONE) continue;
        float B[3] = {tree.n[b].x, deck_y(&tree.n[b]), tree.n[b].z};
        float head = (float)(fl->clock / ARC_TRAVEL), tail = fl->phase == 2 ? (float)((fl->clock - fl->t_end) / ARC_TRAVEL) : 0;
        if (head > 1) head = 1;
        if (tail > 1) tail = 1;
        float frac = fl->total > 0 ? (float)fl->have / fl->total : 0;
        if (fl->phase == 2) frac = 1;
        if (frac > 1) frac = 1;
        int runner = render_carrier(CARRY_DOWNLOAD);
        if (runner) {                           /* on foot, from where the blocks would have come in */
            float W[6] = {B[0] - 0.94f * R, deck_base(), B[2] - 0.34f * R, B[0], B[1], B[2]};
            float L = poly_len(W, 2), rsize = 1.5f + tree.n[b].w * 0.09f * 0.8f;
            if (rsize > 2.6f) rsize = 2.6f;
            render_trail(vp, W, 2, deck_base(), tail * L, head * L, (fl->total > 0 ? (frac < head ? frac : head) : 0) * L);
            static Box run[64];
            int nr = 0;
            double stop = fl->phase == 2 ? fl->t_end : fl->clock;
            for (int k = 0; nr < 64; k++) {
                double s0 = k * ARC_GAP;
                int last = 0;
                if (s0 > stop) { if (fl->phase != 2) break; s0 = fl->t_end; last = 1; }
                float u = (float)((fl->clock - s0) / ARC_TRAVEL);
                if (u >= 0 && u < 1) {
                    float life = u > 0.92f ? (1 - u) / 0.08f : 1;   /* there: into the folder */
                    carrier_at(W, 2, u * L, rsize * life, 1.2f, &run[nr]);   /* a runner's long stride, */
                    run[nr++].b = 255;                  /* legs flung wide */
                }
                if (last) break;
            }
            render_carriers(vp, run, nr, runner);
            continue;
        }
        static float seg[64 * 6];
        int n = fall_piece(B, R, H, tail, head, seg);
        render_glow(vp, w, h, seg, n, CYAN, 0.35f, 6);
        render_glow(vp, w, h, seg, n, CYAN, 0.8f, 1.5f);
        if (fl->total > 0) {                    /* pink as far as it's got */
            n = fall_piece(B, R, H, tail, frac < head ? frac : head, seg);
            render_glow(vp, w, h, seg, n, PINKF, 0.35f, 10);
            render_glow(vp, w, h, seg, n, PINKF, 1.0f, 2.5f);
        }
        float sz = tree.n[b].w * 0.09f;
        if (sz < 0.4f) sz = 0.4f;
        if (sz > 5) sz = 5;
        static float edges[16 * 12 * 6];
        int ne = 0;
        double stop_at = fl->phase == 2 ? fl->t_end : fl->clock;
        for (int k = 0; ; k++) {
            double s0 = k * ARC_GAP;
            int last = 0;
            if (s0 > stop_at) { if (fl->phase != 2) break; s0 = fl->t_end; last = 1; }
            float u = (float)((fl->clock - s0) / ARC_TRAVEL);
            if (u >= 0 && u < 1 && ne < 15 * 12) {
                float life = u > 0.92f ? (1 - u) / 0.08f : 1;
                float P[3];
                fall_point(B, R, H, u, P);
                wire_cube(P, sz / 2 * life, u * 4.0f + k * 1.3f, u * 1.6f, edges, &ne);
            }
            if (last) break;
        }
        render_glow(vp, w, h, edges, ne, CYAN, 0.3f, 7);
        render_glow(vp, w, h, edges, ne, CYAN, 1.0f, 1.6f);
    }
}

void draw_downloads_pct(Mat4 vp)
{
    for (int f = 0; f < nflights; f++) {
        Flight *fl = &flights[f];
        char dir[PATH_MAX];
        snprintf(dir, sizeof dir, "%s", fl->target);
        char *sl = strrchr(dir, '/');
        if (sl) *(sl == dir ? sl + 1 : sl) = 0;
        uint32_t b = shown_folder(dir);
        float sx, sy, depth;
        if (b == NONE || !project(vp, tree.n[b].x + tree.n[b].w / 2, deck_y(&tree.n[b]), tree.n[b].z, view_w(), win_h, &sx, &sy, &depth)) continue;
        char l[48];
        if (fl->total > 0) snprintf(l, sizeof l, "%d%%", (int)(100.0 * (fl->phase == 2 ? 1 : (double)fl->have / fl->total)));
        else human((uint64_t)fl->have, l, sizeof l);
        float tw = text_width(22, l), x = sx + 16, y = sy + 8 + f * 32;   /* beside the folder it lands on */
        text_rect(x - 8, y - 22, tw + 16, 30, (const uint8_t[4]){LC(LK_PANEL), 200});
        text_rect(x - 8, y + 7, tw + 16, 1, PINK);
        text_draw(x, y, 22, l, WHITE);
    }
}

void draw_transfer_pct(Mat4 vp)
{
    float sx, sy, depth;
    if (!arc_top_shown || !project(vp, arc_top[0], arc_top[1], arc_top[2], view_w(), win_h, &sx, &sy, &depth)) return;
    char l[32];
    if (arc_paused) snprintf(l, sizeof l, "%d%%  paused", arc_pct); else snprintf(l, sizeof l, "%d%%", arc_pct);
    float tw = text_width(22, l);
    sy -= 14;                                 /* sitting on the top of the arc */
    pct_x0 = sx - tw / 2 - 8; pct_y0 = sy - 22; pct_x1 = sx + tw / 2 + 8; pct_y1 = sy + 8;
    text_rect(pct_x0, pct_y0, pct_x1 - pct_x0, 30, (const uint8_t[4]){LC(LK_PANEL), 200});
    text_rect(pct_x0, sy + 7, pct_x1 - pct_x0, 1, PINK);
    text_draw(sx - tw / 2, sy, 22, l, arc_paused ? PINK : WHITE);
}

int over_pct(int x, int y) { return pct_x1 > 0 && x >= pct_x0 && x < pct_x1 && y >= pct_y0 && y < pct_y1; }

/* what's being carried, next to the pointer */
void draw_carry(void)
{
    if (dropping && mouse_in) {
        uint32_t to = drop_target();
        if (to == NONE) to = here();
        char line[PATH_MAX + 64];
        snprintf(line, sizeof line, "Into %s   (Shift: move instead of copy)", short_name(to));
        float w = text_width(14, line), x = mouse_x + 18, y = mouse_y + 10;
        if (x + w + 16 > win_w) x = win_w - w - 16;
        text_rect(x - 8, y, w + 16, 26, PANEL);
        text_draw(x, y + 18, 14, line, PINK);
        return;
    }
    if (carrying == NONE || ext_drag) return;
    uint32_t to = drop_target();
    int n;
    targets_for(carrying, &n);
    char what[PATH_MAX], line[PATH_MAX + 64];
    if (n > 1) snprintf(what, sizeof what, "%d items", n); else snprintf(what, sizeof what, "%s", tree_name(&tree, carrying));
    const uint8_t *col = PINK;
    if (button_at(mouse_x, mouse_y) == B_TRASH) snprintf(line, sizeof line, "Move %s to the Trash", what);
    else if (to == NONE) snprintf(line, sizeof line, "%s   (drop on a folder; Esc: cancel)", what);
    else if (n == 1 && to == tree.n[carrying].parent) { snprintf(line, sizeof line, "%s   (already here)", what); col = DIM; }
    else if (tree_within(&tree, to, carrying)) { snprintf(line, sizeof line, "%s   (can't go inside itself)", what); col = DIM; }
    else snprintf(line, sizeof line, "Move %s into %s", what, short_name(to));
    float w = text_width(14, line), x = mouse_x + 18, y = mouse_y + 10;
    if (x + w + 16 > win_w) x = win_w - w - 16;
    text_rect(x - 8, y, w + 16, 26, PANEL);
    text_draw(x, y + 18, 14, line, col);
}

void draw_notice(void)
{
    if (!notice[0]) return;
    float w = text_width(14, notice), x = ui_x + (ui_w - w) / 2, y = ui_y + ui_h - (desk_mode ? 60 : nsel ? 140 : 108);
    const uint8_t EDGE[4] = {LC(LK_ACCENT2), 255}, BG[4] = {LC(LK_SURFACE), 235};
    text_rect(x - 15, y - 1, w + 30, 34, EDGE);
    text_rect(x - 14, y, w + 28, 32, BG);
    text_draw(x, y + 21, 14, notice, WHITE);
}

/* ---- main --------------------------------------------------------------------- */

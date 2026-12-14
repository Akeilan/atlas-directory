/* City (layout.c) without a window: the order a folder's files are read in (by
 * name, newest first, by type), and that the platform lays them out in that
 * order, front-left first, row after row going back. Built twice: once with City
 * built in, once (LIB) loading layouts/city.so through atlas_layout.h, the way
 * any layout is loaded. */
#define _GNU_SOURCE
#include "../src/layout.h"
#include "../src/layouts.h"
#include "check.h"
#include <math.h>
#include <stdlib.h>

#define CELL_GAP 0.3f   /* GAP in layout.c: the space between file blocks */

static const char *order(const Tree *t, uint32_t dir, int show_hidden)
{
    static char out[1024];
    uint32_t n, *ids = layout_files(t, dir, show_hidden, &n);
    size_t o = 0;
    out[0] = 0;
    for (uint32_t k = 0; k < n; k++)
        o += (size_t)snprintf(out + o, sizeof out - o, "%s%s", k ? " " : "", tree_name(t, ids[k]));
    return out;
}

int main(void)
{
#ifdef LIB
    CHECK_EQ(layout_use(LIB), 0);              /* the library loads, and is the one used */
    CHECK_STR(layout_id(), "city");
    CHECK_STR(layout_name(), "City");
#else
    CHECK_STR(layout_id(), "city");            /* built in */
#endif
    Tree t;
    tree_init(&t);
    uint32_t root = tree_add(&t, NONE, "/w", K_DIR, 0, 0, 0);
    tree_add_root(&t, root);
    /* in name order, as the scan adds them */
    const struct { const char *name; uint64_t size; int64_t mtime; } f[] = {
        {".dot.txt", 10, 900}, {"a.jpg", 5000, 300}, {"b.txt", 20, 500}, {"c.PNG", 70000, 100},
        {"d.mp3", 3000000, 700}, {"e.txt", 30, 500}, {"f.jpeg", 900, 200}, {"g", 4, 600},
    };
    for (size_t k = 0; k < sizeof f / sizeof *f; k++)
        tree_add(&t, root, f[k].name, K_FILE, f[k].size, f[k].mtime, 0);
    uint32_t sub = tree_add(&t, root, "sub", K_DIR, 0, 0, 0);
    tree_add(&t, sub, "inside.c", K_FILE, 1, 1, 0);

    /* by name: the folder's own order; folders and (unless asked) hidden ones left out */
    t.n[root].order = O_NAME;
    CHECK_STR(order(&t, root, 0), "a.jpg b.txt c.PNG d.mp3 e.txt f.jpeg g");
    CHECK_STR(order(&t, root, 1), ".dot.txt a.jpg b.txt c.PNG d.mp3 e.txt f.jpeg g");

    /* newest first; the same time keeps name order */
    t.n[root].order = O_NEWEST;
    CHECK_STR(order(&t, root, 0), "d.mp3 g b.txt e.txt a.jpg f.jpeg c.PNG");
    CHECK_STR(order(&t, root, 1), ".dot.txt d.mp3 g b.txt e.txt a.jpg f.jpeg c.PNG");

    /* by type: kinds together (images, audio, documents, other), each type's files
     * by name, a kind's biggest group first; .jpeg goes with .jpg, case doesn't matter */
    t.n[root].order = O_TYPE;
    CHECK_STR(order(&t, root, 0), "a.jpg f.jpeg c.PNG d.mp3 b.txt e.txt g");

    /* an empty folder */
    uint32_t n;
    layout_files(&t, sub, 0, &n);
    CHECK_EQ(n, 1);
    uint32_t empty = tree_add(&t, root, "zempty", K_DIR, 0, 0, 0);
    layout_files(&t, empty, 0, &n);
    CHECK_EQ(n, 0);

    /* laid out: each file in its folder's reading order stands further right in
     * the same row, or starts a row further back; nothing overlaps */
    for (int o = 0; o < O_COUNT; o++) {
        t.n[root].order = (uint8_t)o;
        t.n[root].collapsed = 0;
        Scene s;
        memset(&s, 0, sizeof s);
        layout_build(&t, &s, 0, NULL, 0);
        CHECK(s.nboxes > 0);
        uint32_t *ids = layout_files(&t, root, 0, &n);
        uint32_t *mine = malloc(n * sizeof *mine);
        memcpy(mine, ids, n * sizeof *mine);
        float pleft = 0, pfront = 0;
        for (uint32_t k = 0; k < n; k++) {
            const Node *a = &t.n[mine[k]];
            float lx, lz;                              /* across, and towards you, in its arm's frame */
            arm_local(&s, a->arm, a->x, a->z, &lx, &lz);
            CHECK(a->w > 0 && a->h > 0);
            /* each block is centred in a square cell GAP wider than itself; a row's
             * cells share their front edge */
            float cell = a->w + CELL_GAP, left = lx - cell / 2, front = lz + cell / 2;
            int follows = k > 0 && (o != O_TYPE || tree_same_type(&t, mine[k], mine[k - 1]));
            if (follows) {
                if (fabsf(front - pfront) < 1e-3f) CHECK(left > pleft);   /* the same row: to the right */
                else CHECK(front < pfront);                             /* a new row: further back */
            }
            pleft = left; pfront = front;
            for (uint32_t j = 0; j < k; j++) {         /* no two blocks on top of each other */
                const Node *b = &t.n[mine[j]];
                int apart = fabsf(a->x - b->x) * 2 >= a->w + b->w - 1e-4f ||
                            fabsf(a->z - b->z) * 2 >= a->d + b->d - 1e-4f;
                CHECK(apart);
            }
            /* on its platform */
            const Node *pl = &t.n[root];
            CHECK(fabsf(a->x - pl->x) * 2 <= pl->w + 1e-3f);
            CHECK(fabsf(a->z - pl->z) * 2 <= pl->d + 1e-3f);
        }
        /* by type: a patch for each type (.jpg with .jpeg, .png, .mp3, .txt, none) */
        CHECK_EQ(s.ngroups, o == O_TYPE ? 5 : 0);
        free(mine);
        free(s.boxes); free(s.lines); free(s.beams); free(s.dbeams); free(s.dirs); free(s.groups);
    }

    /* bigger files stand on bigger, taller blocks: d.mp3 (3 MB) and g (4 bytes) */
    {
        Scene s;
        memset(&s, 0, sizeof s);
        t.n[root].order = O_NAME;
        layout_build(&t, &s, 0, NULL, 0);
        uint32_t big = NONE, small = NONE;
        for (uint32_t i = 0; i < t.count; i++) {
            if (!strcmp(tree_name(&t, i), "d.mp3")) big = i;
            if (!strcmp(tree_name(&t, i), "g")) small = i;
        }
        CHECK(big != NONE && small != NONE);
        CHECK(t.n[big].w > t.n[small].w);
        CHECK(t.n[big].h > t.n[small].h);
        free(s.boxes); free(s.lines); free(s.beams); free(s.dbeams); free(s.dirs); free(s.groups);
    }

#ifdef LIB
    /* the example layout in docs/making-a-layout.md loads, and what it draws
     * agrees with where it says things stand */
    CHECK_EQ(layout_use("layouts/terraces.so"), 0);
    CHECK_STR(layout_id(), "terraces");
    {
        Scene s;
        memset(&s, 0, sizeof s);
        layout_build(&t, &s, 0, NULL, 0);
        CHECK(s.nboxes > 0 && s.ndirs > 0 && s.minx < s.maxx);
        uint32_t agree = 0, drawn = 0;
        for (uint32_t b = 0; b < s.nboxes; b++) {
            const Box *q = &s.boxes[b];
            if (q->id >= t.count) continue;
            drawn++;
            const Node *n = &t.n[q->id];
            if (fabsf(q->x - n->x) < 1e-4f && fabsf(q->z - n->z) < 1e-4f && fabsf(q->w - n->w) < 1e-4f) agree++;
        }
        CHECK(drawn > 0);
        CHECK_EQ(agree, drawn);
        free(s.boxes); free(s.lines); free(s.beams); free(s.dbeams); free(s.dirs); free(s.groups);
    }

    /* Radial, the test layout: it loads, its boxes agree with their nodes, no two
     * folders' platforms overlap, the subfolders stand round the start folder,
     * and the computer is in the middle */
    CHECK_EQ(layout_use("layouts/radial.so"), 0);
    CHECK_STR(layout_id(), "radial");
    {
        Scene s;
        memset(&s, 0, sizeof s);
        layout_build(&t, &s, 0, NULL, 0);
        CHECK(s.nboxes > 0 && s.ndirs > 1 && s.nlines > 0);
        CHECK_EQ(s.nroad_of, s.nlines / 2);                 /* every road with its link in the tree */
        uint32_t agree = 0, drawn = 0;
        for (uint32_t b = 0; b < s.nboxes; b++) {
            const Box *q = &s.boxes[b];
            if (q->id >= t.count) continue;
            drawn++;
            const Node *n = &t.n[q->id];
            if (fabsf(q->x - n->x) < 1e-4f && fabsf(q->z - n->z) < 1e-4f && fabsf(q->w - n->w) < 1e-4f) agree++;
        }
        CHECK(drawn > 0);
        CHECK_EQ(agree, drawn);
        for (uint32_t i = 0; i < s.ndirs; i++)
            for (uint32_t j = i + 1; j < s.ndirs; j++) {
                const Node *a = &t.n[s.dirs[i]], *b = &t.n[s.dirs[j]];
                CHECK(fabsf(a->x - b->x) * 2 >= a->w + b->w || fabsf(a->z - b->z) * 2 >= a->d + b->d);
            }
        const Node *r = &t.n[0];
        for (uint32_t i = 1; i < s.ndirs; i++) {
            const Node *k = &t.n[s.dirs[i]];
            CHECK(hypotf(k->x - r->x, k->z - r->z) > (r->w + r->d) / 2);
        }
        /* its way by road, for copies: from the start folder to the deepest folder
         * shown, every point between on one of its roads */
        uint32_t deep = 0;
        int dd = 0;
        for (uint32_t i = 1; i < s.ndirs; i++) {
            int d = 0;
            for (uint32_t a = s.dirs[i]; a != 0 && a != NONE; a = t.n[a].parent) d++;
            if (d > dd) { dd = d; deep = s.dirs[i]; }
        }
        static float way[3 * 400];
        int m = layout_way(&t, &s, NULL, 0, 0, deep, way, 400);
        CHECK(deep != 0 && m > 2);
        CHECK(m > 0 && fabsf(way[0] - t.n[0].x) < 1e-3f && fabsf(way[2] - t.n[0].z) < 1e-3f);
        CHECK(m > 0 && fabsf(way[3 * m - 3] - t.n[deep].x) < 1e-3f && fabsf(way[3 * m - 1] - t.n[deep].z) < 1e-3f);
        int on_road = 0;
        for (int j = 1; j < m - 1; j++) {
            float best = 1e30f;
            for (uint32_t l = 0; l + 1 < s.nlines; l += 2) {
                float ax = s.lines[l].x, az = s.lines[l].z, bx = s.lines[l + 1].x, bz = s.lines[l + 1].z;
                float vx = bx - ax, vz = bz - az, L2 = vx * vx + vz * vz;
                float u = L2 > 0 ? ((way[3 * j] - ax) * vx + (way[3 * j + 2] - az) * vz) / L2 : 0;
                u = u < 0 ? 0 : u > 1 ? 1 : u;
                best = fminf(best, hypotf(way[3 * j] - ax - u * vx, way[3 * j + 2] - az - u * vz));
            }
            if (best < 0.05f) on_road++;
        }
        CHECK_EQ(on_road, m - 2);
        CHECK_EQ(layout_way(&t, &s, NULL, 0, deep, 0, way, 400), 0);   /* only outwards */
        /* square to the circle: every folder an arc of it, every file facing its middle */
        uint32_t arcs = 0, plats = 0, facing = 0, files = 0;
        for (uint32_t b = 0; b < s.nboxes; b++) {
            const Box *q = &s.boxes[b];
            if (q->id >= t.count) continue;
            if (q->a == 128) { plats++; float r = hypotf(q->x, q->z); if (q->bend > 0 && fabsf(q->bend * r - 1) < 1e-3f) arcs++; }
            if (q->a == 255) { files++; if (fabsf(remainderf(q->yaw + atan2f(q->x, -q->z), 6.2831853f)) < 1e-3f && q->bend == 0) facing++; }
        }
        CHECK(plats > 0 && files > 0);
        CHECK_EQ(arcs, plats);
        CHECK_EQ(facing, files);
        /* the computer in the middle, every folder clear of it */
        CHECK(s.hubx == 0 && s.hubz == 0);
        for (uint32_t i = 0; i < s.ndirs; i++) {
            const Node *k = &t.n[s.dirs[i]];
            CHECK(fabsf(k->x) * 2 >= k->w + 6 || fabsf(k->z) * 2 >= k->d + 4);
        }
        free(s.boxes); free(s.lines); free(s.beams); free(s.dbeams); free(s.dirs); free(s.groups);
    }
    /* Village, the Burrows look's layout: it loads, its boxes agree with their
     * nodes, no two folders' greens overlap, the computer's square is round
     * (one box bent all the way round), and the way by lane from the start
     * folder to the deepest folder runs along its lanes */
    CHECK_EQ(layout_use("layouts/village.so"), 0);
    CHECK_STR(layout_id(), "village");
    {
        Scene s;
        memset(&s, 0, sizeof s);
        layout_build(&t, &s, 0, NULL, 0);
        CHECK(s.nboxes > 0 && s.ndirs > 1 && s.nlines > 0);
        uint32_t agree = 0, drawn = 0;
        for (uint32_t b = 0; b < s.nboxes; b++) {
            const Box *q = &s.boxes[b];
            if (q->id >= t.count) continue;
            drawn++;
            const Node *n = &t.n[q->id];
            if (fabsf(q->x - n->x) < 1e-4f && fabsf(q->z - n->z) < 1e-4f && fabsf(q->w - n->w) < 1e-4f) agree++;
        }
        CHECK(drawn > 0);
        CHECK_EQ(agree, drawn);
        /* (each green is turned to face its parent: none overlaps, however turned) */
        for (uint32_t i = 0; i < s.ndirs; i++)
            for (uint32_t j = i + 1; j < s.ndirs; j++) {
                const Node *a = &t.n[s.dirs[i]], *b = &t.n[s.dirs[j]];
                CHECK(hypotf(a->x - b->x, a->z - b->z) >= (hypotf(a->w, a->d) + hypotf(b->w, b->d)) / 2);
            }
        uint32_t deep = 0;
        int dd = 0;
        for (uint32_t i = 1; i < s.ndirs; i++) {
            int d = 0;
            for (uint32_t a = s.dirs[i]; a != 0 && a != NONE; a = t.n[a].parent) d++;
            if (d > dd) { dd = d; deep = s.dirs[i]; }
        }
        static float way[3 * 4000];
        int m = layout_way(&t, &s, NULL, 0, 0, deep, way, 4000);
        CHECK(deep != 0 && m > 2);
        CHECK(m > 0 && fabsf(way[0] - t.n[0].x) < 1e-3f && fabsf(way[2] - t.n[0].z) < 1e-3f);
        CHECK(m > 0 && fabsf(way[3 * m - 3] - t.n[deep].x) < 1e-3f && fabsf(way[3 * m - 1] - t.n[deep].z) < 1e-3f);
        int on_road = 0, inside = 0;
        for (int j = 1; j < m - 1; j++) {
            float best = 1e30f;
            for (uint32_t l = 0; l + 1 < s.nlines; l += 2) {
                float ax = s.lines[l].x, az = s.lines[l].z, bx = s.lines[l + 1].x, bz = s.lines[l + 1].z;
                float vx = bx - ax, vz = bz - az, L2 = vx * vx + vz * vz;
                float u = L2 > 0 ? ((way[3 * j] - ax) * vx + (way[3 * j + 2] - az) * vz) / L2 : 0;
                u = u < 0 ? 0 : u > 1 ? 1 : u;
                best = fminf(best, hypotf(way[3 * j] - ax - u * vx, way[3 * j + 2] - az - u * vz));
            }
            if (best < 0.05f) on_road++;
            /* (or on a folder's green, crossing it to its middle) */
            else for (uint32_t i = 0; i < s.ndirs; i++) {
                const Node *k = &t.n[s.dirs[i]];
                if (fabsf(way[3 * j] - k->x) * 2 <= k->w + 1e-3f && fabsf(way[3 * j + 2] - k->z) * 2 <= k->d + 1e-3f) { inside++; break; }
            }
        }
        CHECK_EQ(on_road + inside, m - 2);
        CHECK(on_road > 0);
        CHECK_EQ(layout_way(&t, &s, NULL, 0, deep, 0, way, 4000), 0);   /* only outwards */
        int round_sq = 0;
        for (uint32_t b = 0; b < s.nboxes; b++)
            if (s.boxes[b].id == HUB_ID && s.boxes[b].a == 128 && fabsf(s.boxes[b].w * s.boxes[b].bend - 6.2831853f) < 1e-3f) round_sq = 1;
        CHECK(round_sq);
        /* every road says which link in the tree it's part of (so Atlas knows
         * which roads meet and which only cross) */
        CHECK(s.nlines > 0 && s.nroad_of == s.nlines / 2);

        free(s.boxes); free(s.lines); free(s.beams); free(s.dbeams); free(s.dirs); free(s.groups);
    }
    return check_done("layout lib");
#else
    return check_done("layout");
#endif
}

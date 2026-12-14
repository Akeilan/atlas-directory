/* mesh.c: reading a look's models. Expedition's and Burrows' all read, every
 * face is fanned with its outline at edge 0, normals are unit length (and on
 * Expedition's point out), and broken files are refused with a reason instead
 * of being half read. */
#define _GNU_SOURCE
#include "../src/mesh.h"
#include "check.h"
#include <glob.h>
#include <math.h>
#include <stdlib.h>

static void put(const char *p, const char *text) { FILE *f = fopen(p, "w"); fputs(text, f); fclose(f); }

int main(void)
{
    char err[200];
    int n;
    glob_t g;
    /* each look's buildings (each with a symbol), then its carriers (none: legs
     * instead). Burrows' thatch and eaves have undersides, so only Expedition's
     * may have nothing facing down. */
    static const char *looks[] = {"expedition", "burrows"};
    for (int lk = 0; lk < 2; lk++)
    for (int carriers = 0; carriers < 2; carriers++) {
    char pat[100];
    snprintf(pat, sizeof pat, carriers ? "looks/%s/meshes/carriers/*.obj" : "looks/%s/meshes/*.obj", looks[lk]);
    CHECK_EQ(glob(pat, 0, NULL, &g), 0);
    CHECK(g.gl_pathc >= (carriers ? 2u : 7u));
    for (size_t k = 0; k < g.gl_pathc; k++) {
        float *v = mesh_load_obj(g.gl_pathv[k], &n, err, sizeof err);
        CHECK(v != NULL);
        if (!v) { fprintf(stderr, "%s: %s\n", g.gl_pathv[k], err); continue; }
        CHECK(n > 0 && n % 3 == 0);
        int symbol = 0, inside = 1, unit = 1, out = 1, legs = 0, body = 0;
        for (int i = 0; i < n; i++) {
            const float *x = v + i * MESH_FLOATS;
            if (x[6] >= 0 && x[6] <= 1 && x[7] >= 0 && x[7] <= 1) symbol = 1;
            if (fabsf(x[0]) > 0.5001f || fabsf(x[2]) > 0.5001f || x[1] < -0.001f) inside = 0;
            if (fabsf(x[3] * x[3] + x[4] * x[4] + x[5] * x[5] - 1) > 1e-3f) unit = 0;
            if (x[4] < -0.5f) out = 0;           /* nothing faces down: no bottoms, nothing inside out */
            if (x[1] < 0.3f) legs = 1;           /* a carrier: legs below the hips (box.vert swings them), */
            if (x[1] > 0.4f) body = 1;           /* and the rest above */
        }
        for (int t = 0; t < n; t += 3)            /* each fan triangle: its middle at 1, its outline at 0 */
            if (v[t * MESH_FLOATS + 8] != 1 || v[(t + 1) * MESH_FLOATS + 8] != 0 || v[(t + 2) * MESH_FLOATS + 8] != 0) inside = 0;
        if (!carriers) CHECK(symbol);             /* each building carries the file's symbol somewhere */
        else { CHECK(!symbol); CHECK(legs && body); }
        CHECK(inside);
        CHECK(unit);
        if (lk == 0) CHECK(out);
        if (!inside || !unit || (!carriers && !symbol)) fprintf(stderr, "%s: inside %d unit %d symbol %d\n", g.gl_pathv[k], inside, unit, symbol);
        free(v);
    }
    globfree(&g);
    }

    /* Burrows' scenery: each reads, stands inside its square on the ground,
     * unit normals, no symbol */
    CHECK_EQ(glob("looks/burrows/meshes/scenery/*.obj", 0, NULL, &g), 0);
    CHECK(g.gl_pathc >= 5u);
    for (size_t k = 0; k < g.gl_pathc; k++) {
        float *v = mesh_load_obj(g.gl_pathv[k], &n, err, sizeof err);
        CHECK(v != NULL);
        if (!v) { fprintf(stderr, "%s: %s\n", g.gl_pathv[k], err); continue; }
        int symbol = 0, inside = 1, unit = 1;
        for (int i = 0; i < n; i++) {
            const float *x = v + i * MESH_FLOATS;
            if (x[6] >= 0 && x[6] <= 1 && x[7] >= 0 && x[7] <= 1) symbol = 1;
            if (fabsf(x[0]) > 0.5001f || fabsf(x[2]) > 0.5001f || x[1] < -0.001f) inside = 0;
            if (fabsf(x[3] * x[3] + x[4] * x[4] + x[5] * x[5] - 1) > 1e-3f) unit = 0;
        }
        CHECK(!symbol);
        CHECK(inside);
        CHECK(unit);
        free(v);
    }
    globfree(&g);

    /* a square, anticlockwise from above: 4 fan triangles, facing up */
    const char *p = "tests/bin/m.obj";
    put(p, "v -0.5 1 0.5\nv 0.5 1 0.5\nv 0.5 1 -0.5\nv -0.5 1 -0.5\nvt 0 1\nvt 1 1\nvt 1 0\nvt 0 0\nf 1/1 2/2 3/3 4/4\n");
    float *v = mesh_load_obj(p, &n, err, sizeof err);
    CHECK(v != NULL);
    CHECK_EQ(n, 12);
    if (v) { CHECK(fabsf(v[4] - 1) < 1e-6f); CHECK(fabsf(v[6] - 0.5f) < 1e-6f); free(v); }

    /* smooth: each corner's own normal (vn, made unit length), the middle their average;
     * "v//n" and "v/t/n" both read */
    put(p, "v -0.5 0 0.5\nv 0.5 0 0.5\nv 0.5 1 0.5\nvt 0 1\nvn -1 0 1\nvn 2 0 2\nvn 0 1 0\nf 1//1 2//2 3//3\n"
           "f 1/1/1 2/1/2 3/1/3\n");
    v = mesh_load_obj(p, &n, err, sizeof err);
    CHECK(v != NULL);
    CHECK_EQ(n, 18);
    if (v) {
        CHECK(fabsf(v[1 * MESH_FLOATS + 3] + 0.70710678f) < 1e-5f);   /* the first triangle's first corner: vn 1 */
        CHECK(fabsf(v[2 * MESH_FLOATS + 3] - 0.70710678f) < 1e-5f);   /* its second: vn 2, unit length */
        float *m = v;                                                 /* the middle: the three averaged */
        CHECK(fabsf(m[3] * m[3] + m[4] * m[4] + m[5] * m[5] - 1) < 1e-5f && m[4] > 0.1f);
        CHECK(v[9 * MESH_FLOATS + 6] == 0);                           /* the second face keeps its symbol place */
        free(v);
    }
    put(p, "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nf 1//1 2//2 3//1\n");    /* a normal that isn't there */
    CHECK(mesh_load_obj(p, &n, err, sizeof err) == NULL);

    /* broken: a corner that isn't there, words it doesn't know in a face, no faces */
    put(p, "v 0 0 0\nv 1 0 0\nf 1 2 3\n");
    CHECK(mesh_load_obj(p, &n, err, sizeof err) == NULL);
    CHECK_STR(err, "line 3 isn't understood");
    put(p, "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 x\n");
    CHECK(mesh_load_obj(p, &n, err, sizeof err) == NULL);
    put(p, "v 0 0 0\n");
    CHECK(mesh_load_obj(p, &n, err, sizeof err) == NULL);
    CHECK_STR(err, "it has no faces");
    CHECK(mesh_load_obj("tests/bin/none.obj", &n, err, sizeof err) == NULL);
    remove(p);
    return check_done("mesh");
}

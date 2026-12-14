/* Atlas: reading a look's models (see mesh.h). */
#define _GNU_SOURCE
#include "mesh.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MESH_MAX_VERTS 200000       /* a file's model: anything bigger is a mistake */

typedef struct { float *a; int n, cap, width; } Arr;

static int push(Arr *r, const float *v)
{
    if (r->n == r->cap) {
        int cap = r->cap ? r->cap * 2 : 64;
        float *a = realloc(r->a, (size_t)cap * (size_t)r->width * sizeof *a);
        if (!a) return -1;
        r->a = a; r->cap = cap;
    }
    memcpy(r->a + (size_t)r->n * (size_t)r->width, v, (size_t)r->width * sizeof *v);
    r->n++;
    return 0;
}

/* one corner of a face: "7", "7/3", "7//2" or "7/3/2"; negative counts from the end */
static int corner(const char *s, int nv, int nt, int nn, int *v, int *t, int *nrm)
{
    char *end;
    long a = strtol(s, &end, 10);
    if (end == s) return -1;
    *v = (int)(a < 0 ? nv + a : a - 1);
    *t = *nrm = -1;
    if (*end == '/' && end[1] != '/') {
        char *e2;
        long b = strtol(end + 1, &e2, 10);
        if (e2 == end + 1) return -1;
        *t = (int)(b < 0 ? nt + b : b - 1);
        end = e2;
    } else if (*end == '/') end++;                   /* "7//2": no texture coordinates */
    if (*end == '/') {
        char *e2;
        long c = strtol(end + 1, &e2, 10);
        if (e2 == end + 1) return -1;
        *nrm = (int)(c < 0 ? nn + c : c - 1);
        end = e2;
    }
    if (*end) return -1;
    if (*v < 0 || *v >= nv || (*t != -1 && (*t < 0 || *t >= nt)) || (*nrm != -1 && (*nrm < 0 || *nrm >= nn))) return -1;
    return 0;
}

float *mesh_load_obj(const char *path, int *nverts, char *err, size_t errlen)
{
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, errlen, "can't open it"); return NULL; }
    Arr pos = {.width = 3}, tex = {.width = 2}, nor = {.width = 3}, out = {.width = MESH_FLOATS};
    char line[4096];
    int lineno = 0, bad = 0;
    while (!bad && fgets(line, sizeof line, f)) {
        lineno++;
        float v[3];
        if (!strncmp(line, "v ", 2)) {
            if (sscanf(line + 2, "%f %f %f", &v[0], &v[1], &v[2]) != 3 || push(&pos, v)) bad = 1;
        } else if (!strncmp(line, "vt ", 3)) {
            if (sscanf(line + 3, "%f %f", &v[0], &v[1]) != 2 || push(&tex, v)) bad = 1;
        } else if (!strncmp(line, "vn ", 3)) {
            if (sscanf(line + 3, "%f %f %f", &v[0], &v[1], &v[2]) != 3) bad = 1;
            float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (!bad && l < 1e-12f) bad = 1;
            if (!bad) { for (int j = 0; j < 3; j++) v[j] /= l; if (push(&nor, v)) bad = 1; }
        } else if (!strncmp(line, "f ", 2)) {
            int cv[64], ct[64], cn[64], n = 0, withuv = 1, smooth = 1;
            for (char *save = NULL, *w = strtok_r(line + 2, " \t\r\n", &save); w; w = strtok_r(NULL, " \t\r\n", &save)) {
                if (n == 64 || corner(w, pos.n, tex.n, nor.n, &cv[n], &ct[n], &cn[n])) { bad = 1; break; }
                if (ct[n] < 0) withuv = 0;
                if (cn[n] < 0) smooth = 0;
                n++;
            }
            if (bad || n < 3) { bad = 1; break; }
            /* its middle, and its normal (Newell's: right for any flat polygon) */
            float mid[3] = {0, 0, 0}, muv[2] = {0, 0}, nm[3] = {0, 0, 0};
            for (int k = 0; k < n; k++) {
                const float *a = pos.a + cv[k] * 3, *b = pos.a + cv[(k + 1) % n] * 3;
                for (int j = 0; j < 3; j++) mid[j] += a[j] / (float)n;
                nm[0] += (a[1] - b[1]) * (a[2] + b[2]);
                nm[1] += (a[2] - b[2]) * (a[0] + b[0]);
                nm[2] += (a[0] - b[0]) * (a[1] + b[1]);
                if (withuv) { muv[0] += tex.a[ct[k] * 2] / (float)n; muv[1] += tex.a[ct[k] * 2 + 1] / (float)n; }
            }
            float l = sqrtf(nm[0] * nm[0] + nm[1] * nm[1] + nm[2] * nm[2]);
            if (l < 1e-12f) continue;                       /* no area: nothing to draw */
            for (int j = 0; j < 3; j++) nm[j] /= l;
            float mn[3] = {nm[0], nm[1], nm[2]};            /* the middle's normal: the corners' (vn), averaged */
            if (smooth) {
                float a[3] = {0, 0, 0};
                for (int k = 0; k < n; k++) for (int j = 0; j < 3; j++) a[j] += nor.a[cn[k] * 3 + j];
                float la = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                if (la > 1e-6f) for (int j = 0; j < 3; j++) mn[j] = a[j] / la;
            }
            for (int k = 0; k < n && !bad; k++) {
                int c[2] = {k, (k + 1) % n};
                float vx[MESH_FLOATS];
                memcpy(vx, mid, sizeof mid); memcpy(vx + 3, mn, sizeof mn);
                vx[6] = withuv ? muv[0] : -1; vx[7] = withuv ? muv[1] : -1; vx[8] = 1;
                if (push(&out, vx)) bad = 1;
                for (int e = 0; e < 2 && !bad; e++) {
                    memcpy(vx, pos.a + cv[c[e]] * 3, 3 * sizeof(float));
                    memcpy(vx + 3, smooth ? nor.a + cn[c[e]] * 3 : nm, 3 * sizeof(float));
                    vx[6] = withuv ? tex.a[ct[c[e]] * 2] : -1;
                    vx[7] = withuv ? tex.a[ct[c[e]] * 2 + 1] : -1;
                    vx[8] = 0;
                    if (push(&out, vx)) bad = 1;
                }
            }
            if (out.n > MESH_MAX_VERTS) { snprintf(err, errlen, "more than %d corners", MESH_MAX_VERTS); bad = 2; }
        }
    }
    fclose(f);
    free(pos.a); free(tex.a); free(nor.a);
    if (bad == 1) snprintf(err, errlen, "line %d isn't understood", lineno);
    if (!bad && !out.n) { snprintf(err, errlen, "it has no faces"); bad = 1; }
    if (bad) { free(out.a); return NULL; }
    *nverts = out.n;
    return out.a;
}

/* Atlas: drawing the landscape. Every block is one instance of a single cube,
 * so the whole scene is uploaded once and drawn in one call; or, in a look
 * with [shapes], one call for each model, the files drawn as it grouped
 * together. */
#include "render.h"
#include "preview.h"
#include "symbol.h"
#include "thumb.h"
#include "look.h"
#include "mesh.h"
#include <SDL2/SDL.h>
#include <glib.h>
#include <epoxy/gl.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static GLuint box_prog, pick_prog, line_prog, grid_prog, ray_prog, ray_vao;
static GLuint sky_prog;                      /* the look's own sky (shaders/sky.frag), if it has one; drawn first */
static GLint sky_vp, sky_eye, sky_fog;
static GLint ru_vp, ru_c, ru_hs, ru_t;
static GLuint cube_vbo, inst_vbo, line_vao, line_vbo, grid_vao;
static GLuint pick_fbo, pick_col, pick_depth;
static int pick_w, pick_h;
static uint32_t nboxes, nlines, nbeams, ndbeams;
static GLuint layer_vbo, tiles, pic_prog, pic_vao, pic_tex;
static GLint pic_rect, pic_screen;
static int pic_w, pic_h;
static GLint bu_time, bu_vp, bu_eye, bu_hover, bu_focus, pu_vp, lu_vp, lu_eye, gu_vp, gu_eye, bu_fog, lu_fog, gu_fog, lu_col, bu_mesh;

/* the models: [0] the block, then the look's (meshes/<name>.obj) */
#define MESHES 24
typedef struct { GLuint vbo, vao, pvao; GLsizei n; } Mesh;
static Mesh meshes[MESHES];
static int nmeshes;
static int kind_mesh[C_COUNT];                 /* which model each kind of file is */
#define GROUND MESHES                          /* a group of its own: the islands, when anything's in a pit */
#define BENT   (MESHES + 1)                    /* and one for boxes bent round a circle: a finer block */
#define GROUPS (MESHES + 2)
#define BENT_SEGS 32
#define BENT_VERTS (BENT_SEGS * 4 * 6 + 2 * 6)
static uint32_t group_at[GROUPS], group_n[GROUPS];   /* where each group's boxes are, in the upload */
static Mesh bent_mesh;
static const Mesh *group_mesh(int m) { return m == BENT ? &bent_mesh : &meshes[m == GROUND ? 0 : m]; }
static Box *sorted;                            /* the boxes grouped by model, when there are models */
static uint32_t *order, cap_sorted;            /* order[k]: the scene's box that sorted[k] is */
static int shaped;                             /* the boxes went up regrouped (or moved): order[] says how */

/* [look] sink: folders and their files sunk this far into the ground, each in a
 * pit (its walls: a box drawn from inside, a = 249) whose opening is cut in the
 * ground (drawn into depth only, before the ground) */
#define RIM 0.03f                              /* a pit's opening: just over the ground and islands' tops */
static float sink;
static int desktop;                          /* on the wallpaper: no ground, nothing far away */
static Box *pits, *holes;                     /* the pits, by their floors; the same, by their openings */
static uint32_t npits, cap_pits;
static const Box *digs_in;                     /* the network's digs and shaft, from bury.c */
static uint32_t ndigs_in;
static GLuint pit_vbo, pit_vao, pit_pvao, hole_prog, hole_vbo, hole_vao;
static int pits_bent;                          /* a pit bent round a circle: pits are drawn from the finer block */
/* the bound pit or hole array's block: the plain one, or the finer one when a
 * pit's bent (all: its normals and the rest too, not just where it is) */
static GLsizei pit_block(int all)
{
    glBindBuffer(GL_ARRAY_BUFFER, pits_bent ? bent_mesh.vbo : cube_vbo);
    const GLsizei st = MESH_FLOATS * sizeof(float);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, (void *)0);
    if (all) {
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, (void *)12);
        glVertexAttribPointer(7, 2, GL_FLOAT, GL_FALSE, st, (void *)24);
        glVertexAttribPointer(8, 1, GL_FLOAT, GL_FALSE, st, (void *)32);
    }
    return pits_bent ? BENT_VERTS : 36;
}
static GLint hu_vp;
static const char *HOLE_VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 p; layout(location=2) in vec3 ipos; layout(location=3) in vec3 isize;\n"
    "layout(location=9) in vec2 ibend; uniform mat4 vp;\n"
    "vec3 place_it(vec3 l){ if (ibend.y != 0.0) { float R = 1.0/ibend.y, th = l.x*ibend.y, r = R - l.z; l.x = r*sin(th); l.z = R - r*cos(th); }\n"
    "  float c = cos(ibend.x), s = sin(ibend.x); return vec3(l.x*c + l.z*s, l.y, -l.x*s + l.z*c); }\n"
    "void main(){ gl_Position = vp*vec4(ipos + place_it(vec3(p.x*isize.x, isize.y, p.z*isize.z)), 1); }\n";
static const char *HOLE_FS = "#version 330 core\nout vec4 o; void main(){ o = vec4(0); }\n";
/* for picking, with folders sunk: the ground, nothing to pick, over what's under it */
static const char *FLOOR_VS =
    "#version 330 core\n"
    "uniform mat4 vp;\n"
    "void main(){ vec2 q = vec2(gl_VertexID == 1 || gl_VertexID >= 4 ? 1.0 : -1.0, gl_VertexID >= 2 && gl_VertexID != 3 ? 1.0 : -1.0);\n"
    "  gl_Position = vp*vec4(q.x*20000.0, 0.0, q.y*20000.0, 1); }\n";
static const char *FLOOR_FS = "#version 330 core\nout uint o; void main(){ o = 0u; }\n";
static GLuint floor_prog, floor_vao;
static GLint fu_vp;
static int16_t *layers_in;                     /* the preview layers as given, in the scene's order */
static uint32_t nlayers_in;
int (*render_kind_of)(const Box *b);

/* roads as strips on the ground, in a look with road.frag */
static GLuint road_prog, road_vao, road_vbo;
static GLuint trail_vao, trail_vbo, carrier_vbo;
static GLint ru2_span, ru2_col2;
static int carrier_mesh[CARRIES];              /* [carriers]: the models carrying a copy, a move, a download; 0: none */

/* [scenery]: models scattered over the open ground, clear of everything laid
 * out; drawn, never picked. Each model's instances together in scen_vbo. */
#define SCENERY 8
#define SCENERY_MAX 30000                      /* instances, at most */
#define SCENERY_ID 0xfffffff0u                 /* their id: nothing to pick (a = 246) */
static int scen_mesh[SCENERY], nscen;
static float scen_spec[SCENERY][4];            /* per 1000 square units; smallest, largest width; where */
static uint32_t scen_at[SCENERY], scen_n[SCENERY];
static GLuint scen_vbo;
static int bridge_mesh;                        /* [look] bridge: its model, 0: none */
static uint32_t bridge_at, bridge_n;           /* the bridges, after the scenery in scen_vbo */
static float last_eye[3], last_fs = 1e9f, last_fr = 1;   /* as the scene was last drawn: for what's drawn over it */
static GLint ru2_vp, ru2_eye, ru2_fog, ru2_col, ru2_t, ru2_clip, lu_clip;
static GLsizei nroadv;
static float road_w = 1.0f;

/* 0 if it doesn't compile (what says which, for the message) */
GLuint gl_program_try(const char *vs, const char *fs, const char *what)
{
    const char *src[2] = {vs, fs};
    GLenum type[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};
    GLuint p = glCreateProgram();
    for (int i = 0; i < 2; i++) {
        GLuint s = glCreateShader(type[i]);
        glShaderSource(s, 1, &src[i], NULL);
        glCompileShader(s);
        GLint ok;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetShaderInfoLog(s, sizeof log, NULL, log);
            fprintf(stderr, "atlas: shader error in %s:\n%s\n", what, log);
            glDeleteShader(s);
            glDeleteProgram(p);
            return 0;
        }
        glAttachShader(p, s);
        glDeleteShader(s);
    }
    glLinkProgram(p);
    GLint ok;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "atlas: shaders don't fit together in %s:\n%s\n", what, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

GLuint gl_program(const char *vs, const char *fs)
{
    GLuint p = gl_program_try(vs, fs, "Atlas");
    if (!p) exit(1);
    return p;
}

/* a program from the look's shaders (vs NULL: vertex shader built in), or
 * Solar's where the look's won't compile */
static GLuint look_program(const char *vs, const char *vfile, const char *ffile)
{
    for (int solar = 0; solar < 2; solar++) {
        char *v = vfile ? look_shader(vfile, PREVIEWS, solar) : NULL, *f = look_shader(ffile, PREVIEWS, solar);
        char what[300];
        snprintf(what, sizeof what, "%s look, %s%s%s", solar ? "the Solar" : look_id(), vfile ? vfile : "", vfile ? " + " : "", ffile);
        GLuint p = (vs || v) && f ? gl_program_try(vs ? vs : v, f, what) : 0;
        free(v); free(f);
        if (p) return p;
        if (!solar) fprintf(stderr, "atlas: using Solar's %s instead\n", ffile);
    }
    exit(1);
}

/* The shaders that make the look come from the look (looks/solar/shaders/ for
 * Solar); these are the ones that don't: picking, and pictures in the pane. */
static const char *PICK_VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 p; layout(location=2) in vec3 ipos; layout(location=3) in vec3 isize;\n"
    "layout(location=5) in uint iid; layout(location=9) in vec2 ibend; uniform mat4 vp; flat out uint id;\n"
    "vec3 place_it(vec3 l){ if (ibend.y != 0.0) { float R = 1.0/ibend.y, th = l.x*ibend.y, r = R - l.z; l.x = r*sin(th); l.z = R - r*cos(th); }\n"
    "  float c = cos(ibend.x), s = sin(ibend.x); return vec3(l.x*c + l.z*s, l.y, -l.x*s + l.z*c); }\n"
    "void main(){ id=iid; gl_Position = vp*vec4(ipos + place_it(p*isize), 1); }\n";
static const char *PICK_FS =
    "#version 330 core\n"
    "flat in uint id; out uint o; void main(){ o = id + 1u; }\n";

static const char *ROAD_VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 p; layout(location=1) in float al; layout(location=2) in float ac;\n"
    "uniform mat4 vp; uniform vec2 clip; out vec3 wpos; out float along; out float across;\n"
    "void main(){ wpos=p; along=al; across=ac; gl_Position = vp*vec4(p,1); gl_ClipDistance[0] = clip.y*(p.y - clip.x); }\n";

/* the whole screen, and the way out through each point of it: the direction
 * from the eye to the far plane (exact under interpolation: the far plane's
 * points go linearly with the screen's) */
static const char *SKY_VS =
    "#version 330 core\n"
    "uniform mat4 vp; uniform vec3 eye; out vec3 ray;\n"
    "void main(){ vec2 q = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);\n"
    "  vec4 f = inverse(vp)*vec4(q, 1.0, 1.0); ray = f.xyz/f.w - eye; gl_Position = vec4(q, 1.0, 1.0); }\n";

static const char *LINE_VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 p; uniform mat4 vp; uniform vec2 clip; out vec3 wpos;\n"
    "void main(){ wpos=p; gl_Position = vp*vec4(p,1); gl_ClipDistance[0] = clip.y*(p.y - clip.x); }\n";

static const char *PIC_VS =
    "#version 330 core\n"
    "uniform vec4 rect; uniform vec2 screen; out vec2 uv;\n"
    "void main(){ uv = vec2(gl_VertexID & 1, gl_VertexID >> 1); vec2 p = rect.xy + uv*rect.zw;\n"
    "  gl_Position = vec4(p.x/screen.x*2.0-1.0, 1.0-p.y/screen.y*2.0, 0, 1); }\n";
static const char *PIC_FS =
    "#version 330 core\n"
    "in vec2 uv; uniform sampler2D pic; out vec4 o; void main(){ o = vec4(texture(pic, uv).rgb, 1); }\n";

static void cube(float *v)
{
    /* 36 vertices: position (x,z in -0.5..0.5, y in 0..1), normal, and what a
     * model has besides (mesh.h): no symbol place, no outline distance */
    static const float f[6][4][3] = {
        {{-.5f,0,.5f},{.5f,0,.5f},{.5f,1,.5f},{-.5f,1,.5f}},      /* front  +z */
        {{.5f,0,-.5f},{-.5f,0,-.5f},{-.5f,1,-.5f},{.5f,1,-.5f}},  /* back   -z */
        {{-.5f,0,-.5f},{-.5f,0,.5f},{-.5f,1,.5f},{-.5f,1,-.5f}},  /* left   -x */
        {{.5f,0,.5f},{.5f,0,-.5f},{.5f,1,-.5f},{.5f,1,.5f}},      /* right  +x */
        {{-.5f,1,.5f},{.5f,1,.5f},{.5f,1,-.5f},{-.5f,1,-.5f}},    /* top    +y */
        {{-.5f,0,-.5f},{.5f,0,-.5f},{.5f,0,.5f},{-.5f,0,.5f}},    /* bottom -y */
    };
    static const float n[6][3] = {{0,0,1},{0,0,-1},{-1,0,0},{1,0,0},{0,1,0},{0,-1,0}};
    static const int idx[6] = {0, 1, 2, 0, 2, 3};
    for (int s = 0; s < 6; s++)
        for (int k = 0; k < 6; k++) {
            const float *p = f[s][idx[k]];
            *v++ = p[0]; *v++ = p[1]; *v++ = p[2];
            *v++ = n[s][0]; *v++ = n[s][1]; *v++ = n[s][2];
            *v++ = -1; *v++ = -1; *v++ = 0;
        }
}

/* the block, in BENT_SEGS pieces across (x): one that's bent round a circle stays round */
static void bent_cube(float *v)
{
    static const float n[6][3] = {{0,0,1},{0,0,-1},{-1,0,0},{1,0,0},{0,1,0},{0,-1,0}};
    static const int idx[6] = {0, 1, 2, 0, 2, 3};
    for (int s = 0; s < 6; s++) {
        int pieces = s == 2 || s == 3 ? 1 : BENT_SEGS;
        for (int k = 0; k < pieces; k++) {
            float a = -0.5f + (float)k / pieces, b = -0.5f + (float)(k + 1) / pieces, q[4][3];
            switch (s) {
            case 0: { float t[4][3] = {{a,0,.5f},{b,0,.5f},{b,1,.5f},{a,1,.5f}}; memcpy(q, t, sizeof q); break; }
            case 1: { float t[4][3] = {{b,0,-.5f},{a,0,-.5f},{a,1,-.5f},{b,1,-.5f}}; memcpy(q, t, sizeof q); break; }
            case 2: { float t[4][3] = {{-.5f,0,-.5f},{-.5f,0,.5f},{-.5f,1,.5f},{-.5f,1,-.5f}}; memcpy(q, t, sizeof q); break; }
            case 3: { float t[4][3] = {{.5f,0,.5f},{.5f,0,-.5f},{.5f,1,-.5f},{.5f,1,.5f}}; memcpy(q, t, sizeof q); break; }
            case 4: { float t[4][3] = {{a,1,.5f},{b,1,.5f},{b,1,-.5f},{a,1,-.5f}}; memcpy(q, t, sizeof q); break; }
            default: { float t[4][3] = {{a,0,-.5f},{b,0,-.5f},{b,0,.5f},{a,0,.5f}}; memcpy(q, t, sizeof q); break; }
            }
            for (int j = 0; j < 6; j++) {
                const float *p = q[idx[j]];
                *v++ = p[0]; *v++ = p[1]; *v++ = p[2];
                *v++ = n[s][0]; *v++ = n[s][1]; *v++ = n[s][2];
                *v++ = -1; *v++ = -1; *v++ = 0;
            }
        }
    }
}

/* the bound vertex array's boxes, from the first-th */
static void instance_attribs_from(GLuint buf, uint32_t first)
{
    size_t o = (size_t)first * sizeof(Box);
    glBindBuffer(GL_ARRAY_BUFFER, buf);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Box), (void *)(o + 0));
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(Box), (void *)(o + 12));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Box), (void *)(o + 24));
    glVertexAttribIPointer(5, 1, GL_UNSIGNED_INT, sizeof(Box), (void *)(o + 28));
    glVertexAttribPointer(9, 2, GL_FLOAT, GL_FALSE, sizeof(Box), (void *)(o + 32));   /* its turn and bend */
    glEnableVertexAttribArray(9); glVertexAttribDivisor(9, 1);
    glBindBuffer(GL_ARRAY_BUFFER, layer_vbo);
    glVertexAttribIPointer(6, 1, GL_SHORT, 2, (void *)((size_t)first * 2));
    for (int i = 2; i <= 6; i++) { glEnableVertexAttribArray(i); glVertexAttribDivisor(i, 1); }
}
static void instance_attribs(uint32_t first) { instance_attribs_from(inst_vbo, first); }

/* a model's vertex arrays: one to draw it, one to pick with */
static void mesh_arrays(Mesh *m)
{
    GLuint v[2];
    glGenVertexArrays(2, v);
    m->vao = v[0]; m->pvao = v[1];
    for (int i = 0; i < 2; i++) {
        glBindVertexArray(v[i]);
        glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
        const GLsizei st = MESH_FLOATS * sizeof(float);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, (void *)0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, (void *)12);
        glVertexAttribPointer(7, 2, GL_FLOAT, GL_FALSE, st, (void *)24);
        glVertexAttribPointer(8, 1, GL_FLOAT, GL_FALSE, st, (void *)32);
        glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(7); glEnableVertexAttribArray(8);
        instance_attribs(0);
    }
    glBindVertexArray(0);
}

/* the look's models, for the kinds of file its [shapes] names */
static void load_meshes(void)
{
    for (int m = 1; m < nmeshes; m++) {
        glDeleteBuffers(1, &meshes[m].vbo);
        GLuint v[2] = {meshes[m].vao, meshes[m].pvao};
        glDeleteVertexArrays(2, v);
    }
    nmeshes = 1;
    char *paths[MESHES] = {0};
    for (int c = 0; c < C_COUNT; c++) {
        kind_mesh[c] = 0;
        char *p = look_mesh(LK_FOLDER + c);
        if (!p) continue;
        int j = 1;
        while (j < nmeshes && strcmp(paths[j], p)) j++;
        if (j < nmeshes) { kind_mesh[c] = j; g_free(p); continue; }
        char err[200];
        int n = 0;
        float *v = nmeshes < MESHES ? mesh_load_obj(p, &n, err, sizeof err) : NULL;
        if (!v) {
            fprintf(stderr, "atlas: look %s: %s: %s; it's a block\n", look_id(), p, nmeshes < MESHES ? err : "too many models");
            g_free(p);
            continue;
        }
        Mesh *m = &meshes[nmeshes];
        glGenBuffers(1, &m->vbo);
        glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * MESH_FLOATS * (GLsizeiptr)sizeof(float), v, GL_STATIC_DRAW);
        free(v);
        m->n = n;
        mesh_arrays(m);
        paths[nmeshes] = p;
        kind_mesh[c] = nmeshes++;
    }
    for (int mv = 0; mv < CARRIES; mv++) {      /* what carries a copy, a move, a download */
        carrier_mesh[mv] = 0;
        char *p = look_carrier(mv);
        if (!p) continue;
        int j = 1;
        while (j < nmeshes && strcmp(paths[j], p)) j++;
        if (j < nmeshes) { carrier_mesh[mv] = j; g_free(p); continue; }
        char err[200];
        int n = 0;
        float *v = nmeshes < MESHES ? mesh_load_obj(p, &n, err, sizeof err) : NULL;
        if (!v) {
            fprintf(stderr, "atlas: look %s: %s: %s; blocks carry it\n", look_id(), p, nmeshes < MESHES ? err : "too many models");
            g_free(p);
            continue;
        }
        Mesh *m = &meshes[nmeshes];
        glGenBuffers(1, &m->vbo);
        glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * MESH_FLOATS * (GLsizeiptr)sizeof(float), v, GL_STATIC_DRAW);
        free(v);
        m->n = n;
        mesh_arrays(m);
        paths[nmeshes] = p;
        carrier_mesh[mv] = nmeshes++;
    }
    char *sp[SCENERY];                          /* the scenery */
    float spec[SCENERY][4];
    int ns = look_scenery(sp, spec, SCENERY);
    nscen = 0;
    for (int k = 0; k < ns; k++) {
        char err[200];
        int n = 0;
        float *v = nmeshes < MESHES ? mesh_load_obj(sp[k], &n, err, sizeof err) : NULL;
        if (!v) {
            fprintf(stderr, "atlas: look %s: %s: %s; left out\n", look_id(), sp[k], nmeshes < MESHES ? err : "too many models");
            g_free(sp[k]);
            continue;
        }
        Mesh *m = &meshes[nmeshes];
        glGenBuffers(1, &m->vbo);
        glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * MESH_FLOATS * (GLsizeiptr)sizeof(float), v, GL_STATIC_DRAW);
        free(v);
        m->n = n;
        mesh_arrays(m);
        paths[nmeshes] = sp[k];
        memcpy(scen_spec[nscen], spec[k], sizeof spec[k]);
        scen_mesh[nscen++] = nmeshes++;
    }
    bridge_mesh = 0;                            /* the bridge where roads cross */
    char *bp = look_bridge();
    if (bp) {
        char err[200];
        int n = 0;
        float *v = nmeshes < MESHES ? mesh_load_obj(bp, &n, err, sizeof err) : NULL;
        if (!v) {
            fprintf(stderr, "atlas: look %s: %s: %s; no bridges\n", look_id(), bp, nmeshes < MESHES ? err : "too many models");
            g_free(bp);
        } else {
            Mesh *m = &meshes[nmeshes];
            glGenBuffers(1, &m->vbo);
            glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * MESH_FLOATS * (GLsizeiptr)sizeof(float), v, GL_STATIC_DRAW);
            free(v);
            m->n = n;
            mesh_arrays(m);
            paths[nmeshes] = bp;
            bridge_mesh = nmeshes++;
        }
    }
    for (int j = 0; j < MESHES; j++) g_free(paths[j]);
}

int render_kind_shaped(int c) { return c >= 0 && c < C_COUNT && nmeshes > 1 ? kind_mesh[c] > 0 : 0; }
int render_carrier(int which) { return desktop || which < 0 || which >= CARRIES ? 0 : carrier_mesh[which]; }

/* the carriers (Box: feet x, y, z; size w = h = d; r the way it faces, 0..255 a
 * turn from +z towards +x; g its step, 0..255 a stride; a 247), model m */
void render_carriers(Mat4 vp, const Box *b, int n, int m)
{
    if (n <= 0 || m <= 0 || m >= nmeshes) return;
    glBindBuffer(GL_ARRAY_BUFFER, carrier_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * (GLsizeiptr)sizeof(Box), b, GL_STREAM_DRAW);
    glEnable(GL_DEPTH_TEST);
    glUseProgram(box_prog);
    glUniformMatrix4fv(bu_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(bu_eye, 1, last_eye);
    glUniform2f(bu_fog, last_fs, last_fr);
    glUniform1ui(bu_hover, 0);                 /* the carriers are NONE: never under the pointer */
    glUniform1ui(bu_focus, 0);
    glUniform1f(bu_time, (float)(SDL_GetTicks() % 1000000) / 1000.0f);
    glUniform1i(bu_mesh, m);
    glBindVertexArray(meshes[m].vao);
    instance_attribs_from(carrier_vbo, 0);
    glDisableVertexAttribArray(6);
    glVertexAttribI1i(6, -1);
    glDrawArraysInstanced(GL_TRIANGLES, 0, meshes[m].n, (GLsizei)n);
}

/* a copy's trail along P (n points, base over the ground), drawn by the look's
 * road.frag: from..to along it walked (the arc colour), up to inked done (the
 * target colour). 0: the look has no road.frag */
int render_trail(Mat4 vp, const float *P, int n, float base, float from, float to, float inked)
{
    if (!road_prog || n < 2 || desktop) return 0;
    static float *v;
    static int cap;
    if ((n - 1) * 6 * 5 > cap) { cap = (n - 1) * 6 * 5 + 300; v = realloc(v, (size_t)cap * sizeof *v); if (!v) { cap = 0; return 0; } }
    float lift = (sink > 0 ? RIM - 0.005f : 0.12f) + 0.006f - base, h = road_w / 2, run = 0;   /* just over the roads */
    int nv = 0;
    for (int k = 0; k + 1 < n; k++) {
        const float *a = P + k * 3, *b = a + 3;
        float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2], L = sqrtf(dx * dx + dz * dz), L3 = sqrtf(dx * dx + dy * dy + dz * dz);
        if (L < 1e-3f) { run += L3; continue; }  /* up or down a shaft: no prints */
        dx /= L; dz /= L;
        float nx = -dz, nz = dx, s0 = run, s1 = run + L3;
        float q[4][5] = {{a[0] - nx * h, a[1] + lift, a[2] - nz * h, s0, -h}, {a[0] + nx * h, a[1] + lift, a[2] + nz * h, s0, h},
                         {b[0] + nx * h, b[1] + lift, b[2] + nz * h, s1, h}, {b[0] - nx * h, b[1] + lift, b[2] - nz * h, s1, -h}};
        static const int idx[6] = {0, 1, 2, 0, 2, 3};
        for (int i = 0; i < 6; i++) memcpy(v + (size_t)(nv++) * 5, q[idx[i]], sizeof q[0]);
        run += L3;
    }
    glBindBuffer(GL_ARRAY_BUFFER, trail_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)nv * 5 * (GLsizeiptr)sizeof(float), v, GL_STREAM_DRAW);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glUseProgram(road_prog);
    glUniformMatrix4fv(ru2_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(ru2_eye, 1, last_eye);
    glUniform2f(ru2_fog, last_fs, last_fr);
    glUniform2f(ru2_clip, 0, 0);
    glUniform3fv(ru2_col, 1, LF(LK_ARC));
    glUniform3fv(ru2_col2, 1, LF(LK_ARC_TARGET));
    glUniform3f(ru2_span, from, to, inked);
    glUniform1f(ru2_t, (float)(SDL_GetTicks() % 1000000) / 1000.0f);
    glBindVertexArray(trail_vao);
    glDrawArrays(GL_TRIANGLES, 0, nv);
    glDepthMask(GL_TRUE);
    return 1;
}

/* glowing lines: each segment a strip facing the screen, bright in the middle */
static const char *GLOW_VS =
    "#version 330 core\n"
    "layout(location=0) in vec4 clip; layout(location=1) in float across;\n"
    "out float a;\n"
    "void main() { a = across; gl_Position = clip; }\n";
static GLuint glow_prog, glow_vao, glow_vbo;
static GLint gu_col, gu_alpha;

/* glowing lines and rays: light, added to what's there; or, in a look with
 * lines = ink, ink: what's there is multiplied by what the shader gives */
static void blend_lines(void)
{
    if (look_ink_lines()) glBlendFunc(GL_DST_COLOR, GL_ZERO);
    else glBlendFunc(GL_ONE, GL_ONE);
}

static void glow_init(void)
{
    glGenVertexArrays(1, &glow_vao);
    glGenBuffers(1, &glow_vbo);
    glBindVertexArray(glow_vao);
    glBindBuffer(GL_ARRAY_BUFFER, glow_vbo);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)(4 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
}

void render_glow(Mat4 vp, int w, int h, const float *seg, int nseg, const float rgb[3], float alpha, float px)
{
    if (nseg <= 0) return;
    static float *v;
    static int cap;
    if (nseg * 30 > cap) { cap = nseg * 30 + 600; v = realloc(v, (size_t)cap * sizeof *v); }
    int nv = 0;
    for (int k = 0; k < nseg; k++) {
        const float *p = seg + k * 6;
        float c[2][4];
        for (int e = 0; e < 2; e++) {
            const float *q = p + e * 3;
            for (int r = 0; r < 4; r++)
                c[e][r] = vp.m[r] * q[0] + vp.m[4 + r] * q[1] + vp.m[8 + r] * q[2] + vp.m[12 + r];
        }
        if (c[0][3] < 0.05f || c[1][3] < 0.05f) continue;          /* behind the eye */
        float ax = c[0][0] / c[0][3] * w / 2, ay = c[0][1] / c[0][3] * h / 2;
        float bx = c[1][0] / c[1][3] * w / 2, by = c[1][1] / c[1][3] * h / 2;
        float dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy);
        if (l < 1e-4f) { dx = 1; dy = 0; } else { dx /= l; dy /= l; }
        float nx = -dy * px / (w / 2.0f), ny = dx * px / (h / 2.0f);   /* across, in NDC */
        float ex = dx * px * 0.5f / (w / 2.0f), ey = dy * px * 0.5f / (h / 2.0f);   /* a little past each end */
        float q[4][5];
        for (int e = 0; e < 2; e++) {
            float sgn = e ? 1.0f : -1.0f, W = c[e][3];
            for (int side = 0; side < 2; side++) {
                float s2 = side ? 1.0f : -1.0f;
                float *o = q[e * 2 + side];
                o[0] = c[e][0] + (nx * s2 + ex * sgn) * W;
                o[1] = c[e][1] + (ny * s2 + ey * sgn) * W;
                o[2] = c[e][2]; o[3] = W; o[4] = s2;
            }
        }
        int idx[6] = {0, 1, 2, 1, 3, 2};
        for (int t = 0; t < 6; t++) { memcpy(v + nv * 5, q[idx[t]], 5 * sizeof(float)); nv++; }
    }
    if (!nv) return;
    glUseProgram(glow_prog);
    glUniform3fv(gu_col, 1, rgb);
    glUniform1f(gu_alpha, alpha);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    blend_lines();                               /* light adds up (or ink darkens) */
    glDisable(GL_CULL_FACE);
    glBindVertexArray(glow_vao);
    glBindBuffer(GL_ARRAY_BUFFER, glow_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * 5 * sizeof(float)), v, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, nv);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

/* the programs that come from the look: again whenever the look changes */
void render_look(void)
{
    GLuint old[5] = {box_prog, line_prog, grid_prog, ray_prog, glow_prog};
    for (int k = 0; k < 5; k++) if (old[k]) glDeleteProgram(old[k]);
    box_prog = look_program(NULL, "box.vert", "box.frag");
    line_prog = look_program(LINE_VS, NULL, "line.frag");
    grid_prog = look_program(NULL, "grid.vert", "grid.frag");
    ray_prog = look_program(NULL, "ray.vert", "ray.frag");
    glow_prog = look_program(GLOW_VS, NULL, "glow.frag");
    if (sky_prog) glDeleteProgram(sky_prog);
    sky_prog = 0;
    char *sf = look_own_shader("sky.frag");               /* (only the look's own: Solar has none) */
    if (sf) {
        char what[300];
        snprintf(what, sizeof what, "%s look, sky.frag", look_id());
        sky_prog = gl_program_try(SKY_VS, sf, what);
        free(sf);
        sky_vp = glGetUniformLocation(sky_prog, "vp");
        sky_eye = glGetUniformLocation(sky_prog, "eye");
        sky_fog = glGetUniformLocation(sky_prog, "fogd");
    }
    gu_col = glGetUniformLocation(glow_prog, "col");
    gu_alpha = glGetUniformLocation(glow_prog, "alpha");
    ru_vp = glGetUniformLocation(ray_prog, "vp");
    ru_c = glGetUniformLocation(ray_prog, "c");
    ru_hs = glGetUniformLocation(ray_prog, "hs");
    ru_t = glGetUniformLocation(ray_prog, "t");
    bu_vp = glGetUniformLocation(box_prog, "vp");
    bu_eye = glGetUniformLocation(box_prog, "eye");
    bu_hover = glGetUniformLocation(box_prog, "hover");
    bu_time = glGetUniformLocation(box_prog, "t");
    bu_focus = glGetUniformLocation(box_prog, "focus");
    lu_vp = glGetUniformLocation(line_prog, "vp");
    lu_eye = glGetUniformLocation(line_prog, "eye");
    gu_vp = glGetUniformLocation(grid_prog, "vp");
    gu_eye = glGetUniformLocation(grid_prog, "eye");
    bu_fog = glGetUniformLocation(box_prog, "fogd");
    lu_fog = glGetUniformLocation(line_prog, "fogd");
    lu_clip = glGetUniformLocation(line_prog, "clip");
    lu_col = glGetUniformLocation(line_prog, "col");
    gu_fog = glGetUniformLocation(grid_prog, "fogd");
    bu_mesh = glGetUniformLocation(box_prog, "mesh");

    /* roads on the ground: only if the look has road.frag; if it won't
     * compile, lines as usual */
    if (road_prog) glDeleteProgram(road_prog);
    road_prog = 0;
    char *rf = look_shader("road.frag", PREVIEWS, 0);
    if (rf) {
        char what[300];
        snprintf(what, sizeof what, "%s look, road.frag", look_id());
        road_prog = gl_program_try(ROAD_VS, rf, what);
        if (!road_prog) fprintf(stderr, "atlas: so the roads are lines\n");
        free(rf);
    }
    road_w = look_road_width();
    sink = look_sink();
    ru2_vp = glGetUniformLocation(road_prog, "vp");
    ru2_eye = glGetUniformLocation(road_prog, "eye");
    ru2_fog = glGetUniformLocation(road_prog, "fogd");
    ru2_clip = glGetUniformLocation(road_prog, "clip");
    ru2_col = glGetUniformLocation(road_prog, "col");
    ru2_t = glGetUniformLocation(road_prog, "t");
    ru2_span = glGetUniformLocation(road_prog, "span");
    ru2_col2 = glGetUniformLocation(road_prog, "col2");
    if (meshes[0].vbo) load_meshes();          /* (at start: once the block is there) */
}

void render_init(void)
{
    glow_init();
    render_look();
    pick_prog = gl_program(PICK_VS, PICK_FS);
    pu_vp = glGetUniformLocation(pick_prog, "vp");
    glGenVertexArrays(1, &ray_vao);

    float v[36 * MESH_FLOATS];
    cube(v);
    glGenBuffers(1, &cube_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, cube_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STATIC_DRAW);
    glGenBuffers(1, &inst_vbo);
    glGenBuffers(1, &layer_vbo);
    glGenTextures(1, &tiles);

    meshes[0] = (Mesh){.vbo = cube_vbo, .n = 36};
    mesh_arrays(&meshes[0]);
    {
        static float bv[BENT_VERTS * MESH_FLOATS];
        bent_cube(bv);
        bent_mesh.n = BENT_VERTS;
        glGenBuffers(1, &bent_mesh.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, bent_mesh.vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof bv, bv, GL_STATIC_DRAW);
        mesh_arrays(&bent_mesh);
    }
    nmeshes = 1;
    load_meshes();

    glGenVertexArrays(1, &road_vao);
    glGenBuffers(1, &road_vbo);
    glBindVertexArray(road_vao);
    glBindBuffer(GL_ARRAY_BUFFER, road_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)12);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)16);
    for (int i = 0; i < 3; i++) glEnableVertexAttribArray(i);
    glGenVertexArrays(1, &trail_vao);           /* a copy's trail: a strip like a road's, made each frame */
    glGenBuffers(1, &trail_vbo);
    glBindVertexArray(trail_vao);
    glBindBuffer(GL_ARRAY_BUFFER, trail_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)12);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)16);
    for (int i = 0; i < 3; i++) glEnableVertexAttribArray(i);
    glGenBuffers(1, &carrier_vbo);

    hole_prog = gl_program(HOLE_VS, HOLE_FS);
    floor_prog = gl_program(FLOOR_VS, FLOOR_FS);
    fu_vp = glGetUniformLocation(floor_prog, "vp");
    glGenVertexArrays(1, &floor_vao);
    hu_vp = glGetUniformLocation(hole_prog, "vp");
    glGenBuffers(1, &pit_vbo);
    GLuint pv[2];
    glGenVertexArrays(2, pv);
    pit_vao = pv[0]; pit_pvao = pv[1];
    for (int i = 0; i < 2; i++) {               /* the block, its instances the pits; no preview layer */
        glBindVertexArray(pv[i]);
        glBindBuffer(GL_ARRAY_BUFFER, cube_vbo);
        const GLsizei st = MESH_FLOATS * sizeof(float);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, (void *)0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, (void *)12);
        glVertexAttribPointer(7, 2, GL_FLOAT, GL_FALSE, st, (void *)24);
        glVertexAttribPointer(8, 1, GL_FLOAT, GL_FALSE, st, (void *)32);
        glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(7); glEnableVertexAttribArray(8);
        instance_attribs_from(pit_vbo, 0);
        glDisableVertexAttribArray(6);
    }
    glGenBuffers(1, &hole_vbo);
    glGenVertexArrays(1, &hole_vao);
    glBindVertexArray(hole_vao);
    glBindBuffer(GL_ARRAY_BUFFER, cube_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, MESH_FLOATS * sizeof(float), (void *)0);
    glEnableVertexAttribArray(0);
    instance_attribs_from(hole_vbo, 0);
    glDisableVertexAttribArray(6);
    glBindVertexArray(0);

    glGenVertexArrays(1, &line_vao);
    glGenBuffers(1, &line_vbo);
    glBindVertexArray(line_vao);
    glBindBuffer(GL_ARRAY_BUFFER, line_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vec3), (void *)0);
    glEnableVertexAttribArray(0);

    static const float quad[] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
    GLuint gvbo;
    glGenVertexArrays(1, &grid_vao);
    glGenBuffers(1, &gvbo);
    glBindVertexArray(grid_vao);
    glBindBuffer(GL_ARRAY_BUFFER, gvbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void *)0);
    glEnableVertexAttribArray(0);
}

/* the preview layers, in the order the boxes went up in */
static void upload_layers(void)
{
    glBindBuffer(GL_ARRAY_BUFFER, layer_vbo);
    if (!shaped || nlayers_in != nboxes) {
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nlayers_in * sizeof *layers_in), layers_in, GL_STATIC_DRAW);
        return;
    }
    int16_t *l = malloc(nboxes * sizeof *l);
    if (!l) return;
    for (uint32_t k = 0; k < nboxes; k++) l[k] = layers_in[order[k]];
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nboxes * sizeof *l), l, GL_STATIC_DRAW);
    free(l);
}

/* the roads as strips on the ground, road_w wide: each segment a quad, a little
 * longer than itself so corners meet; along runs on from the segment before
 * when they join, so a road's pattern does too */
static void upload_roads(const Scene *s)
{
    nroadv = 0;
    if (!road_prog || !s->nlines) return;
    float *v = malloc((size_t)s->nlines / 2 * 6 * 5 * sizeof *v);
    if (!v) return;
    float run = 0, h = road_w / 2;
    const Vec3 *prev = NULL;
    for (uint32_t k = 0; k + 1 < s->nlines; k += 2) {
        const Vec3 *a = &s->lines[k], *b = &s->lines[k + 1];
        float dx = b->x - a->x, dz = b->z - a->z, L = sqrtf(dx * dx + dz * dz);
        if (L < 1e-5f) continue;
        if (!prev || fabsf(prev->x - a->x) > 1e-3f || fabsf(prev->z - a->z) > 1e-3f) run = 0;
        dx /= L; dz /= L;
        float nx = -dz, nz = dx, s0 = run - h, s1 = run + L + h;
        float ax = a->x - dx * h, az = a->z - dz * h, bx = b->x + dx * h, bz = b->z + dz * h;
        /* with folders sunk, just under a pit's opening, so it isn't drawn over them */
        float ya = sink > 0 && !desktop ? a->y - 0.12f + RIM - 0.005f : a->y, yb = sink > 0 && !desktop ? b->y - 0.12f + RIM - 0.005f : b->y;
        float q[4][5] = {{ax - nx * h, ya, az - nz * h, s0, -h}, {ax + nx * h, ya, az + nz * h, s0, h},
                         {bx + nx * h, yb, bz + nz * h, s1, h}, {bx - nx * h, yb, bz - nz * h, s1, -h}};
        static const int idx[6] = {0, 1, 2, 0, 2, 3};
        for (int i = 0; i < 6; i++) memcpy(v + (size_t)(nroadv++) * 5, q[idx[i]], sizeof q[0]);
        run += L;
        prev = b;
    }
    glBindBuffer(GL_ARRAY_BUFFER, road_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)nroadv * 5 * (GLsizeiptr)sizeof(float), v, GL_STATIC_DRAW);
    free(v);
}

/* what's sunk with its folder: folders' platforms and files (and the search's
 * base); not the computer, the drives' gauges and buttons, the desktop's own */
static int dig(const Box *b) { return (b->a == 128 || b->a == 127) && (b->id < DESK_IDS || b->id == SEARCH_BASE); }
static int sinks(const Box *b) { return dig(b) || (b->a >= 253 && b->id < DESK_IDS); }

void render_digs(const Box *d, uint32_t n) { digs_in = d; ndigs_in = n; }

static int by_floor(const void *a, const void *b)
{
    float x = ((const Box *)a)->y, y = ((const Box *)b)->y;
    return x < y ? -1 : x > y;
}
static int by_top(const void *a, const void *b)
{
    float x = ((const Box *)a)->y + ((const Box *)a)->h, y = ((const Box *)b)->y + ((const Box *)b)->h;
    return x < y ? -1 : x > y;
}

/* ---- scenery ---------------------------------------------------------------- */

/* where the ground is taken (by what's laid out, a road, or scenery already
 * placed): a grid of cells over the scene and round it */
static uint8_t *taken;
static int tw, th;
static float tx0, tz0, tc;
static void take_disc(float x, float z, float r)
{
    int i0 = (int)floorf((x - r - tx0) / tc), i1 = (int)floorf((x + r - tx0) / tc);
    int j0 = (int)floorf((z - r - tz0) / tc), j1 = (int)floorf((z + r - tz0) / tc);
    for (int j = j0 < 0 ? 0 : j0; j <= j1 && j < th; j++)
        for (int i = i0 < 0 ? 0 : i0; i <= i1 && i < tw; i++) {
            float cx = tx0 + (i + 0.5f) * tc - x, cz = tz0 + (j + 0.5f) * tc - z;
            if (cx * cx + cz * cz <= (r + tc * 0.71f) * (r + tc * 0.71f)) taken[j * tw + i] = 1;
        }
}
static void take_rect(float x0, float z0, float x1, float z1)
{
    int i0 = (int)floorf((x0 - tx0) / tc), i1 = (int)floorf((x1 - tx0) / tc);
    int j0 = (int)floorf((z0 - tz0) / tc), j1 = (int)floorf((z1 - tz0) / tc);
    for (int j = j0 < 0 ? 0 : j0; j <= j1 && j < th; j++)
        for (int i = i0 < 0 ? 0 : i0; i <= i1 && i < tw; i++) taken[j * tw + i] = 1;
}
static int free_disc(float x, float z, float r)
{
    int i0 = (int)floorf((x - r - tx0) / tc), i1 = (int)floorf((x + r - tx0) / tc);
    int j0 = (int)floorf((z - r - tz0) / tc), j1 = (int)floorf((z + r - tz0) / tc);
    if (i0 < 0 || j0 < 0 || i1 >= tw || j1 >= th) return 0;
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            float cx = tx0 + (i + 0.5f) * tc - x, cz = tz0 + (j + 0.5f) * tc - z;
            if (taken[j * tw + i] && cx * cx + cz * cz <= r * r) return 0;
        }
    return 1;
}
static uint32_t hash3(int32_t a, int32_t b, uint32_t c)
{
    uint32_t h = (uint32_t)a * 0x8da6b343u ^ (uint32_t)b * 0xd8163841u ^ c * 0xcb1ab31fu;
    h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12; h *= 0x297a2d39u; h ^= h >> 15;
    return h;
}
static float unit(uint32_t h) { return (float)(h >> 8) / 16777216.0f; }
/* smooth noise 0..1 over the world, for groves and clearings */
static float grove(float x, float z)
{
    float fx = floorf(x), fz = floorf(z), u = x - fx, v = z - fz;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    int ix = (int)fx, iz = (int)fz;
    float a = unit(hash3(ix, iz, 7)), b = unit(hash3(ix + 1, iz, 7)), c = unit(hash3(ix, iz + 1, 7)), d = unit(hash3(ix + 1, iz + 1, 7));
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}

/* ---- where roads cross ---- */

/* one road (the pieces of one link in the tree)? */
static int same_road(RoadOf p, RoadOf q) { return p.a == q.a && p.b == q.b; }

/* a piece's end, by its point (quantised): to follow a road along its pieces */
typedef struct { uint64_t k; uint32_t at; } End;
static uint64_t pkey(const Vec3 *p)
{
    int32_t x = (int32_t)floorf(p->x * 20.0f), z = (int32_t)floorf(p->z * 20.0f);   /* 5 cm cells */
    return ((uint64_t)(uint32_t)x << 32) | (uint32_t)z;
}
static int by_end(const void *a, const void *b)
{
    uint64_t x = ((const End *)a)->k, y = ((const End *)b)->k;
    return x < y ? -1 : x > y;
}
/* How far the road goes on from end e (0 or 1) of piece i, up to want: along
 * its own pieces (the same link), end to end, until it ends */
static float goes_on(const Scene *s, const End *ends, uint32_t n, uint32_t i, int e, float want)
{
    float d = 0;
    for (int step = 0; step < 512 && d < want; step++) {
        const Vec3 *p = &s->lines[2 * i + e];
        uint32_t next = UINT32_MAX;
        /* another piece of the same road ending within 5 cm (this cell or one next to it) */
        for (int dz = -1; dz <= 1 && next == UINT32_MAX; dz++)
            for (int dx = -1; dx <= 1 && next == UINT32_MAX; dx++) {
                Vec3 q = {p->x + dx * 0.05f, p->y, p->z + dz * 0.05f};
                uint64_t k = pkey(&q);
                uint32_t lo = 0, hi = n;
                while (lo < hi) { uint32_t m = (lo + hi) / 2; if (ends[m].k < k) lo = m + 1; else hi = m; }
                for (uint32_t j = lo; j < n && ends[j].k == k; j++) {
                    uint32_t o = ends[j].at;
                    if (o / 2 == i || !same_road(s->road_of[o / 2], s->road_of[i])) continue;
                    if (hypotf(s->lines[o].x - p->x, s->lines[o].z - p->z) > 0.05f) continue;
                    next = o;
                    break;
                }
            }
        if (next == UINT32_MAX) return d;                  /* its end */
        i = next / 2; e = 1 - (int)(next % 2);
        const Vec3 *a = &s->lines[2 * i], *b = &s->lines[2 * i + 1];
        d += hypotf(b->x - a->x, b->z - a->z);
    }
    return d;
}

/* is (x, z) on something laid out on the ground (a folder, a square, a
 * meadow): a road there runs under it, and wants no bridge */
static int on_ground_box(const Scene *s, float x, float z)
{
    for (uint32_t b = 0; b < s->nboxes; b++) {
        const Box *q = &s->boxes[b];
        if (q->y > 30 || q->a == 246) continue;
        float c = cosf(q->yaw), sn = sinf(q->yaw);
        if (q->bend != 0) {                                /* bent round a circle */
            float R = 1 / q->bend, cx = q->x + sn * R, cz = q->z + c * R;
            float dx = x - cx, dz = z - cz, r = hypotf(dx, dz);
            if (fabsf(r - fabsf(R)) > q->d / 2) continue;
            if (fabsf(q->w / R) >= 6.28f) return 1;
            float ang = atan2f(c * dx - sn * dz, -sn * dx - c * dz);   /* round from the box's middle */
            if (fabsf(ang) * fabsf(R) <= q->w / 2) return 1;
            continue;
        }
        float dx = x - q->x, dz = z - q->z, lx = dx * c - dz * sn, lz = dx * sn + dz * c;
        if (fabsf(lx) <= q->w / 2 && fabsf(lz) <= q->d / 2) return 1;
    }
    return 0;
}

/* Where one road crosses another, each running on past the other (not where
 * one ends on the other), a bridge: its length along the first, over the
 * second. A road is the pieces of one link in the tree (the layout says which
 * each piece is part of); roads the layout didn't say of get none. On the
 * ground only, not under anything laid out. Writes at most max into out; how
 * many. */
static uint32_t crossings(const Scene *s, Box *out, uint32_t max)
{
    uint32_t nseg = s->nroad_of < s->nlines / 2 ? s->nroad_of : s->nlines / 2;
    if (nseg < 2 || !max) return 0;
    End *ends = malloc((size_t)nseg * 2 * sizeof *ends);
    if (!ends) return 0;
    for (uint32_t i = 0; i < nseg * 2; i++) ends[i] = (End){pkey(&s->lines[i]), i};
    qsort(ends, (size_t)nseg * 2, sizeof *ends, by_end);
    /* the pieces in a grid of cells, each in every cell its box touches */
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    for (uint32_t i = 0; i < nseg * 2; i++) {
        x0 = fminf(x0, s->lines[i].x); x1 = fmaxf(x1, s->lines[i].x);
        z0 = fminf(z0, s->lines[i].z); z1 = fmaxf(z1, s->lines[i].z);
    }
    float cell = 4.0f;
    while (((x1 - x0) / cell + 1) * ((z1 - z0) / cell + 1) > 1e6f) cell *= 2;
    int gw = (int)((x1 - x0) / cell) + 1, gh = (int)((z1 - z0) / cell) + 1;
    uint32_t *count = calloc((size_t)gw * gh + 1, sizeof *count), *list = NULL, total = 0;
    for (int pass = 0; pass < 2 && count; pass++) {
        for (uint32_t i = 0; i < nseg; i++) {
            const Vec3 *a = &s->lines[2 * i], *b = &s->lines[2 * i + 1];
            if (a->y > 30 || b->y > 30) continue;
            int i0 = (int)((fminf(a->x, b->x) - x0) / cell), i1 = (int)((fmaxf(a->x, b->x) - x0) / cell);
            int j0 = (int)((fminf(a->z, b->z) - z0) / cell), j1 = (int)((fmaxf(a->z, b->z) - z0) / cell);
            for (int j = j0; j <= j1; j++)
                for (int k = i0; k <= i1; k++) {
                    if (pass == 0) count[j * gw + k + 1]++;
                    else list[count[j * gw + k]++] = i;
                }
        }
        if (pass == 0) {
            for (int c = 1; c <= gw * gh; c++) count[c] += count[c - 1];
            total = count[gw * gh];
            list = malloc((total ? total : 1) * sizeof *list);
            if (!list) break;
        } else for (int c = gw * gh; c > 0; c--) count[c] = count[c - 1];
    }
    uint32_t n = 0;
    if (count && list) count[0] = 0;
    for (int c = 0; count && list && c < gw * gh && n < max; c++)
        for (uint32_t p = count[c]; p < count[c + 1] && n < max; p++)
            for (uint32_t q = p + 1; q < count[c + 1] && n < max; q++) {
                uint32_t A = list[p], B = list[q];
                if (same_road(s->road_of[A], s->road_of[B])) continue;
                const Vec3 *a = &s->lines[2 * A], *b = &s->lines[2 * A + 1], *c2 = &s->lines[2 * B], *d = &s->lines[2 * B + 1];
                float rx = b->x - a->x, rz = b->z - a->z, sx = d->x - c2->x, sz = d->z - c2->z;
                float den = rx * sz - rz * sx;
                if (fabsf(den) < 1e-6f) continue;
                float qx = c2->x - a->x, qz = c2->z - a->z;
                float t = (qx * sz - qz * sx) / den, u = (qx * rz - qz * rx) / den;
                if (t < 0 || t > 1 || u < 0 || u > 1) continue;
                float px = a->x + rx * t, pz = a->z + rz * t;
                if ((int)((px - x0) / cell) + (int)((pz - z0) / cell) * gw != c) continue;   /* found in its own cell only */
                /* both run on past it, both ways: a crossing, not one ending on the other */
                float la = sqrtf(rx * rx + rz * rz), lb = sqrtf(sx * sx + sz * sz), want = road_w * 1.2f;
                if (t * la + goes_on(s, ends, nseg * 2, A, 0, want) < want || (1 - t) * la + goes_on(s, ends, nseg * 2, A, 1, want) < want ||
                    u * lb + goes_on(s, ends, nseg * 2, B, 0, want) < want || (1 - u) * lb + goes_on(s, ends, nseg * 2, B, 1, want) < want) continue;
                if (on_ground_box(s, px, pz)) continue;
                int dup = 0;
                for (uint32_t k = 0; k < n && !dup; k++) dup = hypotf(out[k].x - px, out[k].z - pz) < road_w * 2.5f;
                if (dup) continue;
                float sn = fabsf(den) / (la * lb);                          /* how square they cross */
                float len = road_w * fmaxf(3.2f, 2.0f / fmaxf(sn, 0.45f));
                float y = a->y < 0.5f ? 0 : a->y - 0.12f;
                out[n++] = (Box){px, y, pz, road_w * 1.35f, road_w, len, 200, 200, 200, 246, SCENERY_ID, atan2f(rx, rz), 0};
            }
    free(count); free(list); free(ends);
    return n;
}

/* Scatter the look's scenery over the ground round what's laid out: on a grid
 * fixed to the world (so it stays put as folders open and close), jittered,
 * in groves, never on anything, a road, or another one. The biggest first. */
static void scatter(const Scene *s)
{
    for (int k = 0; k < SCENERY; k++) scen_at[k] = scen_n[k] = 0;
    bridge_at = bridge_n = 0;
    if ((!nscen && !bridge_mesh) || desktop || !s->nboxes || !(s->maxx > s->minx)) return;
    float hi_w = 0;
    for (int k = 0; k < nscen; k++) hi_w = fmaxf(hi_w, scen_spec[k][2]);
    float pad = 30 + hi_w;
    tx0 = s->minx - pad; tz0 = s->minz - pad;
    float W = s->maxx - s->minx + 2 * pad, D = s->maxz - s->minz + 2 * pad;
    tc = 0.5f;
    while ((W / tc) * (D / tc) > 4e6f) tc *= 1.5f;
    tw = (int)ceilf(W / tc); th = (int)ceilf(D / tc);
    taken = calloc((size_t)tw * (size_t)th, 1);
    Box *out = malloc(SCENERY_MAX * sizeof *out);
    if (!taken || !out) { free(taken); free(out); taken = NULL; return; }
    const float M = 0.6f;                                  /* kept clear round everything */
    for (uint32_t b = 0; b < s->nboxes; b++) {
        const Box *x = &s->boxes[b];
        if (x->y > 30) continue;                           /* up in the sky */
        if (x->bend != 0) {                                /* bent round a circle: along it */
            float R = 1.0f / x->bend, c = cosf(x->yaw), sn = sinf(x->yaw);
            int n = 2 + (int)(x->w / 0.5f);
            for (int i = 0; i <= n; i++) {
                float th_ = (-x->w / 2 + x->w * i / n) * x->bend;
                float lx = R * sinf(th_), lz = R - R * cosf(th_);
                take_disc(x->x + lx * c + lz * sn, x->z - lx * sn + lz * c, x->d / 2 + M);
            }
        } else if (x->yaw != 0) take_disc(x->x, x->z, sqrtf(x->w * x->w + x->d * x->d) / 2 + M);
        else take_rect(x->x - x->w / 2 - M, x->z - x->d / 2 - M, x->x + x->w / 2 + M, x->z + x->d / 2 + M);
    }
    for (uint32_t l = 0; l + 1 < s->nlines; l += 2) {     /* the roads */
        const Vec3 *a = &s->lines[l], *b = &s->lines[l + 1];
        if (a->y > 30 || b->y > 30) continue;
        float dx = b->x - a->x, dz = b->z - a->z, L = sqrtf(dx * dx + dz * dz);
        int n = 1 + (int)(L / tc);
        for (int i = 0; i <= n; i++) take_disc(a->x + dx * i / n, a->z + dz * i / n, road_w / 2 + M);
    }
    /* the models, biggest first */
    int ord[SCENERY];
    for (int k = 0; k < nscen; k++) ord[k] = k;
    for (int i = 1; i < nscen; i++)
        for (int j = i; j > 0 && scen_spec[ord[j]][2] > scen_spec[ord[j - 1]][2]; j--) { int t = ord[j]; ord[j] = ord[j - 1]; ord[j - 1] = t; }
    /* how far each cell is from what's laid out (a chamfer pass each way): the
     * scenery thins out away from the village, so it has no edge of its own */
    float *far_ = malloc((size_t)tw * (size_t)th * sizeof *far_);
    if (far_) {
        for (int c = 0; c < tw * th; c++) far_[c] = taken[c] ? 0 : 1e9f;
        const float d1 = tc, d2 = tc * 1.4142f;
        for (int j = 0; j < th; j++)
            for (int i = 0; i < tw; i++) {
                float *f = &far_[j * tw + i];
                if (i > 0) *f = fminf(*f, f[-1] + d1);
                if (j > 0) { *f = fminf(*f, f[-tw] + d1); if (i > 0) *f = fminf(*f, f[-tw - 1] + d2); if (i < tw - 1) *f = fminf(*f, f[-tw + 1] + d2); }
            }
        for (int j = th - 1; j >= 0; j--)
            for (int i = tw - 1; i >= 0; i--) {
                float *f = &far_[j * tw + i];
                if (i < tw - 1) *f = fminf(*f, f[1] + d1);
                if (j < th - 1) { *f = fminf(*f, f[tw] + d1); if (i < tw - 1) *f = fminf(*f, f[tw + 1] + d2); if (i > 0) *f = fminf(*f, f[tw - 1] + d2); }
            }
    }
    uint32_t n = 0;
    Box *br = bridge_mesh ? malloc(4096 * sizeof *br) : NULL;
    uint32_t nbr = br ? crossings(s, br, 4096) : 0;
    for (uint32_t k = 0; k < nbr; k++) take_disc(br[k].x, br[k].z, br[k].d / 2 + M);
    for (int o = 0; o < nscen; o++) {
        int k = ord[o];
        float dens = scen_spec[k][0], lo = scen_spec[k][1], hi = scen_spec[k][2];
        float cell = sqrtf(1000.0f / dens);
        int where = (int)scen_spec[k][3];                  /* anywhere, in groves, in the clearings */
        scen_at[k] = n;
        int i0 = (int)floorf(tx0 / cell), i1 = (int)floorf((tx0 + W) / cell);
        int j0 = (int)floorf(tz0 / cell), j1 = (int)floorf((tz0 + D) / cell);
        for (int j = j0; j <= j1 && n < SCENERY_MAX; j++)
            for (int i = i0; i <= i1 && n < SCENERY_MAX; i++) {
                uint32_t h = hash3(i, j, (uint32_t)k * 977u + 13u);
                float x = (i + unit(h)) * cell, z = (j + unit(hash3(i, j, h))) * cell;
                if (where) {
                    float g = grove(x / 18.0f, z / 18.0f);
                    if (unit(hash3(i, j, h ^ 0x51u)) > (where == 1 ? 1.1f * g - 0.2f : 0.9f - 1.4f * g)) continue;
                }
                float w = lo + (hi - lo) * unit(hash3(j, i, h));
                int big = w > 5;
                if (far_) {                                /* fewer and fewer away from the village */
                    int ci = (int)((x - tx0) / tc), cj = (int)((z - tz0) / tc);
                    float dd = ci >= 0 && cj >= 0 && ci < tw && cj < th ? far_[cj * tw + ci] : 1e9f;
                    float edge_ = pad - hi * 0.5f, keep = 1.0f - (dd - edge_ * 0.25f) / (edge_ * 0.75f);
                    if (unit(hash3(i, j, h ^ 0x77u)) > keep) continue;
                }
                if (!free_disc(x, z, big ? w * 0.5f : w * 0.42f)) continue;
                take_disc(x, z, big ? w * 0.36f : w * 0.3f);
                uint32_t t = hash3(i, j, h ^ 0xabcdu);
                float hh = w * (0.85f + 0.3f * unit(t));
                out[n++] = (Box){x, 0, z, w, hh, w, (uint8_t)(t >> 24), (uint8_t)(t >> 16), (uint8_t)(t >> 8), 246, SCENERY_ID,
                                 unit(hash3(i, j, t)) * 6.2831853f, 0};
            }
        scen_n[k] = n - scen_at[k];
    }
    bridge_at = n;                                         /* and the bridges after them */
    for (uint32_t k = 0; k < nbr && n < SCENERY_MAX; k++) out[n++] = br[k];
    bridge_n = n - bridge_at;
    free(br);
    if (!scen_vbo) glGenBuffers(1, &scen_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, scen_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n ? n : 1) * (GLsizeiptr)sizeof(Box), n ? out : NULL, GL_STATIC_DRAW);
    free(out);
    free(far_);
    free(taken); taken = NULL;
}

static void draw_scenery(Mat4 vp, const float eye[3], float fs, float fr)
{
    if ((!nscen && !bridge_n) || desktop || !scen_vbo) return;
    glUseProgram(box_prog);
    glUniformMatrix4fv(bu_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(bu_eye, 1, eye);
    glUniform2f(bu_fog, fs, fr);
    glUniform1ui(bu_hover, 0);
    glUniform1ui(bu_focus, 0);
    glUniform1f(bu_time, (float)(SDL_GetTicks() % 1000000) / 1000.0f);
    for (int k = 0; k < nscen; k++) {
        if (!scen_n[k] || scen_mesh[k] >= nmeshes) continue;
        glUniform1i(bu_mesh, scen_mesh[k]);
        glBindVertexArray(meshes[scen_mesh[k]].vao);
        instance_attribs_from(scen_vbo, scen_at[k]);
        glDisableVertexAttribArray(6);
        glVertexAttribI1i(6, -1);
        glDrawArraysInstanced(GL_TRIANGLES, 0, meshes[scen_mesh[k]].n, (GLsizei)scen_n[k]);
    }
    if (bridge_n && bridge_mesh < nmeshes) {
        glUniform1i(bu_mesh, bridge_mesh);
        glBindVertexArray(meshes[bridge_mesh].vao);
        instance_attribs_from(scen_vbo, bridge_at);
        glDisableVertexAttribArray(6);
        glVertexAttribI1i(6, -1);
        glDrawArraysInstanced(GL_TRIANGLES, 0, meshes[bridge_mesh].n, (GLsizei)bridge_n);
    }
}

void render_upload(const Scene *s)
{
    int sinking = sink > 0 && !desktop, digging = sinking || (ndigs_in && !desktop);
    /* grouped by model (when the look has any), and the islands on their own
     * (when folders are sunk: drawn after the pits' openings are cut) */
    for (int m = 0; m < GROUPS; m++) group_at[m] = group_n[m] = 0;
    shaped = 0;
    int bent = 0;
    for (uint32_t b = 0; b < s->nboxes && !bent; b++) bent = s->boxes[b].bend != 0;
    if ((nmeshes > 1 && render_kind_of) || digging || bent) {
        if (s->nboxes > cap_sorted) {
            free(sorted); free(order);
            cap_sorted = s->nboxes + 1024;
            sorted = malloc(cap_sorted * sizeof *sorted);
            order = malloc(cap_sorted * sizeof *order);
            if (!sorted || !order) { free(sorted); free(order); sorted = NULL; order = NULL; cap_sorted = 0; }
        }
        uint8_t *mm = cap_sorted ? malloc(s->nboxes ? s->nboxes : 1) : NULL;
        if (mm) {
            for (uint32_t b = 0; b < s->nboxes; b++) {
                const Box *x = &s->boxes[b];
                int c = render_kind_of && nmeshes > 1 ? render_kind_of(x) : -1;
                mm[b] = (uint8_t)(digging && x->a == 251 ? GROUND : x->bend != 0 ? BENT : c >= 0 && c < C_COUNT ? kind_mesh[c] : 0);
                group_n[mm[b]]++;
                if (mm[b] || digging) shaped = 1;
            }
            if (shaped) {
                uint32_t at = 0;
                for (int m = 0; m < GROUPS; m++) { group_at[m] = at; at += group_n[m]; }
                uint32_t fill[GROUPS];
                memcpy(fill, group_at, sizeof fill);
                for (uint32_t b = 0; b < s->nboxes; b++) {
                    uint32_t k = fill[mm[b]]++;
                    sorted[k] = s->boxes[b];
                    order[k] = b;
                    if (sinking && sinks(&sorted[k])) sorted[k].y -= sink;
                }
                /* the islands by their tops, lowest first: they're drawn among the openings */
                for (uint32_t i = group_at[GROUND] + 1; i < group_at[GROUND] + group_n[GROUND]; i++)
                    for (uint32_t j = i; j > group_at[GROUND] && sorted[j - 1].y + sorted[j - 1].h > sorted[j].y + sorted[j].h; j--) {
                        Box t = sorted[j]; sorted[j] = sorted[j - 1]; sorted[j - 1] = t;
                        uint32_t o = order[j]; order[j] = order[j - 1]; order[j - 1] = o;
                    }
            }
            free(mm);
        }
    }
    if (!shaped) { for (int m = 0; m < GROUPS; m++) group_n[m] = 0; group_at[0] = 0; group_n[0] = s->nboxes; }
    glBindBuffer(GL_ARRAY_BUFFER, inst_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)s->nboxes * (GLsizeiptr)sizeof(Box), shaped ? sorted : s->boxes, GL_STATIC_DRAW);

    /* a pit for each folder's platform, from below it up to just over the ground */
    npits = 0;
    if (digging && shaped) {
        for (uint32_t d = 0; d < ndigs_in; d++) {
            if (npits == cap_pits) {
                Box *q = realloc(pits, (cap_pits ? cap_pits * 2 : 256) * sizeof *q);
                if (!q) break;
                pits = q; cap_pits = cap_pits ? cap_pits * 2 : 256;
            }
            pits[npits++] = digs_in[d];
        }
    }
    if (sinking && shaped)
        for (uint32_t b = 0; b < s->nboxes; b++) {
            const Box *x = &s->boxes[b];
            if (!dig(x)) continue;
            if (npits == cap_pits) {
                Box *q = realloc(pits, (cap_pits ? cap_pits * 2 : 256) * sizeof *q);
                if (!q) break;
                pits = q; cap_pits = cap_pits ? cap_pits * 2 : 256;
            }
            pits[npits++] = (Box){x->x, x->y - sink, x->z, x->w, sink + RIM, x->d, x->r, x->g, x->b, 249, x->id, x->yaw, x->bend};
        }
    qsort(pits, npits, sizeof *pits, by_floor);
    pits_bent = 0;
    for (uint32_t k = 0; k < npits && !pits_bent; k++) pits_bent = pits[k].bend != 0;
    Box *hq = realloc(holes, (cap_pits ? cap_pits : 1) * sizeof *hq);
    if (hq) { holes = hq; memcpy(holes, pits, npits * sizeof *pits); qsort(holes, npits, sizeof *holes, by_top); }
    else npits = 0;
    glBindBuffer(GL_ARRAY_BUFFER, pit_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)npits * (GLsizeiptr)sizeof(Box), pits, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, hole_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)npits * (GLsizeiptr)sizeof(Box), holes, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, line_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(s->nlines + s->nbeams + s->ndbeams) * (GLsizeiptr)sizeof(Vec3), NULL, GL_STATIC_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)s->nlines * (GLsizeiptr)sizeof(Vec3), s->lines);
    if (s->nbeams)                               /* the beams after the roads, in the same buffer */
        glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)s->nlines * (GLintptr)sizeof(Vec3),
                        (GLsizeiptr)s->nbeams * (GLsizeiptr)sizeof(Vec3), s->beams);
    if (s->ndbeams)
        glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)(s->nlines + s->nbeams) * (GLintptr)sizeof(Vec3),
                        (GLsizeiptr)s->ndbeams * (GLsizeiptr)sizeof(Vec3), s->dbeams);
    nboxes = s->nboxes;
    scatter(s);
    if (layers_in) upload_layers();            /* in the new order (or back in the scene's) */
    upload_roads(s);
    nlines = s->nlines;
    nbeams = s->nbeams;
    ndbeams = s->ndbeams;
}

void render_desktop(int on) { desktop = on; }

/* which: 0 all but the islands' group (when it's apart), 1 all */
static void draw_boxes(Mat4 vp, const float eye[3], float fs, float fr, uint32_t hover, uint32_t focus, int which)
{
    glUseProgram(box_prog);
    glUniformMatrix4fv(bu_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(bu_eye, 1, eye);
    glUniform2f(bu_fog, fs, fr);
    glUniform1ui(bu_hover, hover);
    glUniform1f(bu_time, (float)(SDL_GetTicks() % 1000000) / 1000.0f);
    glUniform1ui(bu_focus, focus);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tiles);
    for (int m = 0; m < GROUPS; m++) {
        if (!group_n[m] || (m < MESHES && m >= nmeshes)) continue;
        if (which == 0 && m == GROUND) continue;
        const Mesh *me = group_mesh(m);
        glBindVertexArray(me->vao);
        if (shaped) instance_attribs(group_at[m]);
        glUniform1i(bu_mesh, m >= MESHES ? 0 : m);
        glDrawArraysInstanced(GL_TRIANGLES, 0, me->n, (GLsizei)group_n[m]);
    }
}

/* With anything in a pit: from the deepest up, each pit's inside (its walls and
 * floor, seen from within) and the islands, then the openings over them cut
 * (into depth only), so the floors and the ground drawn after have holes where
 * they open; what's in the pits is drawn before all this. pick: for picking. */
#define LEVEL_TOL 0.05f
static void dig_down(Mat4 vp, int pick)
{
    GLuint prog = pick ? pick_prog : box_prog;
    uint32_t ip = 0, ii = 0, ih = 0, isl_n = group_n[GROUND], isl_at = group_at[GROUND];
    for (;;) {
        float L = ih < npits ? holes[ih].y + holes[ih].h : 1e30f;
        uint32_t ih1 = ih, ip1 = ip, ii1 = ii;
        while (ih1 < npits && holes[ih1].y + holes[ih1].h < L + 0.001f) ih1++;
        while (ip1 < npits && pits[ip1].y < L - LEVEL_TOL) ip1++;
        while (ii1 < isl_n && sorted[isl_at + ii1].y + sorted[isl_at + ii1].h < L - LEVEL_TOL) ii1++;
        glUseProgram(prog);
        if (ip1 > ip) {                                /* insides: back faces only */
            glBindVertexArray(pick ? pit_pvao : pit_vao);
            GLsizei nv = pit_block(1);
            instance_attribs_from(pit_vbo, ip);
            glDisableVertexAttribArray(6);
            if (!pick) { glVertexAttribI1i(6, -1); glUniform1i(bu_mesh, 0); }
            glEnable(GL_CULL_FACE);
            glCullFace(GL_FRONT);
            glDrawArraysInstanced(GL_TRIANGLES, 0, nv, (GLsizei)(ip1 - ip));
            glDisable(GL_CULL_FACE);
            glCullFace(GL_BACK);
        }
        if (ii1 > ii) {
            glBindVertexArray(pick ? meshes[0].pvao : meshes[0].vao);
            instance_attribs(isl_at + ii);
            if (!pick) glUniform1i(bu_mesh, 0);
            glDrawArraysInstanced(GL_TRIANGLES, 0, meshes[0].n, (GLsizei)(ii1 - ii));
        }
        if (ih1 > ih) {
            glUseProgram(hole_prog);
            glUniformMatrix4fv(hu_vp, 1, GL_FALSE, vp.m);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glBindVertexArray(hole_vao);
            GLsizei nv = pit_block(0);
            instance_attribs_from(hole_vbo, ih);
            glDisableVertexAttribArray(6);
            glDrawArraysInstanced(GL_TRIANGLES, 0, nv, (GLsizei)(ih1 - ih));
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
        ih = ih1; ip = ip1; ii = ii1;
        if (ih >= npits && ip >= npits && ii >= isl_n) break;
    }
}

/* the roads and beams; part 0 all, 1 what's under the ground, 2 what's over it */
static void draw_lines(Mat4 vp, const float eye[3], float fs, float fr, int part)
{
    float clip[2] = {0, part == 1 ? -1.0f : part == 2 ? 1.0f : 0};
    if (part) glEnable(GL_CLIP_DISTANCE0);
    glUseProgram(line_prog);
    glUniformMatrix4fv(lu_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(lu_eye, 1, eye);
    glUniform2f(lu_fog, fs, fr);
    glUniform2fv(lu_clip, 1, clip);
    glBindVertexArray(line_vao);
    glLineWidth(1.5f);
    if (!road_prog || !nroadv) {
        glUniform3fv(lu_col, 1, LF(LK_ROAD));            /* the roads */
        glDrawArrays(GL_LINES, 0, (GLsizei)nlines);
    }
    if (nbeams) {                                    /* up to the network, dashed */
        glUniform3fv(lu_col, 1, LF(LK_BEAM));
        glDrawArrays(GL_LINES, (GLint)nlines, (GLsizei)nbeams);
    }
    if (ndbeams) {                                   /* to places that are offline: faded */
        glUniform3fv(lu_col, 1, LF(LK_BEAM_OFFLINE));
        glDrawArrays(GL_LINES, (GLint)(nlines + nbeams), (GLsizei)ndbeams);
    }
    if (road_prog && nroadv) {                       /* the roads, as strips on the ground */
        glUseProgram(road_prog);
        glUniformMatrix4fv(ru2_vp, 1, GL_FALSE, vp.m);
        glUniform3fv(ru2_eye, 1, eye);
        glUniform2f(ru2_fog, fs, fr);
        glUniform2fv(ru2_clip, 1, clip);
        glUniform3fv(ru2_col, 1, LF(LK_ROAD));
        glUniform3fv(ru2_col2, 1, LF(LK_ROAD));
        glUniform3f(ru2_span, -1e30f, 1e30f, -1e30f);
        glUniform1f(ru2_t, (float)(SDL_GetTicks() % 1000000) / 1000.0f);
        glBindVertexArray(road_vao);
        glDrawArrays(GL_TRIANGLES, 0, nroadv);
    }
    if (part) glDisable(GL_CLIP_DISTANCE0);
}

void render_scene(Mat4 vp, const float eye[3], float dist, uint32_t hover, uint32_t focus, int w, int h)
{
    float fs = dist * 1.6f + 30, fr = dist * 5.0f + 150;
    if (desktop) { fs = 1e9f; fr = 1; }
    memcpy(last_eye, eye, sizeof last_eye); last_fs = fs; last_fr = fr;
    glViewport(0, 0, w, h);
    if (desktop) glClearColor(0, 0, 0, 0);          /* see-through: the wallpaper shows */
    else glClearColor(LF(LK_BACKGROUND)[0], LF(LK_BACKGROUND)[1], LF(LK_BACKGROUND)[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    if (desktop) goto boxes;
    if (npits) {                                   /* in pits: what's in them first, then down to up, their openings */
        draw_boxes(vp, eye, fs, fr, hover, focus, 0);
        draw_lines(vp, eye, fs, fr, 1);
        dig_down(vp, 0);
    }

    if (sky_prog) {                                /* the look's sky, out at the far plane, behind everything */
        glDisable(GL_DEPTH_TEST);
        glUseProgram(sky_prog);
        glUniformMatrix4fv(sky_vp, 1, GL_FALSE, vp.m);
        glUniform3fv(sky_eye, 1, eye);
        glUniform2f(sky_fog, fs, fr);
        glBindVertexArray(ray_vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_DEPTH_TEST);
    }
    glUseProgram(grid_prog);
    glUniformMatrix4fv(gu_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(gu_eye, 1, eye);
    glUniform2f(gu_fog, fs, fr);
    glBindVertexArray(grid_vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    draw_lines(vp, eye, fs, fr, npits ? 2 : 0);
    if (npits) { draw_scenery(vp, eye, fs, fr); return; }

boxes:
    draw_boxes(vp, eye, fs, fr, hover, focus, 1);
    draw_scenery(vp, eye, fs, fr);
}

/* ---- previews ------------------------------------------------------------------ */

void render_layers(const int16_t *layer, uint32_t n)
{
    int16_t *l = realloc(layers_in, (n ? n : 1) * sizeof *l);
    if (!l) return;
    layers_in = l;
    memcpy(layers_in, layer, n * sizeof *layer);
    nlayers_in = n;
    upload_layers();
}

void render_tile(int layer, const uint16_t *levels)
{
    static int ready = 0;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tiles);
    if (!ready) {                            /* the memory is only taken once something needs it */
        for (int l = 0; l < TILE_LEVELS; l++)
            glTexImage3D(GL_TEXTURE_2D_ARRAY, l, GL_RGB565, TILE >> l, TILE >> l, PREVIEWS + SYMBOLS, 0,
                         GL_RGB, GL_UNSIGNED_SHORT_5_6_5, NULL);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, TILE_LEVELS - 1);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (epoxy_has_gl_extension("GL_EXT_texture_filter_anisotropic"))
            glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, 8);
        ready = 1;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int l = 0; l < TILE_LEVELS; l++) {
        int s = TILE >> l;
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, l, 0, 0, layer, s, s, 1, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, levels);
        levels += s * s;
    }
}

void render_set_picture(const uint8_t *rgb, int w, int h)
{
    if (!pic_tex) {
        pic_prog = gl_program(PIC_VS, PIC_FS);
        pic_rect = glGetUniformLocation(pic_prog, "rect");
        pic_screen = glGetUniformLocation(pic_prog, "screen");
        glGenVertexArrays(1, &pic_vao);
        glGenTextures(1, &pic_tex);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, pic_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);       /* drawn at exactly its size */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    pic_w = w; pic_h = h;
}

void render_picture(float x, float y, int win_w, int win_h)
{
    if (!pic_tex) return;
    glUseProgram(pic_prog);
    glUniform4f(pic_rect, x, y, (float)pic_w, (float)pic_h);
    glUniform2f(pic_screen, (float)win_w, (float)win_h);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, pic_tex);
    glBindVertexArray(pic_vao);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

uint32_t render_pick(Mat4 vp, int w, int h, int mx, int my)
{
    if (w != pick_w || h != pick_h) {
        if (pick_fbo) {
            glDeleteFramebuffers(1, &pick_fbo);
            glDeleteTextures(1, &pick_col);
            glDeleteRenderbuffers(1, &pick_depth);
        }
        glGenFramebuffers(1, &pick_fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, pick_fbo);
        glGenTextures(1, &pick_col);
        glBindTexture(GL_TEXTURE_2D, pick_col);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, w, h, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, NULL);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pick_col, 0);
        glGenRenderbuffers(1, &pick_depth);
        glBindRenderbuffer(GL_RENDERBUFFER, pick_depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, pick_depth);
        pick_w = w; pick_h = h;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, pick_fbo);
    glViewport(0, 0, w, h);
    /* only the pixel under the mouse matters */
    glEnable(GL_SCISSOR_TEST);
    glScissor(mx, h - 1 - my, 1, 1);
    GLuint zero[4] = {0, 0, 0, 0};
    glClearBufferuiv(GL_COLOR, 0, zero);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glUseProgram(pick_prog);
    glUniformMatrix4fv(pu_vp, 1, GL_FALSE, vp.m);
    /* as it's drawn: what's in the pits, then down to up their insides, the
     * islands and the openings, then the ground (nothing) over the rest */
    for (int m = 0; m < GROUPS; m++) {
        if (!group_n[m] || (m < MESHES && m >= nmeshes) || (npits && m == GROUND)) continue;
        const Mesh *me = group_mesh(m);
        glBindVertexArray(me->pvao);
        if (shaped) instance_attribs(group_at[m]);
        glDrawArraysInstanced(GL_TRIANGLES, 0, me->n, (GLsizei)group_n[m]);
    }
    if (npits) {
        dig_down(vp, 1);
        glUseProgram(floor_prog);
        glUniformMatrix4fv(fu_vp, 1, GL_FALSE, vp.m);
        glBindVertexArray(floor_vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    GLuint id = 0;
    glReadPixels(mx, h - 1 - my, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, &id);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return id ? id - 1 : NONE;
}

/* rays from the edges of the w by d top at (x, y, z): drawn after the scene */
/* A spotlight from above, for a pinned folder in a look with pin = spotlight:
 * a round cone of light down from a lamp high up to a round pool on the deck.
 * Made from the vertex number: SPOT_N sides of the cone, then the pool, then
 * the lamp's face. Soft at its edges, as light in the air is; it brightens
 * downwards, and shimmers a little. */
enum { SPOT_N = 64 };
static const char *SPOT_VS =
    "#version 330 core\n"
    "uniform mat4 vp; uniform vec3 c; uniform float R, H, r0; out float v; out float edge; out float across; flat out int part;\n"
    "void main(){\n"
    "  int N = 64, id = gl_VertexID; vec4 e4 = inverse(vp)*vec4(0,0,1,0); vec3 eye = e4.xyz/e4.w;\n"
    "  vec3 p;\n"
    "  if (id < N*6) {                                  /* the cone: a quad a side */\n"
    "    int s = id/6, k = id%6; int ks[6] = int[6](0,1,2,0,2,3); int q = ks[k];\n"
    "    float a = 6.2831853*(float(s) + ((q==1||q==2) ? 1.0 : 0.0))/float(N); float up = q >= 2 ? 1.0 : 0.0;\n"
    "    vec2 dir = vec2(cos(a), sin(a)); float r = mix(R, r0, up);\n"
    "    p = vec3(c.x + dir.x*r, c.y + H*up, c.z + dir.y*r); v = up; part = 0; across = 0.0;\n"
    "    vec3 n = normalize(vec3(dir.x*H, R - r0, dir.y*H)); vec3 look = normalize(eye - p);\n"
    "    edge = abs(dot(n, look));                        /* face-on: the middle of the beam; edge-on: its rim */\n"
    "  } else {                                         /* a round face: the pool (then the lamp) */\n"
    "    int j = id - N*6, f = j/(N*3), s = (j%(N*3))/3, k = j%3;\n"
    "    float a = 6.2831853*(float(s) + (k==2 ? 1.0 : 0.0))/float(N);\n"
    "    float r = k == 0 ? 0.0 : (f == 0 ? R*1.08 : r0);\n"
    "    p = vec3(c.x + cos(a)*r, c.y + (f == 0 ? 0.015 : H), c.z + sin(a)*r);\n"
    "    across = k == 0 ? 0.0 : 1.0; v = float(f); edge = 1.0; part = 1 + f;\n"
    "  }\n"
    "  gl_Position = vp*vec4(p, 1.0); }\n";
static const char *SPOT_FS =
    "#version 330 core\n"
    "in float v; in float edge; in float across; flat in int part; uniform vec3 col; uniform float t; uniform int ink; out vec4 o;\n"
    "void main(){\n"
    "  float a;\n"
    "  if (part == 0) a = 0.30*smoothstep(0.0, 0.7, edge)*pow(1.0 - v, 1.3)*(0.6 + 0.4*smoothstep(1.0, 0.85, v)) + 0.10*smoothstep(0.93, 1.0, v);\n"
    "  else if (part == 1) a = 0.55*smoothstep(1.0, 0.82, across) * (0.75 + 0.25*smoothstep(0.9, 0.3, across));\n"
    "  else a = 1.2*smoothstep(1.0, 0.6, across);\n"
    "  a *= 0.93 + 0.07*sin(t*2.3);\n"
    "  o = ink == 1 ? vec4(mix(vec3(1.0), col, clamp(a, 0.0, 1.0)), 1.0) : vec4(col*a, a); }\n";
static GLuint spot_prog;
static GLint sp_vp, sp_c, sp_R, sp_H, sp_r0, sp_col, sp_t, sp_ink;

void render_spot(Mat4 vp, float x, float y, float z, float R, float H, const float rgb[3])
{
    if (!spot_prog) {
        spot_prog = gl_program_try(SPOT_VS, SPOT_FS, "the spotlight");
        if (!spot_prog) return;
        sp_vp = glGetUniformLocation(spot_prog, "vp"); sp_c = glGetUniformLocation(spot_prog, "c");
        sp_R = glGetUniformLocation(spot_prog, "R"); sp_H = glGetUniformLocation(spot_prog, "H");
        sp_r0 = glGetUniformLocation(spot_prog, "r0"); sp_col = glGetUniformLocation(spot_prog, "col");
        sp_t = glGetUniformLocation(spot_prog, "t"); sp_ink = glGetUniformLocation(spot_prog, "ink");
    }
    glUseProgram(spot_prog);
    glUniformMatrix4fv(sp_vp, 1, GL_FALSE, vp.m);
    glUniform3f(sp_c, x, y, z);
    glUniform1f(sp_R, R); glUniform1f(sp_H, H); glUniform1f(sp_r0, R * 0.14f);
    glUniform3fv(sp_col, 1, rgb);
    glUniform1f(sp_t, (float)(SDL_GetTicks() % 1000000) / 1000.0f);
    glUniform1i(sp_ink, look_ink_lines());
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);                       /* light: adds up, hides nothing */
    glEnable(GL_BLEND);
    blend_lines();
    glDisable(GL_CULL_FACE);
    glBindVertexArray(ray_vao);
    glDrawArrays(GL_TRIANGLES, 0, SPOT_N * 6 + 2 * SPOT_N * 3);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void render_rays(Mat4 vp, float x, float y, float z, float w, float d)
{
    glUseProgram(ray_prog);
    glUniformMatrix4fv(ru_vp, 1, GL_FALSE, vp.m);
    glUniform3f(ru_c, x, y, z);
    glUniform2f(ru_hs, w / 2, d / 2);
    glUniform1f(ru_t, (float)(SDL_GetTicks() % 1000000) / 1000.0f);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);                       /* light: adds up, hides nothing */
    glEnable(GL_BLEND);
    blend_lines();
    glDisable(GL_CULL_FACE);
    glBindVertexArray(ray_vao);
    glDrawArrays(GL_TRIANGLES, 0, 24);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

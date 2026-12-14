/* Atlas: drawing the landscape. Every block is one instance of a single cube,
 * so the whole scene is uploaded once and drawn in one call. */
#include "render.h"
#include "preview.h"
#include "symbol.h"
#include "thumb.h"
#include "look.h"
#include <SDL2/SDL.h>
#include <epoxy/gl.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static GLuint box_prog, pick_prog, line_prog, grid_prog, ray_prog, ray_vao;
static GLint ru_vp, ru_c, ru_hs, ru_t;
static GLuint cube_vbo, inst_vbo, box_vao, pick_vao, line_vao, line_vbo, grid_vao;
static GLuint pick_fbo, pick_col, pick_depth;
static int pick_w, pick_h;
static uint32_t nboxes, nlines, nbeams, ndbeams;
static GLuint layer_vbo, tiles, pic_prog, pic_vao, pic_tex;
static GLint pic_rect, pic_screen;
static int pic_w, pic_h;
static GLint bu_time, bu_vp, bu_eye, bu_hover, bu_focus, pu_vp, lu_vp, lu_eye, gu_vp, gu_eye, bu_fog, lu_fog, gu_fog, lu_col;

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
    "layout(location=5) in uint iid; uniform mat4 vp; flat out uint id;\n"
    "void main(){ id=iid; gl_Position = vp*vec4(ipos + p*isize, 1); }\n";
static const char *PICK_FS =
    "#version 330 core\n"
    "flat in uint id; out uint o; void main(){ o = id + 1u; }\n";

static const char *LINE_VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 p; uniform mat4 vp; out vec3 wpos;\n"
    "void main(){ wpos=p; gl_Position = vp*vec4(p,1); }\n";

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
    /* 36 vertices: position (x,z in -0.5..0.5, y in 0..1) and normal */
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
        }
}

static void instance_attribs(void)
{
    glBindBuffer(GL_ARRAY_BUFFER, inst_vbo);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Box), (void *)0);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(Box), (void *)12);
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Box), (void *)24);
    glVertexAttribIPointer(5, 1, GL_UNSIGNED_INT, sizeof(Box), (void *)28);
    glBindBuffer(GL_ARRAY_BUFFER, layer_vbo);
    glVertexAttribIPointer(6, 1, GL_SHORT, 2, (void *)0);
    for (int i = 2; i <= 6; i++) { glEnableVertexAttribArray(i); glVertexAttribDivisor(i, 1); }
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
    lu_col = glGetUniformLocation(line_prog, "col");
    gu_fog = glGetUniformLocation(grid_prog, "fogd");
}

void render_init(void)
{
    glow_init();
    render_look();
    pick_prog = gl_program(PICK_VS, PICK_FS);
    pu_vp = glGetUniformLocation(pick_prog, "vp");
    glGenVertexArrays(1, &ray_vao);

    float v[36 * 6];
    cube(v);
    glGenBuffers(1, &cube_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, cube_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STATIC_DRAW);
    glGenBuffers(1, &inst_vbo);
    glGenBuffers(1, &layer_vbo);
    glGenTextures(1, &tiles);

    GLuint vaos[2];
    glGenVertexArrays(2, vaos);
    box_vao = vaos[0]; pick_vao = vaos[1];
    for (int i = 0; i < 2; i++) {
        glBindVertexArray(vaos[i]);
        glBindBuffer(GL_ARRAY_BUFFER, cube_vbo);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void *)0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void *)12);
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        instance_attribs();
    }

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

void render_upload(const Scene *s)
{
    glBindBuffer(GL_ARRAY_BUFFER, inst_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)s->nboxes * (GLsizeiptr)sizeof(Box), s->boxes, GL_STATIC_DRAW);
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
    nlines = s->nlines;
    nbeams = s->nbeams;
    ndbeams = s->ndbeams;
}

static int desktop;                          /* on the wallpaper: no ground, nothing far away */
void render_desktop(int on) { desktop = on; }

void render_scene(Mat4 vp, const float eye[3], float dist, uint32_t hover, uint32_t focus, int w, int h)
{
    float fs = dist * 1.6f + 30, fr = dist * 5.0f + 150;
    if (desktop) { fs = 1e9f; fr = 1; }
    glViewport(0, 0, w, h);
    if (desktop) glClearColor(0, 0, 0, 0);          /* see-through: the wallpaper shows */
    else glClearColor(LF(LK_BACKGROUND)[0], LF(LK_BACKGROUND)[1], LF(LK_BACKGROUND)[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    if (desktop) goto boxes;

    glUseProgram(grid_prog);
    glUniformMatrix4fv(gu_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(gu_eye, 1, eye);
    glUniform2f(gu_fog, fs, fr);
    glBindVertexArray(grid_vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    glUseProgram(line_prog);
    glUniformMatrix4fv(lu_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(lu_eye, 1, eye);
    glUniform2f(lu_fog, fs, fr);
    glBindVertexArray(line_vao);
    glLineWidth(1.5f);
    glUniform3fv(lu_col, 1, LF(LK_ROAD));                /* the roads */
    glDrawArrays(GL_LINES, 0, (GLsizei)nlines);
    if (nbeams) {                                    /* up to the network, dashed */
        glUniform3fv(lu_col, 1, LF(LK_BEAM));
        glDrawArrays(GL_LINES, (GLint)nlines, (GLsizei)nbeams);
    }
    if (ndbeams) {                                   /* to places that are offline: faded */
        glUniform3fv(lu_col, 1, LF(LK_BEAM_OFFLINE));
        glDrawArrays(GL_LINES, (GLint)(nlines + nbeams), (GLsizei)ndbeams);
    }

boxes:
    glUseProgram(box_prog);
    glUniformMatrix4fv(bu_vp, 1, GL_FALSE, vp.m);
    glUniform3fv(bu_eye, 1, eye);
    glUniform2f(bu_fog, fs, fr);
    glUniform1ui(bu_hover, hover);
    glUniform1f(bu_time, (float)(SDL_GetTicks() % 1000000) / 1000.0f);
    glUniform1ui(bu_focus, focus);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tiles);
    glBindVertexArray(box_vao);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 36, (GLsizei)nboxes);
}

/* ---- previews ------------------------------------------------------------------ */

void render_layers(const int16_t *layer, uint32_t n)
{
    glBindBuffer(GL_ARRAY_BUFFER, layer_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n * sizeof *layer), layer, GL_STATIC_DRAW);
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
    glBindVertexArray(pick_vao);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 36, (GLsizei)nboxes);
    GLuint id = 0;
    glReadPixels(mx, h - 1 - my, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, &id);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return id ? id - 1 : NONE;
}

/* rays from the edges of the w by d top at (x, y, z): drawn after the scene */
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

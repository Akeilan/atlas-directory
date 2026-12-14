/* Atlas: drawing the landscape. Every block is one instance of a single cube,
 * so the whole scene is uploaded once and drawn in one call. */
#include "render.h"
#include "preview.h"
#include "symbol.h"
#include "thumb.h"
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

GLuint gl_program(const char *vs, const char *fs)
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
            fprintf(stderr, "atlas: shader error:\n%s\n", log);
            exit(1);
        }
        glAttachShader(p, s);
        glDeleteShader(s);
    }
    glLinkProgram(p);
    return p;
}

#define FOG "uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }\n"
#define BG "vec3(0.043, 0.031, 0.125)"

static const char *BOX_VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 p; layout(location=1) in vec3 nrm;\n"
    "layout(location=2) in vec3 ipos; layout(location=3) in vec3 isize; layout(location=4) in vec4 icol;\n"
    "layout(location=5) in uint iid; layout(location=6) in int ilayer;\n"
    "uniform mat4 vp; flat out int layer; out vec3 wpos; out vec3 lpos; out vec3 vn; out vec4 col; flat out uint id; out vec3 sz;\n"
    "void main(){ vec3 w = ipos + vec3(p.x*isize.x, p.y*isize.y, p.z*isize.z);\n"
    "  wpos=w; lpos=p+vec3(0.5,0.0,0.5); vn=nrm; col=icol; id=iid; layer=ilayer; sz=isize; gl_Position = vp*vec4(w,1); }\n";

#define STR_(x) #x
#define STR(x) STR_(x)

static const char *BOX_FS =
    "#version 330 core\n"
    "in vec3 wpos; in vec3 lpos; in vec3 vn; in vec4 col; flat in uint id; in vec3 sz; flat in int layer;\n"
    "uniform sampler2DArray tiles; uniform uint hover; uniform uint focus; uniform float t; out vec4 o;\n" FOG
    "void main(){\n"
    "  bool platform = col.a < 0.75;\n"
    "  vec3 a = abs(vn);\n"
    "  vec2 uv = a.x > 0.5 ? lpos.zy*sz.zy : a.y > 0.5 ? lpos.xz*sz.xz : lpos.xy*sz.xy;\n"
    "  vec2 ext = a.x > 0.5 ? sz.zy : a.y > 0.5 ? sz.xz : sz.xy;\n"
    "  vec2 e2 = min(uv, ext-uv); float edge = min(e2.x, e2.y);\n"
    "  float px = fwidth(edge);\n"
    "  float line = 1.0 - smoothstep(0.02, 0.02 + 1.5*px, edge);\n"
    "  float glow = exp(-edge*6.0)*0.35;\n"
    "  float light = 0.45 + 0.55*max(dot(vn, normalize(vec3(0.4,1.0,0.6))), 0.0);\n"
    "  vec3 body = platform ? vec3(0.16,0.12,0.38)*light : col.rgb*0.42*light;\n"
    "  vec3 c = body + col.rgb*(line*1.1 + glow);\n"
    "  vec3 pic = texture(tiles, vec3(lpos.xz, float(max(layer, 0)))).rgb;\n"
    "  bool symbol = layer >= " STR(PREVIEWS) ";\n"
    "  if (symbol && vn.y > 0.5) c = mix(c*0.75, mix(col.rgb, vec3(1.0), 0.45), pic.g);\n"
    "  else if (layer >= 0 && vn.y > 0.5) c = mix(pic, min(col.rgb*1.1, vec3(1.0)), line);\n"
    "  float a255 = col.a*255.0;\n"
    "  if (abs(a255-254.0) < 0.5 || abs(a255-127.0) < 0.5)\n"
    "    c = mix(c, vec3(1.0,0.31,0.85), 0.45) + vec3(1.0,0.31,0.85)*(line*1.4 + glow);\n"
    "  bool chosen = abs(a255-254.0) < 0.5 || abs(a255-127.0) < 0.5;\n"
    "  if (id == hover && chosen) c = mix(c, vec3(1.0), 0.12 + 0.6*line);\n"
    "  else if (id == hover && layer >= 0 && !symbol && vn.y > 0.5) c = mix(c*1.1, vec3(1.0), smoothstep(0.35, 1.0, max(line, glow*2.5)));\n"
    "  else if (id == hover) c = mix(c, vec3(1.0), 0.35) + col.rgb*0.3;\n"
    "  if (id == focus && platform) c += vec3(0.08,0.06,0.18);\n"
    "  if (abs(a255-253.0) < 0.5) {                     /* a file about to be saved: glowing, pulsing */\n"
    "    float p = 0.6 + 0.4*sin(t*3.2);\n"
    "    c = mix(vec3(0.35,1.0,0.8), vec3(1.0), line) * (0.55 + 0.6*p) + vec3(0.35,1.0,0.8)*glow*2.0*p; }\n"
    "  if (abs(a255-251.0) < 0.5)                         /* a drive's island: dark ground, a faint rim */\n"
    "    c = vec3(0.07,0.055,0.19)*light + col.rgb*(line*0.55 + glow*0.35) + (id == hover ? vec3(0.03,0.03,0.08) : vec3(0.0));\n"
    "  if (abs(a255-250.0) < 0.5) c = col.rgb*0.18*light + col.rgb*line*0.5;   /* a gauge's empty track */\n"
    "  if (abs(a255-252.0) < 0.5) {                     /* a base not mounted: dashed outline, see-through */\n"
    "    float dash = step(0.45, fract((uv.x + uv.y)*1.4));\n"
    "    float l = line*dash;\n"
    "    if (l < 0.15) discard; c = col.rgb*(0.8 + 0.6*l);\n"
    "    if (id == hover) c = c*1.5 + vec3(0.04,0.04,0.1); }\n"
    "  o = vec4(mix(c, " BG ", fog(wpos)), 1.0); }\n";

/* Light rays fanning up and out from the edges of the square where a file is
 * about to be saved: four sheets, made from the vertex number alone. */
static const char *RAY_VS =
    "#version 330 core\n"
    "uniform mat4 vp; uniform vec3 c; uniform vec2 hs; out vec2 uv;\n"
    "void main(){\n"
    "  int e = gl_VertexID / 6, k = gl_VertexID % 6;\n"
    "  int ks[6] = int[6](0,1,2,0,2,3); int q = ks[k];\n"
    "  float u = (q == 1 || q == 2) ? 1.0 : 0.0, v = (q >= 2) ? 1.0 : 0.0;\n"
    "  vec2 dirs[4] = vec2[4](vec2(0,1), vec2(1,0), vec2(0,-1), vec2(-1,0));\n"
    "  vec2 out_ = dirs[e], along = vec2(-out_.y, out_.x);\n"
    "  float ho = dot(abs(out_), hs), ha = dot(abs(along), hs);   /* half its depth or width */\n"
    "  float H = 1.2, spread = H*0.55;               /* the same for every file, big or small */\n"
    "  vec2 xz = c.xz + out_*ho + along*ha*(u*2.0-1.0)*(1.0 + v*0.35) + out_*spread*v;\n"
    "  uv = vec2(u + float(e), v);\n"
    "  gl_Position = vp*vec4(xz.x, c.y + H*v, xz.y, 1.0); }\n";

static const char *RAY_FS =
    "#version 330 core\n"
    "in vec2 uv; uniform float t; out vec4 o;\n"
    "float h(float n){ return fract(sin(n*127.1)*43758.5453); }\n"
    "void main(){\n"
    "  float x = uv.x*9.0, i = floor(x), f = fract(x);\n"
    "  float w = 0.22 + 0.3*h(i), flick = 0.55 + 0.45*sin(t*(2.0 + 2.0*h(i+7.0)) + h(i+3.0)*6.28);\n"
    "  float ray = smoothstep(w, 0.0, abs(f-0.5)) * flick;\n"
    "  float edgefade = smoothstep(0.0, 0.08, fract(uv.x)) * smoothstep(1.0, 0.92, fract(uv.x));\n"
    "  float fade = pow(1.0 - uv.y, 1.6) * edgefade;\n"
    "  float pulse = 0.7 + 0.3*sin(t*3.2);\n"
    "  float a = fade * (0.22 + 1.1*ray) * pulse;\n"
    "  o = vec4(vec3(0.35,1.0,0.8)*a, a); }\n";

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
static const char *LINE_FS =
    "#version 330 core\n"
    "in vec3 wpos; out vec4 o;\n" FOG
    "uniform vec3 col;\n"
    "void main(){ o = vec4(mix(col, " BG ", fog(wpos)), 1.0); }\n";

static const char *GRID_VS =
    "#version 330 core\n"
    "layout(location=0) in vec2 p; uniform mat4 vp; uniform vec3 eye; out vec3 wpos;\n"
    "void main(){ wpos = vec3(p.x*2000.0 + eye.x, -0.02, p.y*2000.0 + eye.z); gl_Position = vp*vec4(wpos,1); }\n";
static const char *GRID_FS =
    "#version 330 core\n"
    "in vec3 wpos; out vec4 o;\n" FOG
    "void main(){ vec2 g = wpos.xz/4.0; vec2 d = abs(fract(g-0.5)-0.5)/fwidth(g);\n"
    "  float l = 1.0 - min(min(d.x,d.y), 1.0);\n"
    "  vec3 c = " BG " + vec3(0.12,0.10,0.35)*l;\n"
    "  o = vec4(mix(c, " BG ", fog(wpos)), 1.0); }\n";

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
static const char *GLOW_FS =
    "#version 330 core\n"
    "in float a; uniform vec3 col; uniform float alpha; out vec4 o;\n"
    "void main() { float f = 1.0 - abs(a); float v = f * f * 0.55 + smoothstep(0.55, 0.95, f) * 0.9;\n"
    "  vec3 c = mix(col, vec3(1.0), smoothstep(0.8, 1.0, f) * 0.5) * v * alpha;\n"
    "  o = vec4(c, max(c.r, max(c.g, c.b))); }\n";
static GLuint glow_prog, glow_vao, glow_vbo;
static GLint gu_col, gu_alpha;

static void glow_init(void)
{
    glow_prog = gl_program(GLOW_VS, GLOW_FS);
    gu_col = glGetUniformLocation(glow_prog, "col");
    gu_alpha = glGetUniformLocation(glow_prog, "alpha");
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
    glBlendFunc(GL_ONE, GL_ONE);                 /* light adds up */
    glDisable(GL_CULL_FACE);
    glBindVertexArray(glow_vao);
    glBindBuffer(GL_ARRAY_BUFFER, glow_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * 5 * sizeof(float)), v, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, nv);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void render_init(void)
{
    glow_init();
    box_prog = gl_program(BOX_VS, BOX_FS);
    pick_prog = gl_program(PICK_VS, PICK_FS);
    line_prog = gl_program(LINE_VS, LINE_FS);
    grid_prog = gl_program(GRID_VS, GRID_FS);
    ray_prog = gl_program(RAY_VS, RAY_FS);
    ru_vp = glGetUniformLocation(ray_prog, "vp");
    ru_c = glGetUniformLocation(ray_prog, "c");
    ru_hs = glGetUniformLocation(ray_prog, "hs");
    ru_t = glGetUniformLocation(ray_prog, "t");
    glGenVertexArrays(1, &ray_vao);
    bu_vp = glGetUniformLocation(box_prog, "vp");
    bu_eye = glGetUniformLocation(box_prog, "eye");
    bu_hover = glGetUniformLocation(box_prog, "hover");
    bu_time = glGetUniformLocation(box_prog, "t");
    bu_focus = glGetUniformLocation(box_prog, "focus");
    pu_vp = glGetUniformLocation(pick_prog, "vp");
    lu_vp = glGetUniformLocation(line_prog, "vp");
    lu_eye = glGetUniformLocation(line_prog, "eye");
    gu_vp = glGetUniformLocation(grid_prog, "vp");
    gu_eye = glGetUniformLocation(grid_prog, "eye");
    bu_fog = glGetUniformLocation(box_prog, "fogd");
    lu_fog = glGetUniformLocation(line_prog, "fogd");
    lu_col = glGetUniformLocation(line_prog, "col");
    gu_fog = glGetUniformLocation(grid_prog, "fogd");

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
    else glClearColor(0.043f, 0.031f, 0.125f, 1);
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
    glUniform3f(lu_col, 1.0f, 0.31f, 0.85f);         /* the roads: neon pink */
    glDrawArrays(GL_LINES, 0, (GLsizei)nlines);
    if (nbeams) {                                    /* up to the network: neon blue, dashed */
        glUniform3f(lu_col, 0.31f, 0.89f, 1.0f);
        glDrawArrays(GL_LINES, (GLint)nlines, (GLsizei)nbeams);
    }
    if (ndbeams) {                                   /* to places that are offline: faded */
        glUniform3f(lu_col, 0.16f, 0.32f, 0.42f);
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
    glBlendFunc(GL_ONE, GL_ONE);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(ray_vao);
    glDrawArrays(GL_TRIANGLES, 0, 24);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

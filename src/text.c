#define _GNU_SOURCE
/* Atlas: on-screen text (FreeType glyphs cached in one texture, drawn in one batch). */
#include <math.h>
#include "text.h"
#include "look.h"
#include <epoxy/gl.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ATLAS 1024
#define SLOTS 8192

typedef struct { uint32_t key; int16_t x, y, w, h, left, top, adv; } Glyph;
typedef struct { float x, y, u, v; uint8_t r, g, b, a; } Vert;

static FT_Library ft;
static FT_Face face;
static Glyph cache[SLOTS];
static int shelf_x, shelf_y, shelf_h;
static GLuint tex, prog, vao, vbo;
static GLint u_screen;
static Vert *verts;
static size_t nverts, cap;

static const char *VS =
    "#version 330 core\n"
    "layout(location=0) in vec2 p; layout(location=1) in vec2 uv; layout(location=2) in vec4 c;\n"
    "uniform vec2 screen; out vec2 vuv; out vec4 vc;\n"
    "void main(){ vuv=uv; vc=c; gl_Position=vec4(p.x/screen.x*2.0-1.0, 1.0-p.y/screen.y*2.0, 0, 1); }\n";
static const char *FS =
    "#version 330 core\n"
    "in vec2 vuv; in vec4 vc; uniform sampler2D atlas; out vec4 o;\n"
    "void main(){ o = vec4(vc.rgb, vc.a * texture(atlas, vuv).r); }\n";

GLuint gl_program(const char *vs, const char *fs);

/* the look's font: a file of its own, or a fontconfig name */
static char *find_font(void)
{
    const char *want = look_font();
    if (want[0] == '/') return strdup(want);
    FcInit();
    FcPattern *p = FcNameParse((const FcChar8 *)want);
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, p, &res);
    char *path = NULL;
    FcChar8 *file;
    if (m && FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch) path = strdup((char *)file);
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(p);
    return path;
}

/* the glyph texture, empty but for the white texel panels use */
static void blank(void)
{
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    uint8_t *zero = calloc(ATLAS, ATLAS);
    zero[0] = zero[1] = zero[ATLAS] = zero[ATLAS + 1] = 255;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, ATLAS, ATLAS, 0, GL_RED, GL_UNSIGNED_BYTE, zero);
    free(zero);
}

static void clear_cache(void)
{
    memset(cache, 0, sizeof cache);
    shelf_x = 2; shelf_y = 0; shelf_h = 2;      /* texel (0,0)-(1,1) stays white for panels */
}

int text_init(void)
{
    char *path = find_font();
    if (!path || FT_Init_FreeType(&ft) || FT_New_Face(ft, path, 0, &face)) {
        fprintf(stderr, "atlas: no usable font found\n");
        return -1;
    }
    free(path);
    glGenTextures(1, &tex);
    blank();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    clear_cache();
    prog = gl_program(VS, FS);
    u_screen = glGetUniformLocation(prog, "screen");
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vert), (void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vert), (void *)8);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vert), (void *)16);
    for (int i = 0; i < 3; i++) glEnableVertexAttribArray(i);
    return 0;
}

/* the look changed: its font from now on (the old one stays if the new one won't load) */
void text_look(void)
{
    char *path = find_font();
    FT_Face f;
    if (!path || FT_New_Face(ft, path, 0, &f)) {
        fprintf(stderr, "atlas: couldn't load the look's font %s\n", path ? path : look_font());
        free(path);
        return;
    }
    free(path);
    FT_Done_Face(face);
    face = f;
    blank();                                   /* nothing of the old font's left between the new glyphs */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    clear_cache();
}

static const Glyph *glyph(uint32_t cp, int px)
{
    uint32_t key = (cp << 6) | (uint32_t)(px & 63);
    uint32_t h = (key * 2654435761u) & (SLOTS - 1);
    for (int probe = 0; probe < 64; probe++, h = (h + 1) & (SLOTS - 1)) {
        if (cache[h].key == key) return &cache[h];
        if (cache[h].key == 0) break;
    }
    if (cache[h].key) { clear_cache(); h = (key * 2654435761u) & (SLOTS - 1); }
    FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px);
    FT_UInt gi = FT_Get_Char_Index(face, cp);
    if (!gi) gi = FT_Get_Char_Index(face, '?');
    if (FT_Load_Glyph(face, gi, FT_LOAD_RENDER)) return NULL;
    FT_Bitmap *b = &face->glyph->bitmap;
    if (shelf_x + (int)b->width + 1 > ATLAS) { shelf_x = 0; shelf_y += shelf_h + 1; shelf_h = 0; }
    if (shelf_y + (int)b->rows + 1 > ATLAS) {      /* atlas full: start over */
        clear_cache();
        return glyph(cp, px);
    }
    Glyph *g = &cache[h];
    g->key = key;
    g->x = (int16_t)shelf_x; g->y = (int16_t)shelf_y;
    g->w = (int16_t)b->width; g->h = (int16_t)b->rows;
    g->left = (int16_t)face->glyph->bitmap_left;
    g->top = (int16_t)face->glyph->bitmap_top;
    g->adv = (int16_t)(face->glyph->advance.x >> 6);
    if (b->width && b->rows) {
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, b->pitch);
        glTexSubImage2D(GL_TEXTURE_2D, 0, shelf_x, shelf_y, (GLsizei)b->width, (GLsizei)b->rows,
                        GL_RED, GL_UNSIGNED_BYTE, b->buffer);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }
    shelf_x += (int)b->width + 1;
    if ((int)b->rows > shelf_h) shelf_h = (int)b->rows;
    return g;
}

static uint32_t utf8_next(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p++;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (extra) c &= 0x3F >> extra;
    while (extra-- && (*p & 0xC0) == 0x80) c = (c << 6) | (*p++ & 0x3F);
    *s = (const char *)p;
    return c;
}

static int turned;
static float turn_ox, turn_oy, turn_c = 1, turn_s;

void text_turn(float ox, float oy, float rad)
{
    turned = rad != 0;
    turn_ox = ox; turn_oy = oy; turn_c = cosf(rad); turn_s = sinf(rad);
}

static void turn(Vert *v)
{
    if (!turned) return;
    float dx = v->x - turn_ox, dy = v->y - turn_oy;
    v->x = turn_ox + dx * turn_c - dy * turn_s;
    v->y = turn_oy + dx * turn_s + dy * turn_c;
}

static void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const uint8_t c[4])
{
    if (nverts + 6 > cap) { cap = cap ? cap * 2 : 8192; verts = realloc(verts, cap * sizeof *verts); }
    Vert a = {x0, y0, u0, v0, c[0], c[1], c[2], c[3]}, b = {x1, y0, u1, v0, c[0], c[1], c[2], c[3]};
    Vert d = {x0, y1, u0, v1, c[0], c[1], c[2], c[3]}, e = {x1, y1, u1, v1, c[0], c[1], c[2], c[3]};
    turn(&a); turn(&b); turn(&d); turn(&e);
    verts[nverts++] = a; verts[nverts++] = b; verts[nverts++] = e;
    verts[nverts++] = a; verts[nverts++] = e; verts[nverts++] = d;
}

void text_rect(float x, float y, float w, float h, const uint8_t rgba[4])
{
    float t = 1.0f / ATLAS;
    quad(x, y, x + w, y + h, 0.5f * t, 0.5f * t, 1.5f * t, 1.5f * t, rgba);
}

float text_width(int px, const char *s)
{
    float w = 0;
    while (*s) { const Glyph *g = glyph(utf8_next(&s), px); if (g) w += g->adv; }
    return w;
}

float text_draw(float x, float y, int px, const char *s, const uint8_t rgba[4])
{
    float t = 1.0f / ATLAS;
    while (*s) {
        const Glyph *g = glyph(utf8_next(&s), px);
        if (!g) continue;
        if (g->w) {
            float gx = x + g->left, gy = y - g->top;
            quad(gx, gy, gx + g->w, gy + g->h, g->x * t, g->y * t, (g->x + g->w) * t, (g->y + g->h) * t, rgba);
        }
        x += g->adv;
    }
    return x;
}

/* what's queued so far, and the box round what was queued since then (0: nothing) */
size_t text_queued(void) { return nverts; }

int text_bounds(size_t from, float b[4])
{
    if (from >= nverts) return 0;
    b[0] = b[2] = verts[from].x; b[1] = b[3] = verts[from].y;
    for (size_t k = from + 1; k < nverts; k++) {
        if (verts[k].x < b[0]) b[0] = verts[k].x;
        if (verts[k].x > b[2]) b[2] = verts[k].x;
        if (verts[k].y < b[1]) b[1] = verts[k].y;
        if (verts[k].y > b[3]) b[3] = verts[k].y;
    }
    return 1;
}

void text_flush(int w, int h)
{
    if (!nverts) return;
    glUseProgram(prog);
    glUniform2f(u_screen, (float)w, (float)h);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nverts * sizeof *verts), verts, GL_STREAM_DRAW);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   /* see-through windows add up right too */
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)nverts);
    nverts = 0;
}

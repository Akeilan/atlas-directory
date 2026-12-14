#define _GNU_SOURCE
/* Atlas: the file type symbols on the roofs.
 *
 * A shape for the kind of file, with its extension below. Drawn once per type, in
 * white on black: the block's own colour is added on the graphics card. */
#include "symbol.h"
#include "preview.h"
#include "render.h"
#include "thumb.h"
#include "look.h"
#include <cairo.h>
#include <librsvg/rsvg.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { S_FILE, S_TEXT, S_CODE, S_SHELL, S_DATA, S_TABLE, S_SLIDES, S_BOOK, S_FONT, S_PICTURE, S_VIDEO,
       S_MUSIC, S_ARCHIVE, S_DISC, S_PROGRAM, S_LINK, S_EJECT, S_LOCK, S_RO, S_BIN,
       S_COMPUTER, S_HOME, S_NETWORK, S_DRIVE, S_BINFULL, S_COUNT };

/* what a look's own svg for each is called (looks/<name>/symbols/<this>.svg) */
static const char *const SHAPE_NAME[S_COUNT] = {
    "file", "text", "code", "shell", "data", "table", "slides", "book", "font", "picture", "video",
    "music", "archive", "disc", "program", "link", "eject", "lock", "readonly", "bin",
    "computer", "home", "network", "drive", "binfull",
};

static struct { int shape; char ext[12]; } made[SYMBOLS];
static int nmade = 0;

static int shape_for(const Node *n, const char *ext)
{
    static const struct { const char *ext; int shape; } special[] = {
        {"sh",S_SHELL},{"bash",S_SHELL},{"zsh",S_SHELL},{"fish",S_SHELL},{"bat",S_SHELL},{"ps1",S_SHELL},
        {"json",S_DATA},{"yaml",S_DATA},{"yml",S_DATA},{"toml",S_DATA},{"ini",S_DATA},{"conf",S_DATA},
        {"cfg",S_DATA},{"xml",S_DATA},{"desktop",S_DATA},{"service",S_DATA},
        {"xls",S_TABLE},{"xlsx",S_TABLE},{"ods",S_TABLE},{"csv",S_TABLE},{"tsv",S_TABLE},
        {"ppt",S_SLIDES},{"pptx",S_SLIDES},{"odp",S_SLIDES},{"epub",S_BOOK},{"mobi",S_BOOK},
        {"ttf",S_FONT},{"otf",S_FONT},{"woff",S_FONT},{"woff2",S_FONT},
        {"iso",S_DISC},{"img",S_DISC},{"qcow2",S_DISC},{"vdi",S_DISC},
    };
    if (n->kind == K_LINK) return S_LINK;
    for (size_t k = 0; k < sizeof special / sizeof *special; k++)
        if (!strcasecmp(ext, special[k].ext)) return special[k].shape;
    switch (n->cat) {
    case C_IMAGE:   return S_PICTURE;
    case C_VIDEO:   return S_VIDEO;
    case C_AUDIO:   return S_MUSIC;
    case C_DOC:     return S_TEXT;
    case C_CODE:    return S_CODE;
    case C_ARCHIVE: return S_ARCHIVE;
    case C_EXEC:    return S_PROGRAM;
    default:        return S_FILE;
    }
}

/* ---- the shapes, in a box 100 wide and high ---------------------------------------- */

static void line(cairo_t *c, double x0, double y0, double x1, double y1)
{
    cairo_move_to(c, x0, y0); cairo_line_to(c, x1, y1); cairo_stroke(c);
}

static void path(cairo_t *c, const double *p, int n, int close)
{
    for (int i = 0; i < n; i++) cairo_line_to(c, p[i * 2], p[i * 2 + 1]);
    if (close) cairo_close_path(c);
    cairo_stroke(c);
}
#define PATH(close, ...) do { const double p_[] = {__VA_ARGS__}; path(c, p_, (int)(sizeof p_ / sizeof *p_ / 2), close); } while (0)

static void box(cairo_t *c, double x, double y, double w, double h) { cairo_rectangle(c, x, y, w, h); cairo_stroke(c); }
static void ring(cairo_t *c, double x, double y, double r) { cairo_arc(c, x, y, r, 0, 2 * M_PI); cairo_stroke(c); }
static void dot(cairo_t *c, double x, double y, double r) { cairo_arc(c, x, y, r, 0, 2 * M_PI); cairo_fill(c); }

static void sheet(cairo_t *c)
{
    PATH(1, 18, 6, 60, 6, 82, 28, 82, 94, 18, 94);
    PATH(0, 60, 6, 60, 28, 82, 28);
}

static void words(cairo_t *c, const char *s, double size, double cx, double cy)
{
    cairo_text_extents_t e;
    int bold;
    const char *family = look_symbol_font(&bold);
    cairo_select_font_face(c, family, CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(c, size);
    cairo_text_extents(c, s, &e);
    cairo_move_to(c, cx - e.width / 2 - e.x_bearing, cy - e.height / 2 - e.y_bearing);
    cairo_show_text(c, s);
}

static void shape(cairo_t *c, int s)
{
    switch (s) {
    case S_FILE: sheet(c); break;
    case S_TEXT:
        sheet(c);
        line(c, 32, 46, 68, 46); line(c, 32, 61, 68, 61); line(c, 32, 76, 56, 76);
        break;
    case S_CODE:
        PATH(0, 30, 24, 4, 50, 30, 76);
        PATH(0, 70, 24, 96, 50, 70, 76);
        line(c, 58, 16, 42, 84);
        break;
    case S_SHELL:
        box(c, 4, 12, 92, 76);
        PATH(0, 20, 34, 38, 50, 20, 66);
        line(c, 48, 68, 74, 68);
        break;
    case S_DATA:
        for (int k = 0; k < 2; k++) {                  /* a pair of braces */
            double m = k ? -1 : 1, x = k ? 100 : 0;
            cairo_move_to(c, x + m * 36, 10);
            cairo_curve_to(c, x + m * 12, 10, x + m * 34, 50, x + m * 8, 50);
            cairo_curve_to(c, x + m * 34, 50, x + m * 12, 90, x + m * 36, 90);
            cairo_stroke(c);
        }
        dot(c, 50, 32, 6); dot(c, 50, 68, 6);
        break;
    case S_TABLE:
        box(c, 6, 12, 88, 76);
        line(c, 6, 37, 94, 37); line(c, 6, 62, 94, 62); line(c, 36, 12, 36, 88); line(c, 65, 12, 65, 88);
        break;
    case S_SLIDES:
        box(c, 6, 10, 88, 58);
        PATH(0, 26, 54, 42, 38, 54, 48, 74, 26);
        line(c, 50, 68, 34, 94); line(c, 50, 68, 66, 94);
        break;
    case S_BOOK:
        PATH(1, 50, 22, 94, 12, 94, 78, 50, 90, 6, 78, 6, 12);
        line(c, 50, 22, 50, 90);
        break;
    case S_FONT: words(c, "Aa", 76, 50, 50); break;
    case S_PICTURE:
        box(c, 5, 12, 90, 76);
        dot(c, 30, 34, 8);
        PATH(0, 10, 82, 38, 52, 54, 68, 70, 44, 90, 72);
        break;
    case S_VIDEO:
        box(c, 5, 14, 90, 72);
        cairo_move_to(c, 40, 32); cairo_line_to(c, 68, 50); cairo_line_to(c, 40, 68);
        cairo_close_path(c); cairo_fill(c);
        break;
    case S_MUSIC:
        dot(c, 26, 78, 13); dot(c, 76, 68, 13);
        PATH(0, 36, 78, 36, 20, 86, 10, 86, 68);
        line(c, 36, 34, 86, 24);
        break;
    case S_ARCHIVE:
        box(c, 6, 10, 88, 24);
        PATH(0, 13, 34, 13, 92, 87, 92, 87, 34);
        line(c, 38, 52, 62, 52);
        break;
    case S_DISC: ring(c, 50, 50, 44); ring(c, 50, 50, 13); break;
    case S_PROGRAM:
        ring(c, 50, 50, 15);
        ring(c, 50, 50, 31);
        for (int k = 0; k < 8; k++) {
            double a = k * M_PI / 4, x = cos(a), y = sin(a);
            line(c, 50 + x * 33, 50 + y * 33, 50 + x * 45, 50 + y * 45);
        }
        break;
    case S_LINK:
        PATH(0, 48, 18, 10, 18, 10, 90, 82, 90, 82, 54);
        line(c, 42, 58, 88, 12);
        PATH(0, 60, 10, 90, 10, 90, 40);
        break;
    case S_EJECT:                                    /* drives: safe to pull out */
        cairo_move_to(c, 50, 14); cairo_line_to(c, 90, 58); cairo_line_to(c, 10, 58);
        cairo_close_path(c); cairo_fill(c);
        cairo_rectangle(c, 10, 70, 80, 16); cairo_fill(c);
        break;
    case S_LOCK:                                     /* needs a password */
        cairo_arc(c, 50, 42, 22, M_PI, 0); cairo_stroke(c);
        line(c, 28, 42, 28, 48); line(c, 72, 42, 72, 48);
        cairo_rectangle(c, 14, 48, 72, 44); cairo_fill(c);
        cairo_set_source_rgb(c, 0, 0, 0);
        dot(c, 50, 66, 7); cairo_rectangle(c, 47, 66, 6, 16); cairo_fill(c);
        cairo_set_source_rgb(c, 1, 1, 1);
        break;
    case S_RO:                                       /* read-only: a pencil, crossed out */
        PATH(1, 18, 84, 24, 62, 64, 22, 80, 38, 40, 78);
        line(c, 56, 30, 72, 46);
        line(c, 12, 12, 88, 88);
        break;
    case S_BIN:                                      /* the Trash: a bin with a lid */
        line(c, 12, 24, 88, 24);
        PATH(0, 38, 24, 40, 12, 60, 12, 62, 24);
        PATH(1, 20, 34, 80, 34, 74, 92, 26, 92);
        line(c, 38, 46, 40, 80); line(c, 50, 46, 50, 80); line(c, 62, 46, 60, 80);
        break;
    case S_BINFULL:                                  /* the Trash with things in it: the lid off, paper over the top */
        PATH(1, 20, 40, 80, 40, 74, 94, 26, 94);
        line(c, 38, 52, 40, 84); line(c, 50, 52, 50, 84); line(c, 62, 52, 60, 84);
        PATH(1, 26, 40, 30, 18, 50, 24, 46, 40);
        PATH(1, 50, 40, 58, 10, 78, 16, 70, 40);
        line(c, 12, 30, 34, 4);
        break;
    case S_COMPUTER:                                 /* the desktop's Computer: a screen on a stand */
        box(c, 6, 10, 88, 60);
        line(c, 50, 70, 50, 84);
        line(c, 26, 90, 74, 90);
        break;
    case S_HOME:                                     /* your home folder: a house */
        PATH(0, 6, 48, 50, 10, 94, 48);
        PATH(0, 18, 38, 18, 92, 82, 92, 82, 38);
        PATH(0, 40, 92, 40, 64, 60, 64, 60, 92);
        break;
    case S_NETWORK:                                  /* other computers: three linked together */
        box(c, 36, 6, 28, 22);
        box(c, 4, 70, 28, 22); box(c, 68, 70, 28, 22);
        PATH(0, 50, 28, 50, 48);
        PATH(0, 18, 70, 18, 48, 82, 48, 82, 70);
        break;
    case S_DRIVE:                                    /* a drive: a box with its light */
        box(c, 6, 28, 88, 44);
        line(c, 6, 56, 94, 56);
        dot(c, 80, 64, 5);
        line(c, 16, 64, 48, 64);
        break;
    }
}

/* the look's own drawing of a shape: an svg, fitted into the same 100 x 100 */
static int own_shape(cairo_t *c, int s)
{
    char *path = look_symbol(SHAPE_NAME[s]);
    if (!path) return 0;
    GError *err = NULL;
    RsvgHandle *h = rsvg_handle_new_from_file(path, &err);
    int ok = 0;
    if (h) {
        RsvgRectangle box = {0, 0, 100, 100};
        ok = rsvg_handle_render_document(h, c, &box, &err);
        g_object_unref(h);
    }
    if (!ok) fprintf(stderr, "atlas: symbol %s: %s\n", path, err ? err->message : "couldn't draw it");
    if (err) g_error_free(err);
    g_free(path);
    return ok;
}

static void draw(int layer, int s, const char *ext)
{
    cairo_surface_t *f = cairo_image_surface_create(CAIRO_FORMAT_RGB24, TILE, TILE);
    cairo_t *c = cairo_create(f);
    cairo_set_source_rgb(c, 1, 1, 1);
    cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
    double size = ext[0] ? 118 : 156, top = ext[0] ? 30 : 50;
    cairo_save(c);
    cairo_translate(c, (TILE - size) / 2, top);
    cairo_scale(c, size / 100, size / 100);
    cairo_set_line_width(c, ext[0] ? 8.5 : 7.5);
    if (!own_shape(c, s)) shape(c, s);
    cairo_restore(c);
    if (ext[0]) {
        cairo_text_extents_t e;
        int bold;
        const char *family = look_symbol_font(&bold);
        cairo_select_font_face(c, family, CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(c, 66);
        cairo_text_extents(c, ext, &e);
        words(c, ext, e.width > 208 ? 66 * 208 / e.width : 66, TILE / 2, 196);
    }
    cairo_destroy(c);
    cairo_surface_flush(f);
    const uint8_t *px = cairo_image_surface_get_data(f);
    int stride = cairo_image_surface_get_stride(f);
    uint8_t *rgb = malloc(TILE * TILE * 3);
    for (int y = 0; y < TILE; y++)
        for (int x = 0; x < TILE; x++) memset(rgb + (y * TILE + x) * 3, px[y * stride + x * 4], 3);
    uint16_t *lv = thumb_tile_levels(rgb);
    render_tile(layer, lv);
    free(lv);
    free(rgb);
    cairo_surface_destroy(f);
}

static int add(int s, const char *ext)
{
    made[nmade].shape = s;
    snprintf(made[nmade].ext, sizeof made[nmade].ext, "%s", ext);
    draw(PREVIEWS + nmade, s, ext);
    return nmade++;
}

/* the look changed: every symbol drawn again, in the same places */
void symbol_look(void)
{
    for (int k = 0; k < nmade; k++) draw(PREVIEWS + k, made[k].shape, made[k].ext);
}

/* 0: eject, 1: lock, 2: read-only, 3: the Trash; the desktop's: 4 computer, 5 home,
 * 6 network, 7 a drive, 8 the Trash with things in it, 9 a disc */
int symbol_mark(int which)
{
    if (!nmade) for (int s = 0; s < S_COUNT; s++) add(s, "");
    if (which == 9) return S_DISC;
    return S_EJECT + (which < 0 || which > 8 ? 0 : which);
}

int symbol_for(const Tree *t, uint32_t i)
{
    if (!nmade) for (int s = 0; s < S_COUNT; s++) add(s, "");      /* each shape without an extension */
    const Node *n = &t->n[i];
    const char *name = tree_name(t, i), *d = strrchr(name, '.');
    char ext[9] = "";
    if (d && d != name && d[1] && strlen(d + 1) <= 8) {
        int letters = 0, ok = 1;
        for (int k = 0; d[k + 1]; k++) {
            unsigned char ch = (unsigned char)d[k + 1];
            if (ch >= 0x80 || !isalnum(ch)) ok = 0;
            if (ch < 0x80 && isalpha(ch)) letters = 1;
            ext[k] = (char)toupper(ch); ext[k + 1] = 0;
        }
        if (!ok || !letters) ext[0] = 0;                            /* "libc.so.6", "notes.2024-03" */
    }
    int s = shape_for(n, ext);
    if (!ext[0]) return s;
    for (int k = S_COUNT; k < nmade; k++) if (made[k].shape == s && !strcmp(made[k].ext, ext)) return k;
    /* unusual extensions can't use up all the room: some is kept for the usual ones */
    return nmade < (n->cat == C_OTHER ? SYMBOLS - 32 : SYMBOLS) ? add(s, ext) : s;
}

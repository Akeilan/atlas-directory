#define _GNU_SOURCE
/* Atlas: looks. A look is a folder: look.ini, and optionally shaders/, symbols/
 * and a font. Solar is built in (from looks/solar, at build time); a look only
 * says what it changes, the rest comes from Solar. */
#include "look.h"
#include "look_builtin.h"
#include <glib.h>
#include <fontconfig/fontconfig.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LookColour look_colour[LK_COUNT];

static const struct { const char *group, *key; } KEYS[LK_COUNT] = {
    [LK_FOLDER] = {"files", "folder"}, [LK_IMAGE] = {"files", "image"}, [LK_VIDEO] = {"files", "video"},
    [LK_AUDIO] = {"files", "audio"}, [LK_DOCUMENT] = {"files", "document"}, [LK_CODE] = {"files", "code"},
    [LK_ARCHIVE] = {"files", "archive"}, [LK_PROGRAM] = {"files", "program"}, [LK_OTHER] = {"files", "other"},
    [LK_BACKGROUND] = {"scene", "background"}, [LK_GRID] = {"scene", "grid"}, [LK_PLATFORM] = {"scene", "platform"},
    [LK_ISLAND] = {"scene", "island"}, [LK_CHOSEN] = {"scene", "chosen"}, [LK_FOCUS] = {"scene", "focus"},
    [LK_SAVING] = {"scene", "saving"}, [LK_ROAD] = {"scene", "road"}, [LK_BEAM] = {"scene", "beam"},
    [LK_BEAM_OFFLINE] = {"scene", "beam_offline"}, [LK_DRIVE] = {"scene", "drive"},
    [LK_DRIVE_OFFLINE] = {"scene", "drive_offline"}, [LK_ALERT] = {"scene", "alert"},
    [LK_HUB_DESK] = {"scene", "hub_desk"}, [LK_ARC] = {"scene", "arc"}, [LK_ARC_TARGET] = {"scene", "arc_target"},
    [LK_PIN_FLAG] = {"scene", "pin_flag"}, [LK_PIN_POLE] = {"scene", "pin_pole"},
    [LK_PIN_LIGHT] = {"scene", "pin_light"},
    [LK_TEXT] = {"panels", "text"}, [LK_TEXT_DIM] = {"panels", "text_dim"}, [LK_FILE_TEXT] = {"panels", "file_text"},
    [LK_ACCENT] = {"panels", "accent"}, [LK_ACCENT2] = {"panels", "accent2"}, [LK_PANEL] = {"panels", "panel"},
    [LK_SURFACE] = {"panels", "surface"}, [LK_CARD] = {"panels", "card"}, [LK_BUTTON] = {"panels", "button"},
    [LK_BUTTON_HOT] = {"panels", "button_hot"}, [LK_BUTTON_ON] = {"panels", "button_on"},
    [LK_TRACK] = {"panels", "track"}, [LK_MARK] = {"panels", "mark"}, [LK_NEW_TEXT] = {"panels", "new_text"},
    [LK_NEW_BG] = {"panels", "new_bg"}, [LK_PREVIEW_PAPER] = {"panels", "preview_paper"},
    [LK_PREVIEW_INK] = {"panels", "preview_ink"}, [LK_CHOSEN_TEXT] = {"panels", "chosen_text"},
    [LK_DESK_COMPUTER] = {"desktop", "computer"}, [LK_DESK_HOME] = {"desktop", "home"},
    [LK_DESK_TRASH] = {"desktop", "trash"}, [LK_DESK_NETWORK] = {"desktop", "network"},
    [LK_DESK_DRIVE] = {"desktop", "drive"},
};

static GKeyFile *solar;                 /* the built-in look: always there */
static GKeyFile *mine;                  /* the look in use, if it isn't the built-in one */
static char *dir;                       /* its folder */
static char id_[256] = "solar";
static char font_[1024], sfont_[256];
static int sbold, ink;

static const char *builtin(const char *name)
{
    for (size_t k = 0; k < sizeof look_files / sizeof *look_files; k++)
        if (!strcmp(look_files[k].name, name)) return look_files[k].text;
    return NULL;
}

/* "79, 227, 255", "0.31, 0.89, 1.0" or "#4fe3ff" */
static int parse(const char *s, LookColour *c)
{
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '#') {
        unsigned r, g, b;
        if (strlen(s) < 7 || sscanf(s + 1, "%2x%2x%2x", &r, &g, &b) != 3) return -1;
        unsigned v[3] = {r, g, b};
        for (int i = 0; i < 3; i++) { c->b[i] = (uint8_t)v[i]; c->f[i] = v[i] / 255.0f; }
        return 0;
    }
    double v[3];
    const char *p = s;
    for (int i = 0; i < 3; i++) {
        char *end;
        v[i] = g_ascii_strtod(p, &end);
        if (end == p) return -1;
        p = end;
        while (*p == ' ' || *p == '\t') p++;
        if (i < 2) { if (*p != ',') return -1; p++; }
    }
    int unit = strchr(s, '.') != NULL;  /* any decimal point: 0..1 */
    for (int i = 0; i < 3; i++) {
        double x = unit ? v[i] : v[i] / 255.0;
        x = x < 0 ? 0 : x > 1 ? 1 : x;
        c->f[i] = (float)x;
        c->b[i] = (uint8_t)(x * 255 + 0.5);
    }
    return 0;
}

static char *value(const char *group, const char *key)
{
    char *v = mine ? g_key_file_get_string(mine, group, key, NULL) : NULL;
    return v ? v : g_key_file_get_string(solar, group, key, NULL);
}

/* The symbols are drawn with cairo, which takes one family, not a list: of
 * "A,B,monospace", the first that's installed (else the last, which fontconfig
 * then stands in for). */
static void first_installed(const char *list, char *out, size_t n)
{
    gchar **fams = g_strsplit(list, ",", -1);
    int k = 0;
    while (fams[k]) k++;
    snprintf(out, n, "%s", k ? g_strstrip(fams[k - 1]) : "sans-serif");
    for (int i = 0; i < k - 1; i++) {
        const char *want = g_strstrip(fams[i]);
        FcPattern *p = FcPatternCreate();
        FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)want);
        FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, NULL);
        FcFontSet *fs = FcFontList(NULL, p, os);
        int have = fs && fs->nfont > 0;
        if (fs) FcFontSetDestroy(fs);
        FcObjectSetDestroy(os);
        FcPatternDestroy(p);
        if (have) { snprintf(out, n, "%s", want); break; }
    }
    g_strfreev(fams);
}

static void apply(void)
{
    for (int k = 0; k < LK_COUNT; k++) {
        char *v = mine ? g_key_file_get_string(mine, KEYS[k].group, KEYS[k].key, NULL) : NULL;
        if (!v || parse(v, &look_colour[k])) {
            if (v) fprintf(stderr, "atlas: look %s: [%s] %s = %s isn't a colour; Solar's is used\n", id_, KEYS[k].group, KEYS[k].key, v);
            g_free(v);
            v = g_key_file_get_string(solar, KEYS[k].group, KEYS[k].key, NULL);
            if (!v || parse(v, &look_colour[k])) fprintf(stderr, "atlas: built-in look: no %s\n", KEYS[k].key);
        }
        g_free(v);
    }
    char *f = value("fonts", "text");
    font_[0] = 0;
    if (f && dir && (g_str_has_suffix(f, ".ttf") || g_str_has_suffix(f, ".otf") || g_str_has_suffix(f, ".ttc"))) {
        char *p = g_build_filename(dir, f, NULL);
        if (g_file_test(p, G_FILE_TEST_IS_REGULAR)) snprintf(font_, sizeof font_, "%s", p);
        g_free(p);
    }
    if (!font_[0]) {
        if (f && (g_str_has_suffix(f, ".ttf") || g_str_has_suffix(f, ".otf") || g_str_has_suffix(f, ".ttc"))) {
            g_free(f);
            f = g_key_file_get_string(solar, "fonts", "text", NULL);
        }
        snprintf(font_, sizeof font_, "%s", f ? f : "sans-serif");
    }
    g_free(f);
    f = value("look", "lines");
    ink = f && !strcmp(g_strstrip(f), "ink");
    g_free(f);
    f = value("fonts", "symbols");
    const char *s = f ? f : "sans-serif:bold";
    const char *colon = strchr(s, ':');
    char fam[sizeof sfont_];
    snprintf(fam, sizeof fam, "%.*s", colon ? (int)(colon - s) : (int)strlen(s), s);
    first_installed(fam, sfont_, sizeof sfont_);
    sbold = colon && strstr(colon, "bold");
    g_free(f);
}

/* where a look's folder is: the user's own first, then the system's */
static char *find(const char *id)
{
    if (!id[0] || strchr(id, '/') || id[0] == '.') return NULL;
    char *p = g_build_filename(g_get_user_data_dir(), "atlas", "looks", id, "look.ini", NULL);
    if (g_file_test(p, G_FILE_TEST_IS_REGULAR)) { *strrchr(p, '/') = 0; return p; }
    g_free(p);
    for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
        p = g_build_filename(*d, "atlas", "looks", id, "look.ini", NULL);
        if (g_file_test(p, G_FILE_TEST_IS_REGULAR)) { *strrchr(p, '/') = 0; return p; }
        g_free(p);
    }
    return NULL;
}

int look_use(const char *id)
{
    if (!solar) {
        solar = g_key_file_new();
        g_key_file_load_from_data(solar, builtin("look.ini"), (gsize)-1, G_KEY_FILE_NONE, NULL);
    }
    char *d = strcmp(id, "solar") ? find(id) : NULL;   /* Solar is always the built-in one */
    GKeyFile *kf = NULL;
    if (d) {
        char *ini = g_build_filename(d, "look.ini", NULL);
        GError *err = NULL;
        kf = g_key_file_new();
        if (!g_key_file_load_from_file(kf, ini, G_KEY_FILE_NONE, &err)) {
            fprintf(stderr, "atlas: look %s: %s\n", ini, err->message);
            g_error_free(err);
            g_key_file_free(kf); kf = NULL;
            g_free(d); d = NULL;
        }
        g_free(ini);
    }
    if (!d && strcmp(id, "solar")) {
        fprintf(stderr, "atlas: no look called %s; Solar it is\n", id);
        g_free(d);
        if (!dir && !mine) apply();     /* nothing set up yet: Solar's */
        return -1;
    }
    if (mine) g_key_file_free(mine);
    g_free(dir);
    mine = kf; dir = d;
    snprintf(id_, sizeof id_, "%s", id);
    apply();
    return 0;
}

static char *remembered_path(void) { return g_build_filename(g_get_user_config_dir(), "atlas", "look", NULL); }

/* what the computer's theme chose, when the user hasn't: $XDG_CONFIG_DIRS/atlas/%s (/etc/xdg) */
static char *system_default(const char *what)
{
    for (const char * const *d = g_get_system_config_dirs(); *d; d++) {
        char *p = g_build_filename(*d, "atlas", what, NULL), *text = NULL;
        int ok = g_file_get_contents(p, &text, NULL, NULL);
        g_free(p);
        if (ok) { g_strstrip(text); if (text[0]) return text; }
        g_free(text);
    }
    return NULL;
}

/* Every Atlas follows the one where a look was chosen (the desktop too):
 * the file it's remembered in is looked at, at most once a second. */
static gint64 seen_mtime = -1, seen_at;

static gint64 mtime(const char *p)
{
    GStatBuf st;
    return g_stat(p, &st) ? 0 : (gint64)st.st_mtim.tv_sec * 1000000000 + st.st_mtim.tv_nsec;
}

int look_elsewhere(char *id, size_t n)
{
    const char *env = getenv("ATLAS_LOOK");
    if (env && env[0]) return 0;                /* this one was told which */
    gint64 t = g_get_monotonic_time();
    if (t - seen_at < 1000000) return 0;
    seen_at = t;
    char *p = remembered_path(), *text = NULL;
    gint64 m = mtime(p);
    int changed = seen_mtime >= 0 && m != seen_mtime;
    seen_mtime = m;
    if (changed && g_file_get_contents(p, &text, NULL, NULL)) {
        g_strstrip(text);
        changed = text[0] && strcmp(text, id_);
        if (changed) snprintf(id, n, "%s", text);
    } else changed = 0;
    g_free(text);
    g_free(p);
    return changed;
}


void look_init(void)
{
    const char *env = getenv("ATLAS_LOOK");
    char *saved = NULL;
    if (!env || !env[0]) {
        char *p = remembered_path();
        if (g_file_get_contents(p, &saved, NULL, NULL)) g_strstrip(saved);
        g_free(p);
        if (!saved || !saved[0]) { g_free(saved); saved = system_default("look"); }
    }
    {
        char *p = remembered_path();
        seen_mtime = mtime(p);
        g_free(p);
    }
    const char *want = env && env[0] ? env : saved && saved[0] ? saved : "solar";
    if (look_use(want)) look_use("solar");
    g_free(saved);
}

const char *look_id(void) { return id_; }

void look_remember(const char *id)
{
    char *p = remembered_path(), *d = g_path_get_dirname(p);
    g_mkdir_with_parents(d, 0700);
    char *line = g_strdup_printf("%s\n", id);
    if (!g_file_set_contents(p, line, -1, NULL)) fprintf(stderr, "atlas: couldn't save the look in %s\n", p);
    seen_mtime = mtime(p);                      /* not news to this one */
    g_free(line); g_free(d); g_free(p);
}

static int has(char **ids, int n, const char *id)
{
    for (int k = 0; k < n; k++) if (!strcmp(ids[k], id)) return 1;
    return 0;
}

int look_list(char ***idsp, char ***namesp)
{
    int n = 0, cap = 8;
    char **ids = malloc(cap * sizeof *ids), **names = malloc(cap * sizeof *names);
    ids[n] = strdup("solar"); names[n] = strdup("Solar"); n++;
    char *roots[64]; int nr = 0;
    roots[nr++] = g_build_filename(g_get_user_data_dir(), "atlas", "looks", NULL);
    for (const char *const *d = g_get_system_data_dirs(); *d && nr < 64; d++) roots[nr++] = g_build_filename(*d, "atlas", "looks", NULL);
    for (int r = 0; r < nr; r++) {
        GDir *gd = g_dir_open(roots[r], 0, NULL);
        const char *e;
        while (gd && (e = g_dir_read_name(gd))) {
            if (e[0] == '.' || has(ids, n, e)) continue;
            char *ini = g_build_filename(roots[r], e, "look.ini", NULL);
            GKeyFile *kf = g_key_file_new();
            if (g_key_file_load_from_file(kf, ini, G_KEY_FILE_NONE, NULL)) {
                if (n == cap) { cap *= 2; ids = realloc(ids, cap * sizeof *ids); names = realloc(names, cap * sizeof *names); }
                char *nm = g_key_file_get_string(kf, "look", "name", NULL);
                ids[n] = strdup(e); names[n] = strdup(nm ? nm : e); n++;
                g_free(nm);
            }
            g_key_file_free(kf);
            g_free(ini);
        }
        if (gd) g_dir_close(gd);
        g_free(roots[r]);
    }
    *idsp = ids; *namesp = names;
    return n;
}

void look_list_free(char **ids, char **names, int n)
{
    for (int k = 0; k < n; k++) { free(ids[k]); free(names[k]); }
    free(ids); free(names);
}

/* The colours go in as constants after the #version line (L_BACKGROUND, ...),
 * then #line 2 so the shader's own line numbers stay right in errors. */
char *look_shader(const char *file, int previews, int solar)
{
    char *text = NULL, *rel = g_build_filename("shaders", file, NULL);
    if (dir && !solar) {
        char *p = g_build_filename(dir, rel, NULL);
        if (!g_file_get_contents(p, &text, NULL, NULL)) text = NULL;
        g_free(p);
    }
    if (!text) text = g_strdup(builtin(rel));
    g_free(rel);
    if (!text) return NULL;
    GString *s = g_string_new(NULL);
    const char *nl = strchr(text, '\n');
    if (nl && !strncmp(text, "#version", 8)) g_string_append_len(s, text, nl + 1 - text);
    else { g_string_append(s, "#version 330 core\n"); nl = text - 1; }
    for (int k = 0; k < LK_COUNT; k++) {
        char up[64], a[3][G_ASCII_DTOSTR_BUF_SIZE];
        int i = 0;
        for (const char *c = KEYS[k].key; *c && i < 62; c++) up[i++] = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
        up[i] = 0;
        if (!strcmp(KEYS[k].group, "desktop")) continue;
        if (!strcmp(KEYS[k].group, "panels") && strcmp(KEYS[k].key, "accent") && strcmp(KEYS[k].key, "accent2") && strcmp(KEYS[k].key, "text")) continue;
        for (int j = 0; j < 3; j++) g_ascii_formatd(a[j], sizeof a[j], "%.9g", look_colour[k].f[j]);
        g_string_append_printf(s, "const vec3 L_%s = vec3(%s, %s, %s);\n", up, a[0], a[1], a[2]);
    }
    char sk[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(sk, sizeof sk, "%.6f", look_sink());
    g_string_append_printf(s, "const float L_SINK = %s;\nconst int L_PREVIEWS = %d;\n#line 2\n", sk, previews);
    g_string_append(s, nl + 1);
    g_free(text);
    return g_string_free(s, FALSE);
}

char *look_own_shader(const char *file)
{
    if (!dir) return NULL;
    char *p = g_build_filename(dir, "shaders", file, NULL);
    int has = g_file_test(p, G_FILE_TEST_IS_REGULAR);
    g_free(p);
    return has ? look_shader(file, 0, 0) : NULL;
}

const char *look_font(void) { return font_; }
int look_ink_lines(void) { return ink; }
const char *look_symbol_font(int *bold) { if (bold) *bold = sbold; return sfont_; }

/* [carriers] copy / move / download: what carries it along the roads, from
 * meshes/carriers/<name>.obj; NULL: Solar's spinning blocks */
char *look_carrier(int which)
{
    static const char *KEY[CARRIES] = {"copy", "move", "download"};
    if (which < 0 || which >= CARRIES) return NULL;
    const char *key = KEY[which];
    char *name = dir && mine ? g_key_file_get_string(mine, "carriers", key, NULL) : NULL;
    if (!name) return NULL;
    char *file = g_strdup_printf("%s.obj", g_strstrip(name));
    char *p = g_build_filename(dir, "meshes", "carriers", file, NULL);
    g_free(file);
    if (!g_file_test(p, G_FILE_TEST_IS_REGULAR)) {
        fprintf(stderr, "atlas: look %s: [carriers] %s = %s: there's no %s; blocks carry it\n", id_, key, name, p);
        g_free(p); p = NULL;
    }
    g_free(name);
    return p;
}

char *look_bridge(void)
{
    char *name = dir && mine ? g_key_file_get_string(mine, "look", "bridge", NULL) : NULL;
    if (!name) return NULL;
    char *file = g_strdup_printf("%s.obj", g_strstrip(name));
    char *p = g_build_filename(dir, "meshes", "scenery", file, NULL);
    g_free(file);
    if (!g_file_test(p, G_FILE_TEST_IS_REGULAR)) {
        fprintf(stderr, "atlas: look %s: [look] bridge = %s: there's no %s\n", id_, name, p);
        g_free(p); p = NULL;
    }
    g_free(name);
    return p;
}

int look_scenery(char **paths, float (*spec)[4], int max)
{
    if (!dir || !mine || !g_key_file_has_group(mine, "scenery")) return 0;
    gsize nk = 0;
    char **keys = g_key_file_get_keys(mine, "scenery", &nk, NULL);
    int n = 0;
    for (gsize k = 0; keys && k < nk && n < max; k++) {
        char *v = g_key_file_get_string(mine, "scenery", keys[k], NULL);
        float d = 0, lo = 0, hi = 0;
        char where[32] = "anywhere";
        int got = v ? sscanf(v, "%f , %f , %f , %31s", &d, &lo, &hi, where) : 0;
        int w = !strcmp(where, "anywhere") ? 0 : !strcmp(where, "groves") ? 1 : !strcmp(where, "open") ? 2 : -1;
        if (got < 3 || w < 0 || !(d > 0 && d <= 200 && lo > 0 && hi >= lo && hi <= 100)) {
            fprintf(stderr, "atlas: look %s: [scenery] %s = %s: want how many per 1000 square units, the smallest and largest width,"
                            " and where (anywhere, groves or open)\n",
                    id_, keys[k], v ? v : "");
            g_free(v);
            continue;
        }
        g_free(v);
        char *file = g_strdup_printf("%s.obj", g_strstrip(keys[k]));
        char *p = g_build_filename(dir, "meshes", "scenery", file, NULL);
        g_free(file);
        if (!g_file_test(p, G_FILE_TEST_IS_REGULAR)) {
            fprintf(stderr, "atlas: look %s: [scenery] %s: there's no %s\n", id_, keys[k], p);
            g_free(p);
            continue;
        }
        paths[n] = p;
        spec[n][0] = d; spec[n][1] = lo; spec[n][2] = hi; spec[n][3] = (float)w;
        n++;
    }
    g_strfreev(keys);
    return n;
}

char *look_mesh(int kind)
{
    if (!dir || kind <= LK_FOLDER || kind > LK_OTHER) return NULL;
    char *name = mine ? g_key_file_get_string(mine, "shapes", KEYS[kind].key, NULL) : NULL;
    if (!name) return NULL;
    char *file = g_strdup_printf("%s.obj", g_strstrip(name));
    char *p = g_build_filename(dir, "meshes", file, NULL);
    g_free(file);
    if (!g_file_test(p, G_FILE_TEST_IS_REGULAR)) {
        fprintf(stderr, "atlas: look %s: [shapes] %s = %s: there's no %s; it's a block\n", id_, KEYS[kind].key, name, p);
        g_free(p); p = NULL;
    }
    g_free(name);
    return p;
}

float look_road_width(void)
{
    char *v = value("look", "road_width");
    float w = v ? (float)g_ascii_strtod(v, NULL) : 0;
    g_free(v);
    return w > 0.05f && w < 20 ? w : 1.0f;
}

int look_pin_spotlight(void)
{
    char *v = value("look", "pin");
    int s = v && !g_ascii_strcasecmp(g_strstrip(v), "spotlight");
    g_free(v);
    return s;
}

int look_network_underground(void)
{
    char *v = value("look", "network");
    int u = v && !g_ascii_strcasecmp(g_strstrip(v), "underground");
    g_free(v);
    return u;
}

float look_building_height(void)
{
    char *v = value("look", "building_height");
    float h = v ? (float)g_ascii_strtod(v, NULL) : 0;
    g_free(v);
    return h > 0 && h <= 3 ? h : 0;
}

float look_sink(void)
{
    char *v = value("look", "sink");
    float s = v ? (float)g_ascii_strtod(v, NULL) : 0;
    g_free(v);
    return s > 0 && s <= 5 ? s : 0;
}

char *look_symbol(const char *shape)
{
    if (!dir) return NULL;
    char *name = g_strdup_printf("%s.svg", shape);
    char *p = g_build_filename(dir, "symbols", name, NULL);
    g_free(name);
    if (g_file_test(p, G_FILE_TEST_IS_REGULAR)) return p;
    g_free(p);
    return NULL;
}

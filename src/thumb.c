#define _GNU_SOURCE
/* Filescape: making previews in the background.
 *
 * Pictures, video, PDFs, fonts, office files and album art go through the
 * desktop's own thumbnailers (/usr/share/thumbnailers) and the shared cache in
 * ~/.cache/thumbnails, exactly as Nemo does it, so neither makes them twice.
 * Those run as separate programs, at low priority, with a time limit.
 * Text files have no thumbnailer: their first lines are drawn here. */
#include "thumb.h"
#include <SDL2/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gio/gio.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#define WORKERS 3
#define TIME_LIMIT 20.0                      /* seconds for one preview */
#define MAX_PICTURE (200u * 1000 * 1000)     /* bigger pictures would need too much memory to open */

static GHashTable *makers;                   /* MIME type -> command line */
static GHashTable *can_cache;                /* ".jpg" -> can it be previewed (main thread only) */
static char *mono_font;
static char cache_dir[PATH_MAX];
static unsigned wake;

static pthread_t threads[WORKERS];
static int started = 0;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t more = PTHREAD_COND_INITIALIZER;
static ThumbJob *queue;
static int nqueue, next_job;
static ThumbJob pane_job;
static int have_pane = 0, quitting = 0;
static uint32_t busy_ids[WORKERS];

typedef struct Done { ThumbDone d; struct Done *next; } Done;
static Done *done_first, *done_last;

/* ---- which files, and with what ---------------------------------------------------- */

static void read_makers(const char *dir)
{
    GDir *d = g_dir_open(dir, 0, NULL);
    const char *f;
    while (d && (f = g_dir_read_name(d))) {
        if (!g_str_has_suffix(f, ".thumbnailer")) continue;
        char *path = g_build_filename(dir, f, NULL);
        GKeyFile *k = g_key_file_new();
        if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)) {
            char *try = g_key_file_get_string(k, "Thumbnailer Entry", "TryExec", NULL);
            char *exec = g_key_file_get_string(k, "Thumbnailer Entry", "Exec", NULL);
            char **mime = g_key_file_get_string_list(k, "Thumbnailer Entry", "MimeType", NULL, NULL);
            char *found = try ? g_find_program_in_path(try) : NULL;
            if (exec && mime && (!try || found))
                for (char **m = mime; *m; m++)
                    if (**m) g_hash_table_replace(makers, g_strdup(g_strstrip(*m)), g_strdup(exec));
            g_free(try); g_free(exec); g_free(found); g_strfreev(mime);
        }
        g_key_file_free(k);
        g_free(path);
    }
    if (d) g_dir_close(d);
}

static const char *maker_for(const char *mime) { return g_hash_table_lookup(makers, mime); }

static char *mime_of(const char *name)
{
    char *type = g_content_type_guess(name, NULL, 0, NULL);
    char *mime = type ? g_content_type_get_mime_type(type) : NULL;
    g_free(type);
    return mime;
}

static int is_text(const char *mime) { return g_content_type_is_a(mime, "text/plain"); }

int thumb_can(const char *name)
{
    if (!started) return 0;
    const char *dot = strrchr(name, '.');
    char *key = dot && dot != name ? g_ascii_strdown(dot, -1) : g_strdup(name);
    gpointer v;
    int can;
    if (g_hash_table_lookup_extended(can_cache, key, NULL, &v)) { can = GPOINTER_TO_INT(v); g_free(key); return can; }
    char *mime = mime_of(name);
    can = mime && (maker_for(mime) || is_text(mime));
    g_free(mime);
    g_hash_table_insert(can_cache, key, GINT_TO_POINTER(can));
    return can;
}

/* ---- the shared cache ---------------------------------------------------------------- */

static void cache_path(const char *uri, const char *size, char *out, size_t len)
{
    char *md5 = g_compute_checksum_for_string(G_CHECKSUM_MD5, uri, -1);
    snprintf(out, len, "%s/%s/%s.png", cache_dir, size, md5);
    g_free(md5);
}

/* the cached picture, if it belongs to the file as it is now */
static GdkPixbuf *cached(const char *uri, const char *size, int64_t mtime)
{
    char path[PATH_MAX + 128];
    cache_path(uri, size, path, sizeof path);
    if (access(path, R_OK)) return NULL;
    GdkPixbuf *p = gdk_pixbuf_new_from_file(path, NULL);
    if (!p) return NULL;
    const char *t = gdk_pixbuf_get_option(p, "tEXt::Thumb::MTime");
    if (t && strtoll(t, NULL, 10) == mtime) return p;
    g_object_unref(p);
    return NULL;
}

static void keep(GdkPixbuf *p, const char *uri, const char *size, int64_t mtime)
{
    char path[PATH_MAX + 128], dir[PATH_MAX + 64], tmp[PATH_MAX + 128], when[32];
    cache_path(uri, size, path, sizeof path);
    snprintf(dir, sizeof dir, "%s/%s", cache_dir, size);
    g_mkdir_with_parents(dir, 0700);
    snprintf(tmp, sizeof tmp, "%s/.filescape-XXXXXX", dir);
    int fd = mkstemp(tmp);                       /* mode 0600, as the standard asks */
    if (fd < 0) return;
    close(fd);
    snprintf(when, sizeof when, "%lld", (long long)mtime);
    if (gdk_pixbuf_save(p, tmp, "png", NULL, "tEXt::Thumb::URI", uri, "tEXt::Thumb::MTime", when,
                        "tEXt::Software", "Filescape", NULL) == FALSE || rename(tmp, path)) unlink(tmp);
}

/* ---- running a thumbnailer -------------------------------------------------------------- */

static double seconds(void) { return g_get_monotonic_time() / 1e6; }

static int run(char **argv)
{
    posix_spawnattr_t at;
    posix_spawn_file_actions_t fa;
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&at, 0);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    int bad = posix_spawnp(&pid, argv[0], &fa, &at, argv, environ);
    posix_spawnattr_destroy(&at);
    posix_spawn_file_actions_destroy(&fa);
    if (bad) return 0;
    double until = seconds() + TIME_LIMIT;
    int status = 0, killed = 0;
    useconds_t nap = 2000;
    for (;;) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR)) break;
        pthread_mutex_lock(&lock);
        int q = quitting;
        pthread_mutex_unlock(&lock);
        if (!killed && (q || seconds() > until)) { kill(-pid, SIGKILL); killed = 1; }
        usleep(nap);
        if (nap < 20000) nap *= 2;
    }
    return !killed && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static GdkPixbuf *make(const char *cmd, const char *path, const char *uri, int px)
{
    char tmp[PATH_MAX + 64], num[16];
    snprintf(tmp, sizeof tmp, "%s/filescape-XXXXXX.png", g_get_tmp_dir());
    int fd = mkstemps(tmp, 4);
    if (fd < 0) return NULL;
    close(fd);
    snprintf(num, sizeof num, "%d", px);
    char **part = NULL;
    GdkPixbuf *p = NULL;
    if (g_shell_parse_argv(cmd, NULL, &part, NULL)) {
        GPtrArray *av = g_ptr_array_new_with_free_func(g_free);
        g_ptr_array_add(av, g_strdup("nice"));
        g_ptr_array_add(av, g_strdup("-n15"));
        for (char **a = part; *a; a++) {
            GString *s = g_string_new(NULL);
            for (const char *c = *a; *c; c++) {
                if (*c != '%' || !c[1]) { g_string_append_c(s, *c); continue; }
                c++;
                if (*c == 'i') g_string_append(s, path);
                else if (*c == 'u') g_string_append(s, uri);
                else if (*c == 'o') g_string_append(s, tmp);
                else if (*c == 's') g_string_append(s, num);
                else if (*c == '%') g_string_append_c(s, '%');
            }
            g_ptr_array_add(av, g_string_free(s, FALSE));
        }
        g_ptr_array_add(av, NULL);
        if (run((char **)av->pdata)) p = gdk_pixbuf_new_from_file(tmp, NULL);
        g_ptr_array_free(av, TRUE);
        g_strfreev(part);
    }
    unlink(tmp);
    return p;
}

/* ---- a page of text ------------------------------------------------------------------------ */

static const uint8_t PAPER[3] = {20, 16, 48}, INK[3] = {205, 222, 255};

static uint32_t next_char(const uint8_t **s, const uint8_t *end)
{
    uint32_t c = *(*s)++;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (c >= 0x80 && !extra) return '?';
    if (extra) c &= 0x3F >> extra;
    while (extra-- && *s < end && (**s & 0xC0) == 0x80) c = (c << 6) | (*(*s)++ & 0x3F);
    return c;
}

static GdkPixbuf *text_page(FT_Face face, const char *path, int w, int h, int px)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    if (fd < 0) return NULL;
    uint8_t buf[16384];
    ssize_t n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? read(fd, buf, sizeof buf) : -1;
    close(fd);
    if (n <= 0 || memchr(buf, 0, (size_t)n)) return NULL;         /* not text after all */

    GdkPixbuf *p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, w, h);
    if (!p) return NULL;
    gdk_pixbuf_fill(p, (guint32)PAPER[0] << 24 | (guint32)PAPER[1] << 16 | (guint32)PAPER[2] << 8 | 0xff);
    guchar *pix = gdk_pixbuf_get_pixels(p);
    int stride = gdk_pixbuf_get_rowstride(p);
    FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px);
    int line = px + px / 3, margin = px * 3 / 4, x = margin, y = margin + px, drew = 0;
    const uint8_t *s = buf, *end = buf + n;
    if (n >= 3 && !memcmp(buf, "\xEF\xBB\xBF", 3)) s += 3;
    while (s < end && y < h + px) {
        uint32_t c = next_char(&s, end);
        if (c == '\n') { x = margin; y += line; continue; }
        if (c == '\t') { x += 2 * px; continue; }
        if (c < 32 || x >= w) continue;                            /* long lines run off the edge */
        if (FT_Load_Char(face, c, FT_LOAD_RENDER)) continue;
        FT_GlyphSlot g = face->glyph;
        for (int r = 0; r < (int)g->bitmap.rows; r++)
            for (int k = 0; k < (int)g->bitmap.width; k++) {
                int dx = x + g->bitmap_left + k, dy = y - g->bitmap_top + r;
                if (dx < 0 || dy < 0 || dx >= w || dy >= h) continue;
                int a = g->bitmap.buffer[r * g->bitmap.pitch + k];
                guchar *o = pix + dy * stride + dx * 3;
                for (int ch = 0; ch < 3; ch++) o[ch] = (guchar)(o[ch] + (INK[ch] - o[ch]) * a / 255);
                if (a) drew = 1;
            }
        x += (int)(g->advance.x >> 6);
    }
    if (!drew) { g_object_unref(p); return NULL; }
    return p;
}

/* ---- to pixels --------------------------------------------------------------------------------- */

/* copy part of a picture, scaled to w x h, onto a plain background */
static uint8_t *flatten(GdkPixbuf *p, double sx, double sy, double sw, double sh, int w, int h)
{
    GdkPixbuf *o = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, w, h);
    if (!o) return NULL;
    gdk_pixbuf_fill(o, 0x1a1640ff);
    double kx = w / sw, ky = h / sh;
    gdk_pixbuf_composite(p, o, 0, 0, w, h, -sx * kx, -sy * ky, kx, ky, GDK_INTERP_BILINEAR, 255);
    uint8_t *rgb = malloc((size_t)w * h * 3);
    const guchar *pix = gdk_pixbuf_read_pixels(o);
    int stride = gdk_pixbuf_get_rowstride(o);
    for (int y = 0; y < h; y++) memcpy(rgb + (size_t)y * w * 3, pix + y * stride, (size_t)w * 3);
    g_object_unref(o);
    return rgb;
}

static uint16_t *tile_levels(uint8_t *rgb)       /* RGB565 with smaller and smaller copies */
{
    static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    uint16_t *out = malloc(TILE_TEXELS * sizeof *out), *o = out;
    for (int l = 0, s = TILE; l < TILE_LEVELS; l++, s /= 2) {
        for (int y = 0; y < s; y++)
            for (int x = 0; x < s; x++) {
                const uint8_t *c = rgb + (y * s + x) * 3;
                int d = bayer[y & 3][x & 3], r = c[0] + d / 2, g = c[1] + d / 4, b = c[2] + d / 2;
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                *o++ = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
            }
        int t = s / 2;
        for (int y = 0; y < t; y++)
            for (int x = 0; x < t; x++)
                for (int k = 0; k < 3; k++) {
                    const uint8_t *a = rgb + (y * 2 * s + x * 2) * 3 + k, *b = a + s * 3;
                    rgb[(y * t + x) * 3 + k] = (uint8_t)((a[0] + a[3] + b[0] + b[3] + 2) / 4);
                }
    }
    return out;
}

static void work(FT_Face face, ThumbJob *j, ThumbDone *r)
{
    struct stat st;
    if (lstat(j->path, &st) || !S_ISREG(st.st_mode) || st.st_size == 0) return;
    if (!strncmp(j->path, cache_dir, strlen(cache_dir)) || !strncmp(j->path, "/proc/", 6) ||
        !strncmp(j->path, "/sys/", 5) || !strncmp(j->path, "/dev/", 5)) return;
    const char *base = strrchr(j->path, '/');
    char *mime = mime_of(base ? base + 1 : j->path);
    char *uri = g_filename_to_uri(j->path, NULL, NULL);
    const char *cmd = mime ? maker_for(mime) : NULL;
    GdkPixbuf *p = NULL;
    int top = 1;                                 /* which part a square roof shows: the top of a page */
    if (cmd && uri) {
        top = !g_str_has_prefix(mime, "image/") && !g_str_has_prefix(mime, "video/");
        if (j->maxw) p = cached(uri, "x-large", st.st_mtime);
        if (!p && !j->maxw && !(p = cached(uri, "large", st.st_mtime))) p = cached(uri, "x-large", st.st_mtime);
        GdkPixbuf *failed = p ? NULL : cached(uri, "fail/filescape", st.st_mtime);
        if (failed) g_object_unref(failed);
        else if (!p && !(g_str_has_prefix(mime, "image/") && st.st_size > MAX_PICTURE)) {
            p = make(cmd, j->path, uri, j->maxw ? 512 : 256);
            pthread_mutex_lock(&lock);
            int q = quitting;
            pthread_mutex_unlock(&lock);
            if (p) keep(p, uri, j->maxw ? "x-large" : "large", st.st_mtime);
            else if (!q) {                       /* remember, so it isn't tried every time */
                GdkPixbuf *no = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 1, 1);
                gdk_pixbuf_fill(no, 0);
                keep(no, uri, "fail/filescape", st.st_mtime);
                g_object_unref(no);
            }
        }
    }
    if (!p && !cmd && face && mime && is_text(mime))
        p = text_page(face, j->path, j->maxw ? j->maxw : TILE, j->maxw ? j->maxh : TILE, j->maxw ? 11 : 15);
    if (p) {
        double w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p);
        if (j->maxw) {                           /* the whole picture */
            double k = fmin(fmin(j->maxw / w, j->maxh / h), 3.0);
            r->w = (int)fmax(1, w * k + 0.5); r->h = (int)fmax(1, h * k + 0.5);
            r->rgb = flatten(p, 0, 0, w, h, r->w, r->h);
        } else {                                 /* a square out of it, to fill the roof */
            double s = fmin(w, h);
            uint8_t *rgb = flatten(p, (w - s) / 2, top ? 0 : (h - s) / 2, s, s, TILE, TILE);
            if (rgb) { r->tile = tile_levels(rgb); free(rgb); }
        }
        r->ok = r->rgb || r->tile;
        g_object_unref(p);
    }
    g_free(mime);
    g_free(uri);
}

static void *worker(void *arg)
{
    int who = GPOINTER_TO_INT(arg);
    FT_Library ft = NULL;
    FT_Face face = NULL;
    if (!FT_Init_FreeType(&ft) && mono_font && FT_New_Face(ft, mono_font, 0, &face)) face = NULL;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!quitting && !have_pane && next_job >= nqueue) pthread_cond_wait(&more, &lock);
        if (quitting) break;
        ThumbJob j;
        if (have_pane) { j = pane_job; have_pane = 0; }
        else { j = queue[next_job++]; busy_ids[who] = j.id; }
        pthread_mutex_unlock(&lock);

        Done *d = calloc(1, sizeof *d);
        d->d.id = j.id; d->d.mtime = j.mtime; d->d.size = j.size; d->d.pane = j.maxw > 0;
        work(face, &j, &d->d);
        free(j.path);

        pthread_mutex_lock(&lock);
        busy_ids[who] = 0;
        int first = !done_first;
        if (done_last) done_last->next = d; else done_first = d;
        done_last = d;
        if (first && !quitting) { SDL_Event e = {0}; e.type = wake; SDL_PushEvent(&e); }
    }
    pthread_mutex_unlock(&lock);
    if (face) FT_Done_Face(face);
    if (ft) FT_Done_FreeType(ft);
    return NULL;
}

/* ---- from the main thread -------------------------------------------------------------------------- */

int thumb_init(unsigned wake_event)
{
    wake = wake_event;
    makers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    can_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    read_makers("/usr/share/thumbnailers");
    read_makers("/usr/local/share/thumbnailers");
    char *own = g_build_filename(g_get_user_data_dir(), "thumbnailers", NULL);
    read_makers(own);
    g_free(own);
    snprintf(cache_dir, sizeof cache_dir, "%s/thumbnails", g_get_user_cache_dir());

    FcPattern *p = FcNameParse((const FcChar8 *)"monospace");
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, p, &res);
    FcChar8 *file;
    if (m && FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch) mono_font = strdup((char *)file);
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(p);

    for (int i = 0; i < WORKERS; i++) {
        if (pthread_create(&threads[i], NULL, worker, GINT_TO_POINTER(i))) break;
        started++;
    }
    return started ? 0 : -1;
}

void thumb_stop(void)
{
    pthread_mutex_lock(&lock);
    quitting = 1;
    pthread_cond_broadcast(&more);
    pthread_mutex_unlock(&lock);
    for (int i = 0; i < started; i++) pthread_join(threads[i], NULL);    /* each stops its own thumbnailer */
}

void thumb_queue(ThumbJob *jobs, int n)
{
    pthread_mutex_lock(&lock);
    for (int i = next_job; i < nqueue; i++) free(queue[i].path);
    free(queue);
    queue = jobs; nqueue = n; next_job = 0;
    if (n) pthread_cond_broadcast(&more);
    pthread_mutex_unlock(&lock);
}

void thumb_pane(ThumbJob job)
{
    pthread_mutex_lock(&lock);
    if (have_pane) free(pane_job.path);
    pane_job = job; have_pane = 1;
    pthread_cond_signal(&more);
    pthread_mutex_unlock(&lock);
}

int thumb_busy(uint32_t id)
{
    int b = 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < WORKERS; i++) if (busy_ids[i] == id) b = 1;
    pthread_mutex_unlock(&lock);
    return b;
}

int thumb_take(ThumbDone *out)
{
    pthread_mutex_lock(&lock);
    Done *d = done_first;
    if (d) { done_first = d->next; if (!done_first) done_last = NULL; }
    pthread_mutex_unlock(&lock);
    if (!d) return 0;
    *out = d->d;
    free(d);
    return 1;
}

void thumb_done_free(ThumbDone *d) { free(d->tile); free(d->rgb); d->tile = NULL; d->rgb = NULL; }

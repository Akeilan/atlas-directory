#define _GNU_SOURCE
#include "tree.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>

/* Address space for up to 64 million entries is reserved once; memory is only
 * used as entries arrive, and nodes never move (no copying as the tree grows). */
#define MAX_NODES (64u << 20)

void tree_init(Tree *t)
{
    memset(t, 0, sizeof *t);
    t->n = mmap(NULL, (size_t)MAX_NODES * sizeof(Node), PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (t->n == MAP_FAILED) { perror("mmap"); exit(1); }
    t->names_cap = 1 << 20;
    t->names = malloc(t->names_cap);
}

static int category(const char *name, int exec)
{
    static const struct { const char *ext; int cat; } map[] = {
        {"jpg",C_IMAGE},{"jpeg",C_IMAGE},{"png",C_IMAGE},{"gif",C_IMAGE},{"webp",C_IMAGE},
        {"svg",C_IMAGE},{"bmp",C_IMAGE},{"tif",C_IMAGE},{"tiff",C_IMAGE},{"heic",C_IMAGE},
        {"avif",C_IMAGE},{"ico",C_IMAGE},{"xcf",C_IMAGE},{"raw",C_IMAGE},{"cr2",C_IMAGE},{"nef",C_IMAGE},
        {"mkv",C_VIDEO},{"mp4",C_VIDEO},{"avi",C_VIDEO},{"mov",C_VIDEO},{"webm",C_VIDEO},
        {"m4v",C_VIDEO},{"mpg",C_VIDEO},{"mpeg",C_VIDEO},{"ts",C_VIDEO},{"wmv",C_VIDEO},{"flv",C_VIDEO},
        {"mp3",C_AUDIO},{"flac",C_AUDIO},{"ogg",C_AUDIO},{"opus",C_AUDIO},{"wav",C_AUDIO},
        {"m4a",C_AUDIO},{"aac",C_AUDIO},{"wma",C_AUDIO},{"mid",C_AUDIO},{"aiff",C_AUDIO},
        {"pdf",C_DOC},{"doc",C_DOC},{"docx",C_DOC},{"odt",C_DOC},{"txt",C_DOC},{"md",C_DOC},
        {"rtf",C_DOC},{"xls",C_DOC},{"xlsx",C_DOC},{"ods",C_DOC},{"ppt",C_DOC},{"pptx",C_DOC},
        {"odp",C_DOC},{"epub",C_DOC},{"csv",C_DOC},{"log",C_DOC},
        {"c",C_CODE},{"h",C_CODE},{"cpp",C_CODE},{"hpp",C_CODE},{"cc",C_CODE},{"py",C_CODE},
        {"js",C_CODE},{"ts",C_CODE},{"tsx",C_CODE},{"go",C_CODE},{"rs",C_CODE},{"java",C_CODE},
        {"sh",C_CODE},{"rb",C_CODE},{"html",C_CODE},{"css",C_CODE},{"json",C_CODE},{"xml",C_CODE},
        {"toml",C_CODE},{"yaml",C_CODE},{"yml",C_CODE},{"lua",C_CODE},{"php",C_CODE},{"ini",C_CODE},
        {"zip",C_ARCHIVE},{"tar",C_ARCHIVE},{"gz",C_ARCHIVE},{"xz",C_ARCHIVE},{"bz2",C_ARCHIVE},
        {"7z",C_ARCHIVE},{"rar",C_ARCHIVE},{"deb",C_ARCHIVE},{"rpm",C_ARCHIVE},{"iso",C_ARCHIVE},
        {"img",C_ARCHIVE},{"zst",C_ARCHIVE},{"tgz",C_ARCHIVE},{"appimage",C_EXEC},{"exe",C_EXEC},
    };
    const char *dot = strrchr(name, '.');
    if (dot && dot != name) {
        for (size_t i = 0; i < sizeof map / sizeof *map; i++)
            if (!strcasecmp(dot + 1, map[i].ext)) return map[i].cat;
    }
    return exec ? C_EXEC : C_OTHER;
}

uint32_t tree_add(Tree *t, uint32_t parent, const char *name, int kind, uint64_t size,
                  int64_t mtime, int exec)
{
    if (t->count >= MAX_NODES) return NONE;
    size_t len = strlen(name) + 1;
    if (t->names_len + len > t->names_cap) {
        while (t->names_len + len > t->names_cap) t->names_cap *= 2;
        t->names = realloc(t->names, t->names_cap);
    }
    memcpy(t->names + t->names_len, name, len);

    uint32_t i = t->count++;
    Node *n = &t->n[i];
    memset(n, 0, sizeof *n);
    n->parent = parent;
    n->first = n->last = n->next = NONE;
    n->name = (uint32_t)t->names_len;
    t->names_len += len;
    n->kind = (uint8_t)kind;
    n->size = kind == K_DIR ? 0 : size;
    n->mtime = mtime;
    n->hidden = name[0] == '.';
    n->collapsed = kind == K_DIR && parent != NONE;   /* folders open when you visit them */
    n->cat = (uint8_t)(kind == K_DIR ? C_DIR : category(name, exec));

    if (parent != NONE) {
        Node *p = &t->n[parent];
        n->net = p->net;                              /* what's on the network is all on the network */
        n->inarch = p->inarch || p->arch;
        if (p->last == NONE) p->first = i; else t->n[p->last].next = i;
        p->last = i;
        if (kind == K_DIR) p->ndirs++; else p->nfiles++;
        if (kind != K_DIR) {
            /* a folder's size includes everything inside it (an archive's stays the size it is on disk) */
            for (uint32_t a = parent; a != NONE && !t->n[a].arch; a = t->n[a].parent) t->n[a].size += size;
        }
    }
    if (n->inarch) return i;                          /* not more on the disk */
    if (kind == K_DIR) t->dirs++; else { t->files++; t->bytes += size; }
    return i;
}

const char *tree_name(const Tree *t, uint32_t i) { return t->names + t->n[i].name; }

int tree_path(const Tree *t, uint32_t i, char *buf, size_t len)
{
    /* walk up to the root, then write the names top-down */
    uint32_t chain[512];
    int k = 0;
    for (uint32_t a = i; a != NONE && k < 512; a = t->n[a].parent) chain[k++] = a;
    size_t pos = 0;
    buf[0] = 0;
    for (int j = k - 1; j >= 0; j--) {
        const char *al = j > 0 && t->n[chain[j]].arch ? tree_alias(chain[j]) : NULL;
        if (al) {                                     /* inside an opened archive: where gvfs shows it */
            int w = snprintf(buf, len, "%s", al);
            if (w < 0 || (size_t)w >= len) return -1;
            pos = (size_t)w;
            continue;
        }
        const char *nm = tree_name(t, chain[j]);
        int w = snprintf(buf + pos, len - pos, "%s%s", (j == k - 1 || (pos && buf[pos - 1] == '/')) ? "" : "/", nm);
        if (w < 0 || (size_t)w >= len - pos) return -1;
        pos += (size_t)w;
    }
    return 0;
}

int tree_visible(const Tree *t, uint32_t i, int show_hidden)
{
    for (uint32_t a = i; a != NONE; a = t->n[a].parent) {
        const Node *n = &t->n[a];
        if (!show_hidden && n->hidden && n->parent != NONE) return 0;
        if (a != i && n->collapsed) return 0;
    }
    return 1;
}

/* ---- changing the tree after the scan (moves, renames, Trash, live updates) ---- */

static void unlink_node(Tree *t, uint32_t i)       /* out of its parent's list */
{
    Node *n = &t->n[i], *p = &t->n[n->parent];
    uint32_t prev = NONE;
    for (uint32_t c = p->first; c != NONE && c != i; c = t->n[c].next) prev = c;
    if (prev == NONE) p->first = n->next; else t->n[prev].next = n->next;
    if (p->last == i) p->last = prev;
    if (n->kind == K_DIR) p->ndirs--; else p->nfiles--;
    n->next = NONE;
}

static void link_sorted(Tree *t, uint32_t i, uint32_t to)   /* files first, then folders, by name */
{
    Node *n = &t->n[i], *q = &t->n[to];
    const char *nm = tree_name(t, i);
    uint32_t prev = NONE;
    for (uint32_t c = q->first; c != NONE; c = t->n[c].next) {
        Node *k = &t->n[c];
        int before = (n->kind == K_DIR) != (k->kind == K_DIR) ? n->kind != K_DIR
                                                              : strcasecmp(nm, tree_name(t, c)) < 0;
        if (before) break;
        prev = c;
    }
    n->next = prev == NONE ? q->first : t->n[prev].next;
    if (prev == NONE) q->first = i; else t->n[prev].next = i;
    if (n->next == NONE) q->last = i;
    n->parent = to;
    if (n->kind == K_DIR) q->ndirs++; else q->nfiles++;
}

static void add_size(Tree *t, uint32_t from, int64_t delta)
{
    for (uint32_t a = from; a != NONE && !t->n[a].arch; a = t->n[a].parent) t->n[a].size += (uint64_t)delta;
}

static void count_subtree(const Tree *t, uint32_t i, uint64_t *files, uint64_t *dirs)
{
    const Node *n = &t->n[i];
    if (n->inarch) return;                            /* never counted: not more on the disk */
    if (n->kind == K_DIR && !n->arch) (*dirs)++; else (*files)++;
    for (uint32_t c = t->n[i].first; c != NONE; c = t->n[c].next) count_subtree(t, c, files, dirs);
}

/* Move node i under a new parent folder (after it was moved on disk). */
void tree_move(Tree *t, uint32_t i, uint32_t to)
{
    uint32_t from = t->n[i].parent;
    if (from == NONE || to == NONE || from == to) return;
    unlink_node(t, i);
    add_size(t, from, -(int64_t)t->n[i].size);
    link_sorted(t, i, to);
    add_size(t, to, (int64_t)t->n[i].size);
}

/* Take node i (and all inside it) out of the picture; it keeps its data, so
 * tree_restore can put it back. Removed nodes have parent NONE. */
void tree_remove(Tree *t, uint32_t i)
{
    uint32_t from = t->n[i].parent;
    if (from == NONE) return;
    uint64_t f = 0, d = 0;
    count_subtree(t, i, &f, &d);
    unlink_node(t, i);
    add_size(t, from, -(int64_t)t->n[i].size);
    t->n[i].parent = NONE;
    if (!t->n[i].inarch) { t->files -= f; t->dirs -= d; t->bytes -= t->n[i].size; }
}

void tree_restore(Tree *t, uint32_t i, uint32_t to)
{
    if (t->n[i].parent != NONE || to == NONE) return;
    uint64_t f = 0, d = 0;
    count_subtree(t, i, &f, &d);
    link_sorted(t, i, to);
    add_size(t, to, (int64_t)t->n[i].size);
    t->files += f; t->dirs += d; t->bytes += t->n[i].size;
}

/* a new entry found after the scan, put in its sorted place */
uint32_t tree_add_sorted(Tree *t, uint32_t parent, const char *name, int kind, uint64_t size,
                         int64_t mtime, int exec)
{
    uint32_t i = tree_add(t, parent, name, kind, size, mtime, exec);
    if (i == NONE) return NONE;
    unlink_node(t, i);
    link_sorted(t, i, parent);
    return i;
}

void tree_rename(Tree *t, uint32_t i, const char *name)
{
    size_t len = strlen(name) + 1;
    if (t->names_len + len > t->names_cap) {
        while (t->names_len + len > t->names_cap) t->names_cap *= 2;
        t->names = realloc(t->names, t->names_cap);
    }
    memcpy(t->names + t->names_len, name, len);
    Node *n = &t->n[i];
    n->name = (uint32_t)t->names_len;
    t->names_len += len;
    n->hidden = name[0] == '.';
    if (n->kind != K_DIR) n->cat = (uint8_t)category(name, n->cat == C_EXEC);
    if (n->parent != NONE) { uint32_t p = n->parent; unlink_node(t, i); link_sorted(t, i, p); }
}

void tree_set_file(Tree *t, uint32_t i, uint64_t size, int64_t mtime)
{
    Node *n = &t->n[i];
    int64_t delta = (int64_t)size - (int64_t)n->size;
    n->size = size; n->mtime = mtime;
    if (n->parent != NONE) add_size(t, n->parent, delta);
    t->bytes += (uint64_t)delta;
}

/* is i still in the picture (connected to the top folder)? */
int tree_alive(const Tree *t, uint32_t i)
{
    if (i == NONE || i >= t->count) return 0;
    while (t->n[i].parent != NONE) i = t->n[i].parent;
    return t->n[i].island;
}

void tree_add_root(Tree *t, uint32_t i)
{
    if (i == NONE || t->nroots >= 64) return;
    t->n[i].island = 1;
    t->roots[t->nroots++] = i;
}

void tree_drop_root(Tree *t, uint32_t i)
{
    for (uint32_t k = 0; k < t->nroots; k++)
        if (t->roots[k] == i) {
            uint64_t f = 0, d = 0;
            count_subtree(t, i, &f, &d);
            t->files -= f; t->dirs -= d; t->bytes -= t->n[i].size;
            t->n[i].island = 0;
            t->roots[k] = t->roots[--t->nroots];
            if (t->ngone == 64) { memmove(t->gone, t->gone + 1, 63 * sizeof *t->gone); t->ngone--; }   /* the oldest is let go */
            t->gone[t->ngone++] = i;
            return;
        }
}

/* The same drive (or share) back at the same place: its old nodes come back
 * instead of a second copy being read (nodes are never freed, so each copy
 * would stay for good). What changed meanwhile is for the caller to read again. */
uint32_t tree_revive_root(Tree *t, const char *path)
{
    if (t->nroots >= 64) return NONE;
    for (uint32_t k = t->ngone; k-- > 0;) {
        uint32_t i = t->gone[k];
        if (strcmp(tree_name(t, i), path)) continue;
        memmove(t->gone + k, t->gone + k + 1, (t->ngone - k - 1) * sizeof *t->gone);
        t->ngone--;
        uint64_t f = 0, d = 0;
        count_subtree(t, i, &f, &d);
        t->files += f; t->dirs += d; t->bytes += t->n[i].size;
        tree_add_root(t, i);
        return i;
    }
    return NONE;
}

uint32_t tree_root_at(const Tree *t, const char *path)
{
    for (uint32_t k = 0; k < t->nroots; k++)
        if (!strcmp(tree_name(t, t->roots[k]), path)) return t->roots[k];
    return NONE;
}

/* is a inside b (or b itself)? */
int tree_within(const Tree *t, uint32_t a, uint32_t b)
{
    for (; a != NONE; a = t->n[a].parent) if (a == b) return 1;
    return 0;
}

const char *tree_type(const Tree *t, uint32_t i)
{
    const char *nm = tree_name(t, i), *dot = strrchr(nm, '.');
    if (!dot || dot == nm) return "";
    return !strcasecmp(dot, ".jpeg") ? ".jpg" : dot;
}

/* no extension: programs apart from the rest; links are never the same type as files */
int tree_same_type(const Tree *t, uint32_t a, uint32_t b)
{
    const char *x = tree_type(t, a);
    return t->n[a].kind == t->n[b].kind && !strcasecmp(x, tree_type(t, b)) && (*x || t->n[a].cat == t->n[b].cat);
}

/* opened archives: where their insides really are */
static struct { uint32_t id; char *path; } alias[64];
static int nalias;

void tree_set_alias(uint32_t i, const char *path)
{
    for (int k = 0; k < nalias; k++)
        if (alias[k].id == i) { free(alias[k].path); alias[k] = alias[--nalias]; break; }
    if (path && nalias < 64) { alias[nalias].id = i; alias[nalias++].path = strdup(path); }
}

const char *tree_alias(uint32_t i)
{
    for (int k = 0; k < nalias; k++) if (alias[k].id == i) return alias[k].path;
    return NULL;
}

void tree_set_kind(Tree *t, uint32_t i, int kind)
{
    Node *n = &t->n[i];
    if (n->kind == kind) return;
    uint32_t p = n->parent;
    if (p == NONE) { n->kind = (uint8_t)kind; return; }
    unlink_node(t, i);
    n->kind = (uint8_t)kind;
    link_sorted(t, i, p);                             /* among the folders now, or the files again */
}

/* a folder by its full path (as the scan has found it so far), or NONE */
uint32_t tree_find(const Tree *t, const char *path)
{
    uint32_t at = NONE;                              /* the top folder it's in (the deepest, if nested) */
    size_t l = 0, best = 0;
    for (uint32_t k = 0; k < t->nroots; k++) {
        const char *root = tree_name(t, t->roots[k]);
        size_t rl = strlen(root);
        if (rl == 1) rl = 0;                         /* "/" */
        if (strncmp(path, root, rl) || (path[rl] && path[rl] != '/')) continue;
        if (at == NONE || rl > best) { at = t->roots[k]; best = rl; l = rl; }
    }
    for (int k = 0; k < nalias; k++) {               /* inside an opened archive */
        size_t al = strlen(alias[k].path);
        if (!strncmp(path, alias[k].path, al) && (path[al] == '/' || !path[al]) && al > l) { at = alias[k].id; l = al; }
    }
    if (at == NONE) return NONE;
    for (const char *s = path + l; *s;) {
        while (*s == '/') s++;
        size_t n = strcspn(s, "/");
        if (!n) break;
        uint32_t c = t->n[at].first;
        for (; c != NONE; c = t->n[c].next) {
            const char *nm = tree_name(t, c);
            if (t->n[c].kind == K_DIR && !strncmp(nm, s, n) && !nm[n]) break;
        }
        if (c == NONE) return NONE;
        at = c;
        s += n;
    }
    return at;
}


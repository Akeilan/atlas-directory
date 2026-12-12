#define _GNU_SOURCE
#include "tree.h"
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
        if (p->last == NONE) p->first = i; else t->n[p->last].next = i;
        p->last = i;
        if (kind == K_DIR) p->ndirs++; else p->nfiles++;
        if (kind != K_DIR) {
            /* a folder's size includes everything inside it */
            for (uint32_t a = parent; a != NONE; a = t->n[a].parent) t->n[a].size += size;
        }
    }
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
        if (!show_hidden && n->hidden && a != 0) return 0;
        if (a != i && n->collapsed) return 0;
    }
    return 1;
}

/* Move node i under a new parent folder (after the file itself was moved on
 * disk): unlink, fix sizes and counts on both sides, insert in name order. */
void tree_move(Tree *t, uint32_t i, uint32_t to)
{
    Node *n = &t->n[i];
    uint32_t from = n->parent;
    if (from == NONE || to == NONE || from == to) return;

    Node *p = &t->n[from];                       /* unlink from the old parent */
    uint32_t prev = NONE;
    for (uint32_t c = p->first; c != NONE && c != i; c = t->n[c].next) prev = c;
    if (prev == NONE) p->first = n->next; else t->n[prev].next = n->next;
    if (p->last == i) p->last = prev;
    if (n->kind == K_DIR) p->ndirs--; else p->nfiles--;
    for (uint32_t a = from; a != NONE; a = t->n[a].parent) t->n[a].size -= n->size;

    Node *q = &t->n[to];                         /* files first, then folders, by name */
    const char *nm = tree_name(t, i);
    prev = NONE;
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
    for (uint32_t a = to; a != NONE; a = t->n[a].parent) t->n[a].size += n->size;
}

/* is a inside b (or b itself)? */
int tree_within(const Tree *t, uint32_t a, uint32_t b)
{
    for (; a != NONE; a = t->n[a].parent) if (a == b) return 1;
    return 0;
}

/* Atlas: the folder tree, as one flat array of nodes. */
#ifndef FS_TREE_H
#define FS_TREE_H
#include <stdint.h>
#include <stddef.h>

#define NONE 0xffffffffu

enum { K_DIR, K_FILE, K_LINK, K_OTHER };
enum { C_DIR, C_IMAGE, C_VIDEO, C_AUDIO, C_DOC, C_CODE, C_ARCHIVE, C_EXEC, C_OTHER, C_COUNT };

enum { O_NAME, O_NEWEST, O_TYPE, O_COUNT };

typedef struct {
    uint32_t parent, first, last, next;   /* tree links */
    uint32_t name;                        /* offset into the name arena */
    uint32_t nfiles, ndirs;               /* direct children */
    uint64_t size;                        /* files: size; folders: everything inside */
    int64_t  mtime;
    uint8_t  kind, cat, scanned, collapsed, hidden;
    uint8_t  other_fs : 1, order : 2;     /* order: how the files on a folder's platform are arranged */
    uint8_t  ghost : 1;                   /* not on disk: where a file being saved will go */
    uint8_t  island : 1;                  /* a top folder that's in the picture (the start folder, or a drive) */
    uint8_t  arm : 2;                     /* which arm of the plus it stands on: 0 ahead, 1 right, 2 behind, 3 left */
    uint8_t  has_spot : 1;                /* ox, oz: where it stood last time, from its folder */
    uint8_t  net : 1;                     /* on the network (or a phone): read only when opened, drawn in the sky */
    uint8_t  arch : 1;                    /* an archive, opened: a folder for now, its insides read through gvfs */
    uint8_t  inarch : 1;                  /* inside an opened archive: look and copy, don't change; not in the totals */
    uint16_t opened;                      /* order folders were opened in: later = further back */
    /* layout (folders: platform; files: box) */
    float x, z, w, d, h, span;
    float area;
    float ox, oz;                           /* folders: ground taken by it and all that's open under it */
} Node;

typedef struct {
    Node    *n;
    uint32_t count;
    char    *names;
    size_t   names_len, names_cap;
    uint64_t files, dirs, bytes;          /* totals so far */
    uint32_t roots[64], nroots;           /* top folders: node 0 first, then mounted drives */
    uint32_t gone[64], ngone;             /* top folders whose drive went away: kept to take back when it returns */
} Tree;

void        tree_init(Tree *t);
uint32_t    tree_add(Tree *t, uint32_t parent, const char *name, int kind, uint64_t size,
                     int64_t mtime, int exec);
const char *tree_name(const Tree *t, uint32_t i);
int         tree_path(const Tree *t, uint32_t i, char *buf, size_t len);
int         tree_visible(const Tree *t, uint32_t i, int show_hidden);
void        tree_move(Tree *t, uint32_t i, uint32_t to);
void        tree_remove(Tree *t, uint32_t i);
void        tree_restore(Tree *t, uint32_t i, uint32_t to);
uint32_t    tree_add_sorted(Tree *t, uint32_t parent, const char *name, int kind, uint64_t size,
                            int64_t mtime, int exec);
void        tree_rename(Tree *t, uint32_t i, const char *name);
void        tree_set_file(Tree *t, uint32_t i, uint64_t size, int64_t mtime);
int         tree_alive(const Tree *t, uint32_t i);
const char *tree_type(const Tree *t, uint32_t i);               /* ".jpg", or "" without an extension */
int         tree_same_type(const Tree *t, uint32_t a, uint32_t b);
uint32_t    tree_find(const Tree *t, const char *path);          /* a folder by its full path, or NONE */
int         tree_within(const Tree *t, uint32_t a, uint32_t b);
void        tree_add_root(Tree *t, uint32_t i);                 /* a new top folder (a drive) */
void        tree_drop_root(Tree *t, uint32_t i);                /* its drive went away: out of the picture */
uint32_t    tree_root_at(const Tree *t, const char *path);      /* the top folder with exactly this path, or NONE */
uint32_t    tree_revive_root(Tree *t, const char *path);        /* a gone top folder at this path, back in the picture (NONE: none) */
void        tree_set_alias(uint32_t i, const char *path);       /* what's inside node i is really at path (NULL: no longer) */
const char *tree_alias(uint32_t i);
void        tree_set_kind(Tree *t, uint32_t i, int kind);       /* an archive turning into a folder and back */

#endif

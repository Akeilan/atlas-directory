/* tree.c: adding, renaming, taking out and putting back, moving, drives going
 * and coming back, finding folders by path, and the totals through all of it. */
#define _GNU_SOURCE
#include "../src/tree.h"
#include "check.h"

/* the names in a folder, in its order, joined by spaces */
static const char *names(const Tree *t, uint32_t dir)
{
    static char out[1024];
    size_t o = 0;
    out[0] = 0;
    for (uint32_t c = t->n[dir].first; c != NONE; c = t->n[c].next)
        o += (size_t)snprintf(out + o, sizeof out - o, "%s%s", o ? " " : "", tree_name(t, c));
    return out;
}

/* the totals and folder sizes, counted again from scratch, against what the tree keeps */
static uint64_t recount(const Tree *t, uint32_t i, uint64_t *files, uint64_t *dirs)
{
    const Node *n = &t->n[i];
    if (n->kind == K_DIR) (*dirs)++; else { (*files)++; return n->size; }
    uint64_t sum = 0, nf = 0, nd = 0;
    for (uint32_t c = n->first; c != NONE; c = t->n[c].next) {
        sum += recount(t, c, files, dirs);
        if (t->n[c].kind == K_DIR) nd++; else nf++;
    }
    CHECK_EQ(n->size, sum);
    CHECK_EQ(n->nfiles, nf);
    CHECK_EQ(n->ndirs, nd);
    return sum;
}

static void check_totals(const Tree *t)
{
    uint64_t files = 0, dirs = 0, bytes = 0;
    for (uint32_t k = 0; k < t->nroots; k++) bytes += recount(t, t->roots[k], &files, &dirs);
    CHECK_EQ(t->files, files);
    CHECK_EQ(t->dirs, dirs);
    CHECK_EQ(t->bytes, bytes);
}

int main(void)
{
    Tree t;
    char p[4096];
    tree_init(&t);

    /* /home/me: x.txt, y.jpg (files), then a, b (folders), in the order the scan
     * adds them; a/deep/z.mp3 */
    uint32_t root = tree_add(&t, NONE, "/home/me", K_DIR, 0, 0, 0);
    tree_add_root(&t, root);
    CHECK_EQ(root, 0);
    uint32_t x = tree_add(&t, root, "x.txt", K_FILE, 100, 10, 0);
    uint32_t y = tree_add(&t, root, "y.jpg", K_FILE, 2000, 20, 0);
    uint32_t a = tree_add(&t, root, "a", K_DIR, 0, 0, 0);
    uint32_t b = tree_add(&t, root, "b", K_DIR, 0, 0, 0);
    uint32_t deep = tree_add(&t, a, "deep", K_DIR, 0, 0, 0);
    uint32_t z = tree_add(&t, deep, "z.mp3", K_FILE, 30000, 30, 0);
    uint32_t prog = tree_add(&t, b, "run", K_FILE, 7, 0, 1);

    CHECK_EQ(t.files, 4);
    CHECK_EQ(t.dirs, 4);
    CHECK_EQ(t.bytes, 32107);
    CHECK_EQ(t.n[root].size, 32107);
    CHECK_EQ(t.n[a].size, 30000);
    check_totals(&t);

    /* what tree_add works out */
    CHECK_EQ(t.n[x].cat, C_DOC);
    CHECK_EQ(t.n[y].cat, C_IMAGE);
    CHECK_EQ(t.n[z].cat, C_AUDIO);
    CHECK_EQ(t.n[prog].cat, C_EXEC);
    CHECK_EQ(t.n[a].cat, C_DIR);
    CHECK_EQ(t.n[a].collapsed, 1);
    CHECK_EQ(t.n[root].collapsed, 0);
    CHECK(t.n[x].size == 100 && t.n[a].nfiles == 0 && t.n[a].ndirs == 1);
    CHECK_STR(tree_type(&t, x), ".txt");
    CHECK(tree_same_type(&t, x, x) && !tree_same_type(&t, x, y));

    /* paths, and folders found by path */
    CHECK_EQ(tree_path(&t, z, p, sizeof p), 0);
    CHECK_STR(p, "/home/me/a/deep/z.mp3");
    CHECK_EQ(tree_path(&t, root, p, sizeof p), 0);
    CHECK_STR(p, "/home/me");
    CHECK_EQ(tree_path(&t, z, p, 8), -1);              /* doesn't fit */
    CHECK_EQ(tree_find(&t, "/home/me"), root);
    CHECK_EQ(tree_find(&t, "/home/me/"), root);
    CHECK_EQ(tree_find(&t, "/home/me/a/deep"), deep);
    CHECK_EQ(tree_find(&t, "/home/me//a/deep/"), deep);
    CHECK_EQ(tree_find(&t, "/home/me/a/nothere"), NONE);
    CHECK_EQ(tree_find(&t, "/home/me/x.txt"), NONE);   /* folders only */
    CHECK_EQ(tree_find(&t, "/home/meow"), NONE);       /* not a prefix match */
    CHECK_EQ(tree_find(&t, "/elsewhere"), NONE);
    CHECK(tree_within(&t, z, a) && tree_within(&t, a, a) && !tree_within(&t, a, b));
    CHECK(tree_alive(&t, z) && !tree_alive(&t, NONE));

    /* sorted adds: files first, then folders, each by name without case */
    uint32_t c = tree_add_sorted(&t, root, "C", K_DIR, 0, 0, 0);
    uint32_t m = tree_add_sorted(&t, root, "m.TXT", K_FILE, 5, 0, 0);
    CHECK_STR(names(&t, root), "m.TXT x.txt y.jpg a b C");
    check_totals(&t);

    /* renames: back in sorted place, hidden from the dot, type from the extension */
    tree_rename(&t, x, ".hidden.png");
    CHECK_STR(tree_name(&t, x), ".hidden.png");
    CHECK_STR(names(&t, root), ".hidden.png m.TXT y.jpg a b C");
    CHECK_EQ(t.n[x].hidden, 1);
    CHECK_EQ(t.n[x].cat, C_IMAGE);
    tree_rename(&t, a, "zz");
    CHECK_STR(names(&t, root), ".hidden.png m.TXT y.jpg b C zz");
    CHECK_EQ(tree_find(&t, "/home/me/zz/deep"), deep);
    CHECK_EQ(tree_find(&t, "/home/me/a/deep"), NONE);
    CHECK_EQ(tree_path(&t, z, p, sizeof p), 0);
    CHECK_STR(p, "/home/me/zz/deep/z.mp3");
    check_totals(&t);

    /* a file changing size */
    tree_set_file(&t, y, 2500, 21);
    CHECK_EQ(t.n[root].size, 32107 - 100 + 100 + 5 + 500);
    check_totals(&t);

    /* take a folder out and put it back */
    uint64_t f0 = t.files, d0 = t.dirs, b0 = t.bytes;
    tree_remove(&t, a);
    CHECK_EQ(t.n[a].parent, NONE);
    CHECK_EQ(t.files, f0 - 1);
    CHECK_EQ(t.dirs, d0 - 2);
    CHECK_EQ(t.bytes, b0 - 30000);
    CHECK(!tree_alive(&t, z));
    CHECK_EQ(tree_find(&t, "/home/me/zz"), NONE);
    check_totals(&t);
    tree_remove(&t, a);                                 /* twice: nothing more happens */
    CHECK_EQ(t.files, f0 - 1);
    tree_restore(&t, a, root);
    CHECK(t.files == f0 && t.dirs == d0 && t.bytes == b0);
    CHECK_STR(names(&t, root), ".hidden.png m.TXT y.jpg b C zz");
    CHECK(tree_alive(&t, z));
    check_totals(&t);
    tree_restore(&t, a, root);                          /* already back: nothing happens */
    CHECK(t.files == f0 && t.dirs == d0 && t.bytes == b0);

    /* take a file out and put it back somewhere else */
    tree_remove(&t, m);
    CHECK_EQ(t.files, f0 - 1);
    tree_restore(&t, m, c);
    CHECK_EQ(t.files, f0);
    CHECK_EQ(t.n[c].size, 5);
    check_totals(&t);

    /* moves: the sizes go along, the totals stay */
    tree_move(&t, deep, b);
    CHECK_EQ(t.n[deep].parent, b);
    CHECK_EQ(t.n[a].size, 0);
    CHECK_EQ(t.n[b].size, 30007);
    CHECK_STR(names(&t, b), "run deep");
    CHECK_EQ(tree_find(&t, "/home/me/b/deep"), deep);
    CHECK(t.files == f0 && t.dirs == d0 && t.bytes == b0);
    check_totals(&t);
    tree_move(&t, y, deep);
    CHECK_STR(names(&t, deep), "y.jpg z.mp3");
    CHECK_EQ(t.n[b].size, 32507);
    check_totals(&t);
    tree_move(&t, y, deep);                             /* already there */
    CHECK_STR(names(&t, deep), "y.jpg z.mp3");

    /* a folder turning into a file and back (an archive opened and closed) */
    tree_set_kind(&t, c, K_FILE);
    CHECK_STR(names(&t, root), ".hidden.png C b zz");     /* m.TXT is in C now, y.jpg in deep */
    tree_set_kind(&t, c, K_DIR);
    CHECK_STR(names(&t, root), ".hidden.png b C zz");

    /* a drive: added, gone, back; the totals follow it */
    uint32_t drv = tree_add(&t, NONE, "/media/usb", K_DIR, 0, 0, 0);
    tree_add_root(&t, drv);
    uint32_t dd = tree_add(&t, drv, "photos", K_DIR, 0, 0, 0);
    tree_add(&t, dd, "p1.png", K_FILE, 400, 0, 0);
    tree_add(&t, drv, "notes.md", K_FILE, 60, 0, 0);
    CHECK_EQ(t.nroots, 2);
    CHECK_EQ(t.files, f0 + 2);
    CHECK_EQ(t.dirs, d0 + 2);
    CHECK_EQ(t.bytes, b0 + 460);
    check_totals(&t);
    CHECK_EQ(tree_root_at(&t, "/media/usb"), drv);
    CHECK_EQ(tree_find(&t, "/media/usb/photos"), dd);

    tree_drop_root(&t, drv);
    CHECK_EQ(t.nroots, 1);
    CHECK_EQ(t.ngone, 1);
    CHECK(t.files == f0 && t.dirs == d0 && t.bytes == b0);
    CHECK_EQ(t.n[drv].island, 0);
    CHECK(!tree_alive(&t, dd));
    CHECK_EQ(tree_root_at(&t, "/media/usb"), NONE);
    CHECK_EQ(tree_find(&t, "/media/usb/photos"), NONE);
    check_totals(&t);
    tree_drop_root(&t, drv);                            /* not a root any more: nothing happens */
    CHECK(t.ngone == 1 && t.files == f0);

    CHECK_EQ(tree_revive_root(&t, "/media/other"), NONE);
    CHECK_EQ(tree_revive_root(&t, "/media/usb"), drv);
    CHECK_EQ(t.nroots, 2);
    CHECK_EQ(t.ngone, 0);
    CHECK_EQ(t.files, f0 + 2);
    CHECK_EQ(t.dirs, d0 + 2);
    CHECK_EQ(t.bytes, b0 + 460);
    CHECK(tree_alive(&t, dd));
    CHECK_EQ(tree_find(&t, "/media/usb/photos"), dd);
    check_totals(&t);
    CHECK_EQ(tree_revive_root(&t, "/media/usb"), NONE);   /* only once */

    /* a drive inside the start folder: the deepest top folder wins */
    uint32_t inner = tree_add(&t, NONE, "/home/me/b/mnt", K_DIR, 0, 0, 0);
    tree_add_root(&t, inner);
    uint32_t in1 = tree_add(&t, inner, "in", K_DIR, 0, 0, 0);
    CHECK_EQ(tree_find(&t, "/home/me/b/mnt/in"), in1);
    CHECK_EQ(tree_find(&t, "/home/me/b/deep"), deep);
    check_totals(&t);

    /* the whole file system as the start folder */
    Tree u;
    tree_init(&u);
    uint32_t slash = tree_add(&u, NONE, "/", K_DIR, 0, 0, 0);
    tree_add_root(&u, slash);
    uint32_t etc = tree_add(&u, slash, "etc", K_DIR, 0, 0, 0);
    tree_add(&u, etc, "fstab", K_FILE, 1, 0, 0);
    CHECK_EQ(tree_find(&u, "/etc"), etc);
    CHECK_EQ(tree_find(&u, "/"), slash);
    CHECK_EQ(tree_path(&u, etc, p, sizeof p), 0);
    CHECK_STR(p, "/etc");

    return check_done("tree");
}

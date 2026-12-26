/* Atlas: file actions: copy and paste, archives, the Trash, renaming several,
 * new files and folders. Split from main.c. */
#define _GNU_SOURCE
#include "app.h"

static uint32_t capclip;

/* the folder something dropped or pasted at would land in */
uint32_t folder_of(uint32_t i)
{
    if (i == NONE || i >= tree.count) return NONE;
    return tree.n[i].kind == K_DIR ? i : tree.n[i].parent;
}

uint32_t drop_target(void) { return folder_of(hover); }

uint32_t here(void)                    /* the folder you're at */
{
    return focus != NONE && !desk_mode ? focus : 0;   /* the desktop is always at its own folder */
}

static void clip_set(const uint32_t *t, int n, int cut, const char *what);

void do_copy(uint32_t i, int cut)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    if (!n) { say("Nothing to copy: point at something or select it first"); return; }
    if (cut && arch_locked(t, n, "cut")) return;
    clip_set(t, n, cut, NULL);
}

static void clip_set(const uint32_t *t, int n, int cut, const char *what)
{
    if ((uint32_t)n > capclip) { capclip = (uint32_t)n * 2; clip = realloc(clip, capclip * sizeof *clip); }
    memcpy(clip, t, (size_t)n * sizeof *clip);
    nclip = (uint32_t)n; clip_cut = cut;
    char **paths = calloc((size_t)n, sizeof *paths), p[PATH_MAX];   /* and for other programs too */
    int np = 0;
    for (int k = 0; k < n; k++) if (!tree_path(&tree, t[k], p, sizeof p)) paths[np++] = strdup(p);
    xshare_offer(paths, np, cut);
    for (int k = 0; k < np; k++) free(paths[k]);
    free(paths);
    char msg[PATH_MAX + 64];
    if (what) snprintf(msg, sizeof msg, "Copied what's in %s: point at a folder and press Ctrl+V", what);
    else if (n == 1) snprintf(msg, sizeof msg, "%s %s: point at a folder and press Ctrl+V", cut ? "Cut" : "Copied", tree_name(&tree, t[0]));
    else snprintf(msg, sizeof msg, "%s %d items: point at a folder and press Ctrl+V", cut ? "Cut" : "Copied", n);
    say(msg);
}

void paste_ours(uint32_t to)
{
    if (!nclip) { say("Nothing to paste: copy (Ctrl+C) or cut (Ctrl+X) something first"); return; }
    if (arch_locked(&to, 1, "paste into")) return;
    open_dest(to);
    if (clip_cut) {
        if (ops_move(clip, (int)nclip, to)) { nclip = 0; relayout_soon(); }
    } else {
        ops_copy(clip, (int)nclip, to);
        say(nclip == 1 ? "Copying…" : "Copying them…");
    }
}

void do_paste(uint32_t to)
{
    if (to == NONE) to = here();
    if (save_mode) return;
    if (arch_locked(&to, 1, "paste into")) return;
    if (!xshare_ours()) { paste_to = to; xshare_ask(); return; }   /* another program's: ask it what */
    paste_ours(to);
}

/* ---- archives: opened in place (read-only), extracted, made --------------------------- */

static struct { uint32_t id; int act, mounted; } awaits[32];   /* opening, and what to do once it's read */
static int nawait;
static uint32_t arch_ids[64];                   /* the archives open now */
char *arch_file[64];                     /* and where each is, to close it should it vanish */
int narch;

int is_archive(uint32_t i)
{
    return i < tree.count && tree.n[i].kind == K_FILE && archive_can_open(tree_name(&tree, i));
}

/* inside an archive you can look and copy, nothing else; an open one stays as it is till it's closed */
int arch_locked(const uint32_t *ids, int n, const char *doing)
{
    for (int k = 0; k < n; k++) {
        if (ids[k] == NONE || ids[k] >= tree.count) continue;
        const Node *a = &tree.n[ids[k]];
        if (a->inarch) {
            (void)doing; say("What's in an archive can't be changed: copy it out, or extract the archive");
            return 1;
        }
        if (a->arch && strcmp(doing, "paste into")) {
            sayf("Close %s first (double-click it), then you can %s it", tree_name(&tree, ids[k]), doing);
            return 1;
        }
        if (a->arch) { say("An archive is read-only: paste somewhere else, or extract it first"); return 1; }
    }
    return 0;
}

static void arch_await(uint32_t i, int act)
{
    for (int k = 0; k < nawait; k++) if (awaits[k].id == i) { if (act) awaits[k].act = act; return; }
    if (nawait < 32) { awaits[nawait].id = i; awaits[nawait].act = act; awaits[nawait++].mounted = tree.n[i].arch; }
}

void arch_open(uint32_t i, int act)
{
    if (i == NONE || !tree_alive(&tree, i)) return;
    Node *n = &tree.n[i];
    if (n->arch) {                              /* open already */
        if (act) arch_await(i, act); else fly_to_node(i);
        return;
    }
    for (int k = 0; k < nawait; k++) if (awaits[k].id == i) { if (act) awaits[k].act = act; return; }   /* on its way */
    char p[PATH_MAX];
    if (tree_path(&tree, i, p, sizeof p)) return;
    arch_await(i, act);
    sayf("Opening %s…", tree_name(&tree, i));
    archive_mount(i, p);
}

void arch_fold(uint32_t i)
{
    for (int k = 0; k < narch; k++)              /* archives opened inside it go first */
        if (arch_ids[k] != i && tree_within(&tree, arch_ids[k], i)) { arch_fold(arch_ids[k]); k = -1; }
    char p[PATH_MAX];
    int have = !tree_path(&tree, i, p, sizeof p);   /* its own path: the file itself */
    Node *n = &tree.n[i];
    while (n->first != NONE) tree_remove(&tree, n->first);
    n->arch = 0;
    tree_set_kind(&tree, i, K_FILE);
    tree_set_alias(i, NULL);
    for (int k = 0; k < narch; k++)
        if (arch_ids[k] == i) { free(arch_file[k]); narch--; arch_ids[k] = arch_ids[narch]; arch_file[k] = arch_file[narch]; break; }
    for (int k = 0; k < nawait; k++) if (awaits[k].id == i) { awaits[k] = awaits[--nawait]; break; }
    uint32_t m = 0;                              /* the clipboard: nothing that's gone */
    for (uint32_t k = 0; k < nclip; k++) if (tree_alive(&tree, clip[k])) clip[m++] = clip[k];
    nclip = m;
    for (int k = 0; k < npins;) if (!tree_alive(&tree, pins[k])) pins[k] = pins[--npins]; else k++;
    if (have) archive_unmount(p);
    sel_prune(); prune_results();
    relayout_soon();
}

static int arch_inside(uint32_t i, uint32_t *ids, int max)   /* what's directly in it */
{
    int n = 0;
    for (uint32_t c = tree.n[i].first; c != NONE && n < max; c = tree.n[c].next) ids[n++] = c;
    return n;
}

static void extract_here(uint32_t i)
{
    uint32_t par = tree.n[i].parent;
    if (par == NONE || tree.n[par].inarch || tree.n[par].arch) { say("Extract it somewhere outside the archive: use Extract to…"); return; }
    char stem[NAME_MAX + 1];
    archive_stem(tree_name(&tree, i), stem, sizeof stem);
    uint32_t ids[4096];
    int n = arch_inside(i, ids, 4096);
    if (!n) { sayf("%s is empty", tree_name(&tree, i)); return; }
    uint32_t to = ops_make_folder(par, stem);  /* a folder of its own: nothing spills out loose */
    if (to == NONE) return;
    open_dest(to);
    relayout_soon();
    ops_copy(ids, n, to);
    sayf("Extracting %s into %s…", tree_name(&tree, i), tree_name(&tree, to));
}

static void extract_to(uint32_t i)
{
    uint32_t ids[4096];
    int n = arch_inside(i, ids, 4096);
    if (!n) { sayf("%s is empty", tree_name(&tree, i)); return; }
    clip_set(ids, n, 0, tree_name(&tree, i));
}

/* opened (or not), and what was waiting on it done once it's read */
int arch_poll(void)                      /* 1: something happened (redraw) */
{
    ArchiveJob j;
    int did = 0;
    while (archive_poll(&j)) {
        did = 1;
        if (j.kind == AJ_MADE) {
            const char *nm = strrchr(j.path, '/');
            nm = nm ? nm + 1 : j.path;
            if (!j.ok) { sayf("Couldn't make %s: %s", nm, j.err); continue; }
            char dir[PATH_MAX];
            snprintf(dir, sizeof dir, "%.*s", (int)(nm - 1 - j.path), j.path);
            uint32_t d = tree_find(&tree, dir);
            if (d != NONE) { ops_resync(d); relayout_soon(); }
            sayf("Made %s", nm);
            continue;
        }
        int w = -1;
        for (int k = 0; k < nawait; k++) if (awaits[k].id == j.id) w = k;
        if (w < 0 || !tree_alive(&tree, j.id) || tree.n[j.id].kind != K_FILE) {   /* gone meanwhile */
            if (j.ok && tree_alive(&tree, j.id) && !tree.n[j.id].arch) { char p[PATH_MAX]; if (!tree_path(&tree, j.id, p, sizeof p)) archive_unmount(p); }
            if (w >= 0) awaits[w] = awaits[--nawait];
            continue;
        }
        if (!j.ok) {
            sayf("Couldn't open %s: %s", tree_name(&tree, j.id), j.err);
            awaits[w] = awaits[--nawait];
            continue;
        }
        Node *n = &tree.n[j.id];
        n->arch = 1;                             /* first: what's read into it is inside it */
        tree_set_alias(j.id, j.path);
        tree_set_kind(&tree, j.id, K_DIR);
        n->collapsed = 0; n->scanned = 0;
        if (open_count < 65535) open_count++;
        n->opened = open_count;
        if (narch < 64) { char p[PATH_MAX]; arch_file[narch] = strdup(tree_path(&tree, j.id, p, sizeof p) ? "" : p); arch_ids[narch++] = j.id; }
        awaits[w].mounted = 1;
        scan_folder(scanner, j.id, j.path);
        relayout_soon();
        if (awaits[w].act == AX_LOOK) { pending_fly = j.id; awaits[w] = awaits[--nawait]; }
    }
    for (int k = 0; k < narch; k++) {           /* gone some other way (its folder to the Trash, say): let go of it */
        uint32_t i = arch_ids[k];
        if (tree_alive(&tree, i) && tree.n[i].arch) continue;
        tree_set_alias(i, NULL);
        if (tree.n[i].arch) { tree.n[i].arch = 0; tree_set_kind(&tree, i, K_FILE); }   /* should it ever come back: a file */
        if (arch_file[k][0]) archive_unmount(arch_file[k]);
        free(arch_file[k]); narch--; arch_ids[k] = arch_ids[narch]; arch_file[k] = arch_file[narch]; k--;
    }
    for (int k = 0; k < nawait; k++) {          /* read now: do what was asked */
        uint32_t i = awaits[k].id;
        if (!awaits[k].mounted || !tree_alive(&tree, i) || !tree.n[i].arch || !tree.n[i].scanned) continue;
        int act = awaits[k].act;
        awaits[k] = awaits[--nawait]; k--;
        if (act == AX_HERE) extract_here(i);
        else if (act == AX_TO) extract_to(i);
        did = 1;
    }
    return did;
}

void do_compress(uint32_t i, int fmt)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    if (!n) return;
    uint32_t par = tree.n[t[0]].parent;
    for (int k = 0; k < n; k++) {
        if (tree.n[t[k]].parent != par) { say("Select things in one folder to put them in one archive"); return; }
        if (tree.n[t[k]].arch) { sayf("Close %s first (double-click it)", tree_name(&tree, t[k])); return; }
    }
    if (par == NONE || tree.n[par].inarch || tree.n[par].arch) { say("An archive is read-only: a new one can't go in it"); return; }
    char dir[PATH_MAX], base[NAME_MAX + 1], out[NAME_MAX + 1], test[PATH_MAX];
    if (tree_path(&tree, par, dir, sizeof dir)) return;
    if (n == 1) {                               /* named after it (a file without its extension) */
        const char *nm = tree_name(&tree, t[0]), *dot = strrchr(nm, '.');
        if (tree.n[t[0]].kind == K_DIR || !dot || dot == nm) snprintf(base, sizeof base, "%s", nm);
        else snprintf(base, sizeof base, "%.*s", (int)(dot - nm), nm);
    } else {                                    /* named after the folder they're in */
        const char *sl = strrchr(dir, '/');
        snprintf(base, sizeof base, "%s", sl && sl[1] ? sl + 1 : "Archive");
    }
    const char *ext = archive_ext(fmt);
    struct stat sb;
    for (int k = 1; k < 1000; k++) {
        if (k == 1) snprintf(out, sizeof out, "%.200s%s", base, ext);
        else snprintf(out, sizeof out, "%.200s (%d)%s", base, k, ext);
        snprintf(test, sizeof test, "%s/%s", dir, out);
        if (safe_lstat(test, &sb)) break;
    }
    char **names = calloc((size_t)n, sizeof *names);
    for (int k = 0; k < n; k++) names[k] = (char *)tree_name(&tree, t[k]);
    archive_compress(names, n, dir, out, fmt);
    free(names);
    sayf("Compressing into %s…", out);
}

/* ---- the Trash: putting back, deleting for good ------------------------------------- */

void do_restore(uint32_t i)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    uint32_t tmp[n > 0 ? n : 1];
    int m = 0;
    for (int k = 0; k < n; k++) if (trash_top(t[k])) tmp[m++] = t[k];
    if (!m) { say("Only what's directly in the Trash can be put back"); return; }
    if (ops_restore(tmp, m)) { sel_prune(); prune_results(); relayout_soon(); }
}

int confirm_net;                         /* what's to go is on the network, where there's no Trash */

void ask_purge(uint32_t i)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    free(confirm_ids);
    confirm_ids = malloc(((size_t)n + 1) * sizeof *confirm_ids);
    nconfirm = 0;
    confirm_net = 0;
    for (int k = 0; k < n; k++)
        if (in_trash(t[k]) || tree.n[t[k]].net) { confirm_ids[nconfirm++] = t[k]; confirm_net |= tree.n[t[k]].net; }
    if (nconfirm) confirm = Q_PURGE;
}

/* Shift+Delete: anything, for good, after asking */
void ask_purge_any(uint32_t i)
{
    int n;
    uint32_t *t = targets_for(i, &n);
    free(confirm_ids);
    confirm_ids = malloc(((size_t)n + 1) * sizeof *confirm_ids);
    nconfirm = 0;
    confirm_net = 0;
    for (int k = 0; k < n; k++)
        if (!top(t[k]) && !trash_root(t[k]) && !tree.n[t[k]].inarch) { confirm_ids[nconfirm++] = t[k]; confirm_net |= tree.n[t[k]].net; }
    if (nconfirm) confirm = Q_PURGE;
    else say("Point at what to delete (or select it), then press Shift+Delete");
}

void ask_empty(void)
{
    uint64_t b;
    if (!trash_count(&b)) { say("The Trash is empty"); return; }
    confirm = Q_EMPTY;
}

void do_confirm(int yes)
{
    int q = confirm;
    confirm = Q_NONE;
    if (q == Q_LAUNCH || q == Q_RUN) {
        if (!yes) return;
        if (q == Q_LAUNCH) { launcher_trust(confirm_path); launch_desktop_file(confirm_path); }
        else run_program(confirm_path, 0);
        recent_add(confirm_path);
        return;
    }
    if (!yes) { say(q == Q_EMPTY ? "Left the Trash as it was" : "Kept them"); return; }
    if (q == Q_PURGE) {
        for (int k = 0; k < nconfirm;) if (!tree_alive(&tree, confirm_ids[k])) confirm_ids[k] = confirm_ids[--nconfirm]; else k++;
        ops_purge(confirm_ids, nconfirm);
    } else if (q == Q_EMPTY) {                 /* everything in every Trash, as it is on disk */
        char **src = NULL, dir[PATH_MAX], p[PATH_MAX];
        int n = 0;
        for (int k = 0; k < trashes.nparts; k++) {
            uint32_t r = trashes.root[k];
            if (r == NONE || tree_path(&tree, r, dir, sizeof dir)) continue;
            int fd = trash_open_files(dir);       /* checked again: it may have become a link since */
            if (fd < 0) continue;
            DIR *d = fdopendir(fd);
            if (!d) { close(fd); continue; }
            struct dirent *e;
            while (d && (e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p) continue;
                src = realloc(src, (size_t)(n + 1) * sizeof *src);
                src[n++] = strdup(p);
            }
            if (d) closedir(d);
        }
        ops_purge_paths(src, n);
        for (int k = 0; k < n; k++) free(src[k]);
        free(src);
    }
}

void do_trash(uint32_t i)
{
    {
        int n, all = 1;
        uint32_t *t = targets_for(i, &n);
        int net = 0;
        for (int k = 0; k < n; k++) { if (!in_trash(t[k])) all = 0; net |= tree.n[t[k]].net; }
        if (n && (all || net)) { ask_purge(i); return; }   /* already in the Trash, or on the network (no Trash there): delete for good? */
    }
    int n;
    uint32_t *t = targets_for(i, &n);
    if (!n) return;
    if (arch_locked(t, n, "delete")) return;
    uint32_t tmp[n];                          /* the selection changes as they go */
    memcpy(tmp, t, (size_t)n * sizeof *tmp);
    if (ops_trash(tmp, n)) { sel_prune(); prune_results(); refresh_islands(); }
}

/* ---- renaming several at once ---------------------------------------------------------
 * One line, two ways:  a name with # for a number and * for each one's own name
 * ("Trip ##" → Trip 01.jpg, Trip 02.jpg; "* small" → IMG_4 small.jpg), the extension
 * kept;  or  old/new  to replace text in every name (a name can't hold a /). */
uint32_t *batch_ids;
int nbatch;

static int batch_cmp(const void *a, const void *b)   /* the map's own order: folder, then place in it */
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    if (tree.n[x].parent != tree.n[y].parent) return tree.n[x].parent < tree.n[y].parent ? -1 : 1;
    for (uint32_t c = tree.n[tree.n[x].parent].first; c != NONE; c = tree.n[c].next) {
        if (c == x) return -1;
        if (c == y) return 1;
    }
    return 0;
}

/* the new names for what's typed; NULL and why, if it can't be done */
char **batch_names(const char *pat, char *why, size_t wl)
{
    why[0] = 0;
    if (!pat[0]) { snprintf(why, wl, "type a name with # for a number, or old/new to replace"); return NULL; }
    const char *slash = strchr(pat, '/');
    int count = 0, star = strchr(pat, '*') != NULL;
    for (const char *c = pat; *c; c++) if (*c == '#') count = 1;
    if (!slash && !count && !star) { snprintf(why, wl, "they can't all have one name: add # to number them, or * for their own"); return NULL; }
    char **out = calloc((size_t)nbatch, sizeof *out);
    int digits = 1;
    for (int m = nbatch; m >= 10; m /= 10) digits++;
    for (int k = 0; k < nbatch; k++) {
        const char *nm = tree_name(&tree, batch_ids[k]);
        GString *g = g_string_new(NULL);
        if (slash) {                                  /* old/new: everywhere in the name */
            size_t fl = (size_t)(slash - pat);
            const char *rep = slash + 1;
            if (!fl) { g_string_free(g, TRUE); snprintf(why, wl, "type what to replace before the /"); goto bad; }
            for (const char *c = nm; *c;) {
                if (!strncmp(c, pat, fl)) { g_string_append(g, rep); c += fl; }
                else g_string_append_c(g, *c++);
            }
        } else {
            const char *dot = tree.n[batch_ids[k]].kind == K_DIR ? NULL : strrchr(nm, '.');
            if (dot == nm) dot = NULL;
            size_t stem = dot ? (size_t)(dot - nm) : strlen(nm);
            for (const char *c = pat; *c;) {
                if (*c == '*') { g_string_append_len(g, nm, (gssize)stem); c++; }
                else if (*c == '#') {
                    int run = 0;
                    while (*c == '#') { run++; c++; }
                    g_string_append_printf(g, "%0*d", run > digits ? run : (run == 1 ? 1 : digits), k + 1);
                } else g_string_append_c(g, *c++);
            }
            if (dot) g_string_append(g, dot);         /* the extension stays */
        }
        out[k] = g_string_free(g, FALSE);
        if (!out[k][0] || strlen(out[k]) > NAME_MAX) { snprintf(why, wl, "\"%s\" can't be a name", out[k]); k++; for (int q = 0; q < k; q++) g_free(out[q]); free(out); return NULL; }
        continue;
    bad:
        for (int q = 0; q < k; q++) g_free(out[q]);
        free(out);
        return NULL;
    }
    for (int k = 0; k < nbatch; k++)                  /* two the same in one folder: say so before trying */
        for (int q = 0; q < k; q++)
            if (tree.n[batch_ids[q]].parent == tree.n[batch_ids[k]].parent && !strcmp(out[q], out[k])) {
                snprintf(why, wl, "two would both be called %s", out[k]);
                for (int z = 0; z < nbatch; z++) g_free(out[z]);
                free(out);
                return NULL;
            }
    return out;
}

void batch_free(char **names) { if (!names) return; for (int k = 0; k < nbatch; k++) g_free(names[k]); free(names); }

int batch_go(void)                         /* Enter: 1 if done (the box closes) */
{
    char why[200];
    char **names = batch_names(edit_buf, why, sizeof why);
    if (!names) { say(why); return 0; }
    int same = 1;
    for (int k = 0; k < nbatch; k++) if (strcmp(names[k], tree_name(&tree, batch_ids[k]))) same = 0;
    if (same) { say("That leaves every name as it is"); batch_free(names); return 1; }
    if (ops_rename_many(batch_ids, names, nbatch)) relayout_soon();
    batch_free(names);
    return 1;
}

static void batch_start(uint32_t *ids, int n)
{
    free(batch_ids);
    batch_ids = malloc((size_t)n * sizeof *batch_ids);
    memcpy(batch_ids, ids, (size_t)n * sizeof *ids);
    nbatch = n;
    qsort(batch_ids, (size_t)n, sizeof *batch_ids, batch_cmp);
    start_edit(E_BATCH, NONE, "", 0);
}

void do_rename(uint32_t i)
{
    {
        int n;
        uint32_t *ids = targets_for(i, &n);
        if (n > 1) {                                  /* several: one pattern for them all */
            uint32_t tmp[n];
            memcpy(tmp, ids, (size_t)n * sizeof *tmp);
            for (int k = 0; k < n; k++)
                if (top(tmp[k]) || trash_top(tmp[k])) { say("Some of these can't be renamed here (a top folder, or in the Trash)"); return; }
            if (arch_locked(tmp, n, "rename")) return;
            batch_start(tmp, n);
            return;
        }
    }
    if (i == NONE && nsel == 1) i = sel[0];
    if (i == NONE || top(i)) { say("Point at what to rename (or select one thing), then press F2"); return; }
    if (arch_locked(&i, 1, "rename")) return;
    start_edit(E_RENAME, i, tree_name(&tree, i), 0);
}

/* naming something just made: its made-up name is marked, the first key replaces it,
 * and a file's extension stays put */
static void name_new(uint32_t f)
{
    start_edit(E_RENAME, f, tree_name(&tree, f), 0);
    edit_fresh = 1;
    char *dot = strrchr(edit_buf, '.');
    if (tree.n[f].kind != K_DIR && dot && dot != edit_buf) {
        snprintf(edit_tail, sizeof edit_tail, "%s", dot);
        *dot = 0;
        edit_cursor = (int)strlen(edit_buf);
    }
}

void do_new_folder(uint32_t in)
{
    if (in == NONE) in = here();
    if (arch_locked(&in, 1, "paste into")) return;
    if (tree.n[in].collapsed) open_dir(in);
    uint32_t f = ops_new_folder(in);
    if (f == NONE) return;
    desk_made(f);
    relayout_soon();
    name_new(f);
}

/* ---- new files: empty, or from ~/Templates ---------------------------------------- */

char tmpl_path[TMPL_MAX][PATH_MAX];
int ntmpl;

static int tmpl_cmp(const void *a, const void *b) { return g_utf8_collate(a, b); }

void tmpl_scan(void)                     /* the templates, by name: plain files, not hidden */
{
    ntmpl = 0;
    const char *d = g_get_user_special_dir(G_USER_DIRECTORY_TEMPLATES);
    char *fallback = NULL;
    if (!d || !strcmp(d, g_get_home_dir())) d = fallback = g_build_filename(g_get_home_dir(), "Templates", NULL);
    GDir *dir = g_dir_open(d, 0, NULL);
    const char *nm;
    char names[TMPL_MAX][PATH_MAX];
    while (dir && ntmpl < TMPL_MAX && (nm = g_dir_read_name(dir))) {
        if (nm[0] == '.') continue;
        char p[PATH_MAX];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", d, nm);
        if (safe_stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        snprintf(names[ntmpl++], PATH_MAX, "%s", p);
    }
    if (dir) g_dir_close(dir);
    qsort(names, (size_t)ntmpl, PATH_MAX, tmpl_cmp);
    memcpy(tmpl_path, names, sizeof names[0] * (size_t)ntmpl);
    g_free(fallback);
}

void do_new_file(uint32_t in, const char *tmpl)
{
    if (in == NONE) in = here();
    if (arch_locked(&in, 1, "paste into")) return;
    if (tree.n[in].collapsed) open_dir(in);
    const char *base = tmpl ? strrchr(tmpl, '/') + 1 : "New file";
    uint32_t f = ops_new_file(in, tmpl, base);
    if (f == NONE) return;
    desk_made(f);
    relayout_soon();
    name_new(f);
}

void do_link(uint32_t t)                 /* links beside them, "Link to X" */
{
    int n;
    uint32_t *ids = targets_for(t, &n);
    if (!n || tree.n[t].parent == NONE) return;
    uint32_t tmp[n], dir = tree.n[t].parent;
    memcpy(tmp, ids, (size_t)n * sizeof *tmp);
    if (arch_locked(&dir, 1, "paste into")) return;
    if (ops_make_links(tmp, n, dir)) relayout_soon();
}

void select_all_here(void)
{
    uint32_t d = here();
    sel_clear();
    for (uint32_t c = tree.n[d].first; c != NONE; c = tree.n[c].next)
        if (show_hidden || !tree.n[c].hidden) sel_add(c);
}

/* ---- right-click menu ---------------------------------------------------------- */

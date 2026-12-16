/* Atlas: the right-click menu, with Copy to, Move to, Send to, Scripts, Open
 * with and who may use it. Split from main.c. */
#define _GNU_SOURCE
#include "look.h"
#include "app.h"
#include "symbol.h"
#include "spots.h"

static int perm_mode;                          /* the menu is the tick boxes of who may use perm_id */
static uint32_t perm_id = NONE;
static unsigned perm_now;
static char perm_text[10];
static void perm_toggle(int bit);
static void perm_inside(void);
static int ow_make_usual = 0, ow_n = 0;
static char **ow_paths;
static int menu_x, menu_y;
#define MENU_ROW 28
static int cappins;

void add_item(int act, const char *label)
{
    if (nmenu >= MENU_MAX) return;
    menu_items[nmenu].act = act;
    snprintf(menu_items[nmenu].label, sizeof menu_items[nmenu].label, "%s", label);
    nmenu++;
}

static int pinned(uint32_t i)
{
    for (int k = 0; k < npins; k++) if (pins[k] == i) return 1;
    return 0;
}

static void pin(uint32_t i, int on)
{
    if (on && !pinned(i)) {
        if (npins == cappins) { cappins = cappins ? cappins * 2 : 16; pins = realloc(pins, (size_t)cappins * sizeof *pins); }
        pins[npins++] = i;
    }
    if (!on) for (int k = 0; k < npins; k++) if (pins[k] == i) { pins[k] = pins[--npins]; break; }
}

static char *act_paths[256], act_parent[PATH_MAX];
static int act_isdir[256], act_n, act_idx[MAX_ACT];
int nact;

void act_gather(uint32_t target)
{
    for (int k = 0; k < act_n; k++) free(act_paths[k]);
    act_n = nact = 0;
    char p[PATH_MAX];
    if (target == NONE) {
        if (tree_path(&tree, here(), act_parent, sizeof act_parent)) return;
    } else {
        int n;
        uint32_t *ids = targets_for(target, &n);
        for (int k = 0; k < n && act_n < 256; k++) {
            if (tree_path(&tree, ids[k], p, sizeof p)) continue;
            act_paths[act_n] = strdup(p);
            act_isdir[act_n++] = tree.n[ids[k]].kind == K_DIR;
        }
        if (!act_n || tree.n[ids[0]].parent == NONE || tree_path(&tree, tree.n[ids[0]].parent, act_parent, sizeof act_parent)) return;
    }
    actions_refresh();
    nact = actions_match(act_paths, act_isdir, act_n, act_parent, act_idx, MAX_ACT);
}

/* ---- what Copy to, Move to, Send to and Scripts act on: gathered as their menu opens ---- */
static char **pick_paths, pick_folder[PATH_MAX];
int pick_n;
static int pick_ndirs;
static char menu_head[96];                    /* a submenu's own heading ("Move 3 to"); "" for the usual */

static void pick_head(const char *verb)
{
    const char *nm = pick_n == 1 ? strrchr(pick_paths[0], '/') + 1 : NULL;
    if (nm) snprintf(menu_head, sizeof menu_head, "%s %.60s to", verb, nm);
    else snprintf(menu_head, sizeof menu_head, "%s %d to", verb, pick_n);
}

static int pick_gather(uint32_t target)
{
    for (int k = 0; k < pick_n; k++) free(pick_paths[k]);
    free(pick_paths);
    pick_paths = NULL; pick_n = pick_ndirs = 0; pick_folder[0] = 0;
    if (target == NONE) return tree_path(&tree, here(), pick_folder, sizeof pick_folder) == 0;
    int n;
    uint32_t *ids = targets_for(target, &n);
    char p[PATH_MAX];
    pick_paths = calloc((size_t)n + 1, sizeof *pick_paths);
    for (int k = 0; k < n; k++) {
        if (tree_path(&tree, ids[k], p, sizeof p)) continue;
        pick_paths[pick_n++] = strdup(p);
        if (tree.n[ids[k]].kind == K_DIR) pick_ndirs++;
    }
    if (pick_n && tree.n[ids[0]].parent != NONE) tree_path(&tree, tree.n[ids[0]].parent, pick_folder, sizeof pick_folder);
    return pick_n > 0;
}

/* where Copy to / Move to / Send to can put them */
static char dest_path[MENU_MAX][PATH_MAX];
static int ndest, dest_move;

static void dest_add(const char *label, const char *path)
{
    if (nmenu >= MENU_MAX || ndest >= MENU_MAX) return;
    for (int k = 0; k < ndest; k++) if (!strcmp(dest_path[k], path)) return;   /* once each */
    snprintf(dest_path[ndest], PATH_MAX, "%s", path);
    add_item(A_DEST + ndest++, label);
}

static void dest_drives(int removable_only)
{
    for (int d = 0; d < ndrv; d++) {
        if (drv[d].net || (removable_only && !drv[d].removable)) continue;
        for (int p = 0; p < drv[d].nparts; p++) {
            const Part *q = &drv[d].parts[p];
            if (!q->mounted || q->ro || !q->mount[0]) continue;
            if (!drv[d].removable && strncmp(q->mount, "/media/", 7) && strncmp(q->mount, "/run/media/", 11) && strncmp(q->mount, "/mnt/", 5)) continue;
            char l[96];
            snprintf(l, sizeof l, "Drive: %.40s   %.40s", q->name, q->mount);
            dest_add(l, q->mount);
        }
    }
}

static void dest_fill(int move)
{
    nmenu = 0; menu_sel = -1; ndest = 0; dest_move = move;
    pick_head(move ? "Move" : "Copy");
    add_item(A_DESTPATH, "Type a folder…   (Tab finishes it)");
    const char *home = g_get_home_dir(), *desk = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP);
    dest_add("Home", home);
    if (desk && strcmp(desk, home) && safe_is_dir(desk)) dest_add("Desktop", desk);
    char p[PATH_MAX], l[96];
    for (int k = 0; k < npins; k++)
        if (tree_alive(&tree, pins[k]) && !tree_path(&tree, pins[k], p, sizeof p)) {
            snprintf(l, sizeof l, "Pinned: %.80s", tree_name(&tree, pins[k]));
            dest_add(l, p);
        }
    dest_drives(0);
    menu_open = 1;
}

static void send_fill(void)
{
    nmenu = 0; menu_sel = -1; ndest = 0; dest_move = 0;
    pick_head("Send");
    char *mail = g_find_program_in_path("xdg-email");
    if (mail) add_item(A_EMAIL, pick_n > 1 ? "Email them…" : "Email it…");
    g_free(mail);
    dest_drives(1);
    if (!ndest) add_item(A_NOTHING, "(no removable drive is plugged in and mounted)");
    menu_open = 1;
}

/* copy or move what was picked into the folder dst */
void dest_go(const char *dst, int move)
{
    char real[PATH_MAX];
    struct stat st;
    if (safe_stat(dst, &st) || !S_ISDIR(st.st_mode)) { sayf("There's no folder at %s", dst); return; }
    if (!safe_realpath(dst, real)) snprintf(real, sizeof real, "%s", dst);
    for (int k = 0; k < pick_n; k++) {
        char r[PATH_MAX];
        const char *s = safe_realpath(pick_paths[k], r) ? r : pick_paths[k];
        size_t l = strlen(s);
        if (!strncmp(real, s, l) && (real[l] == '/' || !real[l])) { sayf("Can't %s a folder into itself", move ? "move" : "copy"); return; }
    }
    if (pick_n) ops_to_path(pick_paths, pick_n, real, move);
}

static void send_email(void)
{
    int nf = 0;
    char **argv = calloc((size_t)pick_n * 2 + 2, sizeof *argv);
    argv[nf++] = "xdg-email";
    for (int k = 0; k < pick_n; k++) {
        struct stat st;
        if (safe_stat(pick_paths[k], &st) || !S_ISREG(st.st_mode)) continue;
        argv[nf++] = "--attach";
        argv[nf++] = pick_paths[k];
    }
    if (nf == 1) say("Folders can't go by email: compress them first (Compress…), then send that");
    else {
        spawn(argv);
        if (pick_ndirs) say("Opening a new email with the files (folders left out: compress them to send them)");
        else say("Opening a new email with them attached");
    }
    free(argv);
}

/* ---- Scripts: as Nemo's, the runnable files in ~/.local/share/nemo/scripts
 * (folders there are submenus), run with the picked files ---- */
static char scr_path[MENU_MAX][PATH_MAX], scr_dir[PATH_MAX];
static int nscr;

static void scripts_root(char *out, size_t n) { snprintf(out, n, "%s/nemo/scripts", g_get_user_data_dir()); }

static int scr_cmp(const void *a, const void *b) { return g_utf8_collate(*(char *const *)a, *(char *const *)b); }

/* the scripts and non-empty folders in dir, sorted; how many */
static int scripts_list(const char *dir, char ***out)
{
    GDir *d = g_dir_open(dir, 0, NULL);
    const char *nm;
    char **v = NULL;
    int n = 0;
    while (d && (nm = g_dir_read_name(d))) {
        if (nm[0] == '.') continue;
        char p[PATH_MAX];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, nm);
        if (safe_stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { char **sub = NULL; int m = scripts_list(p, &sub); for (int k = 0; k < m; k++) free(sub[k]); free(sub); if (!m) continue; }
        else if (!S_ISREG(st.st_mode) || safe_access(p, X_OK)) continue;
        v = realloc(v, (size_t)(n + 1) * sizeof *v);
        v[n++] = strdup(nm);
    }
    if (d) g_dir_close(d);
    if (n) qsort(v, (size_t)n, sizeof *v, scr_cmp);
    *out = v;
    return n;
}

static int scripts_any(const char *dir)
{
    char root[PATH_MAX], **v = NULL;
    if (!dir) { scripts_root(root, sizeof root); dir = root; }
    int n = scripts_list(dir, &v);
    for (int k = 0; k < n; k++) free(v[k]);
    free(v);
    return n > 0;
}

static void scripts_fill(const char *dir)
{
    char **v = NULL;
    int n = scripts_list(dir, &v);
    snprintf(scr_dir, sizeof scr_dir, "%s", dir);
    nmenu = 0; menu_sel = -1; nscr = 0;
    char root[PATH_MAX];
    scripts_root(root, sizeof root);
    snprintf(menu_head, sizeof menu_head, "Scripts%s%.80s", strcmp(dir, root) ? " › " : "", strcmp(dir, root) ? strrchr(dir, '/') + 1 : "");
    for (int k = 0; k < n; k++) {
        if (nscr < MENU_MAX - 1) {
            char l[96];
            snprintf(scr_path[nscr], PATH_MAX, "%s/%s", dir, v[k]);
            int sub = safe_is_dir(scr_path[nscr]);
            snprintf(l, sizeof l, "%.80s%s", v[k], sub ? "   ›" : "");
            add_item(A_SCRIPT + nscr++, l);
        }
        free(v[k]);
    }
    free(v);
    add_item(A_SCRFOLDER, "      Open the scripts folder");
    menu_open = 1;
}

/* ---- the looks there are; picking one changes the look at once ---- */

static char **look_ids, **look_names;
static int nlooks;

static void looks_fill(void)
{
    look_list_free(look_ids, look_names, nlooks);
    nlooks = look_list(&look_ids, &look_names);
    nmenu = 0; menu_sel = -1;
    snprintf(menu_head, sizeof menu_head, "Look");
    for (int k = 0; k < nlooks && nmenu < MENU_MAX; k++) {
        char l[96];
        snprintf(l, sizeof l, "%.60s%s", look_names[k], strcmp(look_ids[k], look_id()) ? "" : "   · in use");
        add_item(A_LOOK + k, l);
    }
    menu_open = 1;
}

void look_switch(const char *id) { look_apply(id, 1); }

/* ---- the layouts there are; picking one lays everything out again with it ---- */

static char **layout_ids, **layout_names;
static int nlayouts;

static void layouts_fill(void)
{
    look_list_free(layout_ids, layout_names, nlayouts);
    nlayouts = layout_list(&layout_ids, &layout_names);
    nmenu = 0; menu_sel = -1;
    snprintf(menu_head, sizeof menu_head, "Layout");
    for (int k = 0; k < nlayouts && nmenu < MENU_MAX; k++) {
        char l[96];
        snprintf(l, sizeof l, "%.60s%s", layout_names[k], strcmp(layout_ids[k], layout_id()) ? "" : "   · in use");
        add_item(A_LAYOUT + k, l);
    }
    menu_open = 1;
}

void layout_switch(const char *id)
{
    if (!strcmp(id, layout_id())) return;
    if (layout_spots_moved) { spots_save(&tree); layout_spots_moved = 0; }   /* the old layout's, kept for it */
    if (layout_use(id)) { sayf("Couldn't load the layout %s (what went wrong is in the report)", id); return; }
    layout_remember(id);
    for (uint32_t i = 0; i < tree.count; i++) tree.n[i].has_spot = 0;     /* where folders stood is the old layout's */
    spots_load();                                                         /* this one's, from last time */
    relayout();
    fly_to_node(here());
    sayf("Layout: %s", layout_name());
}

/* remember: chosen here (and so for next time, and for every other Atlas); else
 * following one chosen in another Atlas */
void look_apply(const char *id, int remember)
{
    if (look_use(id)) { if (remember) sayf("There's no look called %s", id); return; }
    if (remember) look_remember(id);
    ui_colours();
    render_look();
    text_look();
    symbol_look();
    relayout();
    const char *name = id;
    for (int k = 0; k < nlooks; k++) if (!strcmp(look_ids[k], id)) name = look_names[k];
    if (remember) sayf("Look: %s", name);
}

static void run_script(const char *script)
{
    GString *paths = g_string_new(""), *uris = g_string_new("");
    for (int k = 0; k < pick_n; k++) {
        char *u = g_filename_to_uri(pick_paths[k], NULL, NULL);
        g_string_append_printf(paths, "%s\n", pick_paths[k]);
        if (u) g_string_append_printf(uris, "%s\n", u);
        g_free(u);
    }
    char *cur = g_filename_to_uri(pick_folder[0] ? pick_folder : "/", NULL, NULL);
    char **env = g_get_environ();
    env = g_environ_setenv(env, "NEMO_SCRIPT_SELECTED_FILE_PATHS", paths->str, TRUE);
    env = g_environ_setenv(env, "NEMO_SCRIPT_SELECTED_URIS", uris->str, TRUE);
    env = g_environ_setenv(env, "NEMO_SCRIPT_CURRENT_URI", cur ? cur : "file:///", TRUE);
    char **argv = calloc((size_t)pick_n + 2, sizeof *argv);
    argv[0] = (char *)script;
    for (int k = 0; k < pick_n; k++) argv[k + 1] = strrchr(pick_paths[k], '/') && pick_folder[0] && !strncmp(pick_paths[k], pick_folder, strlen(pick_folder))
                                                  ? pick_paths[k] + strlen(pick_folder) + (pick_folder[1] ? 1 : 0) : pick_paths[k];   /* as Nemo: names, from the folder */
    GError *err = NULL;
    if (!g_spawn_async(pick_folder[0] ? pick_folder : NULL, argv, env, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, &err)) {
        sayf("Couldn't run %s: %s", strrchr(script, '/') + 1, err->message);
        g_error_free(err);
    } else sayf("Ran %s", strrchr(script, '/') + 1);
    free(argv);
    g_strfreev(env);
    g_free(cur);
    g_string_free(paths, TRUE); g_string_free(uris, TRUE);
}

void open_menu(uint32_t target, int x, int y)
{
    nmenu = 0; menu_target = target; menu_sel = -1; menu_head[0] = 0;
    menu_x = menu_x0 = x + 2; menu_y = menu_y0 = y + 2;
    if (menu_in_list && list_outside()) {    /* a folder off the map: the list's own */
        snprintf(menu_head, sizeof menu_head, "Not on the map");
        add_item(A_HIDDEN, list_hidden ? "Hide hidden files" : "Show hidden files");
        menu_in_list = 0;
        menu_open = 1; ow_mode = 0; menu_xfer = 0; perm_mode = 0;
        return;
    }
    if (target == NONE) {                    /* the ground: the folder you're at */
        int tr = trash_root(here());
        if (tr) add_item(A_EMPTY, "Empty the Trash…");
        int ro = tree.n[here()].inarch || tree.n[here()].arch;   /* in an archive: look and copy only */
        if (!tr && !ro) add_item(A_NEWDIR, "New folder here");
        if (!tr && !ro) add_item(A_NEWFILE, "New file here…");
        if (!tr && !ro && (nclip || xshare_has_files())) add_item(A_PASTE, clip_cut && xshare_ours() ? "Move here (paste)" : "Paste here");
        add_item(A_SELALL, "Select everything here");
        if (!tr) add_item(A_TERM, "Open a terminal here");
        add_item(A_WINDOW, "Open this folder in a new window");
        add_item(A_GOPATH, "Go to a path…   Ctrl+L");
        if (!save_mode) add_item(A_CONNECT, "Connect to a server…");
        act_gather(NONE);
        if (nact && !tr && !save_mode) add_item(A_ACTIONS, "Actions…");
        if (!tr && !save_mode && scripts_any(NULL)) add_item(A_SCRIPTS, "Scripts…");
        add_item(A_LOOKS, "Look…");
        if (!desk_mode) add_item(A_LAYOUTS, "Layout…");
    } else {
        int n;
        targets_for(target, &n);
        int dir = tree.n[target].kind == K_DIR;
        int ro = tree.n[target].inarch, shut = ro || tree.n[target].arch;   /* inside an archive / an archive, open */
        int ar = n == 1 && !in_trash(target) && (is_archive(target) || tree.n[target].arch);
        if (n == 1 && !(dir && in_trash(target))) add_item(A_OPEN, "Open");
        if (!in_trash(target) && !trash_root(target)) add_item(A_OPENWITH, "Open with…");
        if (trash_top(target)) add_item(A_RESTORE, n > 1 ? "Put them back" : "Put back");
        if (trash_root(target)) add_item(A_EMPTY, "Empty the Trash…");
        if (nresults && n == 1) add_item(A_GOTO, "Go to its location");
        if (ar && !ro) add_item(A_XHERE, "Extract here");
        if (ar) add_item(A_XTO, "Extract to…");
        if (!trash_root(target)) { if (!shut) add_item(A_CUT, "Cut"); add_item(A_COPY, "Copy"); }
        if (dir && !shut && !trash_root(target) && (nclip || xshare_has_files())) add_item(A_PASTE, clip_cut && xshare_ours() ? "Move into this folder" : "Paste into this folder");
        if (!shut && !top(target) && !trash_top(target)) add_item(A_RENAME, n > 1 ? "Rename them…" : "Rename…");   /* in the Trash its name is its record */
        if (in_trash(target)) add_item(A_PURGE, n > 1 ? "Delete them for good…" : "Delete for good…");
        else if (shut) ;                                      /* an archive can't be changed from inside */
        else if (!top(target) && tree.n[target].net) add_item(A_TRASH, n > 1 ? "Delete them for good…" : "Delete for good…");   /* no Trash on the network */
        else if (!top(target)) add_item(A_TRASH, n > 1 ? "Move them to the Trash" : "Move to the Trash");
        if (!ro && !in_trash(target) && !trash_root(target) && !top(target)) add_item(A_COMPRESS, "Compress…");
        if (!ro && !in_trash(target) && !trash_root(target) && !save_mode) {
            add_item(A_COPYTO, "Copy to…");
            if (!shut && !top(target)) add_item(A_MOVETO, "Move to…");
            add_item(A_SENDTO, "Send to…");
        }
        if (dir && !shut && !trash_root(target)) add_item(A_NEWDIR, "New folder inside");
        if (dir && !shut && !in_trash(target) && !trash_root(target)) add_item(A_NEWFILE, "New file inside…");
        if (n == 1 && dir && !in_trash(target) && !trash_root(target) && (on_map(target) || pinned(target)))
            add_item(pinned(target) ? A_UNPIN : A_PIN, pinned(target) ? "Remove the pin" : "Pin location");
        if (!shut && !in_trash(target) && !trash_root(target) && !top(target)) add_item(A_LINK, n > 1 ? "Make links" : "Make link");
        if (n == 1) add_item(A_PATH, "Copy its path");
        if (n == 1 && !shut && !in_trash(target) && !trash_root(target) && tree.n[target].kind != K_LINK)
            add_item(A_WHO, "Who may use it…");
        if (n == 1 && dir && !in_trash(target) && !trash_root(target)) add_item(A_TERM, "Open in Terminal");
        if (n == 1) add_item(A_WINDOW, dir ? "Open in a new window" : "Show in a new window");
        nact = 0;
        if (!in_trash(target) && !trash_root(target) && !save_mode) act_gather(target);
        if (nact) add_item(A_ACTIONS, "Actions…");
        if (!ro && !in_trash(target) && !trash_root(target) && !save_mode && scripts_any(NULL)) add_item(A_SCRIPTS, "Scripts…");
    }
    if (menu_in_list && !trash_on) add_item(A_HIDDEN, list_hidden ? "Hide hidden files" : "Show hidden files");
    menu_in_list = 0;
    menu_open = 1; ow_mode = 0; menu_xfer = 0; perm_mode = 0;
}

/* the menu as a list of programs */
static void ow_fill(void)
{
    nmenu = 0; menu_sel = -1;
    int n = ow_count(), most = MENU_MAX - 2;
    for (int k = 0; k < n && k < most; k++) {
        char l[96];
        snprintf(l, sizeof l, "%s%s", ow_name(k), ow_usual(k) && !ow_query[0] ? "   · usual" : "");
        add_item(A_APP + k, l);
    }
    if (!n) add_item(A_NOTHING, ow_query[0] ? "No program by that name" : "No program says it can open this");
    if (ow_kind()) {
        char l[96];
        snprintf(l, sizeof l, "      Always use it for this kind: %s", ow_kind());
        add_item(A_OWUSUAL, l);
    }
}

void ow_refill(void)
{
    if (ow_query[0]) ow_find(ow_query); else ow_load(ow_paths, ow_n);
    ow_fill();
}

void ow_begin(uint32_t t)
{
    for (int k = 0; k < ow_n; k++) free(ow_paths[k]);
    free(ow_paths);
    int n;
    uint32_t *ids = targets_for(t, &n);
    ow_paths = calloc((size_t)n + 1, sizeof *ow_paths);
    ow_n = 0;
    char p[PATH_MAX];
    for (int k = 0; k < n; k++) if (!tree_path(&tree, ids[k], p, sizeof p)) ow_paths[ow_n++] = strdup(p);
    if (!ow_n) { menu_open = 0; return; }
    ow_mode = 1; ow_make_usual = 0; ow_query[0] = 0; perm_mode = 0; menu_head[0] = 0;
    ow_load(ow_paths, ow_n);
    ow_fill();
    menu_open = 1;
    SDL_StartTextInput();                     /* typing finds another program */
}

/* the menu's heading: what it's for */
static void menu_heading(char *name, size_t len)
{
    int n = 0;
    int spec = menu_target != NONE && menu_target >= DESK_IDS && menu_target < DRV_IDS;
    if (menu_target != NONE && !spec) targets_for(menu_target, &n);
    if (spec) snprintf(name, len, "%s", desk_spec_title(menu_target));
    else if (menu_xfer) { XferState xs; xfer_state(&xs); snprintf(name, len, "%s %d%%", xs.kind == X_MOVE ? "Moving" : "Copying", arc_pct); }
    else if (ow_mode && ow_query[0]) snprintf(name, len, "Find a program: %s_", ow_query);
    else if (ow_mode) snprintf(name, len, "Open %s with  (type to find another)", ow_n > 1 ? "them" : short_name(menu_target));
    else if (perm_mode) snprintf(name, len, "Who may use %s  ·  %s", short_name(perm_id), perm_text);
    else if (menu_head[0]) snprintf(name, len, "%s", menu_head);
    else if (menu_target == NONE) snprintf(name, len, "%s", short_name(here()));
    else if (n > 1) snprintf(name, len, "%d selected", n);
    else snprintf(name, len, "%s", desk_mode ? desk_label(menu_target) : short_name(menu_target));
}

static float menu_width(void)
{
    float w = 120;
    if (ow_mode) w = 300;
    for (int k = 0; k < nmenu; k++) { float t = text_width(14, menu_items[k].label); if (t > w) w = t; }
    if (desk_mode) {                          /* in a window of its own (popmenu.c): the heading must fit in it too */
        char name[80];
        menu_heading(name, sizeof name);
        float t = text_width(12, name) - 6;
        if (t > w) w = t;
    }
    return w + 32;
}

int menu_item_at(int x, int y)
{
    if (!menu_open || x < menu_x || x > menu_x + menu_width()) return -1;
    int k = (y - menu_y - 30) / MENU_ROW;
    return y >= menu_y + 30 && k < nmenu ? k : -1;
}

/* the menu's size, its edge included (the desktop's menu window, popmenu.c) */
void menu_size(int *w, int *h)
{
    *w = (int)ceilf(menu_width()) + 2;
    *h = 30 + MENU_ROW * nmenu + 6 + 2;
}

void menu_do(int k)
{
    uint32_t t = menu_target;
    if (k >= 0 && k < nmenu) {                /* these keep the menu open */
        int a = menu_items[k].act;
        if (desk_mode && desk_menu_do(a)) return;
        if (a == A_OPENWITH) { ow_begin(t); return; }
        if (a == A_OWUSUAL) { ow_make_usual = !ow_make_usual; menu_open = 1; return; }
        if (a == A_NOTHING) { menu_open = 1; return; }
        if (a >= A_PERM && a < A_PERM + 9) { perm_toggle(a - A_PERM); return; }
        if (a == A_WHO) { perm_begin(t); return; }
        if (a == A_COMPRESS) {                  /* the menu turns into the kinds to choose from */
            nmenu = 0; menu_sel = -1;
            add_item(A_ZIP, ".zip   opens anywhere");
            add_item(A_TXZ, ".tar.xz   smallest; for Linux");
            add_item(A_7Z, ".7z   small; Windows needs 7-Zip");
            menu_open = 1;
            return;
        }
        if (a == A_ACTIONS) {                   /* the menu turns into Nemo's actions for these */
            nmenu = 0; menu_sel = -1;
            for (int j = 0; j < nact && nmenu < MENU_MAX; j++) {
                char lab[96];
                actions_label(act_idx[j], act_paths, act_n, act_parent, lab, sizeof lab);
                add_item(A_ACT + j, lab);
            }
            menu_open = 1;
            return;
        }
        if (a >= A_ACT && a < A_ACT + nact) {
            char msg[600];
            menu_open = 0;
            actions_run(act_idx[a - A_ACT], act_paths, act_n, act_parent, msg, sizeof msg);
            say(msg);
            return;
        }
        if (a == A_COPYTO || a == A_MOVETO) { if (pick_gather(t)) dest_fill(a == A_MOVETO); return; }
        if (a == A_SENDTO) { if (pick_gather(t)) send_fill(); return; }
        if (a == A_LOOKS) { looks_fill(); return; }
        if (a == A_LAYOUTS) { layouts_fill(); return; }
        if (a >= A_LAYOUT && a < A_LAYOUT + nlayouts) {
            char id[256];
            snprintf(id, sizeof id, "%s", layout_ids[a - A_LAYOUT]);
            menu_open = 0;
            layout_switch(id);
            return;
        }
        if (a >= A_LOOK && a < A_LOOK + nlooks) {
            char id[256];
            snprintf(id, sizeof id, "%s", look_ids[a - A_LOOK]);
            menu_open = 0;
            look_switch(id);
            return;
        }
        if (a == A_SCRIPTS) { char r[PATH_MAX]; pick_gather(t); scripts_root(r, sizeof r); scripts_fill(r); return; }
        if (a >= A_SCRIPT && a < A_SCRIPT + nscr && safe_is_dir(scr_path[a - A_SCRIPT])) {
            char sub[PATH_MAX];
            snprintf(sub, sizeof sub, "%s", scr_path[a - A_SCRIPT]);
            scripts_fill(sub);
            return;
        }
        if (a == A_NEWFILE) {                   /* the menu turns into the kinds of file */
            tmpl_scan();
            nmenu = 0; menu_sel = -1;
            add_item(A_EMPTYFILE, "Empty file");
            for (int j = 0; j < ntmpl && nmenu < MENU_MAX - 1; j++) {
                char lab[96];
                const char *nm = strrchr(tmpl_path[j], '/') + 1, *dot = strrchr(nm, '.');
                if (dot && dot != nm) snprintf(lab, sizeof lab, "%.*s   %s", (int)(dot - nm) > 60 ? 60 : (int)(dot - nm), nm, dot);
                else snprintf(lab, sizeof lab, "%.60s", nm);
                add_item(A_TMPL + j, lab);
            }
            if (!ntmpl) add_item(A_NOTHING, "(put files in Templates to make more kinds)");
            menu_open = 1;
            return;
        }
        if (a >= A_APP && a < A_DESK0) {
            char msg[512];
            if (ow_launch(a - A_APP, ow_paths, ow_n, ow_make_usual, msg, sizeof msg) == 0)
                for (int q = 0; q < ow_n; q++) recent_add(ow_paths[q]);
            menu_open = 0;
            say(msg);
            return;
        }
    }
    menu_open = 0;
    if (k < 0 || k >= nmenu) return;
    char path[PATH_MAX];
    if (menu_items[k].act >= A_TMPL && menu_items[k].act < A_TMPL + ntmpl) {
        do_new_file(t == NONE ? here() : t, tmpl_path[menu_items[k].act - A_TMPL]);
        return;
    }
    int a = menu_items[k].act;
    if (a >= A_DEST && a < A_DEST + ndest) { dest_go(dest_path[a - A_DEST], dest_move); return; }
    if (a >= A_SCRIPT && a < A_SCRIPT + nscr) { run_script(scr_path[a - A_SCRIPT]); return; }
    switch (a) {
    case A_HIDDEN: list_hidden = !list_hidden; break;
    case A_DESTPATH: start_dest_edit(dest_move); break;
    case A_EMAIL:  send_email(); break;
    case A_SCRFOLDER: {
        char self[PATH_MAX];
        g_mkdir_with_parents(scr_dir, 0755);
        if (self_exe(self, sizeof self)) break;
        char *argv[] = {self, scr_dir, NULL};
        spawn(argv);
        break;
    }
    case A_OPEN:   open_node(t); break;
    case A_GOTO:   go_to_location(t); break;
    case A_WINDOW: open_in_window(t == NONE ? here() : t); break;
    case A_TERM:   open_in_terminal(t == NONE ? here() : t); break;
    case A_PERMIN: perm_inside(); break;
    case A_LINK:   do_link(t); break;
    case A_CONNECT: start_edit(E_CONNECT, NONE, "", 0); break;
    case A_GOPATH: start_goto(); break;
    case A_XHERE:  arch_open(t, AX_HERE); break;
    case A_XTO:    arch_open(t, AX_TO); break;
    case A_ZIP:    do_compress(t, AR_ZIP); break;
    case A_TXZ:    do_compress(t, AR_TXZ); break;
    case A_7Z:     do_compress(t, AR_7Z); break;
    case A_CUT:    do_copy(t, 1); break;
    case A_COPY:   do_copy(t, 0); break;
    case A_PASTE:  do_paste(t == NONE ? here() : t); break;
    case A_RENAME: do_rename(t); break;
    case A_TRASH:  do_trash(t); break;
    case A_NEWDIR: do_new_folder(t == NONE ? here() : t); break;
    case A_EMPTYFILE: do_new_file(t == NONE ? here() : t, NULL); break;
    case A_SELALL: select_all_here(); break;
    case A_PIN:    pin(t, 1); break;
    case A_UNPIN:  pin(t, 0); break;
    case A_RESTORE: do_restore(t); break;
    case A_PURGE:  ask_purge(t); break;
    case A_EMPTY:  ask_empty(); break;
    case A_PAUSE:  { XferState xs; xfer_state(&xs); xfer_pause(!xs.paused); } break;
    case A_CANCEL: arc_cancelled = 1; xfer_cancel(); break;
    case A_PATH:   if (!tree_path(&tree, t, path, sizeof path)) { SDL_SetClipboardText(path); say("Path copied"); } break;
    }
}

/* ---- who may use it: the permissions, as tick boxes that apply at once ------------ */

static void perm_fill(void)
{
    char path[PATH_MAX];
    struct stat st;
    nmenu = 0; menu_sel = -1;
    if (perm_id == NONE || tree_path(&tree, perm_id, path, sizeof path) || safe_lstat(path, &st)) { menu_open = 0; return; }
    perm_now = st.st_mode & 0777;
    for (int k = 0; k < 9; k++) perm_text[k] = (st.st_mode & (0400 >> k)) ? "rwxrwxrwx"[k] : '-';
    perm_text[9] = 0;
    int dir = S_ISDIR(st.st_mode);
    static const char *fw[3] = {"read it", "change it", "run it as a program"};
    static const char *dw[3] = {"see what's in it", "add, rename and remove things in it", "go into it"};
    struct passwd *pw = getpwuid(st.st_uid);
    struct group *gr = getgrgid(st.st_gid);
    char h[3][96];
    snprintf(h[0], sizeof h[0], "Its owner (%s%s) can", pw ? pw->pw_name : "?", st.st_uid == getuid() ? ", you" : "");
    snprintf(h[1], sizeof h[1], "Group %s can", gr ? gr->gr_name : "?");
    snprintf(h[2], sizeof h[2], "Everyone else can");
    for (int c = 0; c < 3; c++) {
        add_item(A_NOTHING, h[c]);
        for (int b = 0; b < 3; b++) {
            char l[96];
            snprintf(l, sizeof l, "          %s", dir ? dw[b] : fw[b]);
            add_item(A_PERM + c * 3 + b, l);
        }
    }
    if (dir) add_item(A_PERMIN, "Give everything inside the same");
}

void perm_begin(uint32_t i)
{
    char path[PATH_MAX];
    struct stat st;
    if (i == NONE || tree_path(&tree, i, path, sizeof path) || safe_lstat(path, &st)) return;
    perm_id = i; perm_mode = 1; ow_mode = 0; menu_xfer = 0; menu_head[0] = 0;
    perm_fill();
    menu_open = 1;
    if (st.st_uid != getuid() && getuid() != 0) {
        struct passwd *pw = getpwuid(st.st_uid);
        sayf("Only its owner (%s) can change these: you can look", pw ? pw->pw_name : "someone else");
    }
}

static void perm_toggle(int bit)
{
    char path[PATH_MAX];
    struct stat st;
    menu_open = 1;
    if (perm_id == NONE || tree_path(&tree, perm_id, path, sizeof path) || safe_lstat(path, &st)) { menu_open = 0; return; }
    if (st.st_uid != getuid() && getuid() != 0) { say("Only its owner can change who may use it"); return; }
    mode_t m = (st.st_mode & 07777) ^ (0400 >> bit);
    if (chmod(path, m)) sayf("Couldn't change it: %s", strerror(errno));
    perm_fill();
}

/* everything inside a folder: folders get the folder's own permissions; files get
 * its read and change ones, keeping whether each could be run (and only where
 * the folder lets that class in at all) */
static mode_t pin_mode;
static int pin_done, pin_bad;
static volatile int pin_state;                 /* 0 idle, 1 working, 2 finished */
static char pin_root[PATH_MAX];

static int pin_one(const char *p, const struct stat *st, int flag, struct FTW *f)
{
    (void)f;
    if (flag == FTW_SL || flag == FTW_SLN || !strcmp(p, pin_root)) return 0;
    mode_t m;
    if (S_ISDIR(st->st_mode)) m = pin_mode;
    else if (S_ISREG(st->st_mode)) m = (pin_mode & 0666) | (st->st_mode & 0111 & ((pin_mode & 0444) >> 2));
    else return 0;
    if ((st->st_mode & 0777) == m) return 0;
    if (chmod(p, m)) pin_bad++; else pin_done++;
    return 0;
}

static void *pin_run(void *arg)
{
    (void)arg;
    nftw(pin_root, pin_one, 32, FTW_PHYS);
    pin_state = 2;
    SDL_Event e = {0};
    e.type = SDL_USEREVENT;
    SDL_PushEvent(&e);
    return NULL;
}

static void perm_inside(void)
{
    struct stat st;
    if (pin_state == 1) { say("Still busy with the last folder"); return; }
    if (perm_id == NONE || tree_path(&tree, perm_id, pin_root, sizeof pin_root) || safe_lstat(pin_root, &st)) return;
    if (st.st_uid != getuid() && getuid() != 0) { say("Only its owner can change who may use it"); return; }
    pin_mode = st.st_mode & 0777; pin_done = pin_bad = 0; pin_state = 1;
    pthread_t th;
    if (pthread_create(&th, NULL, pin_run, NULL)) { pin_state = 0; say("Couldn't start that"); return; }
    pthread_detach(th);
    say("Setting what's inside…");
}

int perm_poll(void)
{
    if (pin_state != 2) return 0;
    pin_state = 0;
    if (pin_bad) sayf("Changed %d thing%s inside; %d couldn't be changed (not yours?)", pin_done, pin_done == 1 ? "" : "s", pin_bad);
    else sayf("Changed %d thing%s inside%s", pin_done, pin_done == 1 ? "" : "s", pin_done ? "" : " (they were already so)");
    return 1;
}

void draw_menu(void)
{
    if (!menu_open) return;
    float w = menu_width(), h = 30 + MENU_ROW * nmenu + 6;
    menu_x = menu_x0; menu_y = menu_y0;       /* where it was asked for, as far as it fits */
    if (menu_x + w > win_w) menu_x = win_w - (int)w - 4;
    if (menu_y + h > win_h) menu_y = win_h - (int)h - 4;
    if (menu_y < 0) menu_y = 0;                 /* taller than the window: from the top */
    if (menu_x < 0) menu_x = 0;
    const uint8_t BG[4] = {LC(LK_SURFACE), 240}, EDGE[4] = {LC(LK_ACCENT), 255}, SEL[4] = {LC(LK_ACCENT2), 110};
    text_rect(menu_x - 1, menu_y - 1, w + 2, h + 2, EDGE);
    text_rect(menu_x, menu_y, w, h, BG);
    char name[80];
    menu_heading(name, sizeof name);
    text_draw(menu_x + 14, menu_y + 20, 12, name, DIM);
    for (int k = 0; k < nmenu; k++) {
        float y = menu_y + 30 + k * MENU_ROW;
        if (k == menu_sel) text_rect(menu_x + 3, y, w - 6, MENU_ROW, SEL);
        int a = menu_items[k].act;
        if (a == A_OWUSUAL) {                 /* a tick box, under a line */
            text_rect(menu_x + 8, y, w - 16, 1, (const uint8_t[4]){LC(LK_ACCENT), 90});
            text_rect(menu_x + 15, y + 8, 13, 13, EDGE);
            text_rect(menu_x + 16, y + 9, 11, 11, BG);
            if (ow_make_usual) text_rect(menu_x + 18, y + 11, 7, 7, PINK);
        }
        if (a >= A_PERM && a < A_PERM + 9) {      /* a tick box */
            text_rect(menu_x + 31, y + 8, 13, 13, EDGE);
            text_rect(menu_x + 32, y + 9, 11, 11, BG);
            if (perm_now & (0400 >> (a - A_PERM))) text_rect(menu_x + 34, y + 11, 7, 7, PINK);
        }
        text_draw(menu_x + 14, y + 19, 14, menu_items[k].label,
                  a == A_TRASH ? PINK : a == A_NOTHING || a == A_OWUSUAL ? DIM : WHITE);
    }
}

/* ---- the list on the right -------------------------------------------------------- */

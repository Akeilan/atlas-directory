/* Atlas: the drives, as islands: their parts, gauges and marks, the Trash
 * folders on them, clicks on them. Split from main.c. */
#define _GNU_SOURCE
#include "app.h"

static int isl_home_part = -1;
static char isl_key[MAX_DRIVES * 2 + 1][64];

const char *drive_name(const Drive *dv, char *out, size_t n)
{
    int named = -1, parts = 0;
    for (int p = 0; p < dv->nparts; p++) { parts++; if (!strncmp(dv->parts[p].name, "partition ", 10)) continue; named = p; }
    if (!strchr(dv->model, ' ') && parts == 1 && named == 0) snprintf(out, n, "%s drive", dv->parts[0].name);
    else snprintf(out, n, "%s", dv->model);
    return out;
}

/* which mount each top folder was read from: one that comes back is the same
 * folder again, read over, not a second copy */
static struct { uint32_t root; long long mid; } root_mid[128];
static int nroot_mid;

static long long *mid_of(uint32_t r)
{
    for (int k = 0; k < nroot_mid; k++) if (root_mid[k].root == r) return &root_mid[k].mid;
    if (nroot_mid == 128) return NULL;
    root_mid[nroot_mid].root = r; root_mid[nroot_mid].mid = -1;
    return &root_mid[nroot_mid++].mid;
}

static uint32_t root_for(const char *mount)     /* a mounted partition's top folder, read the first time */
{
    long long mid = slow_net(mount) ? -1 : drives_mount_id(mount);   /* a network share: never asked (it might not answer) */
    uint32_t r = tree_root_at(&tree, mount);
    if (r != NONE) {                              /* unmounted and back again between two looks: what it holds may differ */
        long long *m = mid_of(r);
        if (m && *m >= 0 && mid >= 0 && *m != mid) {
            ops_refresh(r);
            watch_set(&tree, NULL, 0);            /* its watches ended with the old mount: set afresh at the next layout */
        }
        if (m) *m = mid;
        return r;
    }
    if ((r = tree_revive_root(&tree, mount)) != NONE) ops_refresh(r);   /* back: the copy kept, brought up to date */
    else r = scan_add_root(scanner, &tree, mount);
    long long *m = r != NONE ? mid_of(r) : NULL;
    if (m) *m = mid;
    return r;
}

static float fullness(const Part *q)
{
    return q->mounted && q->used + q->avail ? (float)((double)q->used / (double)(q->used + q->avail)) : -1;
}

/* the Trash: home's, and that of any other drive that has one. Only a Trash
 * that checks out (trash_open_files: real folders of yours all the way, never
 * a link) is one: what's shown, counted and emptied is this one set. */
static void refresh_trashes(void)
{
    Island *is = &trashes;
    memset(is, 0, sizeof *is);
    char td[PATH_MAX], f[PATH_MAX];
    trash_home(td, sizeof td);
    snprintf(f, sizeof f, "%s/files", td);
    trash_ready();
    int np = 0, fd = trash_open_files(f);
    if (fd >= 0) {
        close(fd);
        is->root[np] = root_for(f);
        snprintf(trash_lbl[np++], sizeof *trash_lbl, "Trash");
    } else fprintf(stderr, "atlas: %s isn't a folder of yours (a link?): left out of the Trash\n", f);
    for (int d = 0; d < ndrv; d++)
        for (int p = 0; p < drv[d].nparts && np < ISLAND_PARTS; p++) {
            const Part *q = &drv[d].parts[p];
            if (drv[d].net || !q->mounted || !strcmp(q->mount, "/")) continue;
            if (trash_drive_files(q->mount, f, sizeof f)) continue;
            is->root[np] = root_for(f);
            snprintf(trash_lbl[np++], sizeof *trash_lbl, "Trash on %s", q->name);
        }
    is->nparts = np;
}

/* the network's places on the map or not: the Network button, remembered in
 * ~/.config/atlas/network-shown ("0" when they're off). Off, they're left out
 * like a drive that's gone: what's connected stays connected. */
static int net_on = -1;
static char *net_shown_path(void) { return g_build_filename(g_get_user_config_dir(), "atlas", "network-shown", NULL); }

int net_shown(void)
{
    if (net_on < 0) {
        char *p = net_shown_path(), *v = NULL;
        net_on = !(g_file_get_contents(p, &v, NULL, NULL) && v[0] == '0');
        g_free(v); g_free(p);
    }
    return net_on;
}

void net_show(int on)
{
    if (net_shown() == !!on) return;
    net_on = !!on;
    char *p = net_shown_path(), *d = g_path_get_dirname(p);
    g_mkdir_with_parents(d, 0700);
    if (!g_file_set_contents(p, net_on ? "1\n" : "0\n", -1, NULL)) fprintf(stderr, "atlas: couldn't save the Network button in %s\n", p);
    g_free(d); g_free(p);
    refresh_islands();
}

/* the drive list changed (or arrived): islands to match; what was unmounted
 * leaves the picture */
void refresh_islands(void)
{
    if (desk_mode) {                          /* the desktop: the drives as icons, no islands (nor reading them all) */
        ndrv = drives_get(drv, MAX_DRIVES);
        refresh_trashes();
        uint32_t gone[64];
        int ngone = 0;
        for (uint32_t k = 0; k < tree.nroots; k++)
            if (tree.roots[k] != 0 && !trash_root(tree.roots[k]) && ngone < 64) gone[ngone++] = tree.roots[k];
        for (int g = 0; g < ngone; g++) tree_drop_root(&tree, gone[g]);
        if (ngone) sel_prune();
        relayout_soon();
        return;
    }
    Island old[MAX_DRIVES * 2 + 1];
    char oldkey[MAX_DRIVES * 2 + 1][64];
    int nold = nisl;
    memcpy(old, isl, sizeof isl);
    memcpy(oldkey, isl_key, sizeof isl_key);
    ndrv = drives_get(drv, MAX_DRIVES);
    ndrv += network_get(drv + ndrv, MAX_DRIVES);

    char start[PATH_MAX] = "";                  /* which drive the start folder is on */
    tree_path(&tree, 0, start, sizeof start);
    int home = -1;
    size_t best = 0;
    isl_home_part = -1;
    for (int d = 0; d < ndrv; d++)
        for (int p = 0; p < drv[d].nparts; p++) {
            const Part *q = &drv[d].parts[p];
            size_t l = strlen(q->mount);
            if (drv[d].net || !q->mounted || strncmp(start, q->mount, l) || (l > 1 && start[l] && start[l] != '/')) continue;
            if (home < 0 || l > best) { home = d; best = l; isl_home_part = p; }
        }
    nisl = 0;
    Island *h = &isl[nisl];
    memset(h, 0, sizeof *h);
    h->nparts = 1; h->root[0] = 0; h->eject = -1;
    h->full[0] = home >= 0 ? fullness(&drv[home].parts[isl_home_part]) : -1;
    isl_drive[nisl] = home;
    snprintf(isl_key[nisl++], sizeof *isl_key, "start");
    for (int pass = 0; pass < 3; pass++)        /* drives inside the computer first, then the ones that come out, then the network */
        for (int d = 0; d < ndrv && nisl <= MAX_DRIVES * 2; d++) {
            Drive *dv = &drv[d];
            if (d == home || !dv->nparts || (dv->net ? 2 : (dv->removable || dv->rom)) != pass) continue;
            if (dv->net && !net_shown()) continue;   /* the Network button's off */
            Island *is = &isl[nisl];
            memset(is, 0, sizeof *is);
            is->sky = dv->net;
            is->offline = dv->net && dv->offline;
            isl_drive[nisl] = d;
            snprintf(isl_key[nisl], sizeof *isl_key, "%s", dv->dev);
            is->nparts = dv->nparts < ISLAND_PARTS ? dv->nparts : ISLAND_PARTS;
            int eject = -1, spare = -1;          /* the eject button: on a mounted base with no other mark, if any */
            for (int p = 0; p < is->nparts; p++) {
                const Part *q = &dv->parts[p];
                is->root[p] = q->mounted ? root_for(q->mount) : NONE;
                is->full[p] = fullness(q);
                is->mark[p] = q->locked ? DW_LOCK : q->mounted && q->ro ? DW_RO : 0;
                if (!is->mark[p] && q->mounted && eject < 0) eject = p;
                if (!is->mark[p] && spare < 0) spare = p;
            }
            if (eject < 0) eject = spare >= 0 ? spare : 0;
            is->eject = (dv->removable || dv->rom) ? eject : -1;
            if (dv->net) {                       /* the network: disconnect, once something's connected */
                is->eject = -1;
                for (int p = 0; p < is->nparts && is->eject < 0; p++) if (dv->parts[p].mounted) is->eject = p;
            }
            for (int o = 0; o < nold; o++)        /* things only ever move right: keep where they stood */
                if (!strcmp(oldkey[o], isl_key[nisl]) && old[o].nparts == is->nparts)
                    memcpy(is->part_x, old[o].part_x, sizeof is->part_x);
            nisl++;
        }
    refresh_trashes();
    /* drives that went away: out of the picture */
    uint32_t gone[64];
    int ngone = 0;
    for (uint32_t k = 0; k < tree.nroots; k++) {
        uint32_t r = tree.roots[k];
        int kept = r == 0 || trash_root(r);
        for (int i = 1; i < nisl && !kept; i++)
            for (int p = 0; p < isl[i].nparts; p++) if (isl[i].root[p] == r) kept = 1;
        if (!kept && ngone < 64) gone[ngone++] = r;
    }
    for (int g = 0; g < ngone; g++) tree_drop_root(&tree, gone[g]);
    if (ngone) { sel_prune(); prune_results(); }
    relayout_soon();
}

static const Part *part_of(uint32_t id, const Drive **dv)   /* the partition a drive thing belongs to */
{
    uint32_t k = DRV_ISLAND(id), p = DRV_PART(id);
    if (k >= (uint32_t)nisl || isl_drive[k] < 0) return NULL;
    *dv = &drv[isl_drive[k]];
    if (k == 0) return isl_home_part >= 0 ? &(*dv)->parts[isl_home_part] : NULL;
    return p < (uint32_t)(*dv)->nparts ? &(*dv)->parts[p] : NULL;
}

int trash_count(uint64_t *bytes)          /* everything in the Trash */
{
    int n = 0;
    *bytes = 0;
    for (int p = 0; p < trashes.nparts; p++) {
        uint32_t r = trashes.root[p];
        if (r == NONE || r >= tree.count) continue;
        n += (int)(tree.n[r].nfiles + tree.n[r].ndirs);
        *bytes += tree.n[r].size;
    }
    return n;
}

void drive_click(uint32_t id, int twice)
{
    const Drive *dv = NULL;
    const Part *q = part_of(id, &dv);
    uint32_t what = DRV_WHAT(id);
    if (!dv) return;
    char sz[32];
    if (dv->net) {                               /* a computer on the network, or a phone */
        if (what == DW_EJECT) {
            if (ops_copying()) { say("Wait for the copying to finish, then disconnect"); return; }
            sayf("Disconnecting from %s…", dv->model);
            network_disconnect(dv);
        } else if (what == DW_BASE && q) {
            if (!twice) sayf("%s isn't connected: double-click to connect", q->name);
            else { sayf("Connecting to %s… (if it asks, type the password in the box that opens)", dv->model); network_connect(q->dev); }
        } else if (what != DW_BASE) inspect(NONE);
        return;
    }
    switch (what) {
    case DW_EJECT:
        if (save_mode) { say("Eject it after saving"); break; }
        if (ops_copying()) { say("Wait for the copying to finish, then eject"); break; }
        { char dn[128]; sayf("Ejecting %s…", drive_name(dv, dn, sizeof dn)); }
        drives_eject(dv);
        break;
    case DW_LOCK:
        if (q) { sayf("Unlocking %s: type its password in the box that opens", q->name); drives_unlock(q->dev, q->name); }
        break;
    case DW_RO:
        if (q) sayf("%s is read-only: you can look and copy from it, not change it", q->name);
        break;
    case DW_BASE:
        if (!q) break;
        if (q->nodisc) say("Put a disc in to see it");
        else if (!twice) sayf("%s isn't mounted: double-click to %s", q->name, q->locked ? "unlock it" : "mount it");
        else if (q->locked) { sayf("Unlocking %s: type its password in the box that opens", q->name); drives_unlock(q->dev, q->name); }
        else { sayf("Mounting %s…", q->name); drives_mount(q->dev); }
        break;
    case DW_GAUGE:
        if (q) { human(q->avail, sz, sizeof sz); sayf("%s free on %s", sz, q->name); }
        break;
    default:
        inspect(NONE);
        break;
    }
}

/* the bottom bar, for a drive thing under the pointer */
void drive_words(uint32_t id, char *name, size_t nl, char *line, size_t ll)
{
    const Drive *dv = NULL;
    const Part *q = part_of(id, &dv);
    char a[32], b[32], c[32];
    name[0] = line[0] = 0;
    if (!dv) return;
    if (dv->net) {
        int on = 0, n = dv->nparts;
        for (int p = 0; p < n; p++) on += dv->parts[p].mounted;
        int phone = q && (!strcmp(q->fstype, "mtp") || !strcmp(q->fstype, "gphoto2"));
        switch (DRV_WHAT(id)) {
        case DW_SLAB:
            snprintf(name, nl, "%s", dv->model);
            if (dv->offline) snprintf(line, ll, "on the network · offline: didn't answer just now (asked every 30 s)");
            else snprintf(line, ll, "%s · %d of %d connected", phone ? "on USB" : "on the network", on, n);
            break;
        case DW_EJECT:
            snprintf(name, nl, "Disconnect %s", dv->model);
            snprintf(line, ll, "click: disconnect everything on it");
            break;
        default:
            if (!q) break;
            snprintf(name, nl, "%s", q->name);
            snprintf(line, ll, "%s · %s", q->fstype, dv->offline ? "offline: didn't answer just now · double-click to try anyway"
                                                   : q->mounted ? "connected" : "not connected · double-click to connect");
            break;
        }
        return;
    }
    switch (DRV_WHAT(id)) {
    case DW_SLAB: {
        int on = 0, n = dv->nparts;
        for (int p = 0; p < n; p++) on += dv->parts[p].mounted;
        human(dv->size, a, sizeof a);
        drive_name(dv, name, nl);
        if (DRV_ISLAND(id) == 0) snprintf(line, ll, "drive · %s · where %s is", a, short_name(0));
        else snprintf(line, ll, "%s · %s · %d of %d part%s mounted", dv->rom ? "disc drive" : dv->removable ? "removable drive" : "drive",
                      a, on, n, n == 1 ? "" : "s");
        break;
    }
    case DW_EJECT:
        char dn[128];
        snprintf(name, nl, "Eject %s", drive_name(dv, dn, sizeof dn));
        snprintf(line, ll, "click: unmount everything on it, then it's safe to pull out");
        break;
    case DW_LOCK:
        if (q) { snprintf(name, nl, "%s", q->name); snprintf(line, ll, "locked · click to type its password"); }
        break;
    case DW_RO:
        if (q) { snprintf(name, nl, "%s", q->name); snprintf(line, ll, "read-only · you can look and copy from it, not change it"); }
        break;
    case DW_GAUGE:
        if (q) {
            human(q->used, a, sizeof a); human(q->avail, b, sizeof b); human(q->used + q->avail, c, sizeof c);
            snprintf(name, nl, "%s", q->name);
            snprintf(line, ll, "%s used · %s free of %s (%.0f%% full)", a, b, c, 100.0 * fullness(q));
        }
        break;
    default:
        if (!q) break;
        human(q->size, a, sizeof a);
        snprintf(name, nl, "%s", q->name);
        if (q->nodisc) snprintf(line, ll, "no disc in the drive");
        else snprintf(line, ll, "%s · %s · %s", a, q->fstype, q->locked ? "locked · double-click to type its password"
                                                                         : "not mounted · double-click to mount it");
        break;
    }
}

/* ---- the text box ---------------------------------------------------------------- */

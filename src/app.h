/* Atlas: what main.c and the files split from it share: the window's state and
 * the functions one part calls in another. */
#ifndef ATLAS_APP_H
#define ATLAS_APP_H

#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <ctype.h>
#include <dirent.h>
#include <epoxy/gl.h>
#include <errno.h>
#include <limits.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <pwd.h>
#include <grp.h>
#include <ftw.h>
#include <pthread.h>
#include <sys/statvfs.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include "drives.h"
#include "look.h"
#include "layouts.h"
#include "trash.h"
#include "xfer.h"
#include "xshare.h"
#include "openwith.h"
#include "downloads.h"
#include "layout.h"
#include "bury.h"
#include "math3d.h"
#include "ops.h"
#include "actions.h"
#include "orders.h"
#include "spots.h"
#include "preview.h"
#include "render.h"
#include "scan.h"
#include "text.h"
#include "tree.h"
#include "watch.h"
#include "network.h"
#include "archive.h"
#include "desk.h"
#include "log.h"
#include "slow.h"
#include <signal.h>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib.h>
typedef struct { float tx, tz, yaw, pitch, dist, ty; } Cam;   /* ty: how high the point looked at is (up in the sky, for the network) */
/* the box at the top: a copy going on, a name already taken, or "delete for good?" */
enum { Q_NONE, Q_PURGE, Q_EMPTY, Q_LAUNCH, Q_RUN };   /* LAUNCH: a launcher not marked safe; RUN: a script: run it?
 */
typedef struct { float x, y, w, h; int act; } Btn;
enum { B_STOP, B_REPLACE, B_SKIP, B_BOTH, B_ALL, B_YES, B_NO, B_TRASH, B_EMPTY, B_RECENT, B_TERM, B_SHOW, B_NET };
/* search: results gathered into one neighbourhood in front of the tree */
#define MAX_RESULTS 2000
#define MAX_SCOPE 64
/* the text box: searching, renaming */
enum { E_NONE, E_SEARCH, E_RENAME, E_SAVE, E_CONNECT, E_GOTO, E_BATCH, E_COPYTO, E_MOVETO };
#define UP_ROW 0xfffffffdu
/* right-click menu */
enum { A_OPEN, A_GOTO, A_WINDOW, A_CUT, A_COPY, A_PASTE, A_RENAME, A_TRASH, A_NEWDIR, A_PATH, A_SELALL, A_RESTORE, A_PURGE, A_EMPTY,
       A_OPENWITH, A_OWUSUAL, A_NOTHING, A_PAUSE, A_CANCEL, A_PIN, A_UNPIN, A_CONNECT,
       A_XHERE, A_XTO, A_COMPRESS, A_ZIP, A_TXZ, A_7Z, A_NEWFILE, A_EMPTYFILE, A_GOPATH, A_TERM, A_WHO, A_LINK,
       A_COPYTO, A_MOVETO, A_SENDTO, A_SCRIPTS, A_EMAIL, A_DESTPATH, A_PERM = 40, A_PERMIN = 50, A_TMPL = 60, A_APP = 100, A_DESK0 = 4900, A_HIDDEN = 4996, A_LAYOUTS = 4997, A_LOOKS = 4998, A_ACTIONS = 4999, A_ACT = 5000,
       A_DEST = 6000, A_SCRFOLDER = 6999, A_SCRIPT = 7000, A_LOOK = 8000, A_LAYOUT = 8100 };   /* A_DESK0..: the desktop's */
typedef struct { int act; char label[96]; } Item;
#define MENU_MAX 32
#define PANEL_W 340
enum { AX_LOOK, AX_HERE, AX_TO };
#define TMPL_MAX 20
/* Nemo actions for what the menu is about: gathered as it opens */
#define MAX_ACT 32

/* ---- shared state (defined in main.c and the others) ---- */
extern Tree tree;
extern Scene scene;
extern Scanner *scanner;
extern Cam cam;
extern uint32_t hover;
extern uint32_t focus;
extern uint32_t drv_hover;
extern Drive drv[MAX_DRIVES * 2];
extern int ndrv;
extern Island isl[MAX_DRIVES * 2 + 1];
extern int nisl;
extern int isl_drive[MAX_DRIVES * 2 + 1];
extern Island trashes;
extern int trash_on;
extern char trash_lbl[ISLAND_PARTS][96];
extern int ext_drag;
extern int dropping;
extern uint32_t paste_to;
extern SDL_Cursor *cur_yes;
extern SDL_Cursor *cur_no;
extern char confirm_path[PATH_MAX];
extern int confirm;
extern int ask_all;
extern uint32_t *confirm_ids;
extern int nconfirm;
extern float box_x0;
extern float box_y0;
extern float box_x1;
extern float box_y1;
extern int show_hidden;   /* hidden files on the map: only ever on the desktop, if it's asked */
extern int list_hidden;   /* hidden files in the list on the right (and only there) */
extern int menu_in_list;  /* the menu was opened over the list */
int on_map(uint32_t i);
int  list_outside(void);                /* the list is on a folder off the map (the system's) */
void outside_leave(void);
void outside_enter(const char *path);   /* the list on this folder: the map's, or off it */
void outside_click(int y, int twice, int ctrl, int shift);
extern float addr_x0, addr_x1;          /* the address at the top: click it to type one */
void list_keep(uint32_t dir);           /* the list stays on this folder, whatever's clicked in it */
void list_anchor_at(uint32_t i);        /* Shift+click in the list runs from here */
void list_range(uint32_t to);   /* it has a place on the map: not hidden, nor in a hidden folder */
extern int win_w;
extern int win_h;
extern int mouse_x;
extern int mouse_y;
extern int need_pick;
extern int mouse_in;
extern uint8_t WHITE[4];      /* from the look: see ui_colours() */
extern uint8_t DIM[4];
extern uint8_t CYAN[4];
extern uint8_t PINK[4];
extern uint8_t PANEL[4];
extern uint8_t LABEL_BG[4];
void ui_colours(void);
void look_switch(const char *id);   /* use this look from now on, and next time */
void look_apply(const char *id, int remember);
void layout_switch(const char *id);   /* lay everything out with this layout, from now on */
extern uint32_t results[MAX_RESULTS];
extern uint32_t nresults;
extern uint32_t total_matches;
extern uint32_t scope[MAX_SCOPE];
extern uint32_t nscope;
extern uint32_t shown_scope[MAX_SCOPE];
extern uint32_t nshown_scope;
extern Spot spots[MAX_RESULTS];
extern Spot sbase;
extern char shown_query[256];
extern int recent_on;
extern uint32_t recent_away;
extern uint32_t marked;
extern int editing;
extern int swallow_key;
extern char edit_buf[1024];
extern char edit_tail[NAME_MAX + 1];
extern int edit_fresh;
extern int edit_cursor;
extern uint32_t edit_blink_at;
extern uint32_t edit_target;
extern uint32_t *sel;
extern uint32_t nsel;
extern uint32_t *clip;
extern uint32_t nclip;
extern int clip_cut;
extern int panel_scroll;
extern uint32_t panel_hover;
extern float card_access_y;
extern float card_app_y;
extern Item menu_items[MENU_MAX];
extern int arc_live;
extern int arc_phase;
extern int arc_cancelled;
extern int arc_pct;
extern int arc_paused;
extern int dl_live;
extern int menu_xfer;
extern int ow_mode;
extern char ow_query[64];
extern int nmenu;
extern int menu_open;
extern int menu_x0;
extern int menu_y0;
extern int menu_sel;
extern uint32_t menu_target;
extern uint32_t carrying;
extern uint32_t inspected;
extern uint32_t last_plain;
extern char notice[PATH_MAX * 2];
extern uint32_t pending_fly;
extern int marks_changed;
extern int want_previews;
extern int desk_mode;
/* the top of a folder's platform, where its files stand: lower by the look's
 * sink when folders are sunk into the ground (not on the desktop) */
static inline float place_y(const Node *n) { return n->net ? net_y() : 0; }   /* the ground, or the network's: sky or underground */
static inline float deck_y(const Node *n) { return place_y(n) + PLATFORM_H - (desk_mode ? 0 : look_sink()); }
static inline float deck_base(void) { return PLATFORM_H - (desk_mode ? 0 : look_sink()); }   /* the same, on the ground */
extern uint32_t dcard;
extern unsigned long desk_xwin;
extern float ui_x;
extern float ui_y;
extern float ui_w;
extern float ui_h;
extern int panel_on;
extern uint16_t open_count;
extern uint32_t *pins;
extern int npins;
extern uint32_t keep_still;
extern float still_x;
extern float still_z;
extern uint32_t layout_gen;
extern int save_mode;
extern int save_status;
#define SAVE_START_FAILED 3              /* atlas --save exits: 0 chosen (path on stdout), 1 cancelled, 3 couldn't start */
extern char save_want[PATH_MAX];
extern uint32_t ghost;
extern int running;
extern int first_fit;
extern char **reveal;
extern int reveal_open;
extern int nreveal;
extern int pins_shown;
extern int sel_rays_shown;
extern char *arch_file[64];
extern int narch;
extern int confirm_net;
extern uint32_t *batch_ids;
extern int nbatch;
extern char tmpl_path[TMPL_MAX][PATH_MAX];
extern int ntmpl;
extern int nact;
extern int pick_n;
extern int pic_state;
extern int pic_w;
extern int pic_h;
extern uint32_t click_id;
extern int click_top;
extern int click_scroll;
extern SDL_Window *the_win;
extern Download dls[16];

/* ---- shared functions ---- */
double now(void);
void human(uint64_t b, char *out, size_t n);
void group(uint64_t v, char *out, size_t n);
void say(const char *msg);
void sayf(const char *fmt, ...);
int top(uint32_t i);
int trash_root(uint32_t i);
int in_trash(uint32_t i);
int trash_top(uint32_t i);
const char *short_name(uint32_t i);
void relayout_soon(void);
int view_w(void);
void fly_to(float tx, float tz, float dist);
void open_dir(uint32_t i);
void open_dest(uint32_t to);
void fly_to_node(uint32_t i);
void recent_add(const char *path);
uint32_t find_any(const char *path);
void show_recent(void);
void spawn(char *const argv[]);
int launcher_trusted(const char *path);
void launcher_trust(const char *path);
void launch_desktop_file(const char *path);
void run_program(const char *path, int in_term);
void open_node(uint32_t i);
void show_as_text(const char *path);
int self_exe(char *out, size_t n);
void open_in_window(uint32_t i);
void open_in_terminal(uint32_t i);
int is_sel(uint32_t i);
void sel_clear(void);
void sel_add(uint32_t i);
void sel_toggle(uint32_t i);
void select_also(uint32_t i);
void select_type(uint32_t i);
void next_order(void);
void sel_prune(void);
uint32_t *targets_for(uint32_t i, int *n);
void apply_marks(void);
void relayout(void);
void fly_to_results(void);
void pick_scope(void);
void scope_words(const uint32_t *sc, uint32_t n, char *out, size_t cap);
void run_search(const char *q);
void clear_search(void);
void prune_results(void);
void go_to_location(uint32_t i);
const char *drive_name(const Drive *dv, char *out, size_t n);
void refresh_islands(void);
int  net_shown(void);                    /* the network's places on the map (the Network button), remembered */
void net_show(int on);                   /* on or off: the map redrawn with them or without */
int trash_count(uint64_t *bytes);
void landfill_build(Scene *s);              /* the Trash as a lot of its own, right of the map: after the layout */
int  landfill_where(float *x, float *z, float *side);   /* 0: there's none (the desktop) */
void landfill_fly(void);                     /* over to it */
void drive_click(uint32_t id, int twice);
void drive_words(uint32_t id, char *name, size_t nl, char *line, size_t ll);
void start_edit(int mode, uint32_t target, const char *initial, int swallow);
void edit_split_ext(void);
void edit_set_save_name(const char *name);
int utf8_prev(const char *s, int pos);
int utf8_next(const char *s, int pos);
int utf8_word_prev(const char *s, int pos);
int utf8_word_next(const char *s, int pos);
void start_dest_edit(int move);
void start_goto(void);
int ghost_shown(void);
void ghost_name(void);
void reveal_place(void);
void draw_pins(Mat4 vp, int w, int h);
void draw_sel_rays(Mat4 vp);
void save_place(void);
void save_pick(uint32_t i, int twice);
void save_commit(void);
void go_path(char *typed);
void path_complete(void);
void end_edit(int accept);
uint32_t folder_of(uint32_t i);
uint32_t drop_target(void);
uint32_t here(void);
void do_copy(uint32_t i, int cut);
void paste_ours(uint32_t to);
void do_paste(uint32_t to);
int is_archive(uint32_t i);
int arch_locked(const uint32_t *ids, int n, const char *doing);
void arch_open(uint32_t i, int act);
void arch_fold(uint32_t i);
int arch_poll(void);
void do_compress(uint32_t i, int fmt);
void do_restore(uint32_t i);
void ask_purge(uint32_t i);
void ask_purge_any(uint32_t i);
void ask_empty(void);
void do_confirm(int yes);
void do_trash(uint32_t i);
char **batch_names(const char *pat, char *why, size_t wl);
void batch_free(char **names);
int batch_go(void);
void do_rename(uint32_t i);
void do_new_folder(uint32_t in);
void tmpl_scan(void);
void do_new_file(uint32_t in, const char *tmpl);
void do_link(uint32_t t);
void select_all_here(void);
void add_item(int act, const char *label);
void act_gather(uint32_t target);
void dest_go(const char *dst, int move);
void open_menu(uint32_t target, int x, int y);
void ow_refill(void);
void ow_begin(uint32_t t);
int menu_item_at(int x, int y);
void menu_do(int k);
void perm_begin(uint32_t i);
int perm_poll(void);
void draw_menu(void);
void menu_size(int *w, int *h);
void popmenu_draw(SDL_GLContext gl);
int popmenu_event(SDL_Event *ev);
void desk_draw_card(void);
void desk_draw_picture(void);
void desk_draw_edit(void);
int panel_x(void);
int over_panel(int x, int y);
int pic_space(void);
void card_update(void);
int card_h(void);
void inspect(uint32_t i);
void draw_card(float x0, float top);
int list_top(void);
uint32_t list_dir(void);
void build_rows(void);
int same_row_again(int y);
uint32_t row_at(int x, int y);
void fit_name(const char *name, int px, float w, char *out, size_t len);
void draw_panel(void);
void draw_labels(Mat4 vp);
void draw_edit(float bx, float oy);
void draw_hud(void);
float button_w(const char *key, const char *label);
void button_draw(float x, float y, const char *key, const char *label, int act, int on);
int button_at(int x, int y);
void answer(int ans);
void button_press(int act);
void draw_box(void);
void carry_check(void);
void draw_transfer(Mat4 vp, int w, int h);
void draw_downloads(Mat4 vp, int w, int h);
void draw_downloads_pct(Mat4 vp);
void draw_transfer_pct(Mat4 vp);
int over_pct(int x, int y);
void draw_carry(void);
void draw_notice(void);
const char *desk_spec_title(uint32_t id);
void desk_relayout(void);
const char *desk_label(uint32_t id);
int desk_spec_on(uint32_t id);
int desk_menu_do(int a);
void desk_made(uint32_t id);

#endif

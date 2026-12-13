/* Filescape: sharing files with other programs through X. The clipboard (copy
 * here, paste in Nemo or a chat, and back), and dragging files out of the window
 * onto other programs. It keeps its own connection and thread, apart from SDL's. */
#ifndef FS_XSHARE_H
#define FS_XSHARE_H

int  xshare_init(unsigned wake, unsigned long own_window);   /* 0 if it's running */
void xshare_offer(char *const *paths, int n, int cut);      /* Ctrl+C / Ctrl+X here */
int  xshare_ours(void);                  /* the clipboard is still what we put there */
int  xshare_has_files(void);             /* another program's clipboard holds files */
void xshare_ask(void);                   /* read the clipboard; the answer comes as a wake */
int  xshare_take(char ***paths, int *cut);   /* the answer: how many (0: no files), -1: none yet */
/* dragging out */
void xshare_drag(char *const *paths, int n);  /* begins: the pointer has left the window */
void xshare_drag_at(int root_x, int root_y);
int  xshare_drag_ok(void);               /* what's under the pointer will take them */
void xshare_drag_end(int drop);          /* 0: back inside, or Esc */
int  xshare_shift(void);                 /* Shift held right now (drops land without focus) */
#endif

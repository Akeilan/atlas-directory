#ifndef ATLAS_ACTIONS_H
#define ATLAS_ACTIONS_H

#include <stddef.h>

/* Nemo actions: the .nemo_action files in ~/.local/share/nemo/actions and
 * /usr/share/nemo/actions, offered on the same things Nemo would offer them on. */

void actions_init(unsigned long xid);   /* read them; start checking their conditions */
void actions_refresh(void);             /* the menu is opening: re-check conditions if it's been a while */

/* the actions for these (n may be 0: the folder itself); fills idx, returns how many */
int  actions_match(char *const *paths, const int *isdir, int n, const char *parent, int *idx, int max);
void actions_label(int k, char *const *paths, int n, const char *parent, char *out, size_t len);
int  actions_run(int k, char *const *paths, int n, const char *parent, char *msg, size_t len);   /* 0: started */

void actions_desktop(int on);            /* this is the desktop: its own actions show too */

#endif

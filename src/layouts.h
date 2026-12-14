/* Atlas: which layout is in use (atlas_layout.h says what a layout is). */
#ifndef FS_LAYOUTS_H
#define FS_LAYOUTS_H

void        layout_init(void);                 /* the one chosen last time (~/.config/atlas/layout), or ATLAS_LAYOUT, or City */
int         layout_use(const char *id);        /* an id, or a library's path; 0: done; -1: not loaded (the one in use stays) */
const char *layout_id(void);                   /* "city" */
const char *layout_name(void);                 /* "City" */
void        layout_remember(const char *id);   /* for next time */
int         layout_list(char ***ids, char ***names);   /* free with look_list_free */

#endif

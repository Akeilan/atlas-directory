/* Atlas: removing a file or a whole folder for good, never through a link: a
 * link is removed as the link, what it points at is left as it was. */
#ifndef ATLAS_RMTREE_H
#define ATLAS_RMTREE_H
/* remove name in the folder dfd; each (if not NULL) is told every name as it goes */
int rm_at(int dfd, const char *name, void (*each)(const char *name));
/* remove an absolute path (never "/"). Its folder is opened without following
 * a link; one that's a Trash's files folder is opened the checked way
 * (trash_open_files), so a Trash turned into a link isn't emptied. 0 on success */
int rm_path(const char *path, void (*each)(const char *name));
#endif

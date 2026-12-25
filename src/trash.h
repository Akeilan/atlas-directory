/* Atlas: the Trash (the freedesktop.org one, the same Nemo shows): putting
 * things in, where they came from, putting them back, and the Trash folders on
 * other drives. */
#ifndef FS_TRASH_H
#define FS_TRASH_H
#include <stddef.h>
#include <time.h>

void  trash_home(char *out, size_t len);                 /* ~/.local/share/Trash */
void  trash_ready(void);                                 /* make it if it isn't there */
/* put one path in the Trash; returns its name in the home Trash ("" when it
 * went to another drive's Trash, so it can't be taken back out here), or NULL */
char *trash_put(const char *path);
/* take a name out of the home Trash, back to where it was; 0 on success */
int   trash_take_back(const char *name, const char *to);
/* is this a top folder of things in a Trash (…/Trash/files, …/.Trash-1000/files)? */
int   trash_is_files_dir(const char *dir);
/* open a Trash's files folder for reading and deleting in, every step of the
 * way checked and never through a link: …/Trash, …/.Trash-UID (a real folder
 * of yours) or …/.Trash/UID (.Trash a real folder with the sticky bit, UID a
 * real folder of yours), then files, a real folder of yours. fd or -1 */
int   trash_open_files(const char *dir);
/* a drive's Trash for you, .Trash-UID, or else .Trash/UID, checked as
 * above; 0 and its files folder in out, or -1 */
int   trash_drive_files(const char *mount, char *out, size_t len);
/* where something in a Trash came from, and when it went in; 0 if known */
int   trash_origin(const char *path, char *from, size_t len, time_t *when);
/* put it back where it came from (making the folders on the way if they're
 * gone; another name if that one's taken); the final path in out; 0 on success */
int   trash_restore(const char *path, char *out, size_t len);
/* it left the Trash some other way (moved out, deleted): forget its record */
void  trash_forget(const char *path);
#endif

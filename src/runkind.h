/* Atlas: is a file a program to run? */
#ifndef ATLAS_RUNKIND_H
#define ATLAS_RUNKIND_H
enum { RUN_NOT, RUN_PROGRAM, RUN_SCRIPT };
/* a regular file marked runnable: a built program (or an AppImage), runnable
 * text (a script), or RUN_NOT (not marked, not a file, or neither). Told by
 * what's in it, not only its name: a program needn't have an extension. */
int run_kind(const char *path);
#endif

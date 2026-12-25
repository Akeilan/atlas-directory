/* Atlas: is a path inside a folder? Whole names only: /a/src2 isn't inside /a/src. */
#ifndef ATLAS_PATHNAME_H
#define ATLAS_PATHNAME_H
#include <string.h>
/* what follows the folder in path ("b/c" for /a, /a/b/c), or NULL if path isn't
 * somewhere inside folder (the folder itself isn't). folder: absolute, no trailing / but "/" */
static inline const char *path_in_folder(const char *folder, const char *path)
{
    size_t l = strlen(folder);
    if (!l || strncmp(path, folder, l)) return NULL;
    if (l == 1 && folder[0] == '/') return path[1] ? path + 1 : NULL;
    return path[l] == '/' && path[l + 1] ? path + l + 1 : NULL;
}
#endif

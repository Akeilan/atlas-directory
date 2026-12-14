#pragma once
/* Looking at files on a network drive without hanging when it stops answering.
 *
 * On this computer's own drives these are the plain calls. On a network drive
 * (a share opened through gvfs, cifs, nfs, sshfs and the like) the call runs on
 * a helper thread, and the window waits for it a second at most. A drive that
 * doesn't answer in that time is "not answering": every call on it then fails at
 * once (errno ETIMEDOUT) until a check in the background sees it answer again. */
#include <sys/stat.h>
#include <stddef.h>

void slow_init(unsigned wake_event);               /* wake_event: pushed when a drive stops or starts answering */
int  slow_net(const char *path);                   /* 1 if this is on a network drive */
int  slow_ok(const char *path);                    /* 0 if its drive isn't answering (it asks, briefly, if unsure) */
int  slow_note(char *out, size_t len);             /* "… isn't answering" / "… answers again", once each */

int  safe_stat(const char *path, struct stat *st);
int  safe_lstat(const char *path, struct stat *st);
int  safe_access(const char *path, int mode);
char *safe_realpath(const char *path, char *resolved);   /* resolved: PATH_MAX bytes */
int  safe_exists(const char *path);                /* g_file_test(path, G_FILE_TEST_EXISTS) */
int  safe_is_dir(const char *path);                /* g_file_test(path, G_FILE_TEST_IS_DIR) */

/* changes, the same way. One that gives up (ETIMEDOUT) may still happen once the drive is back. */
#include <sys/types.h>
int  slow_rename(const char *from, const char *to);
int  slow_mkdir(const char *path, mode_t mode);
int  slow_rmdir(const char *path);
int  slow_unlink(const char *path);
int  slow_symlink(const char *target, const char *path);
ssize_t slow_readlink(const char *path, char *buf, size_t len);   /* buf: 0-terminated */
/* fn(blob) on the helper, with path saying which drive: blob is copied there and back,
 * so it holds plain values only (anything fn allocates is lost if it gives up) */
int  slow_call(const char *path, int (*fn)(void *), void *blob, size_t len);

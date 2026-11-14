#ifndef TEST_UTIL_H
#define TEST_UTIL_H

#include <glib.h>

/* Creates a private temporary directory and points HOME at it.
 * Must be called before anything else in main(): config.c derives every path
 * from g_get_home_dir(), which GLib caches for the lifetime of the process. */
void tu_sandbox_init(void);
const char *tu_sandbox(void);
void tu_sandbox_cleanup(void);

/* Empties the sandbox without removing it, so each test starts from a state
 * with no config directory at all. */
void tu_sandbox_reset(void);

/* Path inside the sandbox. Caller frees. */
char *tu_path(const char *first, ...) G_GNUC_NULL_TERMINATED;

void tu_rm_rf(const char *path);
void tu_mkdir_p(const char *path);
/* Writes contents to path, creating parent directories as needed. */
void tu_write(const char *path, const char *contents);
/* Contents of path. Caller frees. Aborts the test if path cannot be read. */
char *tu_read(const char *path);
gboolean tu_exists(const char *path);
gboolean tu_is_dir(const char *path);

#endif /* TEST_UTIL_H */

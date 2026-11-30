#ifndef GAME_H
#define GAME_H

#include <glib.h>

/* TRUE when Elden Ring appears to be running.
 *
 * This exists to keep a Load from being thrown away: the game rewrites its save
 * files when it exits, so a save restored while it is running is overwritten a
 * few minutes later with no warning. */
gboolean game_is_running(void);

/* As game_is_running, against an arbitrary /proc. Only the tests pass anything
 * else. */
gboolean game_is_running_in(const char *proc_root);

#endif /* GAME_H */

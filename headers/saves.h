#ifndef SAVES_H
#define SAVES_H

#include <glib.h>

/* Snapshots the live game save into a new timestamped slot directory and
 * records display_name for it in the config. */
gboolean saves_create(const char *display_name, GError **error);

/* As saves_create, and pins the new slot as the main save. */
gboolean saves_create_main(const char *display_name, GError **error);

/* Copies the live game save into an existing slot, replacing its files. The
 * slot keeps its directory name, so the timestamp it shows is still the one it
 * was first taken at. */
gboolean saves_overwrite(const char *dir, GError **error);

/* Copies the slot's files back over the live game save. Destructive. */
gboolean saves_load(const char *dir, GError **error);

/* Copies the live game save into the backup directory, which no other
 * operation ever writes to or deletes. Overwrites an existing backup. */
gboolean saves_backup_current(GError **error);

/* TRUE when the backup directory already holds a save file. */
gboolean saves_backup_exists(void);

/* Removes the slot directory and its config entry. Refuses to touch the main
 * save: the pin has to be moved to another slot first. */
gboolean saves_delete(const char *dir, GError **error);

/* TRUE when the slot's directory still exists under the active saves dir. */
gboolean saves_slot_exists(const char *dir);

/* TRUE when dir holds at least one .sl2 file. Used to sanity-check a
 * user-entered game save path. */
gboolean saves_dir_has_save_files(const char *dir);

/* Number of slot directories present in saves_dir. */
guint saves_count_in(const char *saves_dir);

/* Moves every slot directory from one saves dir to another, file by file so it
 * works across filesystems. */
gboolean saves_move_all(const char *from_saves_dir, const char *to_saves_dir,
                        GError **error);

#endif /* SAVES_H */

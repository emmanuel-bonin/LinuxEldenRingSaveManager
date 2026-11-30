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

/* TRUE when the slot's directory still exists, at the root of the active saves
 * dir or inside one of its folders. */
gboolean saves_slot_exists(const char *dir);

/*
** folders
**
** A folder is a subdirectory of the saves dir that is not a registered slot.
** The directory is the only record of it: nothing in the config describes a
** folder or which saves are in it, so the two can never disagree. Folders hold
** slots and never other folders.
*/

/* Folder names, sorted. Caller frees with g_strfreev(). */
char **saves_folders(void);

/* Number of slot directories inside a folder. */
guint saves_folder_count(const char *name);

gboolean saves_folder_exists(const char *name);

/* TRUE when name can be used as a folder directory: not empty, no '/', not "."
 * or ".." and not starting with one, and not in the save_ namespace the slot
 * directories use. */
gboolean saves_folder_name_valid(const char *name);

gboolean saves_folder_create(const char *name, GError **error);

/* Renames the directory, which is what the folder is. The saves inside move
 * with it and keep their own names. */
gboolean saves_folder_rename(const char *from, const char *to, GError **error);

/* With keep_saves, the slots inside are moved back to the root of the saves dir
 * and stay listed; otherwise they are deleted along with their config entries.
 * Deleting is refused outright, before anything is removed, when the folder
 * holds the main save. */
gboolean saves_folder_delete(const char *name, gboolean keep_saves,
                             GError **error);

/* Folder the slot sits in, or NULL when it sits at the root of the saves dir or
 * does not exist at all. Caller frees. */
char *saves_slot_folder(const char *dir);

/* Moves a slot into folder, or back to the root of the saves dir when folder is
 * NULL. A no-op when it is already there. */
gboolean saves_slot_move(const char *dir, const char *folder, GError **error);

/* TRUE when dir holds at least one .sl2 file. Used to sanity-check a
 * user-entered game save path. */
gboolean saves_dir_has_save_files(const char *dir);

/* Number of saves present in saves_dir, counting those inside its folders.
 * A folder itself is not a save and does not add to the count. */
guint saves_count_in(const char *saves_dir);

/* Moves every slot directory from one saves dir to another, file by file so it
 * works across filesystems. Folders are recreated at the destination and the
 * saves inside them move with them. */
gboolean saves_move_all(const char *from_saves_dir, const char *to_saves_dir,
                        GError **error);

#endif /* SAVES_H */

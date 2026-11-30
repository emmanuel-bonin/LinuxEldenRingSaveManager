#ifndef CONFIG_H
#define CONFIG_H

#include <glib.h>

/* Locates ~/.elden-ring-save-manager/config.ini and loads it if present.
 * Nothing is written to disk here: on a first run (no config.ini) *first_run is
 * set to TRUE, the game path is left unset, and the caller is expected to run
 * the setup dialog and then call config_commit(). */
gboolean config_init(gboolean *first_run, GError **error);

/* Creates the data/saves directories and writes config.ini. */
gboolean config_commit(GError **error);

/* Fixed bootstrap location, never configurable. */
const char *config_config_dir(void);
const char *config_config_path(void);

/* Configured Elden Ring save folder (holds the live .sl2 files).
 * NULL until the first run is completed. */
const char *config_game_save_dir(void);
void config_set_game_save_dir(const char *path);

/* Configurable directory holding saves/ and backup/. config_saves_dir() and
 * config_backup_dir() are derived from it and are recomputed by
 * config_set_data_dir(). */
const char *config_data_dir(void);
const char *config_saves_dir(void);
const char *config_backup_dir(void);
void config_set_data_dir(const char *path);

/* Default data directory (same as the config directory). */
const char *config_default_data_dir(void);

/* Best guess at the game save folder by scanning the usual Steam locations.
 * Caller frees; NULL when nothing plausible was found. */
char *config_detect_game_save_dir(void);

/* Slot directory names, sorted (chronological, since names are timestamped).
 * Caller frees with g_strfreev(). */
char **config_slot_dirs(void);

/* Display name of a slot. Caller frees. NULL if the slot is unknown. */
char *config_slot_label(const char *dir);

void config_add_slot(const char *dir, const char *label);
/* Also clears the main slot when dir is the one recorded. */
void config_remove_slot(const char *dir);
gboolean config_has_slot(const char *dir);

/* Slot pinned as the main save, or NULL. config_set_main_slot(NULL) clears it.
 * The slot is an ordinary one otherwise: it is listed, loaded and deleted like
 * any other. */
const char *config_main_slot(void);
void config_set_main_slot(const char *dir);

/* Folders whose contents are hidden in the list. Persisted so the tree looks
 * the same on the next run. Expanded is the default: only collapsed folders are
 * recorded. Caller frees with g_strfreev(). */
char **config_collapsed_folders(void);
gboolean config_folder_collapsed(const char *folder);
void config_set_folder_collapsed(const char *folder, gboolean collapsed);
/* Drops any collapsed entry for folder. Used when it is renamed or deleted, so
 * the list cannot accumulate names that no longer exist. */
void config_forget_folder(const char *folder);

/* List order. "date" (the default) or "name". */
const char *config_sort_by(void);
void config_set_sort_by(const char *key);
gboolean config_sort_desc(void);
void config_set_sort_desc(gboolean desc);

#endif /* CONFIG_H */

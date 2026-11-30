#include "saves.h"
#include "config.h"

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <errno.h>
#include <string.h>

/* Names of the subdirectories of dir, unsorted. Empty when dir cannot be read.
 * Collected up front so the caller can move or delete them without iterating
 * the directory it is modifying. */
static GPtrArray *list_subdirs(const char *dir)
{
    GPtrArray *names = g_ptr_array_new_with_free_func(g_free);

    GDir *d = g_dir_open(dir, 0, NULL);
    if (d == NULL)
        return names;

    const char *name;
    while ((name = g_dir_read_name(d)) != NULL) {
        char *path = g_build_filename(dir, name, NULL);
        if (g_file_test(path, G_FILE_TEST_IS_DIR))
            g_ptr_array_add(names, g_strdup(name));
        g_free(path);
    }
    g_dir_close(d);

    return names;
}

static int cmp_name(gconstpointer a, gconstpointer b)
{
    return g_strcmp0(*(const char **)a, *(const char **)b);
}

/* The one rule that tells a folder from a save, given a directory name under a
 * saves dir. Registered slots are saves; so is anything carrying the save_
 * prefix a slot directory would have, which keeps a save whose config entry
 * went missing from being mistaken for an empty folder. */
static gboolean is_folder_name(const char *name)
{
    return !config_has_slot(name) && !g_str_has_prefix(name, "save_");
}

/* Where a slot directory actually is: at the root of the saves dir, or inside
 * one of its folders. NULL when it is nowhere. Caller frees.
 *
 * Every operation on a slot goes through this, so a save works the same whether
 * it has been dragged into a folder or not. */
static char *slot_path(const char *dir)
{
    if (dir == NULL || *dir == '\0')
        return NULL;

    char *path = g_build_filename(config_saves_dir(), dir, NULL);
    if (g_file_test(path, G_FILE_TEST_IS_DIR))
        return path;
    g_free(path);

    char **folders = saves_folders();
    char *found = NULL;
    for (int i = 0; found == NULL && folders[i] != NULL; i++) {
        char *candidate = g_build_filename(config_saves_dir(), folders[i], dir,
                                           NULL);
        if (g_file_test(candidate, G_FILE_TEST_IS_DIR))
            found = candidate;
        else
            g_free(candidate);
    }
    g_strfreev(folders);

    return found;
}

static gboolean is_save_file(const char *name)
{
    return g_str_has_suffix(name, ".sl2") || g_str_has_suffix(name, ".sl2.bak");
}

/* Copies every .sl2 / .sl2.bak file from from_dir into to_dir, overwriting. */
static gboolean copy_save_pair(const char *from_dir, const char *to_dir,
                               GError **error)
{
    GDir *dir = g_dir_open(from_dir, 0, error);
    if (dir == NULL)
        return FALSE;

    int copied = 0;
    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        if (!is_save_file(name))
            continue;

        char *src_path = g_build_filename(from_dir, name, NULL);
        char *dst_path = g_build_filename(to_dir, name, NULL);
        GFile *src = g_file_new_for_path(src_path);
        GFile *dst = g_file_new_for_path(dst_path);

        gboolean ok = g_file_copy(src, dst, G_FILE_COPY_OVERWRITE | G_FILE_COPY_ALL_METADATA,
                                  NULL, NULL, NULL, error);

        g_object_unref(src);
        g_object_unref(dst);
        g_free(src_path);
        g_free(dst_path);

        if (!ok) {
            g_dir_close(dir);
            return FALSE;
        }
        copied++;
    }
    g_dir_close(dir);

    if (copied == 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "No .sl2 save files found in %s", from_dir);
        return FALSE;
    }

    return TRUE;
}

/* Deletes the slot's save files and the directory itself. */
static gboolean remove_slot_dir(const char *slot_dir, GError **error)
{
    GDir *dir = g_dir_open(slot_dir, 0, error);
    if (dir == NULL)
        return FALSE;

    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        char *path = g_build_filename(slot_dir, name, NULL);
        if (g_unlink(path) != 0) {
            g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                        "Could not delete %s: %s", path, g_strerror(errno));
            g_free(path);
            g_dir_close(dir);
            return FALSE;
        }
        g_free(path);
    }
    g_dir_close(dir);

    if (g_rmdir(slot_dir) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not remove %s: %s", slot_dir, g_strerror(errno));
        return FALSE;
    }

    return TRUE;
}

/* save_YYYYmmdd_HHMMSS, suffixed with _N if that name is already taken. */
static char *generate_slot_dir_name(void)
{
    GDateTime *now = g_date_time_new_now_local();
    char *stamp = g_date_time_format(now, "save_%Y%m%d_%H%M%S");
    g_date_time_unref(now);

    char *name = g_strdup(stamp);
    for (int i = 1; config_has_slot(name); i++) {
        g_free(name);
        name = g_strdup_printf("%s_%d", stamp, i);
    }
    g_free(stamp);

    return name;
}

/* Shared by saves_create and saves_create_main. On success *out_slot, when
 * given, holds the generated slot name; the caller frees it. */
static gboolean create_slot(const char *display_name, char **out_slot,
                            GError **error)
{
    char *slot = generate_slot_dir_name();
    char *slot_dir = g_build_filename(config_saves_dir(), slot, NULL);
    gboolean ok = FALSE;

    if (g_mkdir_with_parents(slot_dir, 0755) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not create %s: %s", slot_dir, g_strerror(errno));
        goto out;
    }

    if (!copy_save_pair(config_game_save_dir(), slot_dir, error)) {
        /* Leave no half-written slot behind. */
        remove_slot_dir(slot_dir, NULL);
        goto out;
    }

    config_add_slot(slot, display_name);
    ok = config_commit(error);

out:
    if (ok && out_slot != NULL)
        *out_slot = g_strdup(slot);
    g_free(slot_dir);
    g_free(slot);
    return ok;
}

gboolean saves_create(const char *display_name, GError **error)
{
    return create_slot(display_name, NULL, error);
}

gboolean saves_create_main(const char *display_name, GError **error)
{
    char *slot = NULL;
    if (!create_slot(display_name, &slot, error))
        return FALSE;

    config_set_main_slot(slot);
    g_free(slot);

    return config_commit(error);
}

gboolean saves_overwrite(const char *dir, GError **error)
{
    char *slot_dir = slot_path(dir);
    gboolean ok;

    if (slot_dir == NULL) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "%s does not exist", dir != NULL ? dir : "");
        ok = FALSE;
    } else {
        ok = copy_save_pair(config_game_save_dir(), slot_dir, error);
    }

    g_free(slot_dir);
    return ok;
}

gboolean saves_load(const char *dir, GError **error)
{
    char *slot_dir = slot_path(dir);
    if (slot_dir == NULL) {
        /* copy_save_pair would report the same thing through g_dir_open, but
         * only for a slot at the root: the message has to come from here now
         * that the slot could be in any folder. */
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "%s does not exist", dir != NULL ? dir : "");
        return FALSE;
    }

    gboolean ok = copy_save_pair(slot_dir, config_game_save_dir(), error);
    g_free(slot_dir);
    return ok;
}

gboolean saves_backup_current(GError **error)
{
    const char *backup_dir = config_backup_dir();

    if (g_mkdir_with_parents(backup_dir, 0755) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not create %s: %s", backup_dir, g_strerror(errno));
        return FALSE;
    }

    return copy_save_pair(config_game_save_dir(), backup_dir, error);
}

gboolean saves_backup_exists(void)
{
    return saves_dir_has_save_files(config_backup_dir());
}

gboolean saves_delete(const char *dir, GError **error)
{
    /* Refused here and not only in the UI, so no caller can lose the save the
     * player marked as the one to keep. */
    if (g_strcmp0(dir, config_main_slot()) == 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                    "%s is the main save and cannot be deleted", dir);
        return FALSE;
    }

    char *slot_dir = slot_path(dir);
    if (slot_dir == NULL) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "%s does not exist", dir != NULL ? dir : "");
        return FALSE;
    }

    gboolean ok = remove_slot_dir(slot_dir, error);
    g_free(slot_dir);

    if (!ok)
        return FALSE;

    config_remove_slot(dir);
    return config_commit(error);
}

gboolean saves_slot_exists(const char *dir)
{
    char *slot_dir = slot_path(dir);
    gboolean exists = slot_dir != NULL;
    g_free(slot_dir);
    return exists;
}

gboolean saves_dir_has_save_files(const char *dir)
{
    GDir *d = g_dir_open(dir, 0, NULL);
    if (d == NULL)
        return FALSE;

    gboolean found = FALSE;
    const char *name;
    while (!found && (name = g_dir_read_name(d)) != NULL)
        found = g_str_has_suffix(name, ".sl2");
    g_dir_close(d);

    return found;
}

guint saves_count_in(const char *saves_dir)
{
    GPtrArray *dirs = list_subdirs(saves_dir);
    guint count = 0;

    for (guint i = 0; i < dirs->len; i++) {
        const char *name = dirs->pdata[i];

        /* A folder is not a save: what has to be counted is the saves in it. */
        if (!is_folder_name(name)) {
            count++;
        } else {
            char *path = g_build_filename(saves_dir, name, NULL);
            GPtrArray *inner = list_subdirs(path);
            count += inner->len;
            g_ptr_array_unref(inner);
            g_free(path);
        }
    }

    g_ptr_array_unref(dirs);

    return count;
}

/*
** folders
*/

char **saves_folders(void)
{
    GPtrArray *dirs = list_subdirs(config_saves_dir());
    GPtrArray *names = g_ptr_array_new();

    for (guint i = 0; i < dirs->len; i++) {
        if (is_folder_name(dirs->pdata[i]))
            g_ptr_array_add(names, g_strdup(dirs->pdata[i]));
    }
    g_ptr_array_unref(dirs);

    g_ptr_array_sort(names, cmp_name);
    g_ptr_array_add(names, NULL);

    return (char **)g_ptr_array_free(names, FALSE);
}

guint saves_folder_count(const char *name)
{
    if (!saves_folder_exists(name))
        return 0;

    char *path = g_build_filename(config_saves_dir(), name, NULL);
    GPtrArray *slots = list_subdirs(path);
    guint count = slots->len;

    g_ptr_array_unref(slots);
    g_free(path);

    return count;
}

gboolean saves_folder_name_valid(const char *name)
{
    if (name == NULL || *name == '\0')
        return FALSE;

    /* It becomes a directory name, so it has to be one. */
    if (strchr(name, G_DIR_SEPARATOR) != NULL)
        return FALSE;

    /* A leading dot would hide the folder from the file manager the saves are
     * meant to be visible in, and rules out "." and ".." at the same time. */
    if (*name == '.')
        return FALSE;

    /* Slot directories own this prefix: a folder sharing it could not be told
     * apart from a save. */
    if (g_str_has_prefix(name, "save_"))
        return FALSE;

    return TRUE;
}

gboolean saves_folder_exists(const char *name)
{
    if (!saves_folder_name_valid(name) || config_has_slot(name))
        return FALSE;

    char *path = g_build_filename(config_saves_dir(), name, NULL);
    gboolean exists = g_file_test(path, G_FILE_TEST_IS_DIR);
    g_free(path);

    return exists;
}

gboolean saves_folder_create(const char *name, GError **error)
{
    if (!saves_folder_name_valid(name)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME,
                    "\"%s\" cannot be used as a folder name",
                    name != NULL ? name : "");
        return FALSE;
    }

    char *path = g_build_filename(config_saves_dir(), name, NULL);
    gboolean ok = TRUE;

    if (g_file_test(path, G_FILE_TEST_EXISTS)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                    "\"%s\" already exists", name);
        ok = FALSE;
    } else if (g_mkdir_with_parents(path, 0755) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not create %s: %s", path, g_strerror(errno));
        ok = FALSE;
    }

    g_free(path);

    return ok;
}

gboolean saves_folder_rename(const char *from, const char *to, GError **error)
{
    if (g_strcmp0(from, to) == 0)
        return TRUE;

    if (!saves_folder_exists(from)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "There is no folder named \"%s\"", from != NULL ? from : "");
        return FALSE;
    }
    if (!saves_folder_name_valid(to)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME,
                    "\"%s\" cannot be used as a folder name",
                    to != NULL ? to : "");
        return FALSE;
    }

    char *from_path = g_build_filename(config_saves_dir(), from, NULL);
    char *to_path = g_build_filename(config_saves_dir(), to, NULL);
    gboolean ok = TRUE;

    if (g_file_test(to_path, G_FILE_TEST_EXISTS)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                    "\"%s\" already exists", to);
        ok = FALSE;
    } else if (g_rename(from_path, to_path) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not rename %s: %s", from_path, g_strerror(errno));
        ok = FALSE;
    }

    g_free(from_path);
    g_free(to_path);

    return ok;
}

gboolean saves_folder_delete(const char *name, gboolean keep_saves,
                             GError **error)
{
    if (!saves_folder_exists(name)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "There is no folder named \"%s\"", name != NULL ? name : "");
        return FALSE;
    }

    char *folder_path = g_build_filename(config_saves_dir(), name, NULL);
    GPtrArray *slots = list_subdirs(folder_path);

    /* Checked before anything is removed, so a refusal cannot leave the folder
     * half emptied. saves_delete guards the main save the same way. */
    if (!keep_saves) {
        for (guint i = 0; i < slots->len; i++) {
            if (g_strcmp0(slots->pdata[i], config_main_slot()) != 0)
                continue;

            g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                        "\"%s\" holds the main save, which cannot be deleted. "
                        "Keep the saves, or make another save the main one "
                        "first.", name);
            g_ptr_array_unref(slots);
            g_free(folder_path);
            return FALSE;
        }
    }

    gboolean ok = TRUE;
    gboolean registry_touched = FALSE;

    for (guint i = 0; ok && i < slots->len; i++) {
        char *from = g_build_filename(folder_path, slots->pdata[i], NULL);

        if (keep_saves) {
            char *to = g_build_filename(config_saves_dir(), slots->pdata[i],
                                        NULL);
            if (g_file_test(to, G_FILE_TEST_EXISTS)) {
                g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                            "%s already exists", to);
                ok = FALSE;
            } else if (g_rename(from, to) != 0) {
                g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                            "Could not move %s: %s", from, g_strerror(errno));
                ok = FALSE;
            }
            g_free(to);
        } else {
            ok = remove_slot_dir(from, error);
            if (ok) {
                config_remove_slot(slots->pdata[i]);
                registry_touched = TRUE;
            }
        }

        g_free(from);
    }

    if (ok && g_rmdir(folder_path) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not remove %s: %s", folder_path, g_strerror(errno));
        ok = FALSE;
    }

    g_ptr_array_unref(slots);
    g_free(folder_path);

    /* The deletions are already on disk, so the registry has to be written even
     * when a later step failed; that error is the one worth reporting. */
    if (registry_touched) {
        GError *commit_error = NULL;
        if (!config_commit(&commit_error)) {
            if (ok)
                g_propagate_error(error, commit_error);
            else
                g_clear_error(&commit_error);
            ok = FALSE;
        }
    }

    return ok;
}

char *saves_slot_folder(const char *dir)
{
    char *path = slot_path(dir);
    if (path == NULL)
        return NULL;

    char *parent = g_path_get_dirname(path);
    char *folder = NULL;
    if (g_strcmp0(parent, config_saves_dir()) != 0)
        folder = g_path_get_basename(parent);

    g_free(parent);
    g_free(path);

    return folder;
}

gboolean saves_slot_move(const char *dir, const char *folder, GError **error)
{
    char *from = slot_path(dir);
    if (from == NULL) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "%s does not exist", dir != NULL ? dir : "");
        return FALSE;
    }

    if (folder != NULL && !saves_folder_exists(folder)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "There is no folder named \"%s\"", folder);
        g_free(from);
        return FALSE;
    }

    char *to = folder != NULL
                   ? g_build_filename(config_saves_dir(), folder, dir, NULL)
                   : g_build_filename(config_saves_dir(), dir, NULL);
    gboolean ok = TRUE;

    /* Both paths are inside the saves dir, so one filesystem and one rename:
     * the save files themselves are never read or copied. */
    if (g_strcmp0(from, to) != 0 && g_rename(from, to) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not move %s: %s", from, g_strerror(errno));
        ok = FALSE;
    }

    g_free(from);
    g_free(to);

    return ok;
}

/* Moves one slot directory file by file, then removes the empty original.
 * g_file_move on a directory fails across filesystems, hence the manual walk. */
static gboolean move_slot_dir(const char *from, const char *to, GError **error)
{
    if (g_mkdir_with_parents(to, 0755) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not create %s: %s", to, g_strerror(errno));
        return FALSE;
    }

    GDir *dir = g_dir_open(from, 0, error);
    if (dir == NULL)
        return FALSE;

    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        char *src_path = g_build_filename(from, name, NULL);
        char *dst_path = g_build_filename(to, name, NULL);
        GFile *src = g_file_new_for_path(src_path);
        GFile *dst = g_file_new_for_path(dst_path);

        gboolean ok = g_file_move(src, dst, G_FILE_COPY_OVERWRITE, NULL, NULL,
                                  NULL, error);

        g_object_unref(src);
        g_object_unref(dst);
        g_free(src_path);
        g_free(dst_path);

        if (!ok) {
            g_dir_close(dir);
            return FALSE;
        }
    }
    g_dir_close(dir);

    g_rmdir(from);
    return TRUE;
}

/* Recreates a folder at the destination and moves the slots inside it. Only one
 * level deep: folders never contain folders. */
static gboolean move_folder_dir(const char *from, const char *to, GError **error)
{
    if (g_mkdir_with_parents(to, 0755) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not create %s: %s", to, g_strerror(errno));
        return FALSE;
    }

    GPtrArray *slots = list_subdirs(from);
    gboolean ok = TRUE;

    for (guint i = 0; ok && i < slots->len; i++) {
        char *slot_from = g_build_filename(from, slots->pdata[i], NULL);
        char *slot_to = g_build_filename(to, slots->pdata[i], NULL);
        ok = move_slot_dir(slot_from, slot_to, error);
        g_free(slot_from);
        g_free(slot_to);
    }

    g_ptr_array_unref(slots);

    /* Unlike move_slot_dir, a leftover here means something inside was never
     * moved, which must not pass for success. */
    if (ok && g_rmdir(from) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not remove %s: %s", from, g_strerror(errno));
        ok = FALSE;
    }

    return ok;
}

gboolean saves_move_all(const char *from_saves_dir, const char *to_saves_dir,
                        GError **error)
{
    /* Collect first: moving while iterating the same directory is not safe. */
    GPtrArray *names = list_subdirs(from_saves_dir);

    gboolean ok = TRUE;
    for (guint i = 0; ok && i < names->len; i++) {
        const char *name = names->pdata[i];
        char *from = g_build_filename(from_saves_dir, name, NULL);
        char *to = g_build_filename(to_saves_dir, name, NULL);

        /* move_slot_dir moves files, which is what makes it work across
         * filesystems; a folder holds directories, so it needs the extra
         * level. */
        if (is_folder_name(name))
            ok = move_folder_dir(from, to, error);
        else
            ok = move_slot_dir(from, to, error);

        g_free(from);
        g_free(to);
    }

    g_ptr_array_unref(names);
    return ok;
}

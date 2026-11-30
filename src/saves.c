#include "saves.h"
#include "config.h"

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <errno.h>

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
    char *slot_dir = g_build_filename(config_saves_dir(), dir, NULL);
    gboolean ok;

    if (!g_file_test(slot_dir, G_FILE_TEST_IS_DIR)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "%s does not exist", slot_dir);
        ok = FALSE;
    } else {
        ok = copy_save_pair(config_game_save_dir(), slot_dir, error);
    }

    g_free(slot_dir);
    return ok;
}

gboolean saves_load(const char *dir, GError **error)
{
    char *slot_dir = g_build_filename(config_saves_dir(), dir, NULL);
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

    char *slot_dir = g_build_filename(config_saves_dir(), dir, NULL);
    gboolean ok = remove_slot_dir(slot_dir, error);
    g_free(slot_dir);

    if (!ok)
        return FALSE;

    config_remove_slot(dir);
    return config_commit(error);
}

gboolean saves_slot_exists(const char *dir)
{
    char *slot_dir = g_build_filename(config_saves_dir(), dir, NULL);
    gboolean exists = g_file_test(slot_dir, G_FILE_TEST_IS_DIR);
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
    GDir *d = g_dir_open(saves_dir, 0, NULL);
    if (d == NULL)
        return 0;

    guint count = 0;
    const char *name;
    while ((name = g_dir_read_name(d)) != NULL) {
        char *path = g_build_filename(saves_dir, name, NULL);
        if (g_file_test(path, G_FILE_TEST_IS_DIR))
            count++;
        g_free(path);
    }
    g_dir_close(d);

    return count;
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

gboolean saves_move_all(const char *from_saves_dir, const char *to_saves_dir,
                        GError **error)
{
    GDir *dir = g_dir_open(from_saves_dir, 0, NULL);
    if (dir == NULL)
        return TRUE; /* nothing to move */

    /* Collect first: moving while iterating the same directory is not safe. */
    GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        char *path = g_build_filename(from_saves_dir, name, NULL);
        if (g_file_test(path, G_FILE_TEST_IS_DIR))
            g_ptr_array_add(names, g_strdup(name));
        g_free(path);
    }
    g_dir_close(dir);

    gboolean ok = TRUE;
    for (guint i = 0; ok && i < names->len; i++) {
        char *from = g_build_filename(from_saves_dir, names->pdata[i], NULL);
        char *to = g_build_filename(to_saves_dir, names->pdata[i], NULL);
        ok = move_slot_dir(from, to, error);
        g_free(from);
        g_free(to);
    }

    g_ptr_array_unref(names);
    return ok;
}

#include "config.h"

#include <glib/gstdio.h>

#include <errno.h>
#include <stdlib.h>

#define GROUP_GENERAL "general"
#define GROUP_SAVES   "saves"
#define KEY_GAME_DIR  "game_save_dir"
#define KEY_DATA_DIR  "data_dir"
#define KEY_MAIN_SLOT "main_slot"
#define KEY_SORT_BY   "sort_by"
#define KEY_SORT_DESC "sort_desc"
/* A string list rather than one key per folder: folder names are typed by the
 * user, and GKeyFile keys cannot hold '=' or '[' and lose their surrounding
 * whitespace. As list values they are escaped on the way out. */
#define KEY_COLLAPSED "collapsed_folders"

#define SORT_BY_DATE "date"
#define SORT_BY_NAME "name"

#define APP_DIR_NAME "elden-ring-save-manager"

/* Elden Ring's Steam AppID; the save folder below it is named after the
 * player's SteamID64, which differs per user, so it is discovered by scanning. */
#define ER_SAVE_SUBPATH \
    "steamapps/compatdata/1245620/pfx/drive_c/users/steamuser/AppData/Roaming/EldenRing"

static GKeyFile *keyfile;
static char *config_dir;
static char *config_path;
static char *default_data_dir;
static char *data_dir;
static char *saves_dir;
static char *backup_dir;
static char *game_dir;
static char *main_slot;
static char *sort_by;
static gboolean sort_desc;

static int cmp_str(gconstpointer a, gconstpointer b)
{
    return g_strcmp0(*(const char **)a, *(const char **)b);
}

static void set_data_dir_internal(const char *path)
{
    g_free(data_dir);
    g_free(saves_dir);
    g_free(backup_dir);
    data_dir = g_strdup(path);
    saves_dir = g_build_filename(data_dir, "saves", NULL);
    backup_dir = g_build_filename(data_dir, "backup", NULL);
}

gboolean config_init(gboolean *first_run, GError **error)
{
    config_dir = g_build_filename(g_get_home_dir(), "." APP_DIR_NAME, NULL);
    config_path = g_build_filename(config_dir, "config.ini", NULL);
    default_data_dir = g_strdup(config_dir);
    set_data_dir_internal(default_data_dir);

    keyfile = g_key_file_new();

    g_clear_pointer(&main_slot, g_free);
    g_free(sort_by);
    sort_by = g_strdup(SORT_BY_DATE);
    sort_desc = FALSE;

    if (!g_file_test(config_path, G_FILE_TEST_EXISTS)) {
        *first_run = TRUE;
        return TRUE;
    }
    *first_run = FALSE;

    if (!g_key_file_load_from_file(keyfile, config_path, G_KEY_FILE_KEEP_COMMENTS,
                                   error)) {
        g_prefix_error(error, "Could not read %s: ", config_path);
        return FALSE;
    }

    game_dir = g_key_file_get_string(keyfile, GROUP_GENERAL, KEY_GAME_DIR, NULL);
    if (game_dir != NULL && *game_dir == '\0') {
        g_free(game_dir);
        game_dir = NULL;
    }

    char *stored_data = g_key_file_get_string(keyfile, GROUP_GENERAL, KEY_DATA_DIR,
                                              NULL);
    if (stored_data != NULL && *stored_data != '\0')
        set_data_dir_internal(stored_data);
    g_free(stored_data);

    main_slot = g_key_file_get_string(keyfile, GROUP_GENERAL, KEY_MAIN_SLOT, NULL);
    if (main_slot != NULL && *main_slot == '\0')
        g_clear_pointer(&main_slot, g_free);

    char *stored_sort = g_key_file_get_string(keyfile, GROUP_GENERAL, KEY_SORT_BY,
                                              NULL);
    if (g_strcmp0(stored_sort, SORT_BY_NAME) == 0) {
        g_free(sort_by);
        sort_by = g_strdup(SORT_BY_NAME);
    }
    g_free(stored_sort);

    sort_desc = g_key_file_get_boolean(keyfile, GROUP_GENERAL, KEY_SORT_DESC, NULL);

    /* A config with no usable game path is as good as a first run. */
    if (game_dir == NULL)
        *first_run = TRUE;

    return TRUE;
}

gboolean config_commit(GError **error)
{
    if (g_mkdir_with_parents(saves_dir, 0755) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not create %s: %s", saves_dir, g_strerror(errno));
        return FALSE;
    }
    if (g_mkdir_with_parents(config_dir, 0755) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Could not create %s: %s", config_dir, g_strerror(errno));
        return FALSE;
    }

    g_key_file_set_string(keyfile, GROUP_GENERAL, KEY_GAME_DIR,
                          game_dir != NULL ? game_dir : "");
    g_key_file_set_string(keyfile, GROUP_GENERAL, KEY_DATA_DIR, data_dir);

    if (main_slot != NULL)
        g_key_file_set_string(keyfile, GROUP_GENERAL, KEY_MAIN_SLOT, main_slot);
    else
        g_key_file_remove_key(keyfile, GROUP_GENERAL, KEY_MAIN_SLOT, NULL);

    g_key_file_set_string(keyfile, GROUP_GENERAL, KEY_SORT_BY, sort_by);
    g_key_file_set_boolean(keyfile, GROUP_GENERAL, KEY_SORT_DESC, sort_desc);

    return g_key_file_save_to_file(keyfile, config_path, error);
}

const char *config_config_dir(void)      { return config_dir; }
const char *config_config_path(void)     { return config_path; }
const char *config_game_save_dir(void)   { return game_dir; }
const char *config_data_dir(void)        { return data_dir; }
const char *config_saves_dir(void)       { return saves_dir; }
const char *config_backup_dir(void)      { return backup_dir; }
const char *config_default_data_dir(void) { return default_data_dir; }

void config_set_game_save_dir(const char *path)
{
    g_free(game_dir);
    game_dir = g_strdup(path);
}

void config_set_data_dir(const char *path)
{
    set_data_dir_internal(path);
}

/* Returns the first subdirectory of er_root that holds a .sl2 file. */
static char *find_steam_id_dir(const char *er_root)
{
    GDir *dir = g_dir_open(er_root, 0, NULL);
    if (dir == NULL)
        return NULL;

    char *found = NULL;
    const char *name;
    while (found == NULL && (name = g_dir_read_name(dir)) != NULL) {
        char *candidate = g_build_filename(er_root, name, NULL);

        if (g_file_test(candidate, G_FILE_TEST_IS_DIR)) {
            GDir *inner = g_dir_open(candidate, 0, NULL);
            if (inner != NULL) {
                const char *file;
                while ((file = g_dir_read_name(inner)) != NULL) {
                    if (g_str_has_suffix(file, ".sl2")) {
                        found = g_strdup(candidate);
                        break;
                    }
                }
                g_dir_close(inner);
            }
        }

        g_free(candidate);
    }
    g_dir_close(dir);

    return found;
}

char *config_detect_game_save_dir(void)
{
    /* Native, legacy-symlink and Flatpak Steam installs. */
    const char *steam_roots[] = {
        ".local/share/Steam",
        ".steam/steam",
        ".var/app/com.valvesoftware.Steam/.local/share/Steam",
    };

    for (gsize i = 0; i < G_N_ELEMENTS(steam_roots); i++) {
        char *er_root = g_build_filename(g_get_home_dir(), steam_roots[i],
                                         ER_SAVE_SUBPATH, NULL);
        char *found = find_steam_id_dir(er_root);
        g_free(er_root);
        if (found != NULL)
            return found;
    }

    return NULL;
}

char **config_slot_dirs(void)
{
    gsize n = 0;
    char **keys = g_key_file_get_keys(keyfile, GROUP_SAVES, &n, NULL);
    if (keys == NULL)
        return g_new0(char *, 1);

    qsort(keys, n, sizeof(char *), cmp_str);
    return keys;
}

char *config_slot_label(const char *dir)
{
    return g_key_file_get_string(keyfile, GROUP_SAVES, dir, NULL);
}

void config_add_slot(const char *dir, const char *label)
{
    g_key_file_set_string(keyfile, GROUP_SAVES, dir, label);
}

void config_remove_slot(const char *dir)
{
    g_key_file_remove_key(keyfile, GROUP_SAVES, dir, NULL);

    /* Done here rather than at the call sites so a deleted slot can never stay
     * pinned as the main save. */
    if (g_strcmp0(main_slot, dir) == 0)
        g_clear_pointer(&main_slot, g_free);
}

gboolean config_has_slot(const char *dir)
{
    return g_key_file_has_key(keyfile, GROUP_SAVES, dir, NULL);
}

char **config_collapsed_folders(void)
{
    char **folders = g_key_file_get_string_list(keyfile, GROUP_GENERAL,
                                                KEY_COLLAPSED, NULL, NULL);
    return folders != NULL ? folders : g_new0(char *, 1);
}

gboolean config_folder_collapsed(const char *folder)
{
    if (folder == NULL)
        return FALSE;

    char **stored = config_collapsed_folders();
    gboolean found = g_strv_contains((const char *const *)stored, folder);
    g_strfreev(stored);

    return found;
}

/* Rewrites the list from the stored one, keeping every name but folder. */
static void write_collapsed_without(const char *folder, gboolean then_add)
{
    char **stored = config_collapsed_folders();
    GPtrArray *names = g_ptr_array_new();

    for (int i = 0; stored[i] != NULL; i++) {
        if (g_strcmp0(stored[i], folder) != 0)
            g_ptr_array_add(names, stored[i]);
    }
    if (then_add)
        g_ptr_array_add(names, (char *)folder);

    if (names->len == 0)
        g_key_file_remove_key(keyfile, GROUP_GENERAL, KEY_COLLAPSED, NULL);
    else
        g_key_file_set_string_list(keyfile, GROUP_GENERAL, KEY_COLLAPSED,
                                   (const char * const *)names->pdata,
                                   names->len);

    g_ptr_array_unref(names);
    g_strfreev(stored);
}

/* Only collapsed folders are recorded, so expanding one removes its entry
 * rather than storing a false: a folder nobody has touched reads as expanded. */
void config_set_folder_collapsed(const char *folder, gboolean collapsed)
{
    if (folder == NULL || *folder == '\0')
        return;

    write_collapsed_without(folder, collapsed);
}

void config_forget_folder(const char *folder)
{
    if (folder == NULL)
        return;

    write_collapsed_without(folder, FALSE);
}

const char *config_main_slot(void)  { return main_slot; }
const char *config_sort_by(void)    { return sort_by; }
gboolean config_sort_desc(void)     { return sort_desc; }

void config_set_main_slot(const char *dir)
{
    g_free(main_slot);
    main_slot = g_strdup(dir);
}

void config_set_sort_by(const char *key)
{
    g_free(sort_by);
    sort_by = g_strdup(g_strcmp0(key, SORT_BY_NAME) == 0 ? SORT_BY_NAME
                                                         : SORT_BY_DATE);
}

void config_set_sort_desc(gboolean desc)
{
    sort_desc = desc;
}

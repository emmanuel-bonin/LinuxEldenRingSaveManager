/* Unit tests for config.c.
 *
 * config.c keeps its state in file-scope statics derived from HOME, so every
 * test runs against a sandbox HOME (see test_util.c) and re-enters
 * config_init() on a freshly emptied sandbox. config_init() does not free the
 * previous run's strings; the small leak is deliberate and harmless here. */

#include "test_util.h"

#include "config.h"

#include <glib/gstdio.h>

#define APP_DIR ".elden-ring-save-manager"

/* Must match ER_SAVE_SUBPATH in config.c: the tests encode the layout the
 * detector promises to understand, so a change there must be intentional. */
#define ER_SUBPATH \
    "steamapps/compatdata/1245620/pfx/drive_c/users/steamuser/AppData/Roaming/EldenRing"

static void setup(gpointer fixture, gconstpointer data)
{
    (void)fixture;
    (void)data;
    tu_sandbox_reset();
}

static void teardown(gpointer fixture, gconstpointer data)
{
    (void)fixture;
    (void)data;
    tu_sandbox_reset();
}

/* config_init() on an empty sandbox, asserted to succeed. */
static gboolean init_fresh(void)
{
    gboolean first_run = FALSE;
    GError *error = NULL;

    g_assert_true(config_init(&first_run, &error));
    g_assert_no_error(error);

    return first_run;
}

static void write_config(const char *contents)
{
    char *path = tu_path(APP_DIR, "config.ini", NULL);
    tu_write(path, contents);
    g_free(path);
}

/* ---- bootstrap paths ---------------------------------------------------- */

static void test_init_first_run(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    g_assert_true(init_fresh());
    g_assert_null(config_game_save_dir());
}

static void test_init_derives_paths_from_home(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    char *expect_dir = tu_path(APP_DIR, NULL);
    char *expect_cfg = tu_path(APP_DIR, "config.ini", NULL);
    char *expect_saves = tu_path(APP_DIR, "saves", NULL);
    char *expect_backup = tu_path(APP_DIR, "backup", NULL);

    g_assert_cmpstr(config_config_dir(), ==, expect_dir);
    g_assert_cmpstr(config_config_path(), ==, expect_cfg);
    g_assert_cmpstr(config_default_data_dir(), ==, expect_dir);
    g_assert_cmpstr(config_data_dir(), ==, expect_dir);
    g_assert_cmpstr(config_saves_dir(), ==, expect_saves);
    g_assert_cmpstr(config_backup_dir(), ==, expect_backup);

    g_free(expect_dir);
    g_free(expect_cfg);
    g_free(expect_saves);
    g_free(expect_backup);
}

/* Nothing may be written to disk before the caller has run the setup dialog. */
static void test_init_writes_nothing(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    char *dir = tu_path(APP_DIR, NULL);
    g_assert_false(tu_exists(dir));
    g_free(dir);
}

/* ---- commit ------------------------------------------------------------- */

static void test_commit_creates_dirs_and_file(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    GError *error = NULL;
    g_assert_true(config_commit(&error));
    g_assert_no_error(error);

    g_assert_true(tu_is_dir(config_config_dir()));
    g_assert_true(tu_is_dir(config_saves_dir()));
    g_assert_true(tu_exists(config_config_path()));

    /* backup/ is created lazily by the first backup, not by commit. */
    g_assert_false(tu_exists(config_backup_dir()));
}

static void test_commit_fails_when_saves_dir_blocked(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    /* A regular file where saves/ must go: mkdir cannot succeed. */
    char *blocked = tu_path("blocked", NULL);
    char *as_file = tu_path("blocked", "saves", NULL);
    tu_write(as_file, "not a directory");
    config_set_data_dir(blocked);

    GError *error = NULL;
    g_assert_false(config_commit(&error));
    g_assert_error(error, G_FILE_ERROR, G_FILE_ERROR_NOTDIR);
    g_clear_error(&error);

    g_free(blocked);
    g_free(as_file);
}

static void test_commit_round_trip(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    char *game = tu_path("game", NULL);
    char *data = tu_path("data", NULL);
    config_set_game_save_dir(game);
    config_set_data_dir(data);
    g_assert_true(config_commit(NULL));

    g_assert_false(init_fresh());
    g_assert_cmpstr(config_game_save_dir(), ==, game);
    g_assert_cmpstr(config_data_dir(), ==, data);

    char *expect_saves = g_build_filename(data, "saves", NULL);
    char *expect_backup = g_build_filename(data, "backup", NULL);
    g_assert_cmpstr(config_saves_dir(), ==, expect_saves);
    g_assert_cmpstr(config_backup_dir(), ==, expect_backup);

    g_free(expect_saves);
    g_free(expect_backup);
    g_free(game);
    g_free(data);
}

/* ---- reading an existing config ---------------------------------------- */

static void test_init_existing_config(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    write_config("[general]\n"
                 "game_save_dir=/games/er\n"
                 "data_dir=/mnt/data\n");

    g_assert_false(init_fresh());
    g_assert_cmpstr(config_game_save_dir(), ==, "/games/er");
    g_assert_cmpstr(config_data_dir(), ==, "/mnt/data");
    g_assert_cmpstr(config_saves_dir(), ==, "/mnt/data/saves");
    g_assert_cmpstr(config_backup_dir(), ==, "/mnt/data/backup");
}

/* An empty game path is unusable, so the setup dialog must run again. */
static void test_init_empty_game_dir_is_first_run(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    write_config("[general]\n"
                 "game_save_dir=\n"
                 "data_dir=/mnt/data\n");

    g_assert_true(init_fresh());
    g_assert_null(config_game_save_dir());
    /* The stored data dir is still honoured. */
    g_assert_cmpstr(config_data_dir(), ==, "/mnt/data");
}

static void test_init_missing_game_key_is_first_run(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    write_config("[general]\n"
                 "data_dir=/mnt/data\n");

    g_assert_true(init_fresh());
    g_assert_null(config_game_save_dir());
}

static void test_init_missing_data_dir_falls_back_to_default(gpointer f,
                                                             gconstpointer d)
{
    (void)f; (void)d;

    write_config("[general]\n"
                 "game_save_dir=/games/er\n");

    g_assert_false(init_fresh());
    g_assert_cmpstr(config_data_dir(), ==, config_default_data_dir());
}

static void test_init_empty_data_dir_falls_back_to_default(gpointer f,
                                                           gconstpointer d)
{
    (void)f; (void)d;

    write_config("[general]\n"
                 "game_save_dir=/games/er\n"
                 "data_dir=\n");

    g_assert_false(init_fresh());
    g_assert_cmpstr(config_data_dir(), ==, config_default_data_dir());
}

/* A corrupt config must surface as an error, not be silently reset. */
static void test_init_malformed_config_fails(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    write_config("this is not a key file\n");

    gboolean first_run = FALSE;
    GError *error = NULL;
    g_assert_false(config_init(&first_run, &error));
    g_assert_nonnull(error);
    g_assert_true(g_str_has_prefix(error->message, "Could not read "));
    g_clear_error(&error);
}

/* ---- setters ------------------------------------------------------------ */

static void test_set_data_dir_recomputes_children(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_data_dir("/one");
    g_assert_cmpstr(config_saves_dir(), ==, "/one/saves");
    g_assert_cmpstr(config_backup_dir(), ==, "/one/backup");

    config_set_data_dir("/two");
    g_assert_cmpstr(config_data_dir(), ==, "/two");
    g_assert_cmpstr(config_saves_dir(), ==, "/two/saves");
    g_assert_cmpstr(config_backup_dir(), ==, "/two/backup");
}

static void test_set_game_save_dir(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_game_save_dir("/games/er");
    g_assert_cmpstr(config_game_save_dir(), ==, "/games/er");

    config_set_game_save_dir("/games/other");
    g_assert_cmpstr(config_game_save_dir(), ==, "/games/other");

    config_set_game_save_dir(NULL);
    g_assert_null(config_game_save_dir());
}

/* ---- slots -------------------------------------------------------------- */

static void test_slots_empty(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    char **dirs = config_slot_dirs();
    g_assert_nonnull(dirs);
    g_assert_null(dirs[0]);
    g_strfreev(dirs);
}

static void test_slot_add_and_lookup(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_add_slot("save_20261114_140233", "Before Margit");
    g_assert_true(config_has_slot("save_20261114_140233"));

    char *label = config_slot_label("save_20261114_140233");
    g_assert_cmpstr(label, ==, "Before Margit");
    g_free(label);
}

static void test_slot_unknown(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    g_assert_false(config_has_slot("save_20261114_140233"));
    g_assert_null(config_slot_label("save_20261114_140233"));
}

static void test_slot_add_overwrites_label(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_add_slot("slot", "first");
    config_add_slot("slot", "second");

    char *label = config_slot_label("slot");
    g_assert_cmpstr(label, ==, "second");
    g_free(label);

    char **dirs = config_slot_dirs();
    g_assert_cmpstr(dirs[0], ==, "slot");
    g_assert_null(dirs[1]);
    g_strfreev(dirs);
}

static void test_slot_remove(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_add_slot("a", "A");
    config_add_slot("b", "B");
    config_remove_slot("a");

    g_assert_false(config_has_slot("a"));
    g_assert_true(config_has_slot("b"));
}

static void test_slot_remove_unknown_is_noop(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_add_slot("a", "A");
    config_remove_slot("nope");

    g_assert_true(config_has_slot("a"));
    g_assert_false(config_has_slot("nope"));
}

/* Slot names are timestamps, so sorting them is what puts the list in
 * chronological order in the UI. */
static void test_slot_dirs_sorted(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_add_slot("save_20261114_140233", "c");
    config_add_slot("save_20250101_000000", "a");
    config_add_slot("save_20261114_090000", "b");

    char **dirs = config_slot_dirs();
    g_assert_cmpstr(dirs[0], ==, "save_20250101_000000");
    g_assert_cmpstr(dirs[1], ==, "save_20261114_090000");
    g_assert_cmpstr(dirs[2], ==, "save_20261114_140233");
    g_assert_null(dirs[3]);
    g_strfreev(dirs);
}

static void test_slots_persist(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_game_save_dir("/games/er");
    config_add_slot("save_20261114_140233", "Before Margit");
    g_assert_true(config_commit(NULL));

    g_assert_false(init_fresh());
    g_assert_true(config_has_slot("save_20261114_140233"));

    char *label = config_slot_label("save_20261114_140233");
    g_assert_cmpstr(label, ==, "Before Margit");
    g_free(label);
}

/* Labels are free text; the key file encoding must survive a round trip. */
static void test_slot_label_with_special_characters(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_game_save_dir("/games/er");
    config_add_slot("slot", "Mohg; le = Seigneur\tdu Sang");
    g_assert_true(config_commit(NULL));

    init_fresh();
    char *label = config_slot_label("slot");
    g_assert_cmpstr(label, ==, "Mohg; le = Seigneur\tdu Sang");
    g_free(label);
}

/* ---- main slot ---------------------------------------------------------- */

static void test_main_slot_defaults_to_none(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    g_assert_null(config_main_slot());
}

static void test_main_slot_persists(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_game_save_dir("/games/er");
    config_add_slot("save_20261114_140233", "Main");
    config_set_main_slot("save_20261114_140233");
    g_assert_true(config_commit(NULL));

    init_fresh();
    g_assert_cmpstr(config_main_slot(), ==, "save_20261114_140233");
}

static void test_main_slot_cleared_persists(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_game_save_dir("/games/er");
    config_set_main_slot("a");
    g_assert_true(config_commit(NULL));
    config_set_main_slot(NULL);
    g_assert_true(config_commit(NULL));

    init_fresh();
    g_assert_null(config_main_slot());
}

/* The UI pins the main slot to the top of the list and never checks whether it
 * still exists, so removing a slot has to unpin it. */
static void test_remove_slot_clears_main(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_add_slot("a", "A");
    config_set_main_slot("a");
    config_remove_slot("a");

    g_assert_null(config_main_slot());
}

static void test_remove_other_slot_keeps_main(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_add_slot("a", "A");
    config_add_slot("b", "B");
    config_set_main_slot("a");
    config_remove_slot("b");

    g_assert_cmpstr(config_main_slot(), ==, "a");
}

/* ---- sort order --------------------------------------------------------- */

static void test_sort_defaults_to_date_ascending(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    g_assert_cmpstr(config_sort_by(), ==, "date");
    g_assert_false(config_sort_desc());
}

static void test_sort_persists(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_game_save_dir("/games/er");
    config_set_sort_by("name");
    config_set_sort_desc(TRUE);
    g_assert_true(config_commit(NULL));

    init_fresh();
    g_assert_cmpstr(config_sort_by(), ==, "name");
    g_assert_true(config_sort_desc());
}

/* An unknown key — a hand-edited config, or one from a later version — must
 * fall back to the default rather than leave the comparator without a key. */
static void test_sort_rejects_unknown_key(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    config_set_sort_by("sideways");
    g_assert_cmpstr(config_sort_by(), ==, "date");

    write_config("[general]\n"
                 "game_save_dir=/games/er\n"
                 "sort_by=sideways\n");
    g_assert_false(init_fresh());
    g_assert_cmpstr(config_sort_by(), ==, "date");
}

/* ---- collapsed folders -------------------------------------------------- */

/* A folder nobody has touched is open: only the collapsed ones are recorded, so
 * creating a folder must not need a config write to be usable. */
static void test_folders_expanded_by_default(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    g_assert_false(config_folder_collapsed("Runs"));
    g_assert_false(config_folder_collapsed(NULL));

    char **collapsed = config_collapsed_folders();
    g_assert_null(collapsed[0]);
    g_strfreev(collapsed);
}

static void test_folder_collapsed_persists(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_game_save_dir("/games/er");
    config_set_folder_collapsed("Runs", TRUE);
    config_set_folder_collapsed("Attempts", TRUE);
    g_assert_true(config_commit(NULL));

    init_fresh();
    g_assert_true(config_folder_collapsed("Runs"));
    g_assert_true(config_folder_collapsed("Attempts"));
    g_assert_false(config_folder_collapsed("Other"));
}

/* Expanding drops the entry rather than storing a false, so the list cannot
 * grow a record for every folder ever opened. */
static void test_folder_expanding_removes_the_entry(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_folder_collapsed("Runs", TRUE);
    config_set_folder_collapsed("Attempts", TRUE);
    config_set_folder_collapsed("Runs", FALSE);

    char **collapsed = config_collapsed_folders();
    g_assert_cmpstr(collapsed[0], ==, "Attempts");
    g_assert_null(collapsed[1]);
    g_strfreev(collapsed);

    /* Collapsing twice does not record it twice. */
    config_set_folder_collapsed("Attempts", TRUE);
    collapsed = config_collapsed_folders();
    g_assert_cmpstr(collapsed[0], ==, "Attempts");
    g_assert_null(collapsed[1]);
    g_strfreev(collapsed);
}

static void test_forget_folder(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();

    config_set_folder_collapsed("Runs", TRUE);
    config_forget_folder("Runs");
    g_assert_false(config_folder_collapsed("Runs"));

    /* Forgetting something that was never recorded is not an error. */
    config_forget_folder("Nothing");
    config_forget_folder(NULL);
}

/* Folder names are typed by the user. They are stored as list values precisely
 * so that the characters a key file reserves survive the round trip: as keys
 * these names would be mangled or would corrupt the file. */
static void test_folder_names_with_special_characters(gpointer f,
                                                      gconstpointer d)
{
    (void)f; (void)d;

    init_fresh();
    config_set_game_save_dir("/games/er");

    const char *awkward[] = {
        "NG+ runs", "a=b", "semi;colon", "[bracketed]", "tab\there",
    };

    for (gsize i = 0; i < G_N_ELEMENTS(awkward); i++)
        config_set_folder_collapsed(awkward[i], TRUE);
    g_assert_true(config_commit(NULL));

    init_fresh();
    for (gsize i = 0; i < G_N_ELEMENTS(awkward); i++)
        g_assert_true(config_folder_collapsed(awkward[i]));
}

/* ---- game save dir detection ------------------------------------------- */

/* Creates <steam_root>/<ER subpath>/<id>/ in the sandbox and returns it. */
static char *make_er_dir(const char *steam_root, const char *id)
{
    char *root = tu_path(steam_root, ER_SUBPATH, id, NULL);
    tu_mkdir_p(root);
    return root;
}

static void put_save(const char *dir, const char *name)
{
    char *path = g_build_filename(dir, name, NULL);
    tu_write(path, "save data");
    g_free(path);
}

static void test_detect_none(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    g_assert_null(config_detect_game_save_dir());
}

static void test_detect_native_steam(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *dir = make_er_dir(".local/share/Steam", "76561198000000000");
    put_save(dir, "ER0000.sl2");

    char *found = config_detect_game_save_dir();
    g_assert_cmpstr(found, ==, dir);

    g_free(found);
    g_free(dir);
}

static void test_detect_legacy_steam(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *dir = make_er_dir(".steam/steam", "76561198000000001");
    put_save(dir, "ER0000.sl2");

    char *found = config_detect_game_save_dir();
    g_assert_cmpstr(found, ==, dir);

    g_free(found);
    g_free(dir);
}

static void test_detect_flatpak_steam(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *dir = make_er_dir(".var/app/com.valvesoftware.Steam/.local/share/Steam",
                            "76561198000000002");
    put_save(dir, "ER0000.sl2");

    char *found = config_detect_game_save_dir();
    g_assert_cmpstr(found, ==, dir);

    g_free(found);
    g_free(dir);
}

/* The native install wins when several layouts are present. */
static void test_detect_prefers_native_steam(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *native = make_er_dir(".local/share/Steam", "111");
    char *legacy = make_er_dir(".steam/steam", "222");
    put_save(native, "ER0000.sl2");
    put_save(legacy, "ER0000.sl2");

    char *found = config_detect_game_save_dir();
    g_assert_cmpstr(found, ==, native);

    g_free(found);
    g_free(native);
    g_free(legacy);
}

/* An account folder with no save file is not the one we want. */
static void test_detect_skips_dir_without_save(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *empty = make_er_dir(".local/share/Steam", "111");

    g_assert_null(config_detect_game_save_dir());
    g_free(empty);
}

static void test_detect_ignores_non_save_files(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *dir = make_er_dir(".local/share/Steam", "111");
    put_save(dir, "steam_autocloud.vdf");

    g_assert_null(config_detect_game_save_dir());
    g_free(dir);
}

/* Save files sit one level below the EldenRing folder, never directly in it. */
static void test_detect_ignores_save_at_root(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *root = tu_path(".local/share/Steam", ER_SUBPATH, NULL);
    tu_mkdir_p(root);
    put_save(root, "ER0000.sl2");

    g_assert_null(config_detect_game_save_dir());
    g_free(root);
}

static void test_detect_finds_backup_only_dir(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *dir = make_er_dir(".local/share/Steam", "111");
    put_save(dir, "ER0000.sl2.bak");

    /* ".sl2.bak" ends with ".bak", not ".sl2", so it is not a match. */
    g_assert_null(config_detect_game_save_dir());
    g_free(dir);
}

int main(int argc, char **argv)
{
    tu_sandbox_init();
    g_test_init(&argc, &argv, NULL);

#define ADD(path, fn) g_test_add(path, void, NULL, setup, fn, teardown)
    ADD("/config/init/first-run", test_init_first_run);
    ADD("/config/init/paths", test_init_derives_paths_from_home);
    ADD("/config/init/writes-nothing", test_init_writes_nothing);
    ADD("/config/init/existing", test_init_existing_config);
    ADD("/config/init/empty-game-dir", test_init_empty_game_dir_is_first_run);
    ADD("/config/init/missing-game-key", test_init_missing_game_key_is_first_run);
    ADD("/config/init/missing-data-dir",
        test_init_missing_data_dir_falls_back_to_default);
    ADD("/config/init/empty-data-dir",
        test_init_empty_data_dir_falls_back_to_default);
    ADD("/config/init/malformed", test_init_malformed_config_fails);

    ADD("/config/commit/creates", test_commit_creates_dirs_and_file);
    ADD("/config/commit/blocked", test_commit_fails_when_saves_dir_blocked);
    ADD("/config/commit/round-trip", test_commit_round_trip);

    ADD("/config/set/data-dir", test_set_data_dir_recomputes_children);
    ADD("/config/set/game-dir", test_set_game_save_dir);

    ADD("/config/slots/empty", test_slots_empty);
    ADD("/config/slots/add", test_slot_add_and_lookup);
    ADD("/config/slots/unknown", test_slot_unknown);
    ADD("/config/slots/overwrite", test_slot_add_overwrites_label);
    ADD("/config/slots/remove", test_slot_remove);
    ADD("/config/slots/remove-unknown", test_slot_remove_unknown_is_noop);
    ADD("/config/slots/sorted", test_slot_dirs_sorted);
    ADD("/config/slots/persist", test_slots_persist);
    ADD("/config/slots/special-chars", test_slot_label_with_special_characters);

    ADD("/config/main-slot/default", test_main_slot_defaults_to_none);
    ADD("/config/main-slot/persist", test_main_slot_persists);
    ADD("/config/main-slot/cleared", test_main_slot_cleared_persists);
    ADD("/config/main-slot/remove-clears", test_remove_slot_clears_main);
    ADD("/config/main-slot/remove-other", test_remove_other_slot_keeps_main);

    ADD("/config/folders/default", test_folders_expanded_by_default);
    ADD("/config/folders/persist", test_folder_collapsed_persists);
    ADD("/config/folders/expand-removes",
        test_folder_expanding_removes_the_entry);
    ADD("/config/folders/forget", test_forget_folder);
    ADD("/config/folders/special-chars",
        test_folder_names_with_special_characters);

    ADD("/config/sort/default", test_sort_defaults_to_date_ascending);
    ADD("/config/sort/persist", test_sort_persists);
    ADD("/config/sort/unknown-key", test_sort_rejects_unknown_key);

    ADD("/config/detect/none", test_detect_none);
    ADD("/config/detect/native", test_detect_native_steam);
    ADD("/config/detect/legacy", test_detect_legacy_steam);
    ADD("/config/detect/flatpak", test_detect_flatpak_steam);
    ADD("/config/detect/precedence", test_detect_prefers_native_steam);
    ADD("/config/detect/no-save", test_detect_skips_dir_without_save);
    ADD("/config/detect/other-files", test_detect_ignores_non_save_files);
    ADD("/config/detect/save-at-root", test_detect_ignores_save_at_root);
    ADD("/config/detect/bak-only", test_detect_finds_backup_only_dir);
#undef ADD

    int status = g_test_run();
    tu_sandbox_cleanup();

    return status;
}

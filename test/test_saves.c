/* Unit tests for saves.c.
 *
 * saves.c reads its paths back from config.c, so each test re-initialises the
 * config against a sandbox HOME and points the game save dir and data dir at
 * throwaway directories (see test_util.c). */

#include "test_util.h"

#include "config.h"
#include "saves.h"

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <stdio.h>

#define SL2 "ER0000.sl2"
#define BAK "ER0000.sl2.bak"

typedef struct {
    char *game_dir;
    char *data_dir;
} Fix;

static void setup(Fix *fx, gconstpointer data)
{
    (void)data;
    tu_sandbox_reset();

    gboolean first_run = FALSE;
    g_assert_true(config_init(&first_run, NULL));

    fx->game_dir = tu_path("game", NULL);
    fx->data_dir = tu_path("data", NULL);
    tu_mkdir_p(fx->game_dir);

    config_set_game_save_dir(fx->game_dir);
    config_set_data_dir(fx->data_dir);
    g_assert_true(config_commit(NULL));
}

static void teardown(Fix *fx, gconstpointer data)
{
    (void)data;
    g_free(fx->game_dir);
    g_free(fx->data_dir);
    tu_sandbox_reset();
}

/* Writes a save pair into the live game directory. */
static void put_live_save(Fix *fx, const char *contents)
{
    char *sl2 = g_build_filename(fx->game_dir, SL2, NULL);
    char *bak = g_build_filename(fx->game_dir, BAK, NULL);
    tu_write(sl2, contents);
    tu_write(bak, contents);
    g_free(sl2);
    g_free(bak);
}

/* Name of the one and only registered slot. Caller frees. */
static char *only_slot(void)
{
    char **dirs = config_slot_dirs();
    g_assert_nonnull(dirs[0]);
    g_assert_null(dirs[1]);

    char *name = g_strdup(dirs[0]);
    g_strfreev(dirs);

    return name;
}

static void assert_file_contents(const char *dir, const char *name,
                                 const char *expected)
{
    char *path = g_build_filename(dir, name, NULL);
    char *actual = tu_read(path);
    g_assert_cmpstr(actual, ==, expected);
    g_free(actual);
    g_free(path);
}

/* ---- create ------------------------------------------------------------- */

static void test_create_copies_save_pair(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");

    GError *error = NULL;
    g_assert_true(saves_create("Before Margit", &error));
    g_assert_no_error(error);

    char *slot = only_slot();
    char *label = config_slot_label(slot);
    g_assert_cmpstr(label, ==, "Before Margit");

    char *slot_dir = g_build_filename(config_saves_dir(), slot, NULL);
    g_assert_true(tu_is_dir(slot_dir));
    assert_file_contents(slot_dir, SL2, "live");
    assert_file_contents(slot_dir, BAK, "live");

    g_free(slot_dir);
    g_free(label);
    g_free(slot);
}

/* The slot name is the timestamp the UI parses back for display. */
static void test_create_names_slot_with_timestamp(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");
    g_assert_true(saves_create("x", NULL));

    char *slot = only_slot();
    int y, mo, da, h, mi, s;
    g_assert_cmpint(sscanf(slot, "save_%4d%2d%2d_%2d%2d%2d",
                           &y, &mo, &da, &h, &mi, &s), ==, 6);
    g_assert_cmpint(y, >=, 2024);
    g_assert_cmpint(mo, >=, 1);
    g_assert_cmpint(mo, <=, 12);

    g_free(slot);
}

/* Only save files travel: anything else in the game folder stays put. */
static void test_create_ignores_other_files(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");
    char *other = g_build_filename(fx->game_dir, "steam_autocloud.vdf", NULL);
    tu_write(other, "junk");

    g_assert_true(saves_create("x", NULL));

    char *slot = only_slot();
    char *copied = g_build_filename(config_saves_dir(), slot,
                                    "steam_autocloud.vdf", NULL);
    g_assert_false(tu_exists(copied));

    g_free(copied);
    g_free(slot);
    g_free(other);
}

/* Two slots created back to back must not collide, even within one second. */
static void test_create_avoids_name_collision(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");

    GDateTime *now = g_date_time_new_now_local();
    char *taken = g_date_time_format(now, "save_%Y%m%d_%H%M%S");
    g_date_time_unref(now);

    /* Reserve the name the next create would pick. */
    config_add_slot(taken, "reserved");
    g_assert_true(saves_create("new", NULL));

    char **dirs = config_slot_dirs();
    g_assert_cmpint(g_strv_length(dirs), ==, 2);

    const char *created = g_strcmp0(dirs[0], taken) == 0 ? dirs[1] : dirs[0];
    g_assert_cmpstr(created, !=, taken);
    if (g_str_has_prefix(created, taken)) {
        char *expected = g_strdup_printf("%s_1", taken);
        g_assert_cmpstr(created, ==, expected);
        g_free(expected);
    }

    char *label = config_slot_label(created);
    g_assert_cmpstr(label, ==, "new");

    g_free(label);
    g_strfreev(dirs);
    g_free(taken);
}

static void test_create_persists_to_disk(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");
    g_assert_true(saves_create("Before Margit", NULL));
    char *slot = only_slot();

    gboolean first_run = TRUE;
    g_assert_true(config_init(&first_run, NULL));
    g_assert_false(first_run);
    g_assert_true(config_has_slot(slot));

    g_free(slot);
}

/* Nothing to snapshot: no slot directory and no config entry may be left. */
static void test_create_without_save_files_fails(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    GError *error = NULL;
    g_assert_false(saves_create("x", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);

    g_assert_cmpint(saves_count_in(config_saves_dir()), ==, 0);
    char **dirs = config_slot_dirs();
    g_assert_null(dirs[0]);
    g_strfreev(dirs);
}

/* A lone ".sl2.bak" is still worth snapshotting: both suffixes count as save
 * files, so the copy is not empty and the slot is kept. */
static void test_create_with_only_bak_succeeds(Fix *fx, gconstpointer d)
{
    (void)d;

    char *bak = g_build_filename(fx->game_dir, BAK, NULL);
    tu_write(bak, "old");

    g_assert_true(saves_create("x", NULL));

    char *slot = only_slot();
    char *slot_dir = g_build_filename(config_saves_dir(), slot, NULL);
    assert_file_contents(slot_dir, BAK, "old");

    g_free(slot_dir);
    g_free(slot);
    g_free(bak);
}

static void test_create_with_missing_game_dir_fails(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *gone = tu_path("nowhere", NULL);
    config_set_game_save_dir(gone);

    GError *error = NULL;
    g_assert_false(saves_create("x", &error));
    g_assert_nonnull(error);
    g_clear_error(&error);

    g_assert_cmpint(saves_count_in(config_saves_dir()), ==, 0);
    g_free(gone);
}

static void test_create_with_unwritable_saves_dir_fails(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");

    /* A regular file where saves/ must go. */
    char *blocked = tu_path("blocked", NULL);
    char *as_file = tu_path("blocked", "saves", NULL);
    tu_write(as_file, "not a directory");
    config_set_data_dir(blocked);

    GError *error = NULL;
    g_assert_false(saves_create("x", &error));
    g_assert_error(error, G_FILE_ERROR, G_FILE_ERROR_NOTDIR);
    g_clear_error(&error);

    g_free(as_file);
    g_free(blocked);
}

/* ---- main save ---------------------------------------------------------- */

static void test_create_main_pins_the_new_slot(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");

    GError *error = NULL;
    g_assert_true(saves_create_main("Main save", &error));
    g_assert_no_error(error);

    char *slot = only_slot();
    g_assert_cmpstr(config_main_slot(), ==, slot);

    /* Pinned on disk too: the UI reads it back on the next launch. */
    gboolean first_run = TRUE;
    g_assert_true(config_init(&first_run, NULL));
    g_assert_cmpstr(config_main_slot(), ==, slot);

    g_free(slot);
}

/* Overwriting reuses the slot directory, so the timestamp the UI shows stays
 * the one the save was first taken at. */
static void test_overwrite_replaces_files_in_place(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "old");
    g_assert_true(saves_create("Main save", NULL));
    char *slot = only_slot();

    put_live_save(fx, "new");
    GError *error = NULL;
    g_assert_true(saves_overwrite(slot, &error));
    g_assert_no_error(error);

    /* Still one slot, same name, new contents. */
    char *again = only_slot();
    g_assert_cmpstr(again, ==, slot);

    char *slot_dir = g_build_filename(config_saves_dir(), slot, NULL);
    assert_file_contents(slot_dir, SL2, "new");
    assert_file_contents(slot_dir, BAK, "new");

    g_free(slot_dir);
    g_free(again);
    g_free(slot);
}

/* The label is the user's, not the manager's: an overwrite must not reset it. */
static void test_overwrite_keeps_the_label(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "old");
    g_assert_true(saves_create("My run", NULL));
    char *slot = only_slot();

    put_live_save(fx, "new");
    g_assert_true(saves_overwrite(slot, NULL));

    char *label = config_slot_label(slot);
    g_assert_cmpstr(label, ==, "My run");

    g_free(label);
    g_free(slot);
}

static void test_overwrite_missing_slot_fails(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");

    GError *error = NULL;
    g_assert_false(saves_overwrite("save_20261114_140233", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);

    /* Nothing was created to stand in for it. */
    char **dirs = config_slot_dirs();
    g_assert_null(dirs[0]);
    g_strfreev(dirs);
}

/* With no live save to copy, the slot must keep what it already holds. */
static void test_overwrite_without_live_save_fails(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "old");
    g_assert_true(saves_create("Main save", NULL));
    char *slot = only_slot();

    char *live = g_build_filename(fx->game_dir, SL2, NULL);
    char *live_bak = g_build_filename(fx->game_dir, BAK, NULL);
    g_assert_cmpint(g_unlink(live), ==, 0);
    g_assert_cmpint(g_unlink(live_bak), ==, 0);

    GError *error = NULL;
    g_assert_false(saves_overwrite(slot, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);

    char *slot_dir = g_build_filename(config_saves_dir(), slot, NULL);
    assert_file_contents(slot_dir, SL2, "old");

    g_free(slot_dir);
    g_free(live_bak);
    g_free(live);
    g_free(slot);
}

/* ---- load --------------------------------------------------------------- */

static void test_load_overwrites_live_save(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "snapshot");
    g_assert_true(saves_create("x", NULL));
    char *slot = only_slot();

    put_live_save(fx, "progressed");

    GError *error = NULL;
    g_assert_true(saves_load(slot, &error));
    g_assert_no_error(error);

    assert_file_contents(fx->game_dir, SL2, "snapshot");
    assert_file_contents(fx->game_dir, BAK, "snapshot");

    g_free(slot);
}

/* Loading must not clear unrelated files the game keeps alongside the save. */
static void test_load_leaves_other_files_alone(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "snapshot");
    g_assert_true(saves_create("x", NULL));
    char *slot = only_slot();

    char *other = g_build_filename(fx->game_dir, "steam_autocloud.vdf", NULL);
    tu_write(other, "keep me");

    g_assert_true(saves_load(slot, NULL));
    assert_file_contents(fx->game_dir, "steam_autocloud.vdf", "keep me");

    g_free(other);
    g_free(slot);
}

static void test_load_missing_slot_fails(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    GError *error = NULL;
    g_assert_false(saves_load("save_20261114_140233", &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
}

static void test_load_empty_slot_fails(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *slot_dir = g_build_filename(config_saves_dir(), "save_empty", NULL);
    tu_mkdir_p(slot_dir);

    GError *error = NULL;
    g_assert_false(saves_load("save_empty", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);

    g_free(slot_dir);
}

/* ---- backup ------------------------------------------------------------- */

static void test_backup_creates_dir_and_copies(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");
    g_assert_false(saves_backup_exists());

    GError *error = NULL;
    g_assert_true(saves_backup_current(&error));
    g_assert_no_error(error);

    g_assert_true(tu_is_dir(config_backup_dir()));
    assert_file_contents(config_backup_dir(), SL2, "live");
    assert_file_contents(config_backup_dir(), BAK, "live");
    g_assert_true(saves_backup_exists());
}

static void test_backup_overwrites_previous(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "first");
    g_assert_true(saves_backup_current(NULL));

    put_live_save(fx, "second");
    g_assert_true(saves_backup_current(NULL));

    assert_file_contents(config_backup_dir(), SL2, "second");
}

static void test_backup_without_save_files_fails(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    GError *error = NULL;
    g_assert_false(saves_backup_current(&error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);

    g_assert_false(saves_backup_exists());
}

/* The backup is only considered present when a real .sl2 is there. */
static void test_backup_exists_ignores_bak_only(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *bak = g_build_filename(config_backup_dir(), BAK, NULL);
    tu_write(bak, "old");

    g_assert_false(saves_backup_exists());
    g_free(bak);
}

/* ---- delete ------------------------------------------------------------- */

/* The main save is the one the player marked as worth keeping, so losing it to
 * a stray Delete is the one outcome the manager must make impossible. */
static void test_delete_refuses_the_main_save(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");
    g_assert_true(saves_create_main("Main save", NULL));
    char *slot = only_slot();

    GError *error = NULL;
    g_assert_false(saves_delete(slot, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
    g_clear_error(&error);

    /* Files, registration and the pin all survive. */
    char *slot_dir = g_build_filename(config_saves_dir(), slot, NULL);
    assert_file_contents(slot_dir, SL2, "live");
    g_assert_true(config_has_slot(slot));
    g_assert_cmpstr(config_main_slot(), ==, slot);

    g_free(slot_dir);
    g_free(slot);
}

/* The refusal is not over-broad: the other saves stay deletable. */
static void test_delete_allows_other_saves_while_main_is_set(Fix *fx,
                                                             gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");
    g_assert_true(saves_create_main("Main save", NULL));
    char *main_slot = g_strdup(config_main_slot());

    g_assert_true(saves_create("Before Radahn", NULL));

    char **dirs = config_slot_dirs();
    const char *other = g_strcmp0(dirs[0], main_slot) == 0 ? dirs[1] : dirs[0];

    GError *error = NULL;
    g_assert_true(saves_delete(other, &error));
    g_assert_no_error(error);

    g_assert_true(config_has_slot(main_slot));
    g_assert_cmpstr(config_main_slot(), ==, main_slot);

    g_strfreev(dirs);
    g_free(main_slot);
}

/* Unpinning is the way out: once the pin has moved, the former main save is an
 * ordinary save again. */
static void test_delete_allows_a_former_main_save(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");
    g_assert_true(saves_create_main("Main save", NULL));
    char *slot = only_slot();

    config_set_main_slot(NULL);

    g_assert_true(saves_delete(slot, NULL));
    g_assert_false(config_has_slot(slot));

    g_free(slot);
}

static void test_delete_removes_dir_and_entry(Fix *fx, gconstpointer d)
{
    (void)d;

    put_live_save(fx, "live");
    g_assert_true(saves_create("x", NULL));
    char *slot = only_slot();
    char *slot_dir = g_build_filename(config_saves_dir(), slot, NULL);

    GError *error = NULL;
    g_assert_true(saves_delete(slot, &error));
    g_assert_no_error(error);

    g_assert_false(tu_exists(slot_dir));
    g_assert_false(config_has_slot(slot));

    /* And the removal is on disk, not just in memory. */
    gboolean first_run = TRUE;
    g_assert_true(config_init(&first_run, NULL));
    g_assert_false(config_has_slot(slot));

    g_free(slot_dir);
    g_free(slot);
}

/* The directory is gone but the config entry must survive a failed delete,
 * otherwise the slot would silently disappear from the list. */
static void test_delete_missing_dir_keeps_entry(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    config_add_slot("save_20261114_140233", "orphan");

    GError *error = NULL;
    g_assert_false(saves_delete("save_20261114_140233", &error));
    g_assert_nonnull(error);
    g_clear_error(&error);

    g_assert_true(config_has_slot("save_20261114_140233"));
}

static void test_delete_removes_non_save_files_too(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *slot_dir = g_build_filename(config_saves_dir(), "save_mixed", NULL);
    char *stray = g_build_filename(slot_dir, "notes.txt", NULL);
    tu_write(stray, "stray");
    config_add_slot("save_mixed", "mixed");

    g_assert_true(saves_delete("save_mixed", NULL));
    g_assert_false(tu_exists(slot_dir));

    g_free(stray);
    g_free(slot_dir);
}

/* ---- queries ------------------------------------------------------------ */

static void test_slot_exists(Fix *fx, gconstpointer d)
{
    (void)d;

    g_assert_false(saves_slot_exists("save_20261114_140233"));

    put_live_save(fx, "live");
    g_assert_true(saves_create("x", NULL));
    char *slot = only_slot();
    g_assert_true(saves_slot_exists(slot));

    g_assert_true(saves_delete(slot, NULL));
    g_assert_false(saves_slot_exists(slot));

    g_free(slot);
}

static void test_dir_has_save_files(Fix *fx, gconstpointer d)
{
    (void)d;

    char *missing = tu_path("nowhere", NULL);
    g_assert_false(saves_dir_has_save_files(missing));

    g_assert_false(saves_dir_has_save_files(fx->game_dir));

    char *other = g_build_filename(fx->game_dir, "notes.txt", NULL);
    tu_write(other, "x");
    g_assert_false(saves_dir_has_save_files(fx->game_dir));

    put_live_save(fx, "live");
    g_assert_true(saves_dir_has_save_files(fx->game_dir));

    g_free(other);
    g_free(missing);
}

static void test_count_in(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *missing = tu_path("nowhere", NULL);
    g_assert_cmpint(saves_count_in(missing), ==, 0);

    char *root = tu_path("counted", NULL);
    tu_mkdir_p(root);
    g_assert_cmpint(saves_count_in(root), ==, 0);

    for (int i = 0; i < 3; i++) {
        char *name = g_strdup_printf("save_slot%d", i);
        char *path = g_build_filename(root, name, NULL);
        tu_mkdir_p(path);
        config_add_slot(name, "x");
        g_free(path);
        g_free(name);
    }
    /* Loose files are not slots. */
    char *loose = g_build_filename(root, "stray.txt", NULL);
    tu_write(loose, "x");

    g_assert_cmpint(saves_count_in(root), ==, 3);

    g_free(loose);
    g_free(root);
    g_free(missing);
}

/* The count drives the "move N existing saves?" prompt, so a folder must not be
 * counted as a save: what has to move is the saves inside it. */
static void test_count_in_counts_saves_not_folders(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *root = tu_path("counted", NULL);
    char *folder = g_build_filename(root, "Runs", NULL);
    tu_mkdir_p(folder);

    /* The folder on its own counts for nothing. */
    g_assert_cmpint(saves_count_in(root), ==, 0);

    char *nested = g_build_filename(folder, "save_nested", NULL);
    tu_mkdir_p(nested);
    config_add_slot("save_nested", "x");

    char *at_root = g_build_filename(root, "save_root", NULL);
    tu_mkdir_p(at_root);
    config_add_slot("save_root", "x");

    g_assert_cmpint(saves_count_in(root), ==, 2);

    g_free(at_root);
    g_free(nested);
    g_free(folder);
    g_free(root);
}

/* ---- folders ------------------------------------------------------------ */

/* Registers a slot and writes its save file, at the root of the saves dir or
 * inside folder. */
static void put_slot(const char *dir, const char *folder)
{
    char *path = folder != NULL
                     ? g_build_filename(config_saves_dir(), folder, dir, SL2,
                                        NULL)
                     : g_build_filename(config_saves_dir(), dir, SL2, NULL);

    tu_write(path, dir);
    config_add_slot(dir, dir);

    g_free(path);
}

static gboolean slot_is_in(const char *dir, const char *folder)
{
    char *got = saves_slot_folder(dir);
    gboolean same = g_strcmp0(got, folder) == 0;
    g_free(got);

    return same;
}

/* The name becomes a directory name, so anything that would escape the saves
 * dir, hide the folder or be mistaken for a save has to be refused. */
static void test_folder_name_valid(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_name_valid("NG+ runs"));
    g_assert_true(saves_folder_name_valid("Boss attempts"));
    /* A folder name is a value in the list view, not a key, so punctuation
     * that would break an INI key is still fine here. */
    g_assert_true(saves_folder_name_valid("a=b;c[d]"));

    g_assert_false(saves_folder_name_valid(NULL));
    g_assert_false(saves_folder_name_valid(""));
    g_assert_false(saves_folder_name_valid("."));
    g_assert_false(saves_folder_name_valid(".."));
    g_assert_false(saves_folder_name_valid(".hidden"));
    g_assert_false(saves_folder_name_valid("up/down"));
    g_assert_false(saves_folder_name_valid("../escape"));
    /* Slot directories own this prefix. */
    g_assert_false(saves_folder_name_valid("save_20261114_140233"));
}

static void test_folder_create(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_false(saves_folder_exists("Runs"));
    g_assert_true(saves_folder_create("Runs", NULL));
    g_assert_true(saves_folder_exists("Runs"));

    char *path = g_build_filename(config_saves_dir(), "Runs", NULL);
    g_assert_true(tu_is_dir(path));
    g_free(path);
}

static void test_folder_create_rejects_duplicate(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));

    GError *error = NULL;
    g_assert_false(saves_folder_create("Runs", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS);
    g_clear_error(&error);
}

static void test_folder_create_rejects_invalid_name(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    GError *error = NULL;
    g_assert_false(saves_folder_create("../escape", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME);
    g_clear_error(&error);

    /* Nothing was created under another name either. */
    char **folders = saves_folders();
    g_assert_null(folders[0]);
    g_strfreev(folders);
}

/* The list view draws one row per folder, so a save must never produce one --
 * including a save whose config entry has gone missing, which is still a save
 * sitting on disk and not an empty folder. */
static void test_folders_lists_folders_only(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    g_assert_true(saves_folder_create("Attempts", NULL));
    put_slot("save_20261114_140233", NULL);

    /* A slot directory with no config entry. */
    char *orphan = g_build_filename(config_saves_dir(), "save_orphan", SL2,
                                    NULL);
    tu_write(orphan, "x");
    g_free(orphan);

    char **folders = saves_folders();
    g_assert_cmpstr(folders[0], ==, "Attempts");
    g_assert_cmpstr(folders[1], ==, "Runs");
    g_assert_null(folders[2]);
    g_strfreev(folders);
}

static void test_folder_count(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    g_assert_cmpint(saves_folder_count("Runs"), ==, 0);

    put_slot("save_a", "Runs");
    put_slot("save_b", "Runs");
    put_slot("save_c", NULL);

    g_assert_cmpint(saves_folder_count("Runs"), ==, 2);
    /* Asking about something that is not a folder is not a crash. */
    g_assert_cmpint(saves_folder_count("nope"), ==, 0);
    g_assert_cmpint(saves_folder_count(NULL), ==, 0);
}

static void test_slot_folder_reports_where_a_save_is(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    put_slot("save_a", "Runs");
    put_slot("save_b", NULL);

    g_assert_true(slot_is_in("save_a", "Runs"));
    g_assert_true(slot_is_in("save_b", NULL));
    /* A save that is not on disk is nowhere, not at the root. */
    g_assert_true(slot_is_in("save_gone", NULL));
    g_assert_false(saves_slot_exists("save_gone"));
}

/* Dragging a save into a folder and back out is the only way saves are
 * organised, so it has to move the files and nothing else. */
static void test_slot_move_in_and_out(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    put_slot("save_a", NULL);

    g_assert_true(saves_slot_move("save_a", "Runs", NULL));
    g_assert_true(slot_is_in("save_a", "Runs"));
    g_assert_true(saves_slot_exists("save_a"));

    char *moved = g_build_filename(config_saves_dir(), "Runs", "save_a", SL2,
                                   NULL);
    char *gone = g_build_filename(config_saves_dir(), "save_a", NULL);
    g_assert_true(tu_exists(moved));
    g_assert_false(tu_exists(gone));

    /* The save file itself travelled untouched. */
    char *contents = tu_read(moved);
    g_assert_cmpstr(contents, ==, "save_a");
    g_free(contents);

    /* And back out again. */
    g_assert_true(saves_slot_move("save_a", NULL, NULL));
    g_assert_true(slot_is_in("save_a", NULL));
    g_assert_true(tu_exists(gone));
    g_assert_false(tu_exists(moved));

    /* The label is untouched by a move: it lives in the config. */
    char *label = config_slot_label("save_a");
    g_assert_cmpstr(label, ==, "save_a");
    g_free(label);

    g_free(gone);
    g_free(moved);
}

static void test_slot_move_to_same_place_is_a_noop(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    put_slot("save_a", "Runs");

    g_assert_true(saves_slot_move("save_a", "Runs", NULL));
    g_assert_true(slot_is_in("save_a", "Runs"));

    put_slot("save_b", NULL);
    g_assert_true(saves_slot_move("save_b", NULL, NULL));
    g_assert_true(slot_is_in("save_b", NULL));
    g_assert_true(saves_slot_exists("save_b"));
}

static void test_slot_move_rejects_unknown_targets(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    put_slot("save_a", NULL);

    GError *error = NULL;
    g_assert_false(saves_slot_move("save_a", "Nowhere", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);
    /* The save stayed where it was. */
    g_assert_true(slot_is_in("save_a", NULL));

    g_assert_false(saves_slot_move("save_gone", NULL, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);
}

/* The whole point of folders is that a save keeps working inside one. Every
 * operation resolves the slot through the same lookup, so this is the test that
 * catches a path built from the saves root alone. */
static void test_slot_operations_work_inside_a_folder(Fix *fx, gconstpointer d)
{
    (void)d;

    g_assert_true(saves_folder_create("Runs", NULL));
    put_live_save(fx, "live");
    g_assert_true(saves_create("nested", NULL));

    char *slot = only_slot();
    g_assert_true(saves_slot_move(slot, "Runs", NULL));
    g_assert_true(saves_slot_exists(slot));

    /* Overwrite reaches it. */
    put_live_save(fx, "second");
    g_assert_true(saves_overwrite(slot, NULL));

    char *nested = g_build_filename(config_saves_dir(), "Runs", slot, SL2, NULL);
    char *contents = tu_read(nested);
    g_assert_cmpstr(contents, ==, "second");
    g_free(contents);

    /* Load reaches it. */
    put_live_save(fx, "third");
    g_assert_true(saves_load(slot, NULL));

    char *live = g_build_filename(fx->game_dir, SL2, NULL);
    contents = tu_read(live);
    g_assert_cmpstr(contents, ==, "second");
    g_free(contents);

    /* Delete reaches it, and leaves the folder standing. */
    g_assert_true(saves_delete(slot, NULL));
    g_assert_false(tu_exists(nested));
    g_assert_false(config_has_slot(slot));
    g_assert_true(saves_folder_exists("Runs"));

    g_free(live);
    g_free(nested);
    g_free(slot);
}

static void test_folder_rename(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    put_slot("save_a", "Runs");

    g_assert_true(saves_folder_rename("Runs", "NG+ runs", NULL));

    g_assert_false(saves_folder_exists("Runs"));
    g_assert_true(saves_folder_exists("NG+ runs"));
    /* The save went with it and is still registered under its own name. */
    g_assert_true(slot_is_in("save_a", "NG+ runs"));
    g_assert_true(config_has_slot("save_a"));
}

static void test_folder_rename_rejects_bad_targets(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    g_assert_true(saves_folder_create("Attempts", NULL));

    GError *error = NULL;
    g_assert_false(saves_folder_rename("Runs", "Attempts", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS);
    g_clear_error(&error);

    g_assert_false(saves_folder_rename("Runs", "../escape", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME);
    g_clear_error(&error);

    g_assert_false(saves_folder_rename("Nowhere", "Runs", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);

    /* Both folders are still there, under their own names. */
    g_assert_true(saves_folder_exists("Runs"));
    g_assert_true(saves_folder_exists("Attempts"));
}

static void test_folder_delete_empty(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    g_assert_true(saves_folder_delete("Runs", TRUE, NULL));
    g_assert_false(saves_folder_exists("Runs"));
}

/* Keeping the saves is the answer that must never lose a file: the folder goes,
 * the saves come back to the root and stay listed. */
static void test_folder_delete_keeping_saves(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    put_slot("save_a", "Runs");
    put_slot("save_b", "Runs");

    g_assert_true(saves_folder_delete("Runs", TRUE, NULL));

    g_assert_false(saves_folder_exists("Runs"));
    g_assert_true(slot_is_in("save_a", NULL));
    g_assert_true(slot_is_in("save_b", NULL));
    g_assert_true(config_has_slot("save_a"));
    g_assert_true(config_has_slot("save_b"));

    char *kept = g_build_filename(config_saves_dir(), "save_a", SL2, NULL);
    char *contents = tu_read(kept);
    g_assert_cmpstr(contents, ==, "save_a");
    g_free(contents);
    g_free(kept);
}

static void test_folder_delete_removing_saves(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    put_slot("save_a", "Runs");
    put_slot("save_b", NULL);
    g_assert_true(config_commit(NULL));

    g_assert_true(saves_folder_delete("Runs", FALSE, NULL));

    g_assert_false(saves_folder_exists("Runs"));
    /* The save inside is gone from disk and from the registry. */
    g_assert_false(saves_slot_exists("save_a"));
    g_assert_false(config_has_slot("save_a"));
    /* The one outside was not touched. */
    g_assert_true(saves_slot_exists("save_b"));
    g_assert_true(config_has_slot("save_b"));
}

/* saves_delete refuses to remove the main save; deleting the folder around it
 * must not be a way round that, and must refuse before anything is removed. */
static void test_folder_delete_refuses_to_remove_the_main_save(Fix *fx,
                                                               gconstpointer d)
{
    (void)d;
    (void)fx;

    g_assert_true(saves_folder_create("Runs", NULL));
    put_slot("save_a", "Runs");
    put_slot("save_b", "Runs");
    config_set_main_slot("save_b");

    GError *error = NULL;
    g_assert_false(saves_folder_delete("Runs", FALSE, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
    g_clear_error(&error);

    /* Not even the save it was allowed to delete was touched. */
    g_assert_true(saves_folder_exists("Runs"));
    g_assert_true(saves_slot_exists("save_a"));
    g_assert_true(saves_slot_exists("save_b"));

    /* Keeping them is still allowed: nothing is lost that way. */
    g_assert_true(saves_folder_delete("Runs", TRUE, NULL));
    g_assert_true(slot_is_in("save_b", NULL));
    g_assert_cmpstr(config_main_slot(), ==, "save_b");
}

/* ---- move_all ----------------------------------------------------------- */

static void test_move_all_moves_slots(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *from = tu_path("from", NULL);
    char *to = tu_path("to", NULL);
    char *slot_a = g_build_filename(from, "save_a", NULL);
    char *slot_b = g_build_filename(from, "save_b", NULL);
    char *file_a = g_build_filename(slot_a, SL2, NULL);
    char *file_b = g_build_filename(slot_b, SL2, NULL);
    tu_write(file_a, "a");
    tu_write(file_b, "b");

    GError *error = NULL;
    g_assert_true(saves_move_all(from, to, &error));
    g_assert_no_error(error);

    char *moved_a = g_build_filename(to, "save_a", NULL);
    char *moved_b = g_build_filename(to, "save_b", NULL);
    assert_file_contents(moved_a, SL2, "a");
    assert_file_contents(moved_b, SL2, "b");

    /* The originals are gone, including the now-empty slot directories. */
    g_assert_false(tu_exists(slot_a));
    g_assert_false(tu_exists(slot_b));

    g_free(moved_a);
    g_free(moved_b);
    g_free(file_a);
    g_free(file_b);
    g_free(slot_a);
    g_free(slot_b);
    g_free(from);
    g_free(to);
}

/* Moving from a directory that was never created is a no-op, not an error:
 * the data dir can be changed before any save has been taken. */
/* Changing the manager's data directory moves everything to the new location,
 * file by file so it works across filesystems. A folder holds directories
 * rather than files, so without the extra level its saves would be left behind
 * while the move still reported success. */
static void test_move_all_moves_folders(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *from = tu_path("from", NULL);
    char *to = tu_path("to", NULL);

    char *nested = g_build_filename(from, "Runs", "save_a", SL2, NULL);
    char *at_root = g_build_filename(from, "save_b", SL2, NULL);
    tu_write(nested, "a");
    tu_write(at_root, "b");
    config_add_slot("save_a", "a");
    config_add_slot("save_b", "b");

    GError *error = NULL;
    g_assert_true(saves_move_all(from, to, &error));
    g_assert_no_error(error);

    char *moved_nested = g_build_filename(to, "Runs", "save_a", NULL);
    char *moved_root = g_build_filename(to, "save_b", NULL);
    assert_file_contents(moved_nested, SL2, "a");
    assert_file_contents(moved_root, SL2, "b");

    /* The folder was recreated at the destination and removed at the source. */
    char *old_folder = g_build_filename(from, "Runs", NULL);
    g_assert_false(tu_exists(old_folder));

    g_free(old_folder);
    g_free(moved_nested);
    g_free(moved_root);
    g_free(nested);
    g_free(at_root);
    g_free(from);
    g_free(to);
}

static void test_move_all_missing_source_is_ok(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *from = tu_path("nowhere", NULL);
    char *to = tu_path("to", NULL);

    GError *error = NULL;
    g_assert_true(saves_move_all(from, to, &error));
    g_assert_no_error(error);
    g_assert_false(tu_exists(to));

    g_free(from);
    g_free(to);
}

static void test_move_all_empty_source_is_ok(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *from = tu_path("from", NULL);
    char *to = tu_path("to", NULL);
    tu_mkdir_p(from);

    g_assert_true(saves_move_all(from, to, NULL));
    g_assert_false(tu_exists(to));

    g_free(from);
    g_free(to);
}

static void test_move_all_ignores_loose_files(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *from = tu_path("from", NULL);
    char *to = tu_path("to", NULL);
    char *loose = g_build_filename(from, "stray.txt", NULL);
    tu_write(loose, "x");

    g_assert_true(saves_move_all(from, to, NULL));
    g_assert_true(tu_exists(loose));

    g_free(loose);
    g_free(from);
    g_free(to);
}

static void test_move_all_overwrites_destination(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *from = tu_path("from", NULL);
    char *to = tu_path("to", NULL);
    char *src = g_build_filename(from, "save_a", SL2, NULL);
    char *dst = g_build_filename(to, "save_a", SL2, NULL);
    tu_write(src, "new");
    tu_write(dst, "stale");

    g_assert_true(saves_move_all(from, to, NULL));

    char *moved = g_build_filename(to, "save_a", NULL);
    assert_file_contents(moved, SL2, "new");

    g_free(moved);
    g_free(src);
    g_free(dst);
    g_free(from);
    g_free(to);
}

static void test_move_all_blocked_destination_fails(Fix *fx, gconstpointer d)
{
    (void)d;
    (void)fx;

    char *from = tu_path("from", NULL);
    char *to = tu_path("to", NULL);
    char *src = g_build_filename(from, "save_a", SL2, NULL);
    tu_write(src, "a");
    /* A regular file where the destination saves dir must go. */
    tu_write(to, "not a directory");

    GError *error = NULL;
    g_assert_false(saves_move_all(from, to, &error));
    g_assert_error(error, G_FILE_ERROR, G_FILE_ERROR_NOTDIR);
    g_clear_error(&error);

    /* The source is untouched, so nothing was lost. */
    g_assert_true(tu_exists(src));

    g_free(src);
    g_free(from);
    g_free(to);
}

int main(int argc, char **argv)
{
    tu_sandbox_init();
    g_test_init(&argc, &argv, NULL);

#define ADD(path, fn) g_test_add(path, Fix, NULL, setup, fn, teardown)
    ADD("/saves/create/copies", test_create_copies_save_pair);
    ADD("/saves/create/timestamp", test_create_names_slot_with_timestamp);
    ADD("/saves/create/ignores-others", test_create_ignores_other_files);
    ADD("/saves/create/collision", test_create_avoids_name_collision);
    ADD("/saves/create/persists", test_create_persists_to_disk);
    ADD("/saves/create/no-saves", test_create_without_save_files_fails);
    ADD("/saves/create/bak-only", test_create_with_only_bak_succeeds);
    ADD("/saves/create/missing-game-dir", test_create_with_missing_game_dir_fails);
    ADD("/saves/create/blocked-saves-dir",
        test_create_with_unwritable_saves_dir_fails);

    ADD("/saves/main/create-pins", test_create_main_pins_the_new_slot);
    ADD("/saves/main/overwrite-in-place", test_overwrite_replaces_files_in_place);
    ADD("/saves/main/overwrite-keeps-label", test_overwrite_keeps_the_label);
    ADD("/saves/main/overwrite-missing", test_overwrite_missing_slot_fails);
    ADD("/saves/main/overwrite-no-live-save",
        test_overwrite_without_live_save_fails);

    ADD("/saves/load/overwrites", test_load_overwrites_live_save);
    ADD("/saves/load/keeps-others", test_load_leaves_other_files_alone);
    ADD("/saves/load/missing-slot", test_load_missing_slot_fails);
    ADD("/saves/load/empty-slot", test_load_empty_slot_fails);

    ADD("/saves/backup/creates", test_backup_creates_dir_and_copies);
    ADD("/saves/backup/overwrites", test_backup_overwrites_previous);
    ADD("/saves/backup/no-saves", test_backup_without_save_files_fails);
    ADD("/saves/backup/exists-bak-only", test_backup_exists_ignores_bak_only);

    ADD("/saves/delete/refuses-main", test_delete_refuses_the_main_save);
    ADD("/saves/delete/allows-others",
        test_delete_allows_other_saves_while_main_is_set);
    ADD("/saves/delete/allows-former-main", test_delete_allows_a_former_main_save);
    ADD("/saves/delete/removes", test_delete_removes_dir_and_entry);
    ADD("/saves/delete/missing-dir", test_delete_missing_dir_keeps_entry);
    ADD("/saves/delete/non-save-files", test_delete_removes_non_save_files_too);

    ADD("/saves/query/slot-exists", test_slot_exists);
    ADD("/saves/query/has-save-files", test_dir_has_save_files);
    ADD("/saves/query/count", test_count_in);
    ADD("/saves/query/count-skips-folders",
        test_count_in_counts_saves_not_folders);

    ADD("/saves/folder/name-valid", test_folder_name_valid);
    ADD("/saves/folder/create", test_folder_create);
    ADD("/saves/folder/create-duplicate", test_folder_create_rejects_duplicate);
    ADD("/saves/folder/create-invalid",
        test_folder_create_rejects_invalid_name);
    ADD("/saves/folder/list", test_folders_lists_folders_only);
    ADD("/saves/folder/count", test_folder_count);
    ADD("/saves/folder/slot-folder",
        test_slot_folder_reports_where_a_save_is);
    ADD("/saves/folder/move-in-out", test_slot_move_in_and_out);
    ADD("/saves/folder/move-noop", test_slot_move_to_same_place_is_a_noop);
    ADD("/saves/folder/move-unknown", test_slot_move_rejects_unknown_targets);
    ADD("/saves/folder/slot-operations",
        test_slot_operations_work_inside_a_folder);
    ADD("/saves/folder/rename", test_folder_rename);
    ADD("/saves/folder/rename-rejects", test_folder_rename_rejects_bad_targets);
    ADD("/saves/folder/delete-empty", test_folder_delete_empty);
    ADD("/saves/folder/delete-keeping", test_folder_delete_keeping_saves);
    ADD("/saves/folder/delete-removing", test_folder_delete_removing_saves);
    ADD("/saves/folder/delete-refuses-main",
        test_folder_delete_refuses_to_remove_the_main_save);

    ADD("/saves/move/moves", test_move_all_moves_slots);
    ADD("/saves/move/folders", test_move_all_moves_folders);
    ADD("/saves/move/missing-source", test_move_all_missing_source_is_ok);
    ADD("/saves/move/empty-source", test_move_all_empty_source_is_ok);
    ADD("/saves/move/loose-files", test_move_all_ignores_loose_files);
    ADD("/saves/move/overwrites", test_move_all_overwrites_destination);
    ADD("/saves/move/blocked-destination", test_move_all_blocked_destination_fails);
#undef ADD

    int status = g_test_run();
    tu_sandbox_cleanup();

    return status;
}

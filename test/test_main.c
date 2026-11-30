/* Unit tests for the non-UI logic in main.c.
 *
 * Everything in main.c is static, so the translation unit is included here
 * rather than linked: that is the only way to reach format_slot_timestamp
 * without exporting it. main() is renamed out of the way; nothing in main.c
 * runs, and no GTK call is made. The widget callbacks around it need a
 * display and are not unit tested. */

#include <gtk/gtk.h>

#define main ersm_main_unused
#include "../src/main.c"
#undef main

static void assert_timestamp(const char *dir, const char *expected)
{
    char *got = format_slot_timestamp(dir);
    g_assert_cmpstr(got, ==, expected);
    g_free(got);
}

static void test_format_timestamp(void)
{
    assert_timestamp("save_20261114_140233", "2026-11-14 14:02:33");
}

/* Single-digit fields are zero-padded on the way in and on the way out. */
static void test_format_timestamp_padding(void)
{
    assert_timestamp("save_20260102_030405", "2026-01-02 03:04:05");
    assert_timestamp("save_20261231_235959", "2026-12-31 23:59:59");
}

/* Collision-suffixed names still display the timestamp they were taken at. */
static void test_format_timestamp_with_suffix(void)
{
    assert_timestamp("save_20261114_140233_1", "2026-11-14 14:02:33");
}

/* Anything that is not a slot name must fall back to no timestamp, which is
 * what makes the UI show the raw directory name instead of a wrong date. */
static void test_format_timestamp_rejects_other_names(void)
{
    assert_timestamp("", NULL);
    assert_timestamp("save_", NULL);
    assert_timestamp("save_2026", NULL);
    assert_timestamp("save_20261114", NULL);
    assert_timestamp("save_20261114_", NULL);
    assert_timestamp("backup_20261114_140233", NULL);
    assert_timestamp("my save", NULL);
}

/* The separator is part of the format: without it the fields do not line up. */
static void test_format_timestamp_requires_separator(void)
{
    assert_timestamp("save_20261114140233", NULL);
}

/*
** sort order
**
** compare_slots reads the order from the config, which here is only touched
** through its setters: no config file and no sandbox are involved.
*/

static int compare(const char *dir_a, const char *label_a,
                   const char *dir_b, const char *label_b)
{
    /* The folder plays no part in the order: saves are compared within one
     * group at a time. */
    Slot a = { (char *)dir_a, (char *)label_a, NULL };
    Slot b = { (char *)dir_b, (char *)label_b, NULL };
    const Slot *pa = &a;
    const Slot *pb = &b;

    return compare_slots(&pa, &pb);
}

static void set_order(const char *key, gboolean desc)
{
    config_set_sort_by(key);
    config_set_sort_desc(desc);
}

/* Slot names are timestamps, so comparing them is the date order. */
static void test_sort_by_date(void)
{
    set_order("date", FALSE);
    g_assert_cmpint(compare("save_20250101_000000", "z",
                            "save_20261114_140233", "a"), <, 0);

    set_order("date", TRUE);
    g_assert_cmpint(compare("save_20250101_000000", "z",
                            "save_20261114_140233", "a"), >, 0);
}

static void test_sort_by_name(void)
{
    set_order("name", FALSE);
    g_assert_cmpint(compare("save_20261114_140233", "Altus",
                            "save_20250101_000000", "Caelid"), <, 0);

    set_order("name", TRUE);
    g_assert_cmpint(compare("save_20261114_140233", "Altus",
                            "save_20250101_000000", "Caelid"), >, 0);
}

/* Names are typed by hand, so "ng+" and "NG+" must sort together rather than
 * splitting into two blocks by case. */
static void test_sort_by_name_ignores_case(void)
{
    set_order("name", FALSE);
    g_assert_cmpint(compare("save_a", "altus", "save_b", "Caelid"), <, 0);
    g_assert_cmpint(compare("save_a", "ALTUS", "save_b", "caelid"), <, 0);
}

/* Names are not unique. Without the tie-break on the directory, two saves
 * sharing a name would have no defined order and the list would reshuffle
 * between refreshes. */
static void test_sort_by_name_breaks_ties_on_dir(void)
{
    set_order("name", FALSE);
    g_assert_cmpint(compare("save_20250101_000000", "Same",
                            "save_20261114_140233", "Same"), <, 0);

    set_order("name", TRUE);
    g_assert_cmpint(compare("save_20250101_000000", "Same",
                            "save_20261114_140233", "Same"), >, 0);
}

/* A missing label must not take the comparator down: config_slot_label returns
 * NULL for a slot that is not registered. */
static void test_sort_by_name_handles_missing_label(void)
{
    set_order("name", FALSE);
    g_assert_cmpint(compare("save_a", NULL, "save_b", "Altus"), <, 0);
}

/*
** folder order
**
** Folders are drawn above the saves that are in no folder, and sort among
** themselves by name whichever key the sort bar is on, because a folder has no
** date of its own.
*/

static int compare_folder_names(const char *a, const char *b)
{
    const char *pa = a;
    const char *pb = b;

    return compare_folders(&pa, &pb);
}

static void test_folders_sort_by_name(void)
{
    set_order("date", FALSE);
    g_assert_cmpint(compare_folder_names("Attempts", "Runs"), <, 0);
    g_assert_cmpint(compare_folder_names("Runs", "Attempts"), >, 0);

    set_order("name", FALSE);
    g_assert_cmpint(compare_folder_names("Attempts", "Runs"), <, 0);
}

/* One toggle has to reverse the whole list, folders included, or the list reads
 * as two halves running in opposite directions. */
static void test_folders_follow_the_sort_direction(void)
{
    set_order("date", TRUE);
    g_assert_cmpint(compare_folder_names("Attempts", "Runs"), >, 0);

    set_order("name", TRUE);
    g_assert_cmpint(compare_folder_names("Attempts", "Runs"), >, 0);
}

/* Folder names are typed by hand, so "ng+" and "NG+" must not split into two
 * blocks by case, exactly as save names do not. */
static void test_folders_sort_ignores_case(void)
{
    set_order("name", FALSE);
    g_assert_cmpint(compare_folder_names("attempts", "Runs"), <, 0);
    g_assert_cmpint(compare_folder_names("ATTEMPTS", "runs"), <, 0);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/main/timestamp/format", test_format_timestamp);
    g_test_add_func("/main/timestamp/padding", test_format_timestamp_padding);
    g_test_add_func("/main/timestamp/suffix", test_format_timestamp_with_suffix);
    g_test_add_func("/main/timestamp/rejects",
                    test_format_timestamp_rejects_other_names);
    g_test_add_func("/main/timestamp/separator",
                    test_format_timestamp_requires_separator);

    g_test_add_func("/main/sort/date", test_sort_by_date);
    g_test_add_func("/main/sort/name", test_sort_by_name);
    g_test_add_func("/main/sort/name-case", test_sort_by_name_ignores_case);
    g_test_add_func("/main/sort/name-tie", test_sort_by_name_breaks_ties_on_dir);
    g_test_add_func("/main/sort/name-missing-label",
                    test_sort_by_name_handles_missing_label);

    g_test_add_func("/main/folders/by-name", test_folders_sort_by_name);
    g_test_add_func("/main/folders/direction",
                    test_folders_follow_the_sort_direction);
    g_test_add_func("/main/folders/case", test_folders_sort_ignores_case);

    return g_test_run();
}

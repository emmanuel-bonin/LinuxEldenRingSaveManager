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

    return g_test_run();
}

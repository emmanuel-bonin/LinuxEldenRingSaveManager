/* Unit tests for game.c.
 *
 * game.c reads a /proc tree, so the tests build fake ones in the sandbox and
 * pass them to game_is_running_in. Nothing here looks at the real /proc: the
 * result would depend on whether the machine running the tests happens to have
 * Elden Ring open. */

#include "test_util.h"

#include "game.h"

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

/* <sandbox>/proc/<pid>/comm, as the kernel writes it: the name and a newline. */
static void put_process(const char *pid, const char *comm)
{
    char *path = tu_path("proc", pid, "comm", NULL);
    char *contents = g_strconcat(comm, "\n", NULL);

    tu_write(path, contents);

    g_free(contents);
    g_free(path);
}

static gboolean running(void)
{
    char *proc = tu_path("proc", NULL);
    gboolean found = game_is_running_in(proc);
    g_free(proc);

    return found;
}

/* A missing or empty /proc must read as "not running" rather than failing:
 * the answer only ever greys a button out, and guessing "running" would block
 * Load for no reason. */
static void test_missing_proc(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    g_assert_false(game_is_running_in("/nowhere/at/all"));
    g_assert_false(running());
}

static void test_detects_the_game(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    put_process("1", "systemd");
    put_process("4242", "eldenring.exe");

    g_assert_true(running());
}

static void test_ignores_other_processes(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    put_process("1", "systemd");
    put_process("1234", "steam");
    put_process("1235", "wineserver");
    put_process("1236", "ersm");

    g_assert_false(running());
}

/* comm is capped at 15 characters and a launcher may wrap the name, so the
 * match is on the substring rather than the whole string. */
static void test_matches_name_variants(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    put_process("100", "eldenring.exe");
    g_assert_true(running());

    tu_sandbox_reset();
    put_process("101", "ELDENRING.EXE");
    g_assert_true(running());

    tu_sandbox_reset();
    put_process("102", "eldenring");
    g_assert_true(running());
}

/* /proc is full of entries that are not processes. Opening every one of them
 * would be wasted work, and "self" in particular is a symlink. */
static void test_ignores_non_pid_entries(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    /* Named like the game, but not under a pid: not a running process. */
    put_process("self", "eldenring.exe");
    put_process("sys", "eldenring.exe");
    put_process("12x", "eldenring.exe");

    g_assert_false(running());
}

/* A process that exits between the directory listing and the read leaves a pid
 * with no comm behind. That is ordinary, not a reason to stop scanning. */
static void test_unreadable_comm_is_skipped(gpointer f, gconstpointer d)
{
    (void)f; (void)d;

    char *bare = tu_path("proc", "999", NULL);
    tu_mkdir_p(bare);
    g_free(bare);

    g_assert_false(running());

    put_process("1000", "eldenring.exe");
    g_assert_true(running());
}

int main(int argc, char **argv)
{
    tu_sandbox_init();
    g_test_init(&argc, &argv, NULL);

#define ADD(path, fn) g_test_add(path, void, NULL, setup, fn, teardown)
    ADD("/game/missing-proc", test_missing_proc);
    ADD("/game/detects", test_detects_the_game);
    ADD("/game/ignores-others", test_ignores_other_processes);
    ADD("/game/name-variants", test_matches_name_variants);
    ADD("/game/non-pid-entries", test_ignores_non_pid_entries);
    ADD("/game/unreadable-comm", test_unreadable_comm_is_skipped);
#undef ADD

    int status = g_test_run();
    tu_sandbox_cleanup();

    return status;
}

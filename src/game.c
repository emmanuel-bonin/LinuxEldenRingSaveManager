#include "game.h"

#include <glib/gstdio.h>

#include <string.h>

/* Under Steam/Proton the game runs as eldenring.exe, and Wine puts that name in
 * /proc/<pid>/comm. Matched as a substring rather than compared whole: comm is
 * capped at 15 characters, and a launcher variant should still count.
 *
 * Matching the name is what makes this cheap enough to poll. It is also why it
 * is only ever used to discourage an action, never to allow one. */
#define GAME_PROCESS "eldenring"

static gboolean is_pid(const char *name)
{
    for (const char *c = name; *c != '\0'; c++) {
        if (!g_ascii_isdigit(*c))
            return FALSE;
    }

    return *name != '\0';
}

/* comm of a process, stripped and folded to lower case. NULL when it cannot be
 * read, which is ordinary: processes come and go during the scan. */
static char *read_comm(const char *proc_root, const char *pid)
{
    char *path = g_build_filename(proc_root, pid, "comm", NULL);
    char *contents = NULL;
    gboolean ok = g_file_get_contents(path, &contents, NULL, NULL);
    g_free(path);

    if (!ok)
        return NULL;

    char *name = g_ascii_strdown(g_strstrip(contents), -1);
    g_free(contents);

    return name;
}

gboolean game_is_running_in(const char *proc_root)
{
    GDir *dir = g_dir_open(proc_root, 0, NULL);
    if (dir == NULL)
        return FALSE;

    gboolean found = FALSE;
    const char *name;
    while (!found && (name = g_dir_read_name(dir)) != NULL) {
        /* /proc holds plenty that is not a process: sys, net, self and the
         * rest. Only the numbered entries are worth opening. */
        if (!is_pid(name))
            continue;

        char *comm = read_comm(proc_root, name);
        if (comm != NULL)
            found = strstr(comm, GAME_PROCESS) != NULL;
        g_free(comm);
    }
    g_dir_close(dir);

    return found;
}

gboolean game_is_running(void)
{
    return game_is_running_in("/proc");
}

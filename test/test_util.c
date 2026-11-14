#include "test_util.h"

#include <glib/gstdio.h>

#include <stdarg.h>

static char *sandbox;

const char *tu_sandbox(void)
{
    return sandbox;
}

void tu_sandbox_init(void)
{
    GError *error = NULL;

    sandbox = g_dir_make_tmp("ersm-test-XXXXXX", &error);
    if (sandbox == NULL)
        g_error("Could not create sandbox: %s", error->message);

    g_setenv("HOME", sandbox, TRUE);

    /* If the override did not take effect the suite would read and write the
     * real ~/.elden-ring-save-manager, so refuse to run instead. */
    if (g_strcmp0(g_get_home_dir(), sandbox) != 0)
        g_error("HOME override failed: g_get_home_dir() is %s, expected %s",
                g_get_home_dir(), sandbox);
}

void tu_sandbox_cleanup(void)
{
    tu_rm_rf(sandbox);
    g_free(sandbox);
    sandbox = NULL;
}

void tu_sandbox_reset(void)
{
    GDir *dir = g_dir_open(sandbox, 0, NULL);
    g_assert_nonnull(dir);

    GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL)
        g_ptr_array_add(names, g_strdup(name));
    g_dir_close(dir);

    for (guint i = 0; i < names->len; i++) {
        char *path = g_build_filename(sandbox, names->pdata[i], NULL);
        tu_rm_rf(path);
        g_free(path);
    }
    g_ptr_array_unref(names);
}

char *tu_path(const char *first, ...)
{
    GPtrArray *parts = g_ptr_array_new();
    g_ptr_array_add(parts, sandbox);

    va_list args;
    va_start(args, first);
    for (const char *p = first; p != NULL; p = va_arg(args, const char *))
        g_ptr_array_add(parts, (char *)p);
    va_end(args);
    g_ptr_array_add(parts, NULL);

    char *path = g_build_filenamev((char **)parts->pdata);
    g_ptr_array_unref(parts);

    return path;
}

void tu_rm_rf(const char *path)
{
    GDir *dir = g_dir_open(path, 0, NULL);
    if (dir == NULL) {
        g_unlink(path);
        return;
    }

    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        char *child = g_build_filename(path, name, NULL);
        tu_rm_rf(child);
        g_free(child);
    }
    g_dir_close(dir);

    g_rmdir(path);
}

void tu_mkdir_p(const char *path)
{
    if (g_mkdir_with_parents(path, 0755) != 0)
        g_error("Could not create %s", path);
}

void tu_write(const char *path, const char *contents)
{
    char *parent = g_path_get_dirname(path);
    tu_mkdir_p(parent);
    g_free(parent);

    GError *error = NULL;
    if (!g_file_set_contents(path, contents, -1, &error))
        g_error("Could not write %s: %s", path, error->message);
}

char *tu_read(const char *path)
{
    char *contents = NULL;
    GError *error = NULL;

    if (!g_file_get_contents(path, &contents, NULL, &error))
        g_error("Could not read %s: %s", path, error->message);

    return contents;
}

gboolean tu_exists(const char *path)
{
    return g_file_test(path, G_FILE_TEST_EXISTS);
}

gboolean tu_is_dir(const char *path)
{
    return g_file_test(path, G_FILE_TEST_IS_DIR);
}

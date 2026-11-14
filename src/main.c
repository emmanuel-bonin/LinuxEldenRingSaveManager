#include "config.h"
#include "saves.h"

#include <gtk/gtk.h>

static GtkWindow *window;
static GtkListBox *list;
static GtkWidget *new_button;
static GtkWidget *load_button;
static GtkWidget *delete_button;
static GtkWidget *load_spinner;
static gboolean loading;
static gboolean pending_first_run;

static void refresh_list(void);
static void show_config_dialog(gboolean first_run);

static const char *CSS =
    "row.save-row { padding: 10px 14px; }\n"
    ".save-name { font-weight: bold; font-size: 1.1em; }\n"
    ".save-time { font-size: 0.85em; opacity: 0.6;"
    " font-feature-settings: \"tnum\"; }\n"
    "row:selected .save-time { opacity: 0.8; }\n"
    ".save-empty { opacity: 0.6; font-style: italic; }\n"
    ".field-label { font-weight: bold; }\n"
    ".field-hint { font-size: 0.85em; }\n"
    ".field-hint.dim-label { opacity: 0.6; }\n";

static void load_css(void)
{
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, CSS);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

/*
** dialogs
*/

static void show_message(const char *message, const char *detail)
{
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", message);
    if (detail != NULL)
        gtk_alert_dialog_set_detail(dialog, detail);
    gtk_alert_dialog_show(dialog, window);
    g_object_unref(dialog);
}

static void show_error(const char *message, GError *error)
{
    show_message(message, error != NULL ? error->message : NULL);
}

static void ask(const char *message, const char *detail, const char **choices,
                GAsyncReadyCallback callback, gpointer data)
{
    const char *buttons[4] = { "Cancel", NULL, NULL, NULL };
    gsize n = 1;
    for (gsize i = 0; choices[i] != NULL && n < G_N_ELEMENTS(buttons) - 1; i++)
        buttons[n++] = choices[i];

    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", message);
    gtk_alert_dialog_set_detail(dialog, detail);
    gtk_alert_dialog_set_buttons(dialog, buttons);
    gtk_alert_dialog_set_cancel_button(dialog, 0);
    gtk_alert_dialog_set_default_button(dialog, 0);
    gtk_alert_dialog_set_modal(dialog, TRUE);
    gtk_alert_dialog_choose(dialog, window, NULL, callback, data);
    g_object_unref(dialog);
}

static int ask_choice(GObject *source, GAsyncResult *result)
{
    GError *error = NULL;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result,
                                                &error);
    if (error != NULL) {
        g_clear_error(&error);
        return 0;
    }
    return choice;
}

/*
** list model
*/

static const char *selected_slot(void)
{
    GtkListBoxRow *row = gtk_list_box_get_selected_row(list);
    if (row == NULL)
        return NULL;
    return g_object_get_data(G_OBJECT(row), "slot-dir");
}

/* "save_20261114_140233" -> "2026-11-14 14:02:33"; NULL if it does not match. */
static char *format_slot_timestamp(const char *dir)
{
    int y, mo, d, h, mi, s;
    if (sscanf(dir, "save_%4d%2d%2d_%2d%2d%2d", &y, &mo, &d, &h, &mi, &s) != 6)
        return NULL;
    return g_strdup_printf("%04d-%02d-%02d %02d:%02d:%02d", y, mo, d, h, mi, s);
}

static GtkWidget *create_row(const char *dir, const char *label)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);

    GtkWidget *name = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(name), 0.0);
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(name, "save-name");
    gtk_box_append(GTK_BOX(box), name);

    char *stamp = format_slot_timestamp(dir);
    GtkWidget *subtitle = gtk_label_new(stamp != NULL ? stamp : dir);
    gtk_label_set_xalign(GTK_LABEL(subtitle), 0.0);
    gtk_widget_add_css_class(subtitle, "save-time");
    gtk_box_append(GTK_BOX(box), subtitle);
    g_free(stamp);

    GtkWidget *row = gtk_list_box_row_new();
    gtk_widget_add_css_class(row, "save-row");
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
    g_object_set_data_full(G_OBJECT(row), "slot-dir", g_strdup(dir), g_free);

    return row;
}

static void update_button_state(void)
{
    gboolean has_selection = selected_slot() != NULL;
    gtk_widget_set_sensitive(load_button, has_selection && !loading);
    gtk_widget_set_sensitive(delete_button, has_selection && !loading);
    /* New Save reads the game save folder a running load is writing to. */
    gtk_widget_set_sensitive(new_button, !loading);
}

static void append_placeholder(const char *text)
{
    GtkWidget *empty = gtk_label_new(text);
    gtk_widget_add_css_class(empty, "save-empty");
    gtk_widget_set_margin_top(empty, 24);
    gtk_widget_set_margin_bottom(empty, 24);
    gtk_widget_set_margin_start(empty, 12);
    gtk_widget_set_margin_end(empty, 12);
    gtk_label_set_wrap(GTK_LABEL(empty), TRUE);
    gtk_label_set_justify(GTK_LABEL(empty), GTK_JUSTIFY_CENTER);

    GtkWidget *row = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), empty);
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_list_box_append(list, row);
}

static void refresh_list(void)
{
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(list))) != NULL)
        gtk_list_box_remove(list, child);

    char **slots = config_slot_dirs();
    int shown = 0;
    for (int i = 0; slots[i] != NULL; i++) {
        if (!saves_slot_exists(slots[i]))
            continue;

        char *label = config_slot_label(slots[i]);
        gtk_list_box_append(list, create_row(slots[i], label));
        g_free(label);
        shown++;
    }
    g_strfreev(slots);

    if (shown == 0)
        append_placeholder("No saves yet. Click \"New Save\" to snapshot your "
                           "current game save.");

    update_button_state();
}

/*
** new save
*/

typedef struct {
    GtkWindow *dialog;
    GtkEntry *entry;
} NewSaveDialog;

static void on_new_save_confirm(GtkWidget *source, gpointer data)
{
    (void)source;
    NewSaveDialog *ui = data;

    const char *raw = gtk_editable_get_text(GTK_EDITABLE(ui->entry));
    char *name = g_strstrip(g_strdup(raw));
    if (*name == '\0') {
        g_free(name);
        gtk_widget_grab_focus(GTK_WIDGET(ui->entry));
        return;
    }

    gtk_window_destroy(ui->dialog);

    GError *error = NULL;
    if (!saves_create(name, &error)) {
        show_error("Could not create the save.", error);
        g_clear_error(&error);
    }
    g_free(name);

    refresh_list();
}

static void on_new_save_cancel(GtkWidget *source, gpointer data)
{
    (void)source;
    gtk_window_destroy(((NewSaveDialog *)data)->dialog);
}

static void on_new_save_clicked(GtkWidget *source, gpointer data)
{
    (void)source;
    (void)data;

    if (config_game_save_dir() == NULL) {
        show_message("The Elden Ring save folder is not configured.",
                     "Set it from the menu, under Settings.");
        return;
    }

    NewSaveDialog *ui = g_new0(NewSaveDialog, 1);

    GtkWidget *dialog = gtk_window_new();
    ui->dialog = GTK_WINDOW(dialog);
    gtk_window_set_title(GTK_WINDOW(dialog), "New Save");
    gtk_window_set_transient_for(GTK_WINDOW(dialog), window);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(dialog), FALSE);
    g_object_set_data_full(G_OBJECT(dialog), "ui", ui, g_free);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_window_set_child(GTK_WINDOW(dialog), box);

    GtkWidget *label = gtk_label_new("Name for this save:");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_box_append(GTK_BOX(box), label);

    GtkWidget *entry = gtk_entry_new();
    ui->entry = GTK_ENTRY(entry);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_widget_set_size_request(entry, 280, -1);
    g_signal_connect(entry, "activate", G_CALLBACK(on_new_save_confirm), ui);
    gtk_box_append(GTK_BOX(box), entry);

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(box), buttons);

    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_new_save_cancel), ui);
    gtk_box_append(GTK_BOX(buttons), cancel);

    GtkWidget *create = gtk_button_new_with_label("Create");
    g_signal_connect(create, "clicked", G_CALLBACK(on_new_save_confirm), ui);
    gtk_box_append(GTK_BOX(buttons), create);

    gtk_window_present(GTK_WINDOW(dialog));
    gtk_widget_grab_focus(entry);
}

/*
** load/delete
*/

/* saves_load copies a few megabytes synchronously; run it off the main loop so
 * the spinner can actually paint. */
static void load_thread(GTask *task, gpointer source, gpointer slot,
                        GCancellable *cancellable)
{
    (void)source;
    (void)cancellable;

    GError *error = NULL;
    if (saves_load(slot, &error))
        g_task_return_boolean(task, TRUE);
    else
        g_task_return_error(task, error);
}

static void on_load_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    (void)data;

    GError *error = NULL;
    if (!g_task_propagate_boolean(G_TASK(result), &error)) {
        show_error("Could not load the save.", error);
        g_clear_error(&error);
    }

    gtk_spinner_stop(GTK_SPINNER(load_spinner));
    gtk_widget_set_visible(load_spinner, FALSE);
    loading = FALSE;
    update_button_state();
}

static void load_slot(const char *slot)
{
    if (slot == NULL || loading)
        return;

    loading = TRUE;
    update_button_state();
    gtk_widget_set_visible(load_spinner, TRUE);
    gtk_spinner_start(GTK_SPINNER(load_spinner));

    GTask *task = g_task_new(NULL, NULL, on_load_finished, NULL);
    g_task_set_task_data(task, g_strdup(slot), g_free);
    g_task_run_in_thread(task, load_thread);
    g_object_unref(task);
}

static void on_load_clicked(GtkWidget *source, gpointer data)
{
    (void)source;
    (void)data;
    load_slot(selected_slot());
}

static void on_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer data)
{
    (void)box;
    (void)data;
    load_slot(g_object_get_data(G_OBJECT(row), "slot-dir"));
}

static void on_delete_response(GObject *source, GAsyncResult *result, gpointer data)
{
    char *slot = data;

    if (ask_choice(source, result) == 1) {
        GError *error = NULL;
        if (!saves_delete(slot, &error)) {
            show_error("Could not delete the save.", error);
            g_clear_error(&error);
        }
        refresh_list();
    }

    g_free(slot);
}

static void on_delete_clicked(GtkWidget *source, gpointer data)
{
    (void)source;
    (void)data;

    const char *slot = selected_slot();
    if (slot == NULL)
        return;

    const char *choices[] = { "Delete", NULL };
    char *label = config_slot_label(slot);
    char *message = g_strdup_printf("Delete \"%s\"?", label != NULL ? label : slot);

    ask(message, "The saved files will be removed permanently.", choices,
        on_delete_response, g_strdup(slot));

    g_free(message);
    g_free(label);
}

/*
** backup of the live game save
*/

static void on_backup_response(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)data;

    if (ask_choice(source, result) != 1)
        return;

    GError *error = NULL;
    if (saves_backup_current(&error)) {
        show_message("Your current game save has been backed up.",
                     config_backup_dir());
    } else {
        show_error("Could not back up the current game save.", error);
        g_clear_error(&error);
    }
}

/* Offered at startup for as long as no backup exists: until there is one, the
 * live save is a single mistaken Load away from being overwritten. */
static void prompt_backup_if_missing(void)
{
    if (config_game_save_dir() == NULL || saves_backup_exists())
        return;
    if (!g_file_test(config_game_save_dir(), G_FILE_TEST_IS_DIR))
        return;

    const char *choices[] = { "Back Up Now", NULL };
    char *detail = g_strdup_printf(
        "Loading a save overwrites the files Elden Ring is using. This keeps a "
        "one-off copy of what is there right now in %s, which the manager "
        "never writes to again.",
        config_backup_dir());

    ask("Back up your current game save first?", detail, choices,
        on_backup_response, NULL);

    g_free(detail);
}

static void on_selection_changed(GtkListBox *box, GtkListBoxRow *row, gpointer data)
{
    (void)box;
    (void)row;
    (void)data;
    update_button_state();
}

/*
** first run / settings UI
*/

typedef struct {
    GtkWindow *dialog;
    GtkEntry *game_entry;
    GtkEntry *data_entry;   /* NULL on the first run */
    GtkWidget *hint;
    GtkWidget *save_button;
    gboolean first_run;
} ConfigDialog;

/*
** Pending data-directory change, carried across the migration prompt.
*/
typedef struct {
    char *new_data_dir;
    char *old_saves_dir;
} Migration;

static char *entry_text(GtkEntry *entry)
{
    return g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry))));
}

static void set_hint(GtkWidget *hint, const char *text, const char *css_class)
{
    gtk_label_set_text(GTK_LABEL(hint), text);
    gtk_widget_remove_css_class(hint, "error");
    gtk_widget_remove_css_class(hint, "warning");
    gtk_widget_remove_css_class(hint, "success");
    gtk_widget_remove_css_class(hint, "dim-label");
    gtk_widget_add_css_class(hint, css_class);
}

/*
** Live feedback on the game path, and the gate on the Save button.
*/
static void validate_game_path(ConfigDialog *ui)
{
    char *path = entry_text(ui->game_entry);
    gboolean usable = FALSE;

    if (*path == '\0') {
        set_hint(ui->hint, "Required: the folder that contains ER0000.sl2.",
                 "dim-label");
    } else if (!g_file_test(path, G_FILE_TEST_IS_DIR)) {
        set_hint(ui->hint, "This folder does not exist.", "error");
    } else if (!saves_dir_has_save_files(path)) {
        set_hint(ui->hint, "Folder found, but it contains no .sl2 file. "
                           "Check this is the right one.", "warning");
        usable = TRUE;
    } else {
        set_hint(ui->hint, "Save files found.", "success");
        usable = TRUE;
    }

    gtk_widget_set_sensitive(ui->save_button, usable);
    g_free(path);
}

static void on_game_entry_changed(GtkEditable *editable, gpointer data)
{
    (void)editable;
    validate_game_path(data);
}

static void on_browse_done(GObject *source, GAsyncResult *result, gpointer data)
{
    GError *error = NULL;
    GFile *folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source),
                                                         result, &error);
    if (folder != NULL) {
        char *path = g_file_get_path(folder);
        if (path != NULL)
            gtk_editable_set_text(GTK_EDITABLE(data), path);
        g_free(path);
        g_object_unref(folder);
    }
    g_clear_error(&error); /* cancelling the picker is not an error worth showing */
}

static void on_browse_clicked(GtkWidget *source, gpointer data)
{
    GtkEntry *entry = data;

    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Select Folder");

    char *current = entry_text(entry);
    if (*current != '\0' && g_file_test(current, G_FILE_TEST_IS_DIR)) {
        GFile *folder = g_file_new_for_path(current);
        gtk_file_dialog_set_initial_folder(dialog, folder);
        g_object_unref(folder);
    }
    g_free(current);

    gtk_file_dialog_select_folder(dialog,
                                  GTK_WINDOW(gtk_widget_get_root(source)),
                                  NULL, on_browse_done, entry);
    g_object_unref(dialog);
}

static GtkWidget *make_path_field(const char *title, const char *value,
                                  GtkEntry **out_entry, GtkWidget **out_hint)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

    GtkWidget *label = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_widget_add_css_class(label, "field-label");
    gtk_box_append(GTK_BOX(box), label);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(box), row);

    GtkWidget *entry = gtk_entry_new();
    gtk_widget_set_hexpand(entry, TRUE);
    if (value != NULL)
        gtk_editable_set_text(GTK_EDITABLE(entry), value);
    gtk_box_append(GTK_BOX(row), entry);

    GtkWidget *browse = gtk_button_new_with_label("Browse…");
    g_signal_connect(browse, "clicked", G_CALLBACK(on_browse_clicked), entry);
    gtk_box_append(GTK_BOX(row), browse);

    GtkWidget *hint = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_widget_add_css_class(hint, "field-hint");
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_box_append(GTK_BOX(box), hint);

    *out_entry = GTK_ENTRY(entry);
    if (out_hint != NULL)
        *out_hint = hint;

    return box;
}

static void apply_data_dir(const char *new_data_dir, const char *old_saves_dir,
                           gboolean move)
{
    GError *error = NULL;

    config_set_data_dir(new_data_dir);
    if (!config_commit(&error)) {
        show_error("Could not save the configuration.", error);
        g_clear_error(&error);
    } else if (move &&
               !saves_move_all(old_saves_dir, config_saves_dir(), &error)) {
        show_error("Some saves could not be moved.", error);
        g_clear_error(&error);
    }

    refresh_list();
}

static void commit_config(void)
{
    GError *error = NULL;
    if (!config_commit(&error)) {
        show_error("Could not save the configuration.", error);
        g_clear_error(&error);
    }
    refresh_list();
}

static void on_migration_response(GObject *source, GAsyncResult *result,
                                  gpointer data)
{
    Migration *m = data;

    switch (ask_choice(source, result)) {
    case 1: /* Leave Them */
        apply_data_dir(m->new_data_dir, m->old_saves_dir, FALSE);
        break;
    case 2: /* Move Them */
        apply_data_dir(m->new_data_dir, m->old_saves_dir, TRUE);
        break;
    default: /* Cancel: keep the old location, but keep the game path change */
        commit_config();
        break;
    }

    g_free(m->new_data_dir);
    g_free(m->old_saves_dir);
    g_free(m);
}

static void on_config_save(GtkWidget *source, gpointer data)
{
    (void)source;
    ConfigDialog *ui = data;

    char *game = entry_text(ui->game_entry);
    if (!g_file_test(game, G_FILE_TEST_IS_DIR)) {
        validate_game_path(ui);
        gtk_widget_grab_focus(GTK_WIDGET(ui->game_entry));
        g_free(game);
        return;
    }
    config_set_game_save_dir(game);
    g_free(game);

    char *new_data = NULL;
    if (ui->data_entry != NULL) {
        new_data = entry_text(ui->data_entry);
        if (*new_data == '\0') {
            g_free(new_data);
            new_data = g_strdup(config_default_data_dir());
        }
    }

    gboolean data_changed =
        new_data != NULL && g_strcmp0(new_data, config_data_dir()) != 0;
    char *old_saves = g_strdup(config_saves_dir());
    gboolean was_first_run = ui->first_run;

    gtk_window_destroy(ui->dialog);

    if (!data_changed) {
        commit_config();
    } else if (saves_count_in(old_saves) == 0) {
        apply_data_dir(new_data, old_saves, FALSE);
    } else {
        const char *choices[] = { "Leave Them", "Move Them", NULL };
        char *message = g_strdup_printf("Move %u existing save%s to the new "
                                        "location?",
                                        saves_count_in(old_saves),
                                        saves_count_in(old_saves) == 1 ? "" : "s");
        char *detail = g_strdup_printf("Leaving them behind keeps the files in "
                                       "%s, but they will no longer be listed.",
                                       old_saves);

        Migration *m = g_new0(Migration, 1);
        m->new_data_dir = g_strdup(new_data);
        m->old_saves_dir = g_strdup(old_saves);
        ask(message, detail, choices, on_migration_response, m);

        g_free(message);
        g_free(detail);
    }

    g_free(new_data);
    g_free(old_saves);

    /* Only reachable through the !data_changed branch above (the first run has
     * no data-dir field), so the welcome dialog is closed and nothing else is
     * waiting for an answer. */
    if (was_first_run)
        prompt_backup_if_missing();
}

static void on_config_cancel(GtkWidget *source, gpointer data)
{
    (void)source;
    ConfigDialog *ui = data;
    gboolean first_run = ui->first_run;

    gtk_window_destroy(ui->dialog);

    if (first_run)
        gtk_window_destroy(window);
}

static gboolean on_config_close_request(GtkWindow *dialog, gpointer data)
{
    (void)dialog;
    if (((ConfigDialog *)data)->first_run)
        gtk_window_destroy(window);
    return FALSE; /* let the dialog close */
}

static void show_config_dialog(gboolean first_run)
{
    ConfigDialog *ui = g_new0(ConfigDialog, 1);
    ui->first_run = first_run;

    GtkWidget *dialog = gtk_window_new();
    ui->dialog = GTK_WINDOW(dialog);
    gtk_window_set_title(GTK_WINDOW(dialog),
                         first_run ? "Welcome" : "Settings");
    gtk_window_set_transient_for(GTK_WINDOW(dialog), window);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 620, -1);
    g_object_set_data_full(G_OBJECT(dialog), "ui", ui, g_free);
    g_signal_connect(dialog, "close-request",
                     G_CALLBACK(on_config_close_request), ui);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_window_set_child(GTK_WINDOW(dialog), box);

    if (first_run) {
        GtkWidget *intro = gtk_label_new(
            "Before you can manage saves, point the manager at the folder "
            "where Elden Ring keeps them. Under Steam Proton this is a folder "
            "named after your SteamID, inside the game's compatdata prefix.");
        gtk_label_set_xalign(GTK_LABEL(intro), 0.0);
        gtk_label_set_wrap(GTK_LABEL(intro), TRUE);
        gtk_box_append(GTK_BOX(box), intro);
    }

    /* Prefill from the config, or from a scan of the usual Steam locations. */
    char *game_value = NULL;
    if (config_game_save_dir() != NULL)
        game_value = g_strdup(config_game_save_dir());
    else
        game_value = config_detect_game_save_dir();

    GtkWidget *game_field = make_path_field("Elden Ring save folder",
                                            game_value, &ui->game_entry,
                                            &ui->hint);
    gtk_box_append(GTK_BOX(box), game_field);
    g_signal_connect(ui->game_entry, "changed",
                     G_CALLBACK(on_game_entry_changed), ui);

    if (!first_run) {
        GtkWidget *data_field = make_path_field(
            "Manager save folder", config_data_dir(), &ui->data_entry, NULL);
        gtk_box_append(GTK_BOX(box), data_field);

        GtkWidget *note = gtk_label_new(NULL);
        char *note_text = g_strdup_printf(
            "Your named saves are stored in saves/ inside this folder.\n"
            "Settings themselves always live in %s.",
            config_config_path());
        gtk_label_set_text(GTK_LABEL(note), note_text);
        g_free(note_text);
        gtk_label_set_xalign(GTK_LABEL(note), 0.0);
        gtk_label_set_wrap(GTK_LABEL(note), TRUE);
        gtk_widget_add_css_class(note, "field-hint");
        gtk_widget_add_css_class(note, "dim-label");
        gtk_box_append(GTK_BOX(box), note);
    }

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(box), buttons);

    GtkWidget *cancel = gtk_button_new_with_label(first_run ? "Quit" : "Cancel");
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_config_cancel), ui);
    gtk_box_append(GTK_BOX(buttons), cancel);

    ui->save_button = gtk_button_new_with_label(first_run ? "Continue" : "Save");
    g_signal_connect(ui->save_button, "clicked", G_CALLBACK(on_config_save), ui);
    gtk_box_append(GTK_BOX(buttons), ui->save_button);

    validate_game_path(ui);
    g_free(game_value);

    gtk_window_present(GTK_WINDOW(dialog));
}

/*
** actions
*/

static void action_settings(GSimpleAction *action, GVariant *param, gpointer data)
{
    (void)action;
    (void)param;
    (void)data;
    show_config_dialog(FALSE);
}

static void action_quit(GSimpleAction *action, GVariant *param, gpointer data)
{
    (void)action;
    (void)param;
    g_application_quit(G_APPLICATION(data));
}

/*
** app
*/

static GtkWidget *build_menu_bar(void)
{
    GMenu *bar = g_menu_new();

    GMenu *file = g_menu_new();
    g_menu_append(file, "_Quit", "app.quit");
    g_menu_append_submenu(bar, "_File", G_MENU_MODEL(file));
    g_object_unref(file);

    GMenu *settings = g_menu_new();
    g_menu_append(settings, "_Configure…", "win.settings");
    g_menu_append_submenu(bar, "_Settings", G_MENU_MODEL(settings));
    g_object_unref(settings);

    GtkWidget *menubar = gtk_popover_menu_bar_new_from_model(G_MENU_MODEL(bar));
    g_object_unref(bar);

    return menubar;
}

static void activate(GtkApplication *app, gpointer data)
{
    (void)data;

    load_css();

    GtkWidget *win = gtk_application_window_new(app);
    window = GTK_WINDOW(win);
    gtk_window_set_title(window, "Elden Ring Save Manager");
    gtk_window_set_default_size(window, 560, 420);

    GSimpleAction *settings = g_simple_action_new("settings", NULL);
    g_signal_connect(settings, "activate", G_CALLBACK(action_settings), NULL);
    g_action_map_add_action(G_ACTION_MAP(win), G_ACTION(settings));
    g_object_unref(settings);

    GSimpleAction *quit = g_simple_action_new("quit", NULL);
    g_signal_connect(quit, "activate", G_CALLBACK(action_quit), app);
    g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(quit));
    g_object_unref(quit);

    gtk_application_set_accels_for_action(app, "app.quit",
                                         (const char *[]){ "<Control>q", NULL });

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(window, box);

    gtk_box_append(GTK_BOX(box), build_menu_bar());

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_box_append(GTK_BOX(box), scrolled);

    GtkWidget *list_widget = gtk_list_box_new();
    list = GTK_LIST_BOX(list_widget);
    gtk_list_box_set_selection_mode(list, GTK_SELECTION_SINGLE);
    gtk_list_box_set_show_separators(list, TRUE);
    gtk_list_box_set_activate_on_single_click(list, FALSE);
    g_signal_connect(list_widget, "row-activated", G_CALLBACK(on_row_activated), NULL);
    g_signal_connect(list_widget, "row-selected", G_CALLBACK(on_selection_changed), NULL);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), list_widget);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_top(actions, 12);
    gtk_widget_set_margin_bottom(actions, 12);
    gtk_widget_set_margin_start(actions, 12);
    gtk_widget_set_margin_end(actions, 12);
    gtk_box_append(GTK_BOX(box), actions);

    new_button = gtk_button_new_with_label("New Save");
    g_signal_connect(new_button, "clicked", G_CALLBACK(on_new_save_clicked), NULL);
    gtk_box_append(GTK_BOX(actions), new_button);

    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(actions), spacer);

    load_spinner = gtk_spinner_new();
    gtk_widget_set_visible(load_spinner, FALSE);
    gtk_box_append(GTK_BOX(actions), load_spinner);

    load_button = gtk_button_new_with_label("Load");
    g_signal_connect(load_button, "clicked", G_CALLBACK(on_load_clicked), NULL);
    gtk_box_append(GTK_BOX(actions), load_button);

    delete_button = gtk_button_new_with_label("Delete");
    g_signal_connect(delete_button, "clicked", G_CALLBACK(on_delete_clicked), NULL);
    gtk_box_append(GTK_BOX(actions), delete_button);

    refresh_list();
    gtk_window_present(window);

    if (pending_first_run) {
        show_config_dialog(TRUE);
    } else if (!g_file_test(config_game_save_dir(), G_FILE_TEST_IS_DIR)) {
        char *detail = g_strdup_printf(
            "%s does not exist. Set it again from the menu, under Settings.",
            config_game_save_dir());
        show_message("Elden Ring save folder not found.", detail);
        g_free(detail);
    } else {
        prompt_backup_if_missing();
    }
}

int main(int argc, char **argv)
{
    GError *error = NULL;
    if (!config_init(&pending_first_run, &error)) {
        g_printerr("%s\n", error->message);
        g_clear_error(&error);
        return 1;
    }

    GtkApplication *app = gtk_application_new("org.manu.EldenRingSaveManager",
                                              G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);

    return status;
}

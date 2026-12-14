/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Batch rename: Rename with several items selected opens Peregrine's
 * dialog, which shows every new name, holds Rename back while a name is
 * taken or doubled, asks once about changed extensions and renames in one
 * undo step, a folder and items inside it included. Upstream opened its
 * own dialog, which renamed a folder and its contents in parallel and
 * broke.
 */

#include <config.h>

#include <test-utilities.h>

#include <glib/gstdio.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-undo-manager.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-name-cell.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-batch-rename.h"
#include "peregrine/peregrine-preferences.h"

#define FIELDS_KEY "batch-rename-fields"

static GtkWidget *
find_widget (GtkWidget *widget,
             GType      type)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_widget (child, type);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static GtkWidget *
find_button (GtkWidget  *widget,
             const char *label)
{
    if (GTK_IS_BUTTON (widget) && g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), label) == 0)
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_button (child, label);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static char *
path_of (const char *name)
{
    return g_build_filename (test_get_tmp_dir (), name, NULL);
}

static void
make_file (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_true (g_file_set_contents (path, name, -1, NULL));
}

static void
make_folder (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_cmpint (g_mkdir (path, 0755), ==, 0);
}

static gboolean
exists (const char *name)
{
    g_autofree char *path = path_of (name);

    return g_file_test (path, G_FILE_TEST_EXISTS);
}

static gboolean
count_frame (GtkWidget     *widget,
             GdkFrameClock *clock,
             gpointer       user_data)
{
    (*(guint *) user_data)++;

    return G_SOURCE_CONTINUE;
}

static void
wait_for_frames (GtkWidget *widget)
{
    guint frames = 0;
    guint id = gtk_widget_add_tick_callback (widget, count_frame, &frames, NULL);

    ITER_CONTEXT_WHILE (frames < 3);
    gtk_widget_remove_tick_callback (widget, id);
}

typedef struct
{
    GtkWindow *window;
    NautilusWindowSlot *slot;
    NautilusFilesView *view;
    NautilusListBase *list_base;
} Fixture;

/* A folder with alpha.txt, gamma.txt and the folder beta (b1.txt), shown
 * in the list. */
static void
fixture_open (Fixture *f)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());

    make_file ("alpha.txt");
    make_file ("gamma.txt");
    make_folder ("beta");
    make_file ("beta/b1.txt");

    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    f->window = GTK_WINDOW (gtk_window_new ());
    f->slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    gtk_window_set_default_size (f->window, 900, 800);
    gtk_window_set_child (f->window, GTK_WIDGET (f->slot));
    gtk_window_present (f->window);

    nautilus_window_slot_open_location_full (f->slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (f->slot) == NULL);
    f->view = nautilus_window_slot_get_current_view (f->slot);
    if (nautilus_files_view_get_view_id (f->view) != NAUTILUS_VIEW_LIST_ID)
    {
        nautilus_files_view_change (f->view, NAUTILUS_VIEW_LIST_ID);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (f->view));
    ITER_CONTEXT_WHILE ((f->list_base = NAUTILUS_LIST_BASE (find_widget (GTK_WIDGET (f->slot),
                                                                         NAUTILUS_TYPE_LIST_BASE))) == NULL);
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (f->list_base), NAUTILUS_TYPE_NAME_CELL) == NULL);
    wait_for_frames (GTK_WIDGET (f->list_base));
}

static void
fixture_close (Fixture *f)
{
    PeregrineBatchRenameDialog *dialog = peregrine_batch_rename_get_dialog ();

    if (dialog != NULL)
    {
        adw_dialog_force_close (ADW_DIALOG (dialog));
    }
    gtk_window_destroy (f->window);
    g_object_unref (f->slot);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    g_settings_reset (peregrine_preferences_get (), FIELDS_KEY);
    g_settings_reset (peregrine_preferences_get (), PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE);
    test_clear_tmp_dir ();
}

static NautilusFile *
get_file (const char *name)
{
    g_autofree char *path = path_of (name);
    g_autoptr (GFile) location = g_file_new_for_path (path);

    return nautilus_file_get (location);
}

static void
select_files (Fixture     *f,
              const char **names)
{
    g_autolist (NautilusFile) selection = NULL;
    g_autolist (NautilusFile) selected = NULL;

    for (guint i = 0; names != NULL && names[i] != NULL; i++)
    {
        selection = g_list_append (selection, get_file (names[i]));
    }

    nautilus_files_view_set_selection (f->view, selection, NAUTILUS_SELECTION_SOURCE_MANUAL);
    selected = nautilus_files_view_get_selection (f->view);
    g_assert_cmpuint (g_list_length (selected), ==, g_list_length (selection));
}

static gboolean
is_selected (Fixture    *f,
             const char *name)
{
    g_autolist (NautilusFile) selected = nautilus_files_view_get_selection (f->view);
    g_autoptr (NautilusFile) file = get_file (name);

    return g_list_find (selected, file) != NULL;
}

/* Rename with the items selected: Peregrine's dialog, once it knows what
 * is in their folders. */
static PeregrineBatchRenameDialog *
open_dialog (Fixture     *f,
             const char **names)
{
    GActionGroup *actions = nautilus_files_view_get_private_action_group (f->view);
    PeregrineBatchRenameDialog *dialog;

    select_files (f, names);
    g_assert_true (g_action_group_get_action_enabled (actions, "rename"));
    g_action_group_activate_action (actions, "rename", NULL);

    /* Not upstream's dialog: Peregrine's, at once. */
    dialog = peregrine_batch_rename_get_dialog ();
    g_assert_nonnull (dialog);
    ITER_CONTEXT_WHILE (!peregrine_batch_rename_dialog_is_ready (dialog));

    return dialog;
}

static GtkWidget *
widget (PeregrineBatchRenameDialog *dialog,
        const char                 *name)
{
    GtkWidget *found = peregrine_batch_rename_dialog_get_widget (dialog, name);

    g_assert_nonnull (found);

    return found;
}

static void
set_text (PeregrineBatchRenameDialog *dialog,
          const char                 *name,
          const char                 *text)
{
    gtk_editable_set_text (GTK_EDITABLE (widget (dialog, name)), text);
}

static void
choose (PeregrineBatchRenameDialog *dialog,
        const char                 *name,
        guint                       position)
{
    gtk_drop_down_set_selected (GTK_DROP_DOWN (widget (dialog, name)), position);
}

static void
assert_new_names (PeregrineBatchRenameDialog *dialog,
                  const char * const         *expected)
{
    const char * const *names = peregrine_batch_rename_dialog_get_new_names (dialog);

    g_assert_nonnull (names);
    g_assert_cmpstrv (names, expected);
}

static void
click_rename (PeregrineBatchRenameDialog *dialog)
{
    GtkWidget *button = widget (dialog, "rename_button");

    g_assert_true (gtk_widget_get_sensitive (button));
    g_signal_emit_by_name (button, "clicked");
}

/* Rename, and wait for its undo step: the files are on disk before it is
 * recorded. */
static void
rename_and_wait (PeregrineBatchRenameDialog *dialog)
{
    NautilusFileUndoInfo *before = nautilus_file_undo_manager_get_action ();

    click_rename (dialog);
    ITER_CONTEXT_WHILE (nautilus_file_undo_manager_get_action () == before);
}

static AdwAlertDialog *
wait_for_alert (void)
{
    ITER_CONTEXT_WHILE (peregrine_batch_rename_get_alert () == NULL);

    return ADW_ALERT_DIALOG (peregrine_batch_rename_get_alert ());
}

static void
click_alert (AdwAlertDialog *alert,
             const char     *label)
{
    GtkWidget *button = find_button (GTK_WIDGET (alert), label);

    g_assert_nonnull (button);
    /* gtk_widget_activate clicks later, through a timeout. */
    g_signal_emit_by_name (button, "clicked");
}

/* With two items selected, Rename opens Peregrine's dialog, titled with
 * the number of items, numbering in the window's order. */
static void
test_opens_peregrine_dialog (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "gamma.txt", "alpha.txt", NULL });

    g_assert_cmpstr (adw_dialog_get_title (ADW_DIALOG (dialog)), ==, "Rename 2 Items");
    /* Typing goes to Find at once. */
    g_assert_true (gtk_widget_is_ancestor (adw_dialog_get_focus (ADW_DIALOG (dialog)),
                                           widget (dialog, "find_entry")) ||
                   adw_dialog_get_focus (ADW_DIALOG (dialog)) == widget (dialog, "find_entry"));
    /* Find and Replace by default; with nothing to find, nothing changes. */
    g_assert_cmpuint (gtk_drop_down_get_selected (GTK_DROP_DOWN (widget (dialog, "mode_dropdown"))), ==, 0);
    assert_new_names (dialog, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    g_assert_false (gtk_widget_get_sensitive (widget (dialog, "rename_button")));

    choose (dialog, "mode_dropdown", 2);
    set_text (dialog, "custom_format_entry", "Photo");
    assert_new_names (dialog, (const char *[]) { "Photo1.txt", "Photo2.txt", NULL });

    fixture_close (&f);
}

/* Find and Replace renames on disk in one undo step, which undo and redo
 * take back and forth; the items stay selected under their new names. */
static void
test_replace_and_undo (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });

    set_text (dialog, "find_entry", "A");
    set_text (dialog, "replace_entry", "o");
    /* Case is ignored. */
    assert_new_names (dialog, (const char *[]) { "olpho.txt", "gommo.txt", NULL });
    rename_and_wait (dialog);

    g_assert_true (exists ("olpho.txt"));
    g_assert_true (exists ("gommo.txt"));
    g_assert_false (exists ("alpha.txt"));
    g_assert_false (exists ("gamma.txt"));
    ITER_CONTEXT_WHILE (!is_selected (&f, "olpho.txt") || !is_selected (&f, "gommo.txt"));

    test_operation_undo ();
    g_assert_true (exists ("alpha.txt"));
    g_assert_true (exists ("gamma.txt"));
    g_assert_false (exists ("olpho.txt"));
    g_assert_false (exists ("gommo.txt"));

    test_operation_redo ();
    g_assert_true (exists ("olpho.txt"));
    g_assert_true (exists ("gommo.txt"));

    fixture_close (&f);
}

/* A name taken in the folder, even by a hidden file while hidden files are
 * not shown, or given twice holds Rename back, and the list says which. */
static void
test_conflicts (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;

    g_settings_set_boolean (gtk_filechooser_preferences, NAUTILUS_PREFERENCES_SHOW_HIDDEN_FILES, FALSE);
    make_file (".hidden-alpha.txt");
    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });

    choose (dialog, "mode_dropdown", 1);
    set_text (dialog, "add_entry", ".hidden-");
    choose (dialog, "add_where_dropdown", 1);
    assert_new_names (dialog, (const char *[]) { ".hidden-alpha.txt", ".hidden-gamma.txt", NULL });
    g_assert_cmpint (peregrine_batch_rename_dialog_get_problem (dialog, 0), ==,
                     PEREGRINE_RENAME_PROBLEM_EXISTS);
    g_assert_cmpint (peregrine_batch_rename_dialog_get_problem (dialog, 1), ==,
                     PEREGRINE_RENAME_PROBLEM_NONE);
    g_assert_false (peregrine_batch_rename_dialog_can_rename (dialog));
    g_assert_false (gtk_widget_get_sensitive (widget (dialog, "rename_button")));

    /* The same new name twice. */
    choose (dialog, "mode_dropdown", 3);
    set_text (dialog, "template_name_entry", "same");
    assert_new_names (dialog, (const char *[]) { "same.txt", "same.txt", NULL });
    g_assert_cmpint (peregrine_batch_rename_dialog_get_problem (dialog, 0), ==,
                     PEREGRINE_RENAME_PROBLEM_DUPLICATE);
    g_assert_false (gtk_widget_get_sensitive (widget (dialog, "rename_button")));

    /* An item's own name, given to another that frees it, is no clash. */
    choose (dialog, "mode_dropdown", 0);
    set_text (dialog, "find_entry", "gamma");
    set_text (dialog, "replace_entry", "delta");
    assert_new_names (dialog, (const char *[]) { "alpha.txt", "delta.txt", NULL });
    g_assert_true (gtk_widget_get_sensitive (widget (dialog, "rename_button")));

    fixture_close (&f);
    g_settings_reset (gtk_filechooser_preferences, NAUTILUS_PREFERENCES_SHOW_HIDDEN_FILES);
}

/* A field the template does not know holds Rename back and is named. */
static void
test_unknown_field (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;
    GtkWidget *error_label;

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });

    choose (dialog, "mode_dropdown", 3);
    set_text (dialog, "template_name_entry", "[N]-[C:2]");
    assert_new_names (dialog, (const char *[]) { "alpha-01.txt", "gamma-02.txt", NULL });
    g_assert_true (gtk_widget_get_sensitive (widget (dialog, "rename_button")));

    set_text (dialog, "template_name_entry", "[N]-[Q]");
    error_label = widget (dialog, "template_error_label");
    g_assert_true (gtk_widget_get_visible (error_label));
    g_assert_nonnull (strstr (gtk_label_get_text (GTK_LABEL (error_label)), "[Q]"));
    g_assert_false (gtk_widget_get_sensitive (widget (dialog, "rename_button")));

    fixture_close (&f);
}

/* Changed extensions: asked once for the whole batch. "Keep" renames with
 * the old extensions. */
static void
test_extension_keep (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;
    AdwAlertDialog *alert;

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });

    choose (dialog, "mode_dropdown", 3);
    set_text (dialog, "template_name_entry", "[U][N]");
    set_text (dialog, "template_extension_entry", "md");
    assert_new_names (dialog, (const char *[]) { "ALPHA.md", "GAMMA.md", NULL });
    click_rename (dialog);

    alert = wait_for_alert ();
    g_assert_cmpstr (adw_alert_dialog_get_heading (alert), ==, "Change the Extensions of 2 Items?");
    click_alert (alert, "_Keep Extensions");

    ITER_CONTEXT_WHILE (!exists ("ALPHA.txt") || !exists ("GAMMA.txt"));
    ITER_CONTEXT_WHILE (!is_selected (&f, "ALPHA.txt") || !is_selected (&f, "GAMMA.txt"));
    g_assert_false (exists ("ALPHA.md"));
    g_assert_false (exists ("alpha.txt"));

    fixture_close (&f);
}

/* "Use New Extensions" renames as shown; with the warning off, nothing
 * is asked. */
static void
test_extension_use (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });

    /* Replace over the name alone leaves the extension be. */
    set_text (dialog, "find_entry", ".txt");
    set_text (dialog, "replace_entry", ".md");
    assert_new_names (dialog, (const char *[]) { "alpha.md", "gamma.md", NULL });
    adw_toggle_group_set_active_name (ADW_TOGGLE_GROUP (widget (dialog, "scope_toggle")), "name");
    assert_new_names (dialog, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    adw_toggle_group_set_active_name (ADW_TOGGLE_GROUP (widget (dialog, "scope_toggle")), "whole");
    click_rename (dialog);

    click_alert (wait_for_alert (), "_Use New Extensions");
    ITER_CONTEXT_WHILE (!exists ("alpha.md") || !exists ("gamma.md"));
    ITER_CONTEXT_WHILE (!is_selected (&f, "alpha.md") || !is_selected (&f, "gamma.md"));

    g_settings_set_boolean (peregrine_preferences_get (),
                            PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE, FALSE);
    ITER_CONTEXT_WHILE (peregrine_batch_rename_get_dialog () != NULL ||
                        peregrine_batch_rename_get_alert () != NULL);
    dialog = open_dialog (&f, (const char *[]) { "alpha.md", "gamma.md", NULL });
    set_text (dialog, "find_entry", ".md");
    set_text (dialog, "replace_entry", ".txt");
    click_rename (dialog);
    ITER_CONTEXT_WHILE (!exists ("alpha.txt") || !exists ("gamma.txt"));
    ITER_CONTEXT_WHILE (!is_selected (&f, "alpha.txt") || !is_selected (&f, "gamma.txt"));
    g_assert_null (peregrine_batch_rename_get_alert ());

    fixture_close (&f);
}

/* The fields are as they were left, the next time. */
static void
test_fields_kept (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    choose (dialog, "mode_dropdown", 3);
    set_text (dialog, "template_name_entry", "[N]_[C]");
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (widget (dialog, "counter_start_spin")), 7);
    g_signal_emit_by_name (widget (dialog, "cancel_button"), "clicked");
    ITER_CONTEXT_WHILE (peregrine_batch_rename_get_dialog () != NULL);
    g_assert_true (exists ("alpha.txt"));

    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    g_assert_cmpuint (gtk_drop_down_get_selected (GTK_DROP_DOWN (widget (dialog, "mode_dropdown"))), ==, 3);
    g_assert_true (gtk_widget_is_ancestor (adw_dialog_get_focus (ADW_DIALOG (dialog)),
                                           widget (dialog, "template_name_entry")));
    g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (widget (dialog, "template_name_entry"))), ==, "[N]_[C]");
    assert_new_names (dialog, (const char *[]) { "alpha_7.txt", "gamma_8.txt", NULL });

    fixture_close (&f);
}

/* In the tree, a folder renamed with an item inside it: both renamed, and
 * undone in one step. Upstream's renamer lost the item. */
static void
test_folder_and_contents (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;
    GtkWidget *column_view;
    GListModel *model;
    g_autoptr (GtkTreeListRow) row = NULL;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    fixture_open (&f);

    column_view = find_widget (GTK_WIDGET (f.list_base), GTK_TYPE_COLUMN_VIEW);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 3);
    /* Folders first: beta is the first row. */
    row = g_list_model_get_item (model, 0);
    gtk_tree_list_row_set_expanded (row, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 4);

    dialog = open_dialog (&f, (const char *[]) { "beta", "beta/b1.txt", "alpha.txt", NULL });
    choose (dialog, "mode_dropdown", 1);
    set_text (dialog, "add_entry", "-x");
    assert_new_names (dialog, (const char *[]) { "beta-x", "b1-x.txt", "alpha-x.txt", NULL });
    rename_and_wait (dialog);

    g_assert_true (exists ("beta-x/b1-x.txt"));
    g_assert_true (exists ("alpha-x.txt"));
    g_assert_false (exists ("beta"));
    /* All three stay selected, the item inside the folder included. */
    ITER_CONTEXT_WHILE (!is_selected (&f, "beta-x") || !is_selected (&f, "beta-x/b1-x.txt") ||
                        !is_selected (&f, "alpha-x.txt"));

    test_operation_undo ();
    g_assert_true (exists ("beta/b1.txt"));
    g_assert_true (exists ("alpha.txt"));
    g_assert_false (exists ("beta-x"));

    fixture_close (&f);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
}

/* Name and Date: the time of the rename, the same for every item. */
static void
test_name_and_date (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;
    g_autoptr (GDateTime) now = g_date_time_new_local (2026, 9, 8, 13, 5, 47);

    peregrine_batch_rename_set_now (now);
    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });

    choose (dialog, "mode_dropdown", 2);
    choose (dialog, "format_dropdown", 2);
    g_assert_false (gtk_widget_get_visible (widget (dialog, "start_spin")));
    {
        const char * const *names = peregrine_batch_rename_dialog_get_new_names (dialog);

        /* Blank Custom Name: each keeps its name. */
        g_assert_true (g_str_has_prefix (names[0], "alpha 2026-09-08 at "));
        g_assert_true (g_str_has_suffix (names[0], ".txt"));
        g_assert_true (g_str_has_prefix (names[1], "gamma 2026-09-08 at "));
    }
    /* With a Custom Name, both get the same name. */
    set_text (dialog, "custom_format_entry", "Trip");
    g_assert_cmpint (peregrine_batch_rename_dialog_get_problem (dialog, 1), ==,
                     PEREGRINE_RENAME_PROBLEM_DUPLICATE);

    fixture_close (&f);
    peregrine_batch_rename_set_now (NULL);
}

/* Insert ▸ a field puts it where the cursor is in the last mask used. */
static void
test_insert_field (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;
    GtkEditable *name_entry;

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    choose (dialog, "mode_dropdown", 3);
    name_entry = GTK_EDITABLE (widget (dialog, "template_name_entry"));
    gtk_editable_set_text (name_entry, "[N]-");
    gtk_widget_grab_focus (GTK_WIDGET (name_entry));
    gtk_editable_set_position (name_entry, -1);

    gtk_widget_activate_action (GTK_WIDGET (dialog), "rename.insert", "s", "[C]");
    g_assert_cmpstr (gtk_editable_get_text (name_entry), ==, "[N]-[C]");
    assert_new_names (dialog, (const char *[]) { "alpha-1.txt", "gamma-2.txt", NULL });

    fixture_close (&f);
}

/* A name taken after the dialog looked: that item is not renamed, the
 * file in the way is left alone, the rest are renamed and the user is
 * told which failed. */
static void
test_name_taken_meanwhile (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;
    AdwAlertDialog *alert;
    g_autofree char *contents = NULL;
    g_autofree char *intruder = path_of ("gamma-new.txt");

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    choose (dialog, "mode_dropdown", 1);
    set_text (dialog, "add_entry", "-new");
    assert_new_names (dialog, (const char *[]) { "alpha-new.txt", "gamma-new.txt", NULL });

    g_assert_true (g_file_set_contents (intruder, "keep me", -1, NULL));
    rename_and_wait (dialog);

    alert = wait_for_alert ();
    g_assert_cmpstr (adw_alert_dialog_get_heading (alert), ==, "An Item Could Not Be Renamed");
    g_assert_nonnull (strstr (adw_alert_dialog_get_body (alert), "gamma.txt"));
    g_assert_true (exists ("alpha-new.txt"));
    g_assert_true (exists ("gamma.txt"));
    g_assert_true (g_file_get_contents (intruder, &contents, NULL, NULL));
    g_assert_cmpstr (contents, ==, "keep me");

    /* Undo takes back what was renamed. */
    click_alert (alert, "_OK");
    test_operation_undo ();
    g_assert_true (exists ("alpha.txt"));
    g_assert_false (exists ("alpha-new.txt"));
    g_assert_true (exists ("gamma-new.txt"));

    fixture_close (&f);
}

/* Dates taken, read from the photos' EXIF data before Rename may go; an
 * item without one gets its Date Modified and says so. */
static void
test_dates_taken (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;
    /* A little-endian TIFF: IFD0 points to the Exif IFD at 26, whose
     * DateTimeOriginal is the text at 44. */
    static const guint8 tiff[64] =
    {
        'I', 'I', 42, 0, 8, 0, 0, 0,
        1, 0, 0x69, 0x87, 4, 0, 1, 0, 0, 0, 26, 0, 0, 0, 0, 0, 0, 0,
        1, 0, 0x03, 0x90, 2, 0, 20, 0, 0, 0, 44, 0, 0, 0, 0, 0, 0, 0,
        '2', '0', '1', '9', ':', '0', '7', ':', '1', '4', ' ',
        '0', '9', ':', '3', '0', ':', '0', '0', 0,
    };
    g_autofree char *photo = path_of ("photo.tif");

    g_assert_true (g_file_set_contents (photo, (const char *) tiff, sizeof (tiff), NULL));
    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "photo.tif", "alpha.txt", NULL });

    choose (dialog, "mode_dropdown", 3);
    choose (dialog, "date_source_dropdown", 2);
    set_text (dialog, "template_name_entry", "[d] [N]");
    ITER_CONTEXT_WHILE (!peregrine_batch_rename_dialog_is_ready (dialog));
    {
        const char * const *names = peregrine_batch_rename_dialog_get_new_names (dialog);

        /* In the window's order. */
        g_assert_true (g_str_has_suffix (names[0], " alpha.txt"));
        g_assert_false (g_str_has_prefix (names[0], "2019"));
        g_assert_cmpstr (names[1], ==, "2019-07-14 photo.tif");
    }
    g_assert_true (gtk_widget_get_sensitive (widget (dialog, "rename_button")));

    fixture_close (&f);
}

/* The window closed while renaming: the rename ends, and nothing it
 * leaves behind keeps the files view alive without its window. */
static void
test_window_closed_while_renaming (void)
{
    Fixture f = { 0 };
    PeregrineBatchRenameDialog *dialog;
    NautilusFileUndoInfo *before = nautilus_file_undo_manager_get_action ();
    GWeakRef view;

    fixture_open (&f);
    dialog = open_dialog (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    choose (dialog, "mode_dropdown", 1);
    set_text (dialog, "add_entry", "-closed");
    g_weak_ref_init (&view, f.view);

    click_rename (dialog);
    gtk_window_destroy (f.window);
    g_object_unref (f.slot);
    ITER_CONTEXT_WHILE (nautilus_file_undo_manager_get_action () == before);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));

    g_assert_true (exists ("alpha-closed.txt"));
    g_assert_true (exists ("gamma-closed.txt"));
    g_assert_null (g_weak_ref_get (&view));
    g_weak_ref_clear (&view);

    g_settings_reset (peregrine_preferences_get (), FIELDS_KEY);
    test_clear_tmp_dir ();
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;
    g_autoptr (NautilusFileUndoManager) undo_manager = NULL;

    test_isolate_user_dirs ();
    gtk_test_init (&argc, &argv, NULL);

    if (nautilus_application_is_sandboxed ())
    {
        g_message ("view tests don't work inside a sandbox.");

        return 77;
    }

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    adw_init ();
    peregrine_init ();
    undo_manager = nautilus_file_undo_manager_new ();

    g_test_add_func ("/peregrine/batch-rename/dialog/opens-peregrine-dialog", test_opens_peregrine_dialog);
    g_test_add_func ("/peregrine/batch-rename/dialog/replace-and-undo", test_replace_and_undo);
    g_test_add_func ("/peregrine/batch-rename/dialog/conflicts", test_conflicts);
    g_test_add_func ("/peregrine/batch-rename/dialog/unknown-field", test_unknown_field);
    g_test_add_func ("/peregrine/batch-rename/dialog/extension-keep", test_extension_keep);
    g_test_add_func ("/peregrine/batch-rename/dialog/extension-use", test_extension_use);
    g_test_add_func ("/peregrine/batch-rename/dialog/fields-kept", test_fields_kept);
    g_test_add_func ("/peregrine/batch-rename/dialog/folder-and-contents", test_folder_and_contents);
    g_test_add_func ("/peregrine/batch-rename/dialog/name-and-date", test_name_and_date);
    g_test_add_func ("/peregrine/batch-rename/dialog/insert-field", test_insert_field);
    g_test_add_func ("/peregrine/batch-rename/dialog/name-taken-meanwhile", test_name_taken_meanwhile);
    g_test_add_func ("/peregrine/batch-rename/dialog/dates-taken", test_dates_taken);
    g_test_add_func ("/peregrine/batch-rename/dialog/window-closed-while-renaming", test_window_closed_while_renaming);

    return g_test_run ();
}

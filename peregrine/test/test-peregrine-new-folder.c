/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * New Folder: no dialog; the folder is made at once as "Untitled Folder"
 * ("Untitled Folder 2" and so on) and its name opens for editing in place.
 * New Folder with Selection makes "Selected Items" beside the items, from
 * one item on, also on Ctrl+Alt+N. Upstream asked for the name in a dialog.
 */

#include <config.h>

#include <test-utilities.h>

#include <glib/gstdio.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-grid-cell.h>
#include <nautilus-list-base.h>
#include <nautilus-list-base-private.h>
#include <nautilus-name-cell.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-inline-rename.h"
#include "peregrine/peregrine-new-folder.h"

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

static char *
path_of (const char *name)
{
    return g_build_filename (test_get_tmp_dir (), name, NULL);
}

static void
make_file (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_true (g_file_set_contents (path, "", 0, NULL));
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

static void
wait_ms (guint ms)
{
    gint64 end = g_get_monotonic_time () + ms * 1000;

    while (g_get_monotonic_time () < end)
    {
        g_main_context_iteration (NULL, FALSE);
        g_usleep (5000);
    }
}

typedef struct
{
    GtkWindow *window;
    NautilusWindowSlot *slot;
    NautilusFilesView *view;
    NautilusListBase *list_base;
} Fixture;

/* A folder with alpha.txt, gamma.txt and the folder beta (b1.txt, b2.txt),
 * shown in @view_id. */
static void
fixture_open (Fixture *f,
              guint    view_id)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());

    make_file ("alpha.txt");
    make_file ("gamma.txt");
    make_folder ("beta");
    make_file ("beta/b1.txt");
    make_file ("beta/b2.txt");

    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    f->window = GTK_WINDOW (gtk_window_new ());
    f->slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    gtk_window_set_default_size (f->window, 700, 400);
    gtk_window_set_child (f->window, GTK_WIDGET (f->slot));
    gtk_window_present (f->window);

    nautilus_window_slot_open_location_full (f->slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (f->slot) == NULL);
    f->view = nautilus_window_slot_get_current_view (f->slot);
    if (nautilus_files_view_get_view_id (f->view) != view_id)
    {
        nautilus_files_view_change (f->view, view_id);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (f->view));
    ITER_CONTEXT_WHILE ((f->list_base = NAUTILUS_LIST_BASE (find_widget (GTK_WIDGET (f->slot),
                                                                         NAUTILUS_TYPE_LIST_BASE))) == NULL);
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (f->list_base),
                                     view_id == NAUTILUS_VIEW_GRID_ID ? NAUTILUS_TYPE_GRID_CELL :
                                                                        NAUTILUS_TYPE_NAME_CELL) == NULL);
    wait_for_frames (GTK_WIDGET (f->list_base));
}

static void
fixture_close (Fixture *f)
{
    peregrine_inline_rename_cancel (f->list_base);
    gtk_window_destroy (f->window);
    g_object_unref (f->slot);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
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

    for (guint i = 0; names[i] != NULL; i++)
    {
        selection = g_list_append (selection, get_file (names[i]));
    }

    nautilus_files_view_set_selection (f->view, selection, NAUTILUS_SELECTION_SOURCE_MANUAL);
    selected = nautilus_files_view_get_selection (f->view);
    g_assert_cmpuint (g_list_length (selected), ==, g_list_length (selection));
}

static void
activate (Fixture    *f,
          const char *action)
{
    GActionGroup *actions = nautilus_files_view_get_private_action_group (f->view);

    g_assert_true (g_action_group_get_action_enabled (actions, action));
    g_action_group_activate_action (actions, action, NULL);
}

/* The field, once it is on screen and has the keyboard. */
static GtkWidget *
wait_for_field (Fixture *f)
{
    GtkWidget *field = NULL;

    ITER_CONTEXT_WHILE ((field = peregrine_inline_rename_get_field (f->list_base)) == NULL ||
                        !gtk_widget_get_mapped (field) ||
                        !gtk_widget_is_focus (field));
    wait_for_frames (field);

    return field;
}

static void
assert_whole_name_selected (GtkWidget  *field,
                            const char *name)
{
    int start;
    int end;

    g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (field)), ==, name);
    g_assert_true (gtk_editable_get_selection_bounds (GTK_EDITABLE (field), &start, &end));
    g_assert_cmpint (start, ==, 0);
    g_assert_cmpint (end, ==, g_utf8_strlen (name, -1));
}

/* No dialog anywhere: upstream's NautilusNewFolderDialog is an AdwDialog
 * over the window. */
static void
assert_no_dialog (Fixture *f)
{
    g_assert_null (find_widget (GTK_WIDGET (f->window), ADW_TYPE_DIALOG));
}

static void
rename_to (Fixture    *f,
           GtkWidget  *field,
           const char *name)
{
    gtk_editable_set_text (GTK_EDITABLE (field), name);
    g_signal_emit_by_name (field, "activate");
    ITER_CONTEXT_WHILE (!exists (name));
    ITER_CONTEXT_WHILE (peregrine_inline_rename_get_field (f->list_base) != NULL);
}

/* New Folder makes "Untitled Folder" at once, with its whole name open for
 * editing; Return renames it. */
static void
test_new_folder (void)
{
    Fixture f = { 0 };
    GtkWidget *field;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    activate (&f, "new-folder");

    field = wait_for_field (&f);
    assert_no_dialog (&f);
    g_assert_true (g_file_test (path_of ("Untitled Folder"), G_FILE_TEST_IS_DIR));
    assert_whole_name_selected (field, "Untitled Folder");

    rename_to (&f, field, "Projects");
    g_assert_false (exists ("Untitled Folder"));
    g_assert_true (g_file_test (path_of ("Projects"), G_FILE_TEST_IS_DIR));

    fixture_close (&f);
}

/* Further ones are numbered: "Untitled Folder 2", "… 3". */
static void
test_new_folder_numbered (void)
{
    Fixture f = { 0 };
    GtkWidget *field;

    make_folder ("Untitled Folder");
    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);

    activate (&f, "new-folder");
    field = wait_for_field (&f);
    g_assert_true (exists ("Untitled Folder 2"));
    assert_whole_name_selected (field, "Untitled Folder 2");
    peregrine_inline_rename_cancel (f.list_base);

    activate (&f, "new-folder");
    ITER_CONTEXT_WHILE (!exists ("Untitled Folder 3"));
    field = wait_for_field (&f);
    assert_whole_name_selected (field, "Untitled Folder 3");

    fixture_close (&f);
}

/* Escape keeps "Untitled Folder". */
static void
test_new_folder_escape (void)
{
    Fixture f = { 0 };
    GtkWidget *field;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    activate (&f, "new-folder");
    field = wait_for_field (&f);
    gtk_editable_set_text (GTK_EDITABLE (field), "never");
    peregrine_inline_rename_cancel (f.list_base);

    wait_ms (300);
    g_assert_true (exists ("Untitled Folder"));
    g_assert_false (exists ("never"));

    fixture_close (&f);
}

/* The same in the grid. */
static void
test_new_folder_grid (void)
{
    Fixture f = { 0 };
    GtkWidget *field;

    fixture_open (&f, NAUTILUS_VIEW_GRID_ID);
    activate (&f, "new-folder");

    field = wait_for_field (&f);
    assert_no_dialog (&f);
    assert_whole_name_selected (field, "Untitled Folder");
    rename_to (&f, field, "Grid Folder");

    fixture_close (&f);
}

/* New Folder with Selection moves the items into "Selected Items"
 * and opens its name. */
static void
test_with_selection (void)
{
    Fixture f = { 0 };
    GtkWidget *field;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    select_files (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    activate (&f, "new-folder-with-selection");

    field = wait_for_field (&f);
    assert_no_dialog (&f);
    assert_whole_name_selected (field, "Selected Items");
    ITER_CONTEXT_WHILE (!exists ("Selected Items/alpha.txt") ||
                        !exists ("Selected Items/gamma.txt"));
    g_assert_false (exists ("alpha.txt"));
    g_assert_false (exists ("gamma.txt"));

    rename_to (&f, field, "Both");
    g_assert_true (exists ("Both/alpha.txt"));

    fixture_close (&f);
}

/* One selected item is enough (upstream wanted two). */
static void
test_with_selection_one (void)
{
    Fixture f = { 0 };
    GtkWidget *field;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    select_files (&f, (const char *[]) { "alpha.txt", NULL });
    activate (&f, "new-folder-with-selection");

    field = wait_for_field (&f);
    assert_whole_name_selected (field, "Selected Items");
    ITER_CONTEXT_WHILE (!exists ("Selected Items/alpha.txt"));

    fixture_close (&f);
}

/* Items inside a folder open in the list's tree: the new folder is made
 * beside them, in that folder, not at the top of the window. */
static void
test_with_selection_in_tree (void)
{
    Fixture f = { 0 };
    GtkWidget *column_view;
    GListModel *model;
    g_autoptr (GtkTreeListRow) row = NULL;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);

    column_view = find_widget (GTK_WIDGET (f.list_base), GTK_TYPE_COLUMN_VIEW);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 3);
    /* Folders first: beta is the first row. */
    row = g_list_model_get_item (model, 0);
    gtk_tree_list_row_set_expanded (row, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 5);

    select_files (&f, (const char *[]) { "beta/b1.txt", "beta/b2.txt", NULL });
    activate (&f, "new-folder-with-selection");

    wait_for_field (&f);
    ITER_CONTEXT_WHILE (!exists ("beta/Selected Items/b1.txt") ||
                        !exists ("beta/Selected Items/b2.txt"));
    g_assert_false (exists ("Selected Items"));

    fixture_close (&f);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
}

/* Ctrl+Alt+N is New Folder with Selection. */
static void
test_with_selection_shortcut (void)
{
    Fixture f = { 0 };
    gboolean found = FALSE;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    select_files (&f, (const char *[]) { "gamma.txt", NULL });

    for (GtkWidget *widget = GTK_WIDGET (f.list_base);
         widget != NULL && !found;
         widget = gtk_widget_get_parent (widget))
    {
        g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

        for (guint i = 0; i < g_list_model_get_n_items (controllers) && !found; i++)
        {
            g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

            if (!GTK_IS_SHORTCUT_CONTROLLER (controller))
            {
                continue;
            }

            for (guint j = 0; j < g_list_model_get_n_items (G_LIST_MODEL (controller)) && !found; j++)
            {
                g_autoptr (GtkShortcut) shortcut = g_list_model_get_item (G_LIST_MODEL (controller), j);
                GtkShortcutTrigger *trigger = gtk_shortcut_get_trigger (shortcut);

                if (GTK_IS_KEYVAL_TRIGGER (trigger) &&
                    gtk_keyval_trigger_get_keyval (GTK_KEYVAL_TRIGGER (trigger)) == GDK_KEY_n &&
                    gtk_keyval_trigger_get_modifiers (GTK_KEYVAL_TRIGGER (trigger)) == (GDK_CONTROL_MASK | GDK_ALT_MASK))
                {
                    found = gtk_shortcut_action_activate (gtk_shortcut_get_action (shortcut), 0, widget, NULL);
                }
            }
        }
    }
    g_assert_true (found);

    wait_for_field (&f);
    ITER_CONTEXT_WHILE (!exists ("Selected Items/gamma.txt"));

    fixture_close (&f);
}

/* New Document shares upstream's ending with New Folder; it does not open
 * a name for editing. */
static void
test_new_document_untouched (void)
{
    Fixture f = { 0 };
    g_autofree char *uri = NULL;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    uri = nautilus_files_view_get_backing_uri (f.view);
    nautilus_files_view_new_file_with_initial_contents (f.view, uri, "notes.txt", "", 0);

    ITER_CONTEXT_WHILE (!exists ("notes.txt"));
    wait_ms (500);
    g_assert_null (peregrine_inline_rename_get_field (f.list_base));

    fixture_close (&f);
}

/* The free name skips taken ones. */
static void
test_free_name (void)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autofree char *uri = g_file_get_uri (location);
    g_autofree char *first = NULL;
    g_autofree char *third = NULL;
    g_autofree char *items = NULL;

    first = peregrine_new_folder_free_name (uri, FALSE);
    g_assert_cmpstr (first, ==, "Untitled Folder");

    make_folder ("Untitled Folder");
    make_file ("Untitled Folder 2");
    third = peregrine_new_folder_free_name (uri, FALSE);
    g_assert_cmpstr (third, ==, "Untitled Folder 3");

    items = peregrine_new_folder_free_name (uri, TRUE);
    g_assert_cmpstr (items, ==, "Selected Items");

    test_clear_tmp_dir ();
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;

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

    g_test_add_func ("/peregrine/new-folder/free-name", test_free_name);
    g_test_add_func ("/peregrine/new-folder/new-folder", test_new_folder);
    g_test_add_func ("/peregrine/new-folder/numbered", test_new_folder_numbered);
    g_test_add_func ("/peregrine/new-folder/escape", test_new_folder_escape);
    g_test_add_func ("/peregrine/new-folder/grid", test_new_folder_grid);
    g_test_add_func ("/peregrine/new-folder/with-selection", test_with_selection);
    g_test_add_func ("/peregrine/new-folder/with-selection-one", test_with_selection_one);
    g_test_add_func ("/peregrine/new-folder/with-selection-in-tree", test_with_selection_in_tree);
    g_test_add_func ("/peregrine/new-folder/with-selection-shortcut", test_with_selection_shortcut);
    g_test_add_func ("/peregrine/new-folder/new-document-untouched", test_new_document_untouched);

    return g_test_run ();
}

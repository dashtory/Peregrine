/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
#include <nautilus-view-info.h>
#include <nautilus-view-item.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-tree-drop.h"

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

static gboolean
count_frame (GtkWidget     *widget,
             GdkFrameClock *clock,
             gpointer       user_data)
{
    guint *frames = user_data;

    (*frames)++;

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

/* A cell of the row showing @position, which must be laid out. */
static NautilusViewCell *
get_cell (GtkWidget *column_view,
          guint      position)
{
    for (GtkWidget *child = gtk_widget_get_first_child (column_view);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "listview") != 0)
        {
            continue;
        }
        for (GtkWidget *row = gtk_widget_get_first_child (child);
             row != NULL;
             row = gtk_widget_get_next_sibling (row))
        {
            GtkWidget *cell = find_widget (row, NAUTILUS_TYPE_VIEW_CELL);

            if (gtk_widget_get_mapped (row) && cell != NULL &&
                nautilus_view_cell_get_position (NAUTILUS_VIEW_CELL (cell)) == position)
            {
                return NAUTILUS_VIEW_CELL (cell);
            }
        }
    }

    g_assert_not_reached ();
}

static GtkDropTarget *
get_drop_target (NautilusViewCell *cell)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (GTK_WIDGET (cell));

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (GTK_IS_DROP_TARGET (controller))
        {
            return GTK_DROP_TARGET (controller);
        }
    }

    g_assert_not_reached ();
}

static gboolean
shows_drop (GListModel *model,
            guint       position)
{
    g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, position);
    g_autoptr (NautilusViewItem) item = gtk_tree_list_row_get_item (row);
    gboolean drag_accept;

    g_object_get (item, "drag-accept", &drag_accept, NULL);

    return drag_accept;
}

static GFile *
get_file_at (GListModel *model,
             guint       position)
{
    g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, position);
    g_autoptr (NautilusViewItem) item = gtk_tree_list_row_get_item (row);

    return nautilus_file_get_location (nautilus_view_item_get_file (item));
}

static void
set_file_list (GValue *value,
               GFile  *file)
{
    g_autoptr (GSList) files = g_slist_prepend (NULL, file);

    g_value_init (value, GDK_TYPE_FILE_LIST);
    g_value_set_boxed (value, files);
}

/* In the tree: drop_dir, opened, holding inner_dir and inner_file; then
 * top_file. A drop beside a file inside an open folder goes into that
 * folder; upstream took it to the folder on view, the top of the tree, and
 * moved the file there. A folder dropped on itself goes nowhere (see
 * test_tree_drop_into_dragged). */
static void
test_tree_drop_into_open_folder (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) dir = g_file_get_child (location, "drop_dir");
    g_autoptr (GFile) inner_dir = g_file_get_child (dir, "inner_dir");
    g_autoptr (GFile) inner_file = g_file_get_child (dir, "inner_file");
    g_autoptr (GFile) top_file = g_file_get_child (location, "top_file");
    g_autoptr (GFileOutputStream) out1 = NULL;
    g_autoptr (GFileOutputStream) out2 = NULL;
    NautilusFilesView *files_view;
    GtkWidget *column_view;
    GListModel *model;
    g_autoptr (GtkTreeListRow) folder = NULL;
    NautilusViewCell *cell;
    GtkDropTarget *target;
    GdkDragAction action = 0;
    g_auto (GValue) value = G_VALUE_INIT;
    g_autoptr (NautilusViewItem) item = NULL;
    g_autoptr (GFile) item_location = NULL;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    g_assert_true (g_file_make_directory (dir, NULL, NULL));
    g_assert_true (g_file_make_directory (inner_dir, NULL, NULL));
    out1 = g_file_create (inner_file, G_FILE_CREATE_NONE, NULL, NULL);
    out2 = g_file_create (top_file, G_FILE_CREATE_NONE, NULL, NULL);

    gtk_window_set_default_size (window, 600, 400);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);
    nautilus_window_slot_open_location_full (slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    files_view = nautilus_window_slot_get_current_view (slot);
    if (nautilus_files_view_get_view_id (files_view) != NAUTILUS_VIEW_LIST_ID)
    {
        nautilus_files_view_change (files_view, NAUTILUS_VIEW_LIST_ID);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));
    column_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_COLUMN_VIEW);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 2);

    /* Folders first: drop_dir, then top_file. */
    folder = g_list_model_get_item (model, 0);
    gtk_tree_list_row_set_expanded (folder, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 4);
    wait_for_frames (column_view);

    /* The pointer comes over inner_file: drop_dir shows the drop and takes
     * it, and stops showing it when the pointer leaves. */
    cell = get_cell (column_view, 2);
    target = get_drop_target (cell);
    g_signal_emit_by_name (target, "enter", 10.0, 10.0, &action);
    g_assert_cmpint (action, !=, 0);
    g_assert_true (shows_drop (model, 0));
    g_assert_false (shows_drop (model, 2));
    g_signal_emit_by_name (target, "leave");
    g_assert_false (shows_drop (model, 0));

    set_file_list (&value, inner_file);
    item = peregrine_tree_drop_get_item (cell, &value);
    item_location = nautilus_file_get_location (nautilus_view_item_get_file (item));
    g_assert_true (g_file_equal (item_location, dir));
    g_clear_object (&item);
    g_clear_object (&item_location);
    g_value_unset (&value);

    /* inner_dir is dragged onto itself: until what is dragged is known,
     * it shows the drop; then nothing does, and the drop is its own,
     * which the view refuses. */
    cell = get_cell (column_view, 1);
    target = get_drop_target (cell);
    {
        g_autoptr (GFile) at_1 = get_file_at (model, 1);

        g_assert_true (g_file_equal (at_1, inner_dir));
    }
    g_signal_emit_by_name (target, "enter", 10.0, 10.0, &action);
    g_assert_true (shows_drop (model, 1));
    set_file_list (&value, inner_dir);
    item = peregrine_tree_drop_get_item (cell, &value);
    item_location = nautilus_file_get_location (nautilus_view_item_get_file (item));
    g_assert_true (g_file_equal (item_location, inner_dir));
    g_assert_true (peregrine_tree_drop_is_into_dragged (nautilus_view_item_get_file (item), &value));
    g_assert_false (shows_drop (model, 1));
    g_assert_false (shows_drop (model, 0));
    g_signal_emit_by_name (target, "leave");
    g_assert_false (shows_drop (model, 0));
    g_assert_false (shows_drop (model, 1));
    g_clear_object (&item);
    g_clear_object (&item_location);
    g_value_unset (&value);

    /* A file at the top is left to the view, as upstream does. */
    cell = get_cell (column_view, 3);
    target = get_drop_target (cell);
    action = 0;
    g_signal_emit_by_name (target, "enter", 10.0, 10.0, &action);
    g_assert_cmpint (action, ==, 0);
    g_assert_false (shows_drop (model, 3));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

static void
set_file_list_2 (GValue *value,
                 GFile  *first,
                 GFile  *second)
{
    g_autoptr (GSList) files = g_slist_prepend (g_slist_prepend (NULL, second), first);

    g_value_init (value, GDK_TYPE_FILE_LIST);
    g_value_set_boxed (value, files);
}

/* The location of the item a drop on @cell goes into, given @value. */
static GFile *
get_drop_location (NautilusViewCell *cell,
                   const GValue     *value)
{
    g_autoptr (NautilusViewItem) item = peregrine_tree_drop_get_item (cell, value);

    return nautilus_file_get_location (nautilus_view_item_get_file (item));
}

/* In the tree, a_dir and b_dir opened:
 *   0 a_dir, 1 b_dir, 2 c_file (in b_dir), 3 e_file (in a_dir), 4 f_dir, 5 z_file.
 * Nothing goes into what is dragged: a selection dropped on one of its
 * own folders, or a folder dropped on something inside it, lights nothing
 * up and is refused, instead of starting a move that fails with "Folder
 * Cannot Be Moved Into Itself". Upstream checked only the first dragged
 * file. */
static void
test_tree_drop_into_dragged (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) a_dir = g_file_get_child (location, "a_dir");
    g_autoptr (GFile) b_dir = g_file_get_child (a_dir, "b_dir");
    g_autoptr (GFile) c_file = g_file_get_child (b_dir, "c_file");
    g_autoptr (GFile) e_file = g_file_get_child (a_dir, "e_file");
    g_autoptr (GFile) f_dir = g_file_get_child (location, "f_dir");
    g_autoptr (GFile) z_file = g_file_get_child (location, "z_file");
    g_autoptr (GFileOutputStream) out1 = NULL;
    g_autoptr (GFileOutputStream) out2 = NULL;
    g_autoptr (GFileOutputStream) out3 = NULL;
    NautilusFilesView *files_view;
    GtkWidget *column_view;
    GListModel *model;
    NautilusViewCell *cell;
    GtkDropTarget *target;
    GdkDragAction action = 0;
    g_auto (GValue) value = G_VALUE_INIT;
    g_auto (GValue) text = G_VALUE_INIT;
    g_autoptr (NautilusFile) b_dir_file = nautilus_file_get (b_dir);
    g_autoptr (NautilusFile) f_dir_file = nautilus_file_get (f_dir);

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    g_assert_true (g_file_make_directory (a_dir, NULL, NULL));
    g_assert_true (g_file_make_directory (b_dir, NULL, NULL));
    g_assert_true (g_file_make_directory (f_dir, NULL, NULL));
    out1 = g_file_create (c_file, G_FILE_CREATE_NONE, NULL, NULL);
    out2 = g_file_create (e_file, G_FILE_CREATE_NONE, NULL, NULL);
    out3 = g_file_create (z_file, G_FILE_CREATE_NONE, NULL, NULL);

    gtk_window_set_default_size (window, 600, 400);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);
    nautilus_window_slot_open_location_full (slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    files_view = nautilus_window_slot_get_current_view (slot);
    if (nautilus_files_view_get_view_id (files_view) != NAUTILUS_VIEW_LIST_ID)
    {
        nautilus_files_view_change (files_view, NAUTILUS_VIEW_LIST_ID);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));
    column_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_COLUMN_VIEW);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 3);
    {
        g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, 0);

        gtk_tree_list_row_set_expanded (row, TRUE);
    }
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 5);
    {
        g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, 1);

        gtk_tree_list_row_set_expanded (row, TRUE);
    }
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 6);
    wait_for_frames (column_view);
    {
        g_autoptr (GFile) at_1 = get_file_at (model, 1);
        g_autoptr (GFile) at_2 = get_file_at (model, 2);
        g_autoptr (GFile) at_4 = get_file_at (model, 4);

        g_assert_true (g_file_equal (at_1, b_dir));
        g_assert_true (g_file_equal (at_2, c_file));
        g_assert_true (g_file_equal (at_4, f_dir));
    }

    /* f_dir and b_dir are dragged onto b_dir: it lights up until what is
     * dragged is known, then nothing does, and the drop stays b_dir's own. */
    cell = get_cell (column_view, 1);
    target = get_drop_target (cell);
    g_signal_emit_by_name (target, "enter", 10.0, 10.0, &action);
    g_assert_true (shows_drop (model, 1));
    set_file_list_2 (&value, f_dir, b_dir);
    {
        g_autoptr (GFile) into = get_drop_location (cell, &value);

        g_assert_true (g_file_equal (into, b_dir));
    }
    g_assert_false (shows_drop (model, 0));
    g_assert_false (shows_drop (model, 1));
    g_assert_true (peregrine_tree_drop_is_into_dragged (b_dir_file, &value));
    g_signal_emit_by_name (target, "leave");
    g_value_unset (&value);

    /* a_dir is dragged onto c_file, inside it: b_dir lights up as the
     * folder c_file is in, until what is dragged is known. */
    cell = get_cell (column_view, 2);
    target = get_drop_target (cell);
    g_signal_emit_by_name (target, "enter", 10.0, 10.0, &action);
    g_assert_true (shows_drop (model, 1));
    set_file_list (&value, a_dir);
    {
        g_autoptr (GFile) into = get_drop_location (cell, &value);

        g_assert_true (g_file_equal (into, c_file));
    }
    g_assert_false (shows_drop (model, 0));
    g_assert_false (shows_drop (model, 1));
    g_assert_false (shows_drop (model, 2));
    g_assert_true (peregrine_tree_drop_is_into_dragged (b_dir_file, &value));
    g_signal_emit_by_name (target, "leave");
    g_value_unset (&value);

    /* What is not dragged still takes drops, and a dragged file is no
     * target of its own: e_file and z_file dropped on e_file go into
     * a_dir, b_dir onto f_dir into f_dir. */
    cell = get_cell (column_view, 3);
    target = get_drop_target (cell);
    g_signal_emit_by_name (target, "enter", 10.0, 10.0, &action);
    set_file_list_2 (&value, e_file, z_file);
    {
        g_autoptr (GFile) into = get_drop_location (cell, &value);

        g_assert_true (g_file_equal (into, a_dir));
    }
    g_assert_true (shows_drop (model, 0));
    g_signal_emit_by_name (target, "leave");
    g_value_unset (&value);

    cell = get_cell (column_view, 4);
    set_file_list (&value, b_dir);
    {
        g_autoptr (GFile) into = get_drop_location (cell, &value);

        g_assert_true (g_file_equal (into, f_dir));
    }
    g_assert_false (peregrine_tree_drop_is_into_dragged (f_dir_file, &value));
    g_value_unset (&value);

    /* Until what is dragged is known, and for text, nothing is refused. */
    g_assert_false (peregrine_tree_drop_is_into_dragged (b_dir_file, NULL));
    g_value_init (&text, G_TYPE_STRING);
    g_value_set_string (&text, g_file_peek_path (b_dir));
    g_assert_false (peregrine_tree_drop_is_into_dragged (b_dir_file, &text));

    gtk_window_destroy (window);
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
        g_message ("list view tests don't work inside a sandbox.");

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

    g_test_add_func ("/peregrine/list-view/tree-drop-into-open-folder",
                     test_tree_drop_into_open_folder);
    g_test_add_func ("/peregrine/list-view/tree-drop-into-dragged",
                     test_tree_drop_into_dragged);

    return g_test_run ();
}

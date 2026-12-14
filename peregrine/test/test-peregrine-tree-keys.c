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
#include <nautilus-list-view.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-tree-keys.h"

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

/* Presses @keyval the way the list view takes it: through the shortcut it
 * sets up for the tree. GTK cannot be sent key events in a test. */
static gboolean
press (GtkWidget *list_view,
       guint      keyval)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (list_view);

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (!GTK_IS_SHORTCUT_CONTROLLER (controller))
        {
            continue;
        }

        for (guint j = 0; j < g_list_model_get_n_items (G_LIST_MODEL (controller)); j++)
        {
            g_autoptr (GtkShortcut) shortcut = g_list_model_get_item (G_LIST_MODEL (controller), j);
            GtkShortcutTrigger *trigger = gtk_shortcut_get_trigger (shortcut);

            if (GTK_IS_KEYVAL_TRIGGER (trigger) &&
                gtk_keyval_trigger_get_keyval (GTK_KEYVAL_TRIGGER (trigger)) == keyval &&
                gtk_keyval_trigger_get_modifiers (GTK_KEYVAL_TRIGGER (trigger)) == 0)
            {
                return gtk_shortcut_action_activate (gtk_shortcut_get_action (shortcut), 0, list_view, NULL);
            }
        }
    }

    g_assert_not_reached ();
}

static gboolean
is_expanded (GListModel *model,
             guint       position)
{
    g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, position);

    return gtk_tree_list_row_get_expanded (row);
}

/* Three folders with a file each, and a file beside them. With the three
 * selected, Right opens them all and Left closes them all; upstream opened
 * and closed only the row the keyboard was on. */
static void
test_right_left_on_selected_folders (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    NautilusFilesView *files_view;
    GtkWidget *list_view;
    GtkWidget *column_view;
    GListModel *model;
    GtkSelectionModel *selection;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    for (guint i = 0; i < 3; i++)
    {
        g_autofree char *name = g_strdup_printf ("keys_dir_%u", i);
        g_autoptr (GFile) dir = g_file_get_child (location, name);
        g_autoptr (GFile) child = g_file_get_child (dir, "child");
        g_autoptr (GFileOutputStream) out = NULL;

        g_assert_true (g_file_make_directory (dir, NULL, NULL));
        out = g_file_create (child, G_FILE_CREATE_NONE, NULL, NULL);
        g_assert_nonnull (out);
    }
    {
        g_autoptr (GFile) file = g_file_get_child (location, "keys_file");
        g_autoptr (GFileOutputStream) out = g_file_create (file, G_FILE_CREATE_NONE, NULL, NULL);

        g_assert_nonnull (out);
    }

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
    list_view = find_widget (GTK_WIDGET (slot), NAUTILUS_TYPE_LIST_VIEW);
    column_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_COLUMN_VIEW);
    g_assert_nonnull (list_view);
    g_assert_nonnull (column_view);
    selection = gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view));
    model = G_LIST_MODEL (selection);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 4);

    /* Folders first: the three, then the file. Only files selected: the
     * key is not Peregrine's. */
    gtk_selection_model_select_item (selection, 3, TRUE);
    g_assert_false (peregrine_tree_keys_press (GTK_COLUMN_VIEW (column_view), GDK_KEY_Right));
    g_assert_false (peregrine_tree_keys_press (GTK_COLUMN_VIEW (column_view), GDK_KEY_Left));

    gtk_selection_model_select_range (selection, 0, 3, TRUE);
    g_assert_true (press (list_view, GDK_KEY_Right));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 7);
    /* Each folder is followed by its file now. */
    g_assert_true (is_expanded (model, 0));
    g_assert_true (is_expanded (model, 2));
    g_assert_true (is_expanded (model, 4));
    /* Open already: nothing for Peregrine to do. */
    g_assert_false (peregrine_tree_keys_press (GTK_COLUMN_VIEW (column_view), GDK_KEY_Right));

    /* The folders are still the selection; a file inside one joins it. */
    g_assert_true (gtk_selection_model_is_selected (selection, 0));
    g_assert_true (gtk_selection_model_is_selected (selection, 2));
    g_assert_true (gtk_selection_model_is_selected (selection, 4));
    gtk_selection_model_select_item (selection, 1, FALSE);
    g_assert_true (press (list_view, GDK_KEY_Left));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) > 4);
    g_assert_false (is_expanded (model, 0));
    g_assert_false (is_expanded (model, 1));
    g_assert_false (is_expanded (model, 2));

    /* Right to left, the keys swap, as upstream's do. */
    gtk_widget_set_direction (column_view, GTK_TEXT_DIR_RTL);
    g_assert_false (peregrine_tree_keys_press (GTK_COLUMN_VIEW (column_view), GDK_KEY_Right));
    g_assert_true (peregrine_tree_keys_press (GTK_COLUMN_VIEW (column_view), GDK_KEY_Left));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 7);

    gtk_window_destroy (window);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
    gtk_settings_reset_property (gtk_settings_get_default (), "gtk-enable-animations");
    test_clear_tmp_dir ();
}

#define PLACE_DIRS 30
#define PLACE_CHILDREN 8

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

    /* Not ITER_CONTEXT_WHILE: thumbnails and file monitors of this many
     * files turn the loop more often than it allows between two frames. */
    while (frames < 4)
    {
        g_main_context_iteration (NULL, TRUE);
    }
    gtk_widget_remove_tick_callback (widget, id);
}

/* The row widget that shows @item now, or %NULL if it is off screen. */
static GtkWidget *
find_row_of (GtkWidget      *column_view,
             GtkTreeListRow *item)
{
    guint position = gtk_tree_list_row_get_position (item);
    GtkWidget *list = NULL;

    for (GtkWidget *child = gtk_widget_get_first_child (column_view);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "listview") == 0)
        {
            list = child;
        }
    }
    g_assert_nonnull (list);

    for (GtkWidget *row = gtk_widget_get_first_child (list);
         row != NULL;
         row = gtk_widget_get_next_sibling (row))
    {
        GtkWidget *cell = find_widget (row, NAUTILUS_TYPE_VIEW_CELL);

        if (cell != NULL && gtk_widget_get_mapped (row) &&
            nautilus_view_cell_get_position (NAUTILUS_VIEW_CELL (cell)) == position)
        {
            return row;
        }
    }

    return NULL;
}

static double
get_row_y (GtkWidget      *column_view,
           GtkTreeListRow *item)
{
    GtkWidget *row = find_row_of (column_view, item);
    graphene_rect_t bounds;

    g_assert_nonnull (row);
    g_assert_true (gtk_widget_compute_bounds (row, column_view, &bounds));

    return bounds.origin.y;
}

/* In a list scrolled part of the way, three selected folders on screen
 * open downwards: the topmost of them stays where it is, with the keyboard
 * on it, and the new rows come below. GTK keeps the row in the middle of
 * the view in place instead, so the folders above it went up and out of
 * sight. Closing them again leaves the topmost one in place too. */
static void
test_right_left_keep_place (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    NautilusFilesView *files_view;
    GtkWidget *list_view;
    GtkWidget *column_view;
    GtkWidget *scrolled_window;
    GtkAdjustment *adjustment;
    GListModel *model;
    GtkSelectionModel *selection;
    g_autoptr (GtkTreeListRow) top = NULL;
    GtkWidget *focus;
    double y;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    for (guint i = 0; i < PLACE_DIRS; i++)
    {
        g_autofree char *name = g_strdup_printf ("place_dir_%02u", i);
        g_autoptr (GFile) dir = g_file_get_child (location, name);

        g_assert_true (g_file_make_directory (dir, NULL, NULL));
        for (guint j = 0; j < PLACE_CHILDREN; j++)
        {
            g_autofree char *child_name = g_strdup_printf ("child_%u", j);
            g_autoptr (GFile) child = g_file_get_child (dir, child_name);
            g_autoptr (GFileOutputStream) out = g_file_create (child, G_FILE_CREATE_NONE, NULL, NULL);

            g_assert_nonnull (out);
        }
    }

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
    list_view = find_widget (GTK_WIDGET (slot), NAUTILUS_TYPE_LIST_VIEW);
    column_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_COLUMN_VIEW);
    g_assert_nonnull (list_view);
    g_assert_nonnull (column_view);
    selection = gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view));
    model = G_LIST_MODEL (selection);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < PLACE_DIRS);
    wait_for_frames (column_view);

    /* Part of the way down, with the three folders in the upper half. */
    scrolled_window = gtk_widget_get_ancestor (column_view, GTK_TYPE_SCROLLED_WINDOW);
    adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled_window));
    gtk_adjustment_set_value (adjustment,
                              (gtk_adjustment_get_upper (adjustment) - gtk_adjustment_get_page_size (adjustment)) / 2);
    wait_for_frames (column_view);
    for (guint i = 0; i < PLACE_DIRS && top == NULL; i++)
    {
        g_autoptr (GtkTreeListRow) item = g_list_model_get_item (model, i);
        GtkWidget *row = find_row_of (column_view, item);
        graphene_rect_t bounds;

        if (row != NULL && gtk_widget_compute_bounds (row, column_view, &bounds) && bounds.origin.y > 40)
        {
            /* The keyboard on the last of the three, as after Shift and Down. */
            gtk_selection_model_select_range (selection, i, 3, TRUE);
            gtk_widget_grab_focus (column_view);
            gtk_column_view_scroll_to (GTK_COLUMN_VIEW (column_view), i + 2, NULL, GTK_LIST_SCROLL_FOCUS, NULL);
            top = g_steal_pointer (&item);
        }
    }
    g_assert_nonnull (top);
    wait_for_frames (column_view);
    y = get_row_y (column_view, top);

    g_assert_true (press (list_view, GDK_KEY_Right));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < PLACE_DIRS + 3 * PLACE_CHILDREN);
    wait_for_frames (column_view);
    g_assert_cmpfloat_with_epsilon (get_row_y (column_view, top), y, 1);
    focus = gtk_root_get_focus (GTK_ROOT (window));
    g_assert_true (focus == find_row_of (column_view, top));

    g_assert_true (press (list_view, GDK_KEY_Left));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) > PLACE_DIRS);
    wait_for_frames (column_view);
    g_assert_cmpfloat_with_epsilon (get_row_y (column_view, top), y, 1);
    focus = gtk_root_get_focus (GTK_ROOT (window));
    g_assert_true (focus == find_row_of (column_view, top));

    gtk_window_destroy (window);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
    gtk_settings_reset_property (gtk_settings_get_default (), "gtk-enable-animations");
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

    g_test_add_func ("/peregrine/list-view/right-left-on-selected-folders",
                     test_right_left_on_selected_folders);
    g_test_add_func ("/peregrine/list-view/right-left-keep-place",
                     test_right_left_keep_place);

    return g_test_run ();
}

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <gtk/gtk.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-name-cell.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
#include <nautilus-view-info.h>
#include <nautilus-view-item.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-spring.h"

/* A folder hovered during a drag opens after a moment. The timer that
 * opens it stops when the pointer leaves its row; under X11 a drop sends
 * no leave, so a drop stops it too. A drop on a row did; one on the view,
 * beside the rows, did not: the folder under the pointer opened after
 * the drop, or, once the drop had moved its row away, the timer ran on a
 * freed row and the app crashed. The folder blinks before it opens
 * (peregrine-spring.c), so a timer left running shows as a blink. */

static GtkWidget *
find_widget (GtkWidget *widget,
             GType      type)
{
    if (g_type_is_a (G_OBJECT_TYPE (widget), type))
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

static GObject *
find_controller (GtkWidget *widget,
                 GType      type)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (g_type_is_a (G_OBJECT_TYPE (controller), type))
        {
            return controller;
        }
    }

    return NULL;
}

static gboolean
count_frame (GtkWidget     *widget,
             GdkFrameClock *frame_clock,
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

/* Waits up to @ms for @widget to get @css_class. By the clock, not by
 * ITER_CONTEXT_WHILE (), which gives up after 100 turns of the main loop:
 * in the full display suite other tests' windows wake this one, and the
 * turns run out before the time does. */
static gboolean
wait_for_class (GtkWidget  *widget,
                const char *css_class,
                guint       ms)
{
    gint64 end = g_get_monotonic_time () + ms * 1000;

    while (!gtk_widget_has_css_class (widget, css_class) && g_get_monotonic_time () < end)
    {
        g_main_context_iteration (NULL, FALSE);
        g_usleep (1000);
    }

    return gtk_widget_has_css_class (widget, css_class);
}

/* The name cell of the file called @name. */
static GtkWidget *
find_name_cell (GtkWidget  *widget,
                const char *name)
{
    if (NAUTILUS_IS_NAME_CELL (widget))
    {
        g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (NAUTILUS_VIEW_CELL (widget));

        if (item != NULL && g_strcmp0 (nautilus_file_get_name (nautilus_view_item_get_file (item)), name) == 0)
        {
            return widget;
        }
    }
    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_name_cell (child, name);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static void
test_drop_on_view_stops_hover (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    NautilusWindowSlot *slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    NautilusFilesView *files_view;
    GtkWidget *column_view;
    GtkWidget *list_base;
    GtkWidget *cell;
    GtkWidget *row;
    GObject *hover;
    GObject *view_drop;
    g_auto (GValue) value = G_VALUE_INIT;
    g_autoslist (GFile) files = NULL;
    gboolean accepted = TRUE;

    file_hierarchy_create ((char *[]) { "folder/", "file", NULL }, "");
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
    ITER_CONTEXT_WHILE ((column_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_COLUMN_VIEW)) == NULL);
    ITER_CONTEXT_WHILE ((cell = find_name_cell (column_view, "folder")) == NULL);
    wait_for_frames (column_view);
    list_base = find_widget (GTK_WIDGET (slot), NAUTILUS_TYPE_LIST_BASE);

    /* The pointer of a drag comes onto the folder's row and moves in it.
     * The row watches the drag, not the cell. */
    row = gtk_widget_get_parent (gtk_widget_get_parent (cell));
    hover = find_controller (row, GTK_TYPE_DROP_CONTROLLER_MOTION);
    g_assert_nonnull (hover);
    g_signal_emit_by_name (hover, "enter", 2.0, 2.0);
    g_signal_emit_by_name (hover, "motion", 40.0, 2.0);

    /* It drops on the view. */
    view_drop = find_controller (list_base, GTK_TYPE_DROP_TARGET);
    g_assert_nonnull (view_drop);
    files = g_slist_append (NULL, g_file_get_child (location, "file"));
    g_value_init (&value, GDK_TYPE_FILE_LIST);
    g_value_set_boxed (&value, files);
    g_signal_emit_by_name (view_drop, "drop", &value, 300.0, 300.0, &accepted);

    /* The folder neither blinks nor opens, however long the pointer rests. */
    g_assert_false (wait_for_class (row, PEREGRINE_SPRING_BLINK_CLASS,
                                    2 * (PEREGRINE_SPRING_DELAY_MS +
                                         2 * PEREGRINE_SPRING_BLINKS * PEREGRINE_SPRING_BLINK_MS)));

    gtk_window_destroy (window);
    g_object_unref (slot);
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

    peregrine_init ();

    g_test_add_func ("/peregrine/list-view/drop-on-view-stops-hover",
                     test_drop_on_view_stops_hover);

    return g_test_run ();
}

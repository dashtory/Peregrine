/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-enums.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-grid-cell.h>
#include <nautilus-image.h>
#include <nautilus-list-base.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
#include <nautilus-view-info.h>
#include <nautilus-view-item.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-grid-hit.h"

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

/* AdwApplication loads upstream's style.css at startup, which tests skip. */
static void
load_upstream_css (void)
{
    g_autoptr (GtkCssProvider) provider = gtk_css_provider_new ();

    gtk_css_provider_load_from_resource (provider, "/org/gnome/nautilus/style.css");
    gtk_style_context_add_provider_for_display (gdk_display_get_default (),
                                                GTK_STYLE_PROVIDER (provider),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

static GtkWidget *
show_grid (GtkWindow           *window,
           NautilusWindowSlot **slot_out,
           guint                n_items,
           int                  width)
{
    NautilusWindowSlot *slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    NautilusFilesView *files_view;
    GtkWidget *grid = NULL;
    GtkWidget *item = NULL;

    gtk_window_set_default_size (window, width, 500);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);

    nautilus_window_slot_open_location_full (slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    files_view = nautilus_window_slot_get_current_view (slot);
    if (nautilus_files_view_get_view_id (files_view) != NAUTILUS_VIEW_GRID_ID)
    {
        nautilus_files_view_change (files_view, NAUTILUS_VIEW_GRID_ID);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));
    ITER_CONTEXT_WHILE ((grid = find_widget (GTK_WIDGET (slot), GTK_TYPE_GRID_VIEW)) == NULL);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (G_LIST_MODEL (gtk_grid_view_get_model (GTK_GRID_VIEW (grid)))) < n_items ||
                        (item = gtk_widget_get_first_child (grid)) == NULL ||
                        gtk_widget_get_width (item) == 0);
    wait_for_frames (grid);

    *slot_out = slot;

    return grid;
}

static GtkWidget *
find_name (GtkWidget *cell)
{
    for (GtkWidget *child = gtk_widget_get_first_child (cell);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (gtk_widget_has_css_class (child, "icon-ui-labels-box"))
        {
            return gtk_widget_get_first_child (child);
        }
    }

    g_assert_not_reached ();
}

/* The grid cell showing the file called @name. */
static GtkWidget *
find_cell (GtkWidget  *grid,
           const char *name)
{
    for (GtkWidget *child = gtk_widget_get_first_child (grid);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *cell = gtk_widget_get_first_child (child);

        if (NAUTILUS_IS_GRID_CELL (cell) && gtk_widget_get_mapped (cell) &&
            g_strcmp0 (gtk_label_get_text (GTK_LABEL (find_name (cell))), name) == 0)
        {
            return cell;
        }
    }

    g_assert_not_reached ();
}

static graphene_rect_t
bounds_in (GtkWidget *widget,
           GtkWidget *target)
{
    graphene_rect_t bounds;

    g_assert_true (gtk_widget_compute_bounds (widget, target, &bounds));

    return bounds;
}

/* Whether the pointer at (@x, @y) of @grid lands on @cell. */
static gboolean
picks_cell (GtkWidget *grid,
            GtkWidget *cell,
            double     x,
            double     y)
{
    GtkWidget *picked = gtk_widget_pick (grid, x, y, GTK_PICK_DEFAULT);

    g_assert_nonnull (picked);
    g_test_message ("(%.0f, %.0f) picks %s", x, y, G_OBJECT_TYPE_NAME (picked));

    return picked == cell || gtk_widget_is_ancestor (picked, cell);
}

static gboolean
picks_grid (GtkWidget *grid,
            double     x,
            double     y)
{
    return gtk_widget_pick (grid, x, y, GTK_PICK_DEFAULT) == grid;
}

/* An item in the grid takes the pointer only on its icon and on its name's
 * text: anywhere else in its column is the grid's empty space. A press that
 * started on the icon keeps the whole item until the button comes up. A
 * shortened name still shows in full in a tooltip. */
static void
test_hit_icon_and_name (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autofree char *long_name = g_strnfill (120, 'x');
    g_autoptr (GFile) long_file = g_file_get_child (location, long_name);
    g_autoptr (GFileOutputStream) stream = NULL;
    g_autoptr (GtkTooltip) tooltip = NULL;
    GtkWidget *grid;
    GtkWidget *cell;
    GtkWidget *icon = NULL;
    graphene_rect_t icon_box, name_box, cell_box;
    gboolean answered = FALSE;

    create_multiple_files ("a", 3);
    stream = g_file_create (long_file, G_FILE_CREATE_NONE, NULL, NULL);
    g_assert_nonnull (stream);
    g_assert_true (g_output_stream_close (G_OUTPUT_STREAM (stream), NULL, NULL));
    grid = show_grid (window, &slot, 4, 800);

    cell = find_cell (grid, "a_file_1");
    for (GtkWidget *child = gtk_widget_get_first_child (cell); child != NULL; child = gtk_widget_get_next_sibling (child))
    {
        if (NAUTILUS_IS_IMAGE (child))
        {
            icon = child;
        }
    }
    g_assert_nonnull (icon);
    icon_box = bounds_in (icon, grid);
    name_box = bounds_in (find_name (cell), grid);
    cell_box = bounds_in (cell, grid);
    g_assert_cmpfloat (name_box.origin.x, >, cell_box.origin.x + 2);

    /* The icon and the name. */
    g_assert_true (picks_cell (grid, cell,
                               icon_box.origin.x + icon_box.size.width / 2,
                               icon_box.origin.y + icon_box.size.height / 2));
    g_assert_true (picks_cell (grid, cell,
                               name_box.origin.x + name_box.size.width / 2,
                               name_box.origin.y + name_box.size.height / 2));

    /* Beside the icon, and at the name's height by the item's edge. */
    g_assert_true (picks_grid (grid,
                               icon_box.origin.x - 4,
                               icon_box.origin.y + icon_box.size.height / 2));
    g_assert_true (picks_grid (grid,
                               cell_box.origin.x + 1,
                               name_box.origin.y + name_box.size.height / 2));

    /* While a press that began on the item lasts. */
    peregrine_grid_hit_set_pressed_for_test (cell);
    g_assert_true (picks_cell (grid, cell,
                               icon_box.origin.x - 4,
                               icon_box.origin.y + icon_box.size.height / 2));
    peregrine_grid_hit_set_pressed_for_test (NULL);
    g_assert_true (picks_grid (grid,
                               icon_box.origin.x - 4,
                               icon_box.origin.y + icon_box.size.height / 2));

    /* The tooltip of a shortened name. */
    cell = find_cell (grid, long_name);
    g_assert_true (pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (find_name (cell)))));
    name_box = bounds_in (find_name (cell), cell);
    tooltip = g_object_new (GTK_TYPE_TOOLTIP, NULL);
    g_signal_emit_by_name (cell, "query-tooltip",
                           (int) (name_box.origin.x + name_box.size.width / 2),
                           (int) (name_box.origin.y + name_box.size.height / 2),
                           FALSE, tooltip, &answered);
    g_assert_true (answered);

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
    load_upstream_css ();
    peregrine_init ();

    g_test_add_func ("/peregrine/grid-view/hit-icon-and-name", test_hit_icon_and_name);

    return g_test_run ();
}

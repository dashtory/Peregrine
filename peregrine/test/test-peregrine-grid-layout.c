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
#include <nautilus-list-base.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"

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

/* The items of the grid's first row, left to right. */
static GPtrArray *
get_first_row (GtkWidget *grid)
{
    GPtrArray *row = g_ptr_array_new ();
    double top = G_MAXDOUBLE;

    for (GtkWidget *child = gtk_widget_get_first_child (grid);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        graphene_rect_t bounds;

        if (g_strcmp0 (gtk_widget_get_css_name (child), "child") != 0 ||
            !gtk_widget_get_mapped (child) ||
            !gtk_widget_compute_bounds (child, grid, &bounds))
        {
            continue;
        }

        if (bounds.origin.y < top - 0.5)
        {
            top = bounds.origin.y;
            g_ptr_array_set_size (row, 0);
        }
        if (G_APPROX_VALUE (bounds.origin.y, top, 0.5))
        {
            g_ptr_array_add (row, child);
        }
    }

    return row;
}

static int
compare_x (gconstpointer a,
           gconstpointer b)
{
    GtkWidget *grid = gtk_widget_get_parent (*(GtkWidget **) a);
    graphene_point_t pa, pb;

    g_assert_true (gtk_widget_compute_point (*(GtkWidget **) a, grid, &GRAPHENE_POINT_INIT (0, 0), &pa));
    g_assert_true (gtk_widget_compute_point (*(GtkWidget **) b, grid, &GRAPHENE_POINT_INIT (0, 0), &pb));

    return (pa.x > pb.x) - (pa.x < pb.x);
}

/* Every item of the first row is @pitch wide and @pitch after the one
 * before it; the first starts 10px from the grid's border box. Returns how
 * many items the row holds. */
static guint
check_pitch (GtkWidget *grid,
             int        pitch)
{
    g_autoptr (GPtrArray) row = get_first_row (grid);
    graphene_rect_t grid_box;

    g_ptr_array_sort (row, compare_x);
    g_assert_cmpuint (row->len, >=, 2);
    g_assert_true (gtk_widget_compute_bounds (grid, grid, &grid_box));

    for (guint i = 0; i < row->len; i++)
    {
        graphene_rect_t bounds;

        g_assert_true (gtk_widget_compute_bounds (row->pdata[i], grid, &bounds));
        g_test_message ("item %u at %.1f, %.1f wide", i, bounds.origin.x, bounds.size.width);
        g_assert_cmpfloat_with_epsilon (bounds.size.width, pitch, 0.5);
        g_assert_cmpfloat_with_epsilon (bounds.origin.x - grid_box.origin.x, 10 + i * pitch, 0.5);
    }

    return row->len;
}

/* Counts painted frames in which an item of the first row was not at its
 * place on the pitch: the spare width must go to the padding before GTK
 * draws, or the columns spread for a frame. */
typedef struct
{
    GtkWidget *grid;
    int pitch;
    guint frames;
    guint wrong_frames;
} FrameCheck;

static void
check_painted_frame (GdkFrameClock *clock,
                     FrameCheck    *check)
{
    g_autoptr (GPtrArray) row = get_first_row (check->grid);
    graphene_rect_t grid_box;

    g_ptr_array_sort (row, compare_x);
    g_assert_true (gtk_widget_compute_bounds (check->grid, check->grid, &grid_box));
    check->frames++;
    for (guint i = 0; i < row->len; i++)
    {
        graphene_rect_t bounds;

        g_assert_true (gtk_widget_compute_bounds (row->pdata[i], check->grid, &bounds));
        if (!G_APPROX_VALUE (bounds.origin.x - grid_box.origin.x, 10 + i * check->pitch, 0.5))
        {
            check->wrong_frames++;
            return;
        }
    }
}

/* The columns keep one pitch whatever the window's width; only the number
 * of columns follows the width, and the rest of the row stays empty. */
static void
test_fixed_columns (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusListBase *list_base;
    GtkWidget *grid;
    guint narrow, wide;
    FrameCheck check = { 0 };
    GdkFrameClock *clock;
    gulong handler;

    create_multiple_files ("grid", 12);
    grid = show_grid (window, &slot, 12, 600);

    narrow = check_pitch (grid, 110);

    /* Through widths that change the spare part and the number of columns,
     * watching every frame drawn on the way. */
    check.grid = grid;
    check.pitch = 110;
    clock = gtk_widget_get_frame_clock (grid);
    handler = g_signal_connect (clock, "after-paint", G_CALLBACK (check_painted_frame), &check);
    for (int width = 610; width <= 760; width += 15)
    {
        gtk_window_set_default_size (window, width, 500);
        ITER_CONTEXT_WHILE (gtk_widget_get_width (GTK_WIDGET (window)) != width);
        wait_for_frames (grid);
    }
    g_signal_handler_disconnect (clock, handler);
    g_test_message ("%u of %u frames with spread columns", check.wrong_frames, check.frames);
    g_assert_cmpuint (check.frames, >, 0);
    g_assert_cmpuint (check.wrong_frames, ==, 0);
    wide = check_pitch (grid, 110);
    g_assert_cmpuint (wide, >, narrow);

    /* Right to left, the columns start at the right edge and the spare
     * width is on the left. */
    gtk_widget_set_direction (grid, GTK_TEXT_DIR_RTL);
    wait_for_frames (grid);
    {
        GtkWidget *first = gtk_widget_get_first_child (grid);
        graphene_rect_t grid_box, bounds;

        g_assert_true (gtk_widget_compute_bounds (grid, grid, &grid_box));
        g_assert_true (gtk_widget_compute_bounds (first, grid, &bounds));
        g_assert_cmpfloat_with_epsilon (grid_box.origin.x + grid_box.size.width - (bounds.origin.x + bounds.size.width),
                                        10, 0.5);
    }
    gtk_widget_set_direction (grid, GTK_TEXT_DIR_NONE);
    wait_for_frames (grid);

    list_base = NAUTILUS_LIST_BASE (gtk_widget_get_ancestor (grid, NAUTILUS_TYPE_LIST_BASE));
    nautilus_list_base_set_zoom_level (list_base, NAUTILUS_GRID_ZOOM_LEVEL_MEDIUM);
    wait_for_frames (grid);
    check_pitch (grid, 142);

    gtk_window_destroy (window);
    g_settings_reset (nautilus_icon_view_preferences, NAUTILUS_PREFERENCES_ICON_VIEW_DEFAULT_ZOOM_LEVEL);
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

    g_test_add_func ("/peregrine/grid-view/fixed-columns", test_fixed_columns);

    return g_test_run ();
}

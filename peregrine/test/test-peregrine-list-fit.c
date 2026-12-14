/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <math.h>
#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-enums.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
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

static GtkWidget *
get_list_view (GtkWidget *column_view)
{
    for (GtkWidget *child = gtk_widget_get_first_child (column_view);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "listview") == 0)
        {
            return child;
        }
    }

    g_assert_not_reached ();
}

/* Visible rows of the list, in widget order. */
static GPtrArray *
get_mapped_rows (GtkWidget *list_view)
{
    GPtrArray *rows = g_ptr_array_new ();

    for (GtkWidget *child = gtk_widget_get_first_child (list_view);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "row") == 0 &&
            gtk_widget_get_mapped (child))
        {
            g_ptr_array_add (rows, child);
        }
    }

    return rows;
}

static guint
get_row_position (GtkWidget *row)
{
    GtkWidget *cell = find_widget (row, NAUTILUS_TYPE_VIEW_CELL);

    g_assert_nonnull (cell);

    return nautilus_view_cell_get_position (NAUTILUS_VIEW_CELL (cell));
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

/* A tick callback keeps frames coming even when a change draws nothing
 * new. */
static void
wait_for_frames (GtkWidget *widget)
{
    guint frames = 0;
    guint id = gtk_widget_add_tick_callback (widget, count_frame, &frames, NULL);

    ITER_CONTEXT_WHILE (frames < 3);
    gtk_widget_remove_tick_callback (widget, id);
}

/* Opens the test directory in list view, in a window, once it holds
 * @n_items items. */
static GtkWidget *
show_list_view (GtkWindow           *window,
                NautilusWindowSlot **slot_out,
                guint                n_items)
{
    NautilusWindowSlot *slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    NautilusFilesView *files_view;
    GtkWidget *column_view;
    GListModel *model;

    gtk_window_set_default_size (window, 600, 400);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);

    nautilus_window_slot_open_location_full (slot, tmp_location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    files_view = nautilus_window_slot_get_current_view (slot);
    if (nautilus_files_view_get_view_id (files_view) != NAUTILUS_VIEW_LIST_ID)
    {
        nautilus_files_view_change (files_view, NAUTILUS_VIEW_LIST_ID);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    column_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_COLUMN_VIEW);
    g_assert_nonnull (column_view);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < n_items);
    wait_for_frames (column_view);

    *slot_out = slot;

    return column_view;
}

static GtkWidget *
get_row_at_position (GtkWidget *list_view,
                     guint      position)
{
    g_autoptr (GPtrArray) rows = get_mapped_rows (list_view);

    for (guint i = 0; i < rows->len; i++)
    {
        if (get_row_position (rows->pdata[i]) == position)
        {
            return rows->pdata[i];
        }
    }

    g_assert_not_reached ();
}

static GtkWidget *
find_by_css_name (GtkWidget  *widget,
                  const char *css_name)
{
    if (g_strcmp0 (gtk_widget_get_css_name (widget), css_name) == 0)
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_by_css_name (child, css_name);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

/* AdwApplication loads upstream's style.css at startup, which tests skip;
 * without it the list has no row gaps to remove. */
static void
load_upstream_css (void)
{
    g_autoptr (GtkCssProvider) provider = gtk_css_provider_new ();

    gtk_css_provider_load_from_resource (provider, "/org/gnome/nautilus/style.css");
    gtk_style_context_add_provider_for_display (gdk_display_get_default (),
                                                GTK_STYLE_PROVIDER (provider),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

/* Colour of @widget's own rendering at (@x, @y), in @widget's coordinates,
 * as a native-order ARGB value. */
static guint32
get_pixel_at (GtkWidget *widget,
              int        x,
              int        y)
{
    graphene_rect_t box;
    int width, height;
    g_autoptr (GdkPaintable) paintable = gtk_widget_paintable_new (widget);
    GtkSnapshot *snapshot = gtk_snapshot_new ();
    g_autoptr (GskRenderNode) node = NULL;
    g_autoptr (GskRenderer) renderer = gsk_cairo_renderer_new ();
    g_autoptr (GdkTexture) texture = NULL;
    g_autofree guint8 *pixels = NULL;
    gsize stride;

    /* The paintable draws the border box, while widget coordinates start at
     * the content box. */
    g_assert_true (gtk_widget_compute_bounds (widget, widget, &box));
    width = ceilf (box.size.width);
    height = ceilf (box.size.height);
    stride = width * 4;
    x -= floorf (box.origin.x);
    y -= floorf (box.origin.y);
    g_assert_true (x >= 0 && x < width && y >= 0 && y < height);

    gdk_paintable_snapshot (paintable, snapshot, width, height);
    node = gtk_snapshot_free_to_node (snapshot);
    g_assert_nonnull (node);
    g_assert_true (gsk_renderer_realize_for_display (renderer, gtk_widget_get_display (widget), NULL));
    texture = gsk_renderer_render_texture (renderer, node, &GRAPHENE_RECT_INIT (0, 0, width, height));
    gsk_renderer_unrealize (renderer);

    pixels = g_malloc (stride * height);
    gdk_texture_download (texture, pixels, stride);

    return *(guint32 *) (pixels + y * stride + x * 4);
}

static GtkWidget *
get_header (GtkWidget *column_view)
{
    for (GtkWidget *child = gtk_widget_get_first_child (column_view);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "header") == 0)
        {
            return child;
        }
    }

    g_assert_not_reached ();
}

/* The list at one zoom level: rows of @row_height, 10px from the sides of
 * the list, the column headers 28px high and the first row 5px below them;
 * the tree's arrow in the middle of its row. */
static void
check_list_at_zoom (NautilusListZoomLevel zoom_level,
                    double                row_height,
                    double                arrow_left)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GFile) dir = g_file_new_build_filename (test_get_tmp_dir (), "fit_dir", NULL);
    GtkWidget *column_view;
    GtkWidget *list_view;
    GtkWidget *header;
    GtkWidget *row;
    GtkWidget *expander;
    graphene_rect_t view_box, row_box, header_box, arrow_box;

    g_settings_set_enum (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_ZOOM_LEVEL, zoom_level);
    g_assert_true (g_file_make_directory (dir, NULL, NULL));
    create_multiple_files ("fit", 3);

    column_view = show_list_view (window, &slot, 4);
    list_view = get_list_view (column_view);
    header = get_header (column_view);
    /* Folders sort first. */
    row = get_row_at_position (list_view, 0);
    expander = find_by_css_name (row, "expander");
    g_assert_nonnull (expander);

    g_assert_true (gtk_widget_compute_bounds (column_view, column_view, &view_box));
    g_assert_true (gtk_widget_compute_bounds (row, column_view, &row_box));
    g_assert_true (gtk_widget_compute_bounds (header, column_view, &header_box));
    g_assert_true (gtk_widget_compute_bounds (expander, column_view, &arrow_box));
    g_test_message ("zoom %d: row %.1f high, %.1f from the left, %.1f from the right; "
                    "header %.1f high, first row %.1f below it; arrow %.1f high at %.1f in a row at %.1f; "
                    "its box %.1f into the row",
                    zoom_level, row_box.size.height,
                    row_box.origin.x - view_box.origin.x,
                    view_box.origin.x + view_box.size.width - row_box.origin.x - row_box.size.width,
                    header_box.size.height,
                    row_box.origin.y - header_box.origin.y - header_box.size.height,
                    arrow_box.size.height, arrow_box.origin.y, row_box.origin.y,
                    arrow_box.origin.x - row_box.origin.x);

    g_assert_cmpfloat_with_epsilon (row_box.size.height, row_height, 0.5);
    g_assert_cmpfloat_with_epsilon (row_box.origin.x - view_box.origin.x, 10, 0.5);
    g_assert_cmpfloat_with_epsilon (view_box.origin.x + view_box.size.width - row_box.origin.x - row_box.size.width,
                                    10, 0.5);
    g_assert_cmpfloat_with_epsilon (header_box.size.height, 28, 0.5);
    g_assert_cmpfloat_with_epsilon (row_box.origin.y - header_box.origin.y - header_box.size.height, 5, 0.5);
    g_assert_cmpfloat_with_epsilon (arrow_box.origin.y + arrow_box.size.height / 2,
                                    row_box.origin.y + row_box.size.height / 2, 0.5);
    /* The arrow's box from the row's edge: the arrow sits near it, not
     * 14px in. */
    g_assert_cmpfloat_with_epsilon (arrow_box.origin.x - row_box.origin.x, arrow_left, 0.5);

    /* A thin line between two column titles, in the middle of the header. */
    {
        GtkWidget *title = gtk_widget_get_next_sibling (gtk_widget_get_first_child (header));
        graphene_rect_t title_box;
        gboolean line = FALSE;
        int y;

        g_assert_nonnull (title);
        g_assert_true (gtk_widget_compute_bounds (title, header, &title_box));
        y = title_box.origin.y + title_box.size.height / 2;
        /* Within a pixel of the title's edge, which may fall between two. */
        for (int dx = -1; dx <= 1; dx++)
        {
            line |= get_pixel_at (header, title_box.origin.x + dx, y) != get_pixel_at (header, title_box.origin.x + 4, y);
            g_assert_true (get_pixel_at (header, title_box.origin.x + dx, title_box.origin.y + 1) ==
                           get_pixel_at (header, title_box.origin.x + 4, title_box.origin.y + 1));
        }
        g_assert_true (line);
    }

    gtk_window_destroy (window);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_ZOOM_LEVEL);
    test_clear_tmp_dir ();
}

/* The rows: 20px with icons of 16, 36px with icons of 32; 72px with icons
 * of 64 keeps the medium level's margins in proportion. */
static void
test_row_heights (void)
{
    check_list_at_zoom (NAUTILUS_LIST_ZOOM_LEVEL_SMALL, 20, 2);
    check_list_at_zoom (NAUTILUS_LIST_ZOOM_LEVEL_MEDIUM, 36, 0);
    check_list_at_zoom (NAUTILUS_LIST_ZOOM_LEVEL_LARGE, 72, 0);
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
    load_upstream_css ();
    peregrine_init ();

    g_test_add_func ("/peregrine/list-view/row-heights", test_row_heights);

    return g_test_run ();
}

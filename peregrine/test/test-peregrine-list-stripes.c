/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-list-stripes"

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-list-stripes.h"

#define FILE_COUNT 40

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

static void
wait_for_frames (GtkWidget *widget)
{
    GdkFrameClock *clock = gtk_widget_get_frame_clock (widget);
    gint64 target = gdk_frame_clock_get_frame_counter (clock) + 3;

    ITER_CONTEXT_WHILE (gdk_frame_clock_get_frame_counter (clock) < target);
}

/* Every visible row is striped by its absolute position in the model. */
static void
assert_rows_striped_by_position (GtkWidget *list_view)
{
    g_autoptr (GPtrArray) rows = get_mapped_rows (list_view);

    g_assert_cmpuint (rows->len, >, 2);

    for (guint i = 0; i < rows->len; i++)
    {
        GtkWidget *row = rows->pdata[i];
        guint position = get_row_position (row);

        g_assert_cmpuint (position, !=, GTK_INVALID_LIST_POSITION);
        g_assert_cmpint (gtk_widget_has_css_class (row, PEREGRINE_ROW_ODD_CLASS),
                         ==,
                         position % 2 == 1);
    }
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

/* Whether two ARGB colours match, allowing for rounding in blending. */
static gboolean
colors_match (guint32 a,
              guint32 b)
{
    for (guint shift = 0; shift < 32; shift += 8)
    {
        if (ABS ((int) ((a >> shift) & 0xff) - (int) ((b >> shift) & 0xff)) > 2)
        {
            return FALSE;
        }
    }

    return TRUE;
}

/* Colour of @row's background next to its right end, where no cell draws. */
static guint32
get_row_color (GtkWidget *list_view,
               GtkWidget *row)
{
    graphene_rect_t bounds;

    g_assert_true (gtk_widget_compute_bounds (row, list_view, &bounds));

    return get_pixel_at (list_view,
                         bounds.origin.x + bounds.size.width - 3,
                         bounds.origin.y + bounds.size.height / 2);
}

static void
test_list_rows_striped (void)
{
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) first_location = g_file_get_child (tmp_location, "aaa_first");
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *column_view;
    GtkWidget *list_view;
    GtkAdjustment *vadjustment;
    g_autoptr (GPtrArray) rows = NULL;
    graphene_rect_t first_bounds, second_bounds;
    GListModel *model;
    guint n_items;

    create_multiple_files ("stripes", FILE_COUNT);

    column_view = show_list_view (window, &slot, FILE_COUNT);
    list_view = get_list_view (column_view);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));

    assert_rows_striped_by_position (list_view);

    /* Rows touch: no vertical gap between them (peregrine.css). */
    rows = get_mapped_rows (list_view);
    g_assert_true (gtk_widget_compute_bounds (rows->pdata[0], list_view, &first_bounds));
    g_assert_true (gtk_widget_compute_bounds (rows->pdata[1], list_view, &second_bounds));
    g_assert_cmpfloat_with_epsilon (second_bounds.origin.y,
                                    first_bounds.origin.y + first_bounds.size.height,
                                    0.5);

    /* Odd and even rows look different: the rule in peregrine.css applies. */
    g_assert_false (colors_match (get_row_color (list_view, rows->pdata[0]),
                                  get_row_color (list_view, rows->pdata[1])));

    /* Scrolling by one row shifts every row to the other parity of the widget
     * order; the class must still follow the position. */
    vadjustment = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (column_view));
    g_assert_cmpfloat (gtk_adjustment_get_upper (vadjustment), >, gtk_adjustment_get_page_size (vadjustment));
    gtk_adjustment_set_value (vadjustment, first_bounds.size.height);
    wait_for_frames (column_view);
    assert_rows_striped_by_position (list_view);

    gtk_adjustment_set_value (vadjustment, 0);
    wait_for_frames (column_view);

    /* An item added above shifts the positions of the rows below it without
     * rebinding them. */
    n_items = g_list_model_get_n_items (model);
    g_object_unref (g_file_create (first_location, G_FILE_CREATE_NONE, NULL, NULL));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) == n_items);
    wait_for_frames (column_view);
    assert_rows_striped_by_position (list_view);

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* While all rows fit, the stripes go on below the last row. */
static void
test_list_stripes_fill_empty_space (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *column_view;
    GtkWidget *list_view;
    GListModel *model;
    g_autoptr (GPtrArray) rows = NULL;
    graphene_rect_t last_bounds;
    graphene_rect_t striped_bounds = GRAPHENE_RECT_INIT (0, 0, 0, 0);
    graphene_rect_t band_bounds;
    GtkWidget *last_row = NULL;
    guint32 row_colors[2] = { 0 };
    guint n_items;
    int x, band_y;

    /* Three files and a folder: four rows, an even count. */
    create_multiple_files ("fill", 3);

    column_view = show_list_view (window, &slot, 4);
    list_view = get_list_view (column_view);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    n_items = g_list_model_get_n_items (model);

    rows = get_mapped_rows (list_view);
    for (guint i = 0; i < rows->len; i++)
    {
        guint position = get_row_position (rows->pdata[i]);

        row_colors[position % 2] = get_row_color (list_view, rows->pdata[i]);
        if (position == n_items - 1)
        {
            last_row = rows->pdata[i];
        }
    }
    g_assert_nonnull (last_row);
    g_assert_false (colors_match (row_colors[0], row_colors[1]));
    g_assert_true (gtk_widget_compute_bounds (last_row, list_view, &last_bounds));
    g_assert_cmpfloat (last_bounds.origin.y + 3 * last_bounds.size.height, <, gtk_widget_get_height (list_view));

    /* Bands below the last row look like the rows that would be there. */
    x = last_bounds.origin.x + last_bounds.size.width - 3;
    for (guint band = 0; band < 2; band++)
    {
        guint position = n_items + band;

        band_y = last_bounds.origin.y + last_bounds.size.height * (band + 1.5);
        g_assert_true (colors_match (get_pixel_at (list_view, x, band_y), row_colors[position % 2]));
    }

    /* A striped band has the shape of a striped row: as wide, with the
     * same round corners. The second row and the second band are striped. */
    for (guint i = 0; i < rows->len; i++)
    {
        if (get_row_position (rows->pdata[i]) == 1)
        {
            g_assert_true (gtk_widget_compute_bounds (rows->pdata[i], list_view, &striped_bounds));
        }
    }
    band_bounds = last_bounds;
    band_bounds.origin.y += 2 * last_bounds.size.height;
    for (guint i = 0; i < 2; i++)
    {
        const graphene_rect_t *box = (i == 0) ? &striped_bounds : &band_bounds;
        int left = box->origin.x;
        int right = box->origin.x + box->size.width - 1;
        int top = box->origin.y;
        int bottom = box->origin.y + box->size.height - 1;

        g_test_message ("%s: corners", (i == 0) ? "row" : "band");
        g_assert_true (colors_match (get_pixel_at (list_view, left, top), row_colors[0]));
        g_assert_true (colors_match (get_pixel_at (list_view, right, top), row_colors[0]));
        g_assert_true (colors_match (get_pixel_at (list_view, left, bottom), row_colors[0]));
        g_assert_true (colors_match (get_pixel_at (list_view, right, bottom), row_colors[0]));
        g_test_message ("%s: edges", (i == 0) ? "row" : "band");
        g_assert_true (colors_match (get_pixel_at (list_view, left + 8, top), row_colors[1]));
        g_assert_true (colors_match (get_pixel_at (list_view, right - 8, bottom), row_colors[1]));
        g_assert_true (colors_match (get_pixel_at (list_view, left, top + 8), row_colors[1]));
        g_assert_true (colors_match (get_pixel_at (list_view, right, bottom - 8), row_colors[1]));
        g_test_message ("%s: beside", (i == 0) ? "row" : "band");
        g_assert_true (colors_match (get_pixel_at (list_view, left - 2, top + 8), row_colors[0]));
        g_assert_true (colors_match (get_pixel_at (list_view, right + 2, top + 8), row_colors[0]));
    }

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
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

    load_upstream_css ();
    peregrine_init ();

    g_test_add_func ("/peregrine/list-view/rows-striped",
                     test_list_rows_striped);
    g_test_add_func ("/peregrine/list-view/stripes-fill-empty-space",
                     test_list_stripes_fill_empty_space);

    return g_test_run ();
}

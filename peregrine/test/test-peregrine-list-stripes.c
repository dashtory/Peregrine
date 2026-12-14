/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-list-stripes"

#include <math.h>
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
#include "peregrine/peregrine-spring.h"
#include "peregrine/peregrine-tree-motion.h"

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

static void
wait_for_frames (GtkWidget *widget)
{
    guint frames = 0;
    guint id = gtk_widget_add_tick_callback (widget, count_frame, &frames, NULL);

    ITER_CONTEXT_WHILE (frames < 3);
    gtk_widget_remove_tick_callback (widget, id);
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

/* Whether the test wants its window to look inactive. Display tests run
 * side by side, and another test's window can take the focus and put this
 * one in backdrop, which greys the selection: colours are read with the
 * window in the state the test asked for. */
static gboolean want_backdrop = FALSE;

static void
keep_backdrop (GtkWidget *widget)
{
    GtkWidget *root = GTK_WIDGET (gtk_widget_get_root (widget));
    gboolean backdrop = (gtk_widget_get_state_flags (root) & GTK_STATE_FLAG_BACKDROP) != 0;

    if (backdrop != want_backdrop)
    {
        if (want_backdrop)
        {
            gtk_widget_set_state_flags (root, GTK_STATE_FLAG_BACKDROP, FALSE);
        }
        else
        {
            gtk_widget_unset_state_flags (root, GTK_STATE_FLAG_BACKDROP);
        }
        wait_for_frames (widget);
    }
}

static void
set_backdrop (GtkWidget *widget,
              gboolean   backdrop)
{
    want_backdrop = backdrop;
    keep_backdrop (widget);
}

static void
get_text_color (GtkWidget *widget,
                GdkRGBA   *color)
{
    keep_backdrop (widget);
    gtk_widget_get_color (widget, color);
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

    keep_backdrop (widget);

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

/* The largest difference between two ARGB colours in one channel. */
static int
color_distance (guint32 a,
                guint32 b)
{
    int distance = 0;

    for (guint shift = 0; shift < 32; shift += 8)
    {
        distance = MAX (distance, ABS ((int) ((a >> shift) & 0xff) - (int) ((b >> shift) & 0xff)));
    }

    return distance;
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

/* While the pointer is over a row, or presses it, the row keeps its own
 * background, stripe included: there is no hover highlight. */
static void
test_list_no_hover_highlight (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *list_view;
    g_autoptr (GPtrArray) rows = NULL;

    create_multiple_files ("hover", 3);
    list_view = get_list_view (show_list_view (window, &slot, 4));
    rows = get_mapped_rows (list_view);

    for (guint i = 0; i < 2; i++)
    {
        GtkWidget *row = rows->pdata[i];
        guint32 color = get_row_color (list_view, row);

        for (guint j = 0; j < 2; j++)
        {
            GtkStateFlags flag = (j == 0) ? GTK_STATE_FLAG_PRELIGHT : GTK_STATE_FLAG_ACTIVE;

            gtk_widget_set_state_flags (row, flag, FALSE);
            wait_for_frames (list_view);
            g_assert_true (colors_match (get_row_color (list_view, row), color));
            gtk_widget_unset_state_flags (row, flag);
            wait_for_frames (list_view);
        }
    }

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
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

/* Adjacent selected rows make one block, rounded only at its top and
 * bottom. */
static void
test_list_selection_joined (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *column_view;
    GtkWidget *list_view;
    GtkSelectionModel *selection;
    const struct
    {
        gboolean above;
        gboolean below;
    } expected[] = { { FALSE, TRUE }, { TRUE, TRUE }, { TRUE, FALSE }, { FALSE, FALSE } };
    GtkWidget *middle;
    graphene_rect_t bounds;
    guint32 inside;

    create_multiple_files ("joined", 4);
    column_view = show_list_view (window, &slot, 5);
    list_view = get_list_view (column_view);
    selection = gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view));

    gtk_selection_model_select_range (selection, 0, 3, TRUE);
    wait_for_frames (list_view);
    for (guint i = 0; i < G_N_ELEMENTS (expected); i++)
    {
        GtkWidget *row = get_row_at_position (list_view, i);

        g_assert_cmpint (gtk_widget_has_css_class (row, PEREGRINE_ROW_JOINS_ABOVE_CLASS), ==, expected[i].above);
        g_assert_cmpint (gtk_widget_has_css_class (row, PEREGRINE_ROW_JOINS_BELOW_CLASS), ==, expected[i].below);
    }

    /* The middle row is square: its corner has the selection's colour. */
    middle = get_row_at_position (list_view, 1);
    g_assert_true (gtk_widget_compute_bounds (middle, list_view, &bounds));
    inside = get_pixel_at (list_view, bounds.origin.x + bounds.size.width / 2, bounds.origin.y + bounds.size.height / 2);
    g_assert_true (colors_match (get_pixel_at (list_view, bounds.origin.x, bounds.origin.y), inside));
    g_assert_true (colors_match (get_pixel_at (list_view, bounds.origin.x, bounds.origin.y + bounds.size.height - 1),
                                 inside));

    /* Unselecting the middle splits the block. */
    gtk_selection_model_unselect_item (selection, 1);
    wait_for_frames (list_view);
    g_assert_false (gtk_widget_has_css_class (get_row_at_position (list_view, 0), PEREGRINE_ROW_JOINS_BELOW_CLASS));
    g_assert_false (gtk_widget_has_css_class (get_row_at_position (list_view, 2), PEREGRINE_ROW_JOINS_ABOVE_CLASS));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* A selected file shows by its background alone: no focus ring. */
static void
test_list_selected_no_ring (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *column_view;
    GtkWidget *list_view;
    GtkWidget *row;
    graphene_rect_t bounds;
    int middle;

    create_multiple_files ("ring", 2);
    column_view = show_list_view (window, &slot, 3);
    list_view = get_list_view (column_view);

    gtk_selection_model_select_item (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)), 0, TRUE);
    row = get_row_at_position (list_view, 0);
    /* The test's window is not active, so focus does not show on its own. */
    gtk_widget_set_state_flags (row, GTK_STATE_FLAG_FOCUSED | GTK_STATE_FLAG_FOCUS_VISIBLE, FALSE);
    wait_for_frames (list_view);
    g_assert_true (gtk_widget_get_state_flags (row) & GTK_STATE_FLAG_SELECTED);

    /* libadwaita's ring is 2px inside the row's edge. */
    g_assert_true (gtk_widget_compute_bounds (row, list_view, &bounds));
    middle = bounds.origin.y + bounds.size.height / 2;
    g_assert_true (colors_match (get_pixel_at (list_view, bounds.origin.x + 1, middle),
                                 get_pixel_at (list_view, bounds.origin.x + 5, middle)));
    gtk_widget_unset_state_flags (row, GTK_STATE_FLAG_FOCUSED | GTK_STATE_FLAG_FOCUS_VISIBLE);

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* The system's accent colour as a native-order ARGB value, as drawn. */
static guint32
get_accent_pixel (void)
{
    g_autofree GdkRGBA *accent = adw_style_manager_get_accent_color_rgba (adw_style_manager_get_default ());

    return 0xffu << 24 |
           (guint32) roundf (accent->red * 255) << 16 |
           (guint32) roundf (accent->green * 255) << 8 |
           (guint32) roundf (accent->blue * 255);
}

static GtkWidget *
find_shown_label (GtkWidget *widget)
{
    if (GTK_IS_LABEL (widget) && gtk_widget_get_mapped (widget))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_shown_label (child);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

/* Selected files show in the system's accent colour, with the accent's
 * text colour, instead of a pale tint of grey. Under the pointer and while
 * pressed too, and in a joined block. In a window that is not active, the
 * selection turns grey. */
static void
test_list_selection_accent (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkSelectionModel *selection;
    GtkWidget *column_view;
    GtkWidget *list_view;
    GtkWidget *row;
    GdkRGBA text;
    GdkRGBA unselected_text;
    guint32 accent = get_accent_pixel ();
    guint32 grey;

    create_multiple_files ("accent", 3);
    column_view = show_list_view (window, &slot, 4);
    list_view = get_list_view (column_view);
    selection = gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view));

    gtk_selection_model_select_item (selection, 1, TRUE);
    wait_for_frames (list_view);
    row = get_row_at_position (list_view, 1);
    g_assert_true (colors_match (get_row_color (list_view, row), accent));

    get_text_color (find_shown_label (row), &text);
    g_assert_cmpfloat_with_epsilon (text.red, 1.0, 0.01);
    g_assert_cmpfloat_with_epsilon (text.green, 1.0, 0.01);
    g_assert_cmpfloat_with_epsilon (text.blue, 1.0, 0.01);

    gtk_widget_set_state_flags (row, GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_ACTIVE, FALSE);
    wait_for_frames (list_view);
    g_assert_true (colors_match (get_row_color (list_view, row), accent));
    gtk_widget_unset_state_flags (row, GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_ACTIVE);

    /* An odd row, striped when not selected, and a joined block. */
    gtk_selection_model_select_range (selection, 0, 3, TRUE);
    wait_for_frames (list_view);
    for (guint i = 0; i < 3; i++)
    {
        g_assert_true (colors_match (get_row_color (list_view, get_row_at_position (list_view, i)), accent));
    }

    /* In a window that is not active, grey with the text's own colour.
     * The test's window is not active but not in backdrop either: set it. */
    gtk_selection_model_select_item (selection, 1, TRUE);
    wait_for_frames (list_view);
    get_text_color (find_shown_label (get_row_at_position (list_view, 2)), &unselected_text);
    set_backdrop (GTK_WIDGET (window), TRUE);
    row = get_row_at_position (list_view, 1);
    grey = get_row_color (list_view, row);
    g_assert_false (colors_match (grey, accent));
    g_assert_cmpint (ABS ((int) ((grey >> 16) & 0xff) - (int) (grey & 0xff)), <=, 2);
    g_assert_cmpint (ABS ((int) ((grey >> 8) & 0xff) - (int) (grey & 0xff)), <=, 2);
    g_assert_false (colors_match (grey, get_row_color (list_view, get_row_at_position (list_view, 2))));
    get_text_color (find_shown_label (row), &text);
    g_assert_true (gdk_rgba_equal (&text, &unselected_text));
    set_backdrop (GTK_WIDGET (window), FALSE);
    g_assert_true (colors_match (get_row_color (list_view, row), accent));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* Whether showing keyboard focus on @widget leaves its left edge as it was,
 * where libadwaita draws the ring (2px inside the edge). */
static gboolean
focus_leaves_edge (GtkWidget *widget,
                   GtkWidget *view)
{
    graphene_rect_t bounds;
    guint32 before, after;
    int x, y;

    g_assert_true (gtk_widget_compute_bounds (widget, view, &bounds));
    x = bounds.origin.x + 1;
    y = bounds.origin.y + bounds.size.height / 2;
    before = get_pixel_at (view, x, y);
    /* The test's window is not active, so focus does not show on its own. */
    gtk_widget_set_state_flags (widget, GTK_STATE_FLAG_FOCUSED | GTK_STATE_FLAG_FOCUS_VISIBLE, FALSE);
    wait_for_frames (view);
    after = get_pixel_at (view, x, y);
    gtk_widget_unset_state_flags (widget, GTK_STATE_FLAG_FOCUSED | GTK_STATE_FLAG_FOCUS_VISIBLE);
    wait_for_frames (view);

    return colors_match (before, after);
}

/* No focus ring on files at all: GTK shows it on the focused row whenever
 * the window gets focus back. */
static void
test_no_focus_ring (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *column_view;
    GtkWidget *list_view;
    GtkWidget *grid_view;
    GtkWidget *child = NULL;

    create_multiple_files ("focus", 3);
    column_view = show_list_view (window, &slot, 4);
    list_view = get_list_view (column_view);
    wait_for_frames (list_view);

    /* Unselected rows, striped and plain. */
    g_assert_false (gtk_widget_get_state_flags (get_row_at_position (list_view, 0)) & GTK_STATE_FLAG_SELECTED);
    g_assert_true (focus_leaves_edge (get_row_at_position (list_view, 0), list_view));
    g_assert_true (focus_leaves_edge (get_row_at_position (list_view, 1), list_view));

    nautilus_files_view_change (nautilus_window_slot_get_current_view (slot), NAUTILUS_VIEW_GRID_ID);
    ITER_CONTEXT_WHILE ((grid_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_GRID_VIEW)) == NULL ||
                        (child = gtk_widget_get_first_child (grid_view)) == NULL ||
                        gtk_widget_get_width (child) == 0);
    wait_for_frames (grid_view);
    g_assert_true (focus_leaves_edge (child, grid_view));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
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

/* @widget's rendering, as native-order ARGB values; @width wide. */
static guint32 *
render (GtkWidget *widget,
        int       *width)
{
    graphene_rect_t box;
    int height;
    g_autoptr (GdkPaintable) paintable = gtk_widget_paintable_new (widget);
    GtkSnapshot *snapshot = gtk_snapshot_new ();
    g_autoptr (GskRenderNode) node = NULL;
    g_autoptr (GskRenderer) renderer = gsk_cairo_renderer_new ();
    g_autoptr (GdkTexture) texture = NULL;
    guint32 *pixels;

    g_assert_true (gtk_widget_compute_bounds (widget, widget, &box));
    *width = ceilf (box.size.width);
    height = ceilf (box.size.height);
    gdk_paintable_snapshot (paintable, snapshot, *width, height);
    node = gtk_snapshot_free_to_node (snapshot);
    g_assert_nonnull (node);
    g_assert_true (gsk_renderer_realize_for_display (renderer, gtk_widget_get_display (widget), NULL));
    texture = gsk_renderer_render_texture (renderer, node, &GRAPHENE_RECT_INIT (0, 0, *width, height));
    gsk_renderer_unrealize (renderer);
    pixels = g_new (guint32, *width * height);
    gdk_texture_download (texture, (guint8 *) pixels, *width * 4);

    return pixels;
}

/* Pixels that differ between two renderings inside @area. */
static guint
count_differences (const guint32         *a,
                   const guint32         *b,
                   int                    width,
                   const graphene_rect_t *area)
{
    guint differences = 0;

    for (int y = ceilf (area->origin.y); y < floorf (area->origin.y + area->size.height); y++)
    {
        for (int x = ceilf (area->origin.x); x < floorf (area->origin.x + area->size.width); x++)
        {
            differences += a[y * width + x] != b[y * width + x];
        }
    }

    return differences;
}

/* The window's rendering with the tree's motion at @progress. */
static guint32 *
render_at (GtkWindow *window,
           GtkWidget *motion,
           double     progress)
{
    int width;

    g_object_set (motion, "progress", progress, NULL);
    /* A widget needing a new layout renders as nothing. */
    wait_for_frames (motion);

    return render (GTK_WIDGET (window), &width);
}

/* The motion of a folder opening or closing, paused once it plays. */
static GtkWidget *
pause_motion (GtkWindow *window)
{
    GtkWidget *motion = find_by_css_name (GTK_WIDGET (window), PEREGRINE_TREE_MOTION_CSS_NAME);
    AdwAnimation *animation;

    g_assert_nonnull (motion);
    g_assert_true (gtk_widget_get_visible (motion));
    animation = g_object_get_data (G_OBJECT (motion), PEREGRINE_TREE_MOTION_ANIMATION_KEY);
    ITER_CONTEXT_WHILE (adw_animation_get_state (animation) != ADW_ANIMATION_PLAYING);
    adw_animation_pause (animation);

    return motion;
}

static void
end_motion (GtkWidget *motion)
{
    adw_animation_skip (g_object_get_data (G_OBJECT (motion), PEREGRINE_TREE_MOTION_ANIMATION_KEY));
    g_assert_false (gtk_widget_get_visible (motion));
}

/* A folder opening in the tree slides everything below it down, its items
 * coming out from under it, and closing slides them back up under it, in
 * the same time whatever their number. Halfway, the area below the folder
 * shows neither the list before nor after; at the start and the end it
 * matches them. */
static void
test_tree_rows_slide (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GFile) dir = g_file_new_build_filename (test_get_tmp_dir (), "slide_dir", NULL);
    GtkWidget *column_view;
    GtkWidget *list_view;
    GtkWidget *motion;
    GListModel *model;
    g_autoptr (GtkTreeListRow) folder = NULL;
    graphene_rect_t folder_box, list_box, area;
    int width;
    g_autofree guint32 *closed = NULL;
    g_autofree guint32 *start = NULL;
    g_autofree guint32 *middle = NULL;
    g_autofree guint32 *end = NULL;
    g_autofree guint32 *open = NULL;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", TRUE, NULL);
    create_multiple_files ("slide", 2);
    /* Two: an even number keeps the rows below on the same stripes, which
     * follow positions. */
    for (guint i = 0; i < 2; i++)
    {
        g_autofree char *name = g_strdup_printf ("child_%u", i);
        g_autoptr (GFile) child = g_file_get_child (dir, name);
        g_autoptr (GFileOutputStream) out = g_file_create (child, G_FILE_CREATE_NONE, NULL, NULL);
    }
    column_view = show_list_view (window, &slot, 3);
    list_view = get_list_view (column_view);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    /* As NautilusWindow is, which gives the list its background. */
    gtk_widget_add_css_class (GTK_WIDGET (window), "view");
    wait_for_frames (list_view);

    /* Below the folder, which comes first, inside the list; the scroll bar
     * comes and goes on the right, and the edge of the window's rounded
     * corners blends a little differently at the bottom. */
    g_assert_true (gtk_widget_compute_bounds (get_row_at_position (list_view, 0), GTK_WIDGET (window), &folder_box));
    g_assert_true (gtk_widget_compute_bounds (list_view, GTK_WIDGET (window), &list_box));
    graphene_rect_init (&area, list_box.origin.x, folder_box.origin.y + folder_box.size.height,
                        list_box.size.width - 24,
                        list_box.origin.y + list_box.size.height - folder_box.origin.y - folder_box.size.height - 16);
    closed = render (GTK_WIDGET (window), &width);

    folder = g_list_model_get_item (model, 0);
    g_assert_true (GTK_IS_TREE_LIST_ROW (folder));
    gtk_tree_list_row_set_expanded (folder, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 5);
    motion = pause_motion (window);
    start = render_at (window, motion, 0);
    middle = render_at (window, motion, 0.5);
    end = render_at (window, motion, 1);
    end_motion (motion);
    wait_for_frames (list_view);
    open = render (GTK_WIDGET (window), &width);
    g_assert_cmpuint (count_differences (closed, start, width, &area), ==, 0);
    g_assert_cmpuint (count_differences (end, open, width, &area), ==, 0);
    g_assert_cmpuint (count_differences (middle, start, width, &area), >, 0);
    g_assert_cmpuint (count_differences (middle, open, width, &area), >, 0);

    g_clear_pointer (&start, g_free);
    g_clear_pointer (&middle, g_free);
    g_clear_pointer (&end, g_free);
    gtk_tree_list_row_set_expanded (folder, FALSE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) > 3);
    motion = pause_motion (window);
    start = render_at (window, motion, 0);
    middle = render_at (window, motion, 0.5);
    end = render_at (window, motion, 1);
    end_motion (motion);
    wait_for_frames (list_view);
    g_clear_pointer (&closed, g_free);
    closed = render (GTK_WIDGET (window), &width);
    g_assert_cmpuint (count_differences (open, start, width, &area), ==, 0);
    g_assert_cmpuint (count_differences (end, closed, width, &area), ==, 0);
    g_assert_cmpuint (count_differences (middle, start, width, &area), >, 0);
    g_assert_cmpuint (count_differences (middle, closed, width, &area), >, 0);

    /* Without animations, nothing moves. */
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    gtk_tree_list_row_set_expanded (folder, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 5);
    wait_for_frames (list_view);
    g_assert_false (gtk_widget_get_visible (motion));

    gtk_window_destroy (window);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
    gtk_settings_reset_property (gtk_settings_get_default (), "gtk-enable-animations");
    test_clear_tmp_dir ();
}

/* The height of @widget's drawing in @row, and how opaque its most opaque
 * pixel is (0–255): on a row with no background, a glyph's tone is its
 * alpha. */
static void
measure_glyph (GtkWidget *row,
               GtkWidget *widget,
               int       *height,
               guint     *alpha)
{
    graphene_rect_t area;
    int width;
    g_autofree guint32 *pixels = render (row, &width);
    int top = -1, bottom = -1;

    g_assert_true (gtk_widget_compute_bounds (widget, row, &area));
    *alpha = 0;
    for (int y = floorf (area.origin.y); y < ceilf (area.origin.y + area.size.height); y++)
    {
        for (int x = floorf (area.origin.x); x < ceilf (area.origin.x + area.size.width); x++)
        {
            guint a = pixels[y * width + x] >> 24;

            *alpha = MAX (*alpha, a);
            if (a > 0x20)
            {
                top = top < 0 ? y : top;
                bottom = y;
            }
        }
    }
    *height = top < 0 ? 0 : bottom - top + 1;
}

static GtkWidget *
find_label (GtkWidget  *widget,
            const char *prefix)
{
    if (GTK_IS_LABEL (widget) && g_str_has_prefix (gtk_label_get_text (GTK_LABEL (widget)), prefix))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_label (child, prefix);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

/* The tree's arrow is small and in the dates' tone, not a full-size dark
 * glyph. */
static void
test_tree_arrow_light (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GFile) dir = g_file_new_build_filename (test_get_tmp_dir (), "arrow_dir", NULL);
    GtkWidget *column_view;
    GtkWidget *row;
    GtkWidget *expander;
    GtkWidget *date;
    int arrow_height, date_height;
    guint arrow_alpha, date_alpha;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    g_assert_true (g_file_make_directory (dir, NULL, NULL));
    column_view = show_list_view (window, &slot, 1);
    row = get_row_at_position (get_list_view (column_view), 0);
    expander = find_by_css_name (row, "expander");
    /* Made a moment ago. */
    date = find_label (row, "Today");
    g_assert_nonnull (expander);
    g_assert_nonnull (date);

    /* The first row has no stripe. */
    measure_glyph (row, expander, &arrow_height, &arrow_alpha);
    measure_glyph (row, date, &date_height, &date_alpha);
    /* Small, but not as small as it first was (6px), which was hard to
     * see and to hit. */
    g_assert_cmpint (arrow_height, >=, 8);
    g_assert_cmpint (arrow_height, <=, 10);
    g_assert_cmpuint (arrow_alpha, <=, date_alpha + 8);

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

static GtkWidget *
find_by_css_class (GtkWidget  *widget,
                   const char *css_class)
{
    if (gtk_widget_has_css_class (widget, css_class))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_by_css_class (child, css_class);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

/* At every zoom level, the tree's arrow takes clicks in a box as wide as
 * the file's icon, and the arrow of a folder inside an open folder sits
 * under the middle of that folder's icon. */
static void
check_tree_arrow_at_zoom (NautilusListZoomLevel zoom_level,
                          float                 icon_size)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GFile) dir = g_file_new_build_filename (test_get_tmp_dir (), "nest_dir", NULL);
    g_autoptr (GFile) inner = g_file_get_child (dir, "inner");
    g_autoptr (GFile) leaf = g_file_get_child (inner, "leaf");
    g_autoptr (GFile) sibling = g_file_get_child (dir, "sibling");
    g_autoptr (GFileOutputStream) out = NULL;
    g_autoptr (GFileOutputStream) sibling_out = NULL;
    g_autoptr (GtkTreeListRow) folder = NULL;
    GtkWidget *column_view;
    GtkWidget *list_view;
    GListModel *model;
    GtkWidget *parent_row, *child_row, *file_row;
    GtkWidget *expander, *icon, *child_expander, *child_icon, *file_icon;
    graphene_rect_t box, icon_box, child_box, child_icon_box, file_icon_box;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    g_settings_set_enum (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_ZOOM_LEVEL, zoom_level);
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    g_assert_true (g_file_make_directory (dir, NULL, NULL));
    g_assert_true (g_file_make_directory (inner, NULL, NULL));
    out = g_file_create (leaf, G_FILE_CREATE_NONE, NULL, NULL);
    sibling_out = g_file_create (sibling, G_FILE_CREATE_NONE, NULL, NULL);
    g_assert_nonnull (out);
    g_assert_nonnull (sibling_out);

    column_view = show_list_view (window, &slot, 1);
    list_view = get_list_view (column_view);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    folder = g_list_model_get_item (model, 0);
    gtk_tree_list_row_set_expanded (folder, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 3);
    wait_for_frames (list_view);

    /* Folders sort first: nest_dir, inner, sibling. */
    parent_row = get_row_at_position (list_view, 0);
    child_row = get_row_at_position (list_view, 1);
    file_row = get_row_at_position (list_view, 2);
    expander = find_by_css_name (parent_row, "expander");
    icon = find_by_css_class (parent_row, "nautilus-image");
    child_expander = find_by_css_name (child_row, "expander");
    child_icon = find_by_css_class (child_row, "nautilus-image");
    file_icon = find_by_css_class (file_row, "nautilus-image");
    g_assert_nonnull (expander);
    g_assert_nonnull (icon);
    g_assert_nonnull (child_expander);
    g_assert_nonnull (child_icon);
    g_assert_nonnull (file_icon);
    g_assert_null (find_by_css_name (file_row, "expander"));

    g_assert_true (gtk_widget_compute_bounds (expander, parent_row, &box));
    g_assert_true (gtk_widget_compute_bounds (icon, parent_row, &icon_box));
    g_assert_true (gtk_widget_compute_bounds (child_expander, parent_row, &child_box));
    g_assert_true (gtk_widget_compute_bounds (child_icon, parent_row, &child_icon_box));
    g_assert_true (gtk_widget_compute_bounds (file_icon, parent_row, &file_icon_box));
    g_test_message ("zoom %d: arrow box %.0fx%.0f at %.0f, icon %.0f wide at %.0f, child arrow at %.0f",
                    zoom_level, box.size.width, box.size.height, box.origin.x,
                    icon_box.size.width, icon_box.origin.x, child_box.origin.x);

    /* The whole box takes the click. */
    g_assert_cmpfloat_with_epsilon (box.size.width, icon_size, 0.5);
    g_assert_cmpfloat (box.size.height, >=, icon_size);
    g_assert_true (gtk_widget_pick (parent_row, box.origin.x + 1, box.origin.y + 1, GTK_PICK_DEFAULT) == expander);
    g_assert_true (gtk_widget_pick (parent_row, box.origin.x + box.size.width - 1,
                                    box.origin.y + box.size.height - 1, GTK_PICK_DEFAULT) == expander);

    /* The arrow one level in, under the middle of the icon above. */
    g_assert_cmpfloat_with_epsilon (child_box.origin.x + child_box.size.width / 2,
                                    icon_box.origin.x + icon_box.size.width / 2, 2);
    /* A file and a folder side by side keep their icons in one column. */
    g_assert_cmpfloat_with_epsilon (file_icon_box.origin.x + file_icon_box.size.width / 2,
                                    child_icon_box.origin.x + child_icon_box.size.width / 2, 0.5);

    gtk_window_destroy (window);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_ZOOM_LEVEL);
    gtk_settings_reset_property (gtk_settings_get_default (), "gtk-enable-animations");
    test_clear_tmp_dir ();
}

static void
test_tree_arrow_area (void)
{
    check_tree_arrow_at_zoom (NAUTILUS_LIST_ZOOM_LEVEL_SMALL, NAUTILUS_LIST_ICON_SIZE_SMALL);
    check_tree_arrow_at_zoom (NAUTILUS_LIST_ZOOM_LEVEL_MEDIUM, NAUTILUS_LIST_ICON_SIZE_MEDIUM);
    check_tree_arrow_at_zoom (NAUTILUS_LIST_ZOOM_LEVEL_LARGE, NAUTILUS_LIST_ICON_SIZE_LARGE);
}

/* A folder about to open under a drag blinks: the blink's class takes the
 * row's drop highlight off, leaving the row as it is with no drag over
 * it. */
static void
test_spring_blink (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GFile) dir = g_file_new_build_filename (test_get_tmp_dir (), "spring_dir", NULL);
    GtkWidget *column_view;
    GtkWidget *row;
    graphene_rect_t box;
    int width;
    g_autofree guint32 *plain = NULL;
    g_autofree guint32 *lit = NULL;
    g_autofree guint32 *blinked = NULL;

    g_assert_true (g_file_make_directory (dir, NULL, NULL));
    column_view = show_list_view (window, &slot, 1);
    row = get_row_at_position (get_list_view (column_view), 0);
    g_assert_true (gtk_widget_compute_bounds (row, row, &box));

    gtk_widget_set_state_flags (row, GTK_STATE_FLAG_DROP_ACTIVE, FALSE);
    wait_for_frames (row);
    lit = render (row, &width);

    gtk_widget_add_css_class (row, PEREGRINE_SPRING_BLINK_CLASS);
    wait_for_frames (row);
    blinked = render (row, &width);

    /* Last: the row's icon may still be loading at first. */
    gtk_widget_remove_css_class (row, PEREGRINE_SPRING_BLINK_CLASS);
    gtk_widget_unset_state_flags (row, GTK_STATE_FLAG_DROP_ACTIVE);
    wait_for_frames (row);
    plain = render (row, &width);

    g_assert_cmpuint (count_differences (plain, lit, width, &box), >, 0);
    g_assert_cmpuint (count_differences (plain, blinked, width, &box), ==, 0);

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* The drop-motion controllers on @widget itself. */
static GPtrArray *
get_hover_controllers (GtkWidget *widget)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);
    GPtrArray *found = g_ptr_array_new_with_free_func (g_object_unref);

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (GTK_IS_DROP_CONTROLLER_MOTION (controller))
        {
            g_ptr_array_add (found, g_steal_pointer (&controller));
        }
    }

    return found;
}

static guint
count_hover_controllers_below (GtkWidget *widget)
{
    guint count = 0;

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        g_autoptr (GPtrArray) own = get_hover_controllers (child);

        /* GTK's tree arrow has one of its own, to open a folder in place. */
        count += (GTK_IS_TREE_EXPANDER (child) ? 0 : own->len) + count_hover_controllers_below (child);
    }

    return count;
}

/* A drag that rests anywhere on a folder's row opens the folder, not only
 * one over its icon and name: the row itself watches the drag, and no
 * smaller widget inside it does. */
static void
test_spring_whole_row (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GFile) dir = g_file_new_build_filename (test_get_tmp_dir (), "spring_row_dir", NULL);
    GtkWidget *column_view;
    GtkWidget *row;
    g_autoptr (GPtrArray) controllers = NULL;
    graphene_rect_t box;

    g_assert_true (g_file_make_directory (dir, NULL, NULL));
    column_view = show_list_view (window, &slot, 1);
    row = get_row_at_position (get_list_view (column_view), 0);
    g_assert_true (gtk_widget_compute_bounds (row, row, &box));

    controllers = get_hover_controllers (row);
    g_assert_cmpuint (controllers->len, ==, 1);
    g_assert_cmpuint (count_hover_controllers_below (row), ==, 0);

    /* The drag comes in at the row's far end, off every cell's text, and
     * moves a little there. */
    g_signal_emit_by_name (controllers->pdata[0], "enter", box.size.width - 4.0, 2.0);
    g_signal_emit_by_name (controllers->pdata[0], "motion", box.size.width - 40.0, 2.0);

    g_assert_true (wait_for_class (row, PEREGRINE_SPRING_BLINK_CLASS,
                                   2 * (PEREGRINE_SPRING_DELAY_MS + PEREGRINE_SPRING_BLINK_MS)));

    /* Leaving calls the folder off. */
    g_signal_emit_by_name (controllers->pdata[0], "leave");
    g_assert_false (gtk_widget_has_css_class (row, PEREGRINE_SPRING_BLINK_CLASS));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* Narrow margins: rows start 10px from the sides of the view and 5px under
 * the column headers. */
static void
test_list_margins (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *column_view;
    GtkWidget *list_view;
    g_autoptr (GPtrArray) rows = NULL;
    graphene_rect_t in_view, in_list, view_box, list_box;

    create_multiple_files ("margins", 3);
    column_view = show_list_view (window, &slot, 4);
    list_view = get_list_view (column_view);
    rows = get_mapped_rows (list_view);

    for (guint i = 0; i < rows->len; i++)
    {
        if (get_row_position (rows->pdata[i]) == 0)
        {
            g_assert_true (gtk_widget_compute_bounds (rows->pdata[i], column_view, &in_view));
            g_assert_true (gtk_widget_compute_bounds (rows->pdata[i], list_view, &in_list));
        }
    }

    /* From the view's border box: its padding is the margin. */
    g_assert_true (gtk_widget_compute_bounds (column_view, column_view, &view_box));
    g_assert_cmpfloat_with_epsilon (in_view.origin.x - view_box.origin.x, 10, 0.5);
    g_assert_cmpfloat_with_epsilon (view_box.origin.x + view_box.size.width - in_view.origin.x - in_view.size.width,
                                    10, 0.5);
    g_assert_true (gtk_widget_compute_bounds (list_view, list_view, &list_box));
    g_assert_cmpfloat_with_epsilon (in_list.origin.y - list_box.origin.y, 5, 0.5);

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* The same in the grid: no hover highlight, narrow margins. */
static void
test_grid_hover_and_margins (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *grid_view;
    GtkWidget *child = NULL;
    graphene_rect_t bounds, grid_box;
    guint32 color;
    int x, y;

    create_multiple_files ("grid", 3);
    show_list_view (window, &slot, 4);
    nautilus_files_view_change (nautilus_window_slot_get_current_view (slot), NAUTILUS_VIEW_GRID_ID);
    ITER_CONTEXT_WHILE ((grid_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_GRID_VIEW)) == NULL ||
                        (child = gtk_widget_get_first_child (grid_view)) == NULL ||
                        gtk_widget_get_width (child) == 0);
    wait_for_frames (grid_view);

    /* From the grid's border box: 8px above, so the icon starts 14px down
     * (the cell's padding adds 6), and 10px at the start of the row. */
    g_assert_true (gtk_widget_compute_bounds (grid_view, grid_view, &grid_box));
    g_assert_true (gtk_widget_compute_bounds (child, grid_view, &bounds));
    g_assert_cmpfloat_with_epsilon (bounds.origin.y - grid_box.origin.y, 8, 0.5);
    g_assert_cmpfloat_with_epsilon (bounds.origin.x - grid_box.origin.x, 10, 0.5);

    /* A corner of the item, clear of its icon and label. */
    x = bounds.origin.x + 4;
    y = bounds.origin.y + bounds.size.height / 2;
    color = get_pixel_at (grid_view, x, y);
    gtk_widget_set_state_flags (child, GTK_STATE_FLAG_PRELIGHT, FALSE);
    wait_for_frames (grid_view);
    g_assert_true (colors_match (get_pixel_at (grid_view, x, y), color));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

static gboolean
is_grey (guint32 color)
{
    return ABS ((int) ((color >> 16) & 0xff) - (int) (color & 0xff)) <= 2 &&
           ABS ((int) ((color >> 8) & 0xff) - (int) (color & 0xff)) <= 2;
}

/* Where the grid draws an item's selection: beside its name, inside the
 * pill's ends; beside its icon, on the plate; in the tile's corner. */
typedef struct
{
    guint32 name;
    guint32 icon;
    guint32 corner;
} GridColors;

static GridColors
get_grid_colors (GtkWidget *grid_view,
                 GtkWidget *child)
{
    GtkWidget *label = gtk_widget_get_first_child (find_by_css_class (child, "icon-ui-labels-box"));
    GtkWidget *icon = find_by_css_class (child, "nautilus-image");
    graphene_rect_t bounds;
    GridColors colors;

    g_assert_true (gtk_widget_compute_bounds (label, grid_view, &bounds));
    colors.name = get_pixel_at (grid_view, bounds.origin.x - 2, bounds.origin.y + bounds.size.height / 2);
    g_assert_true (gtk_widget_compute_bounds (icon, grid_view, &bounds));
    colors.icon = get_pixel_at (grid_view, bounds.origin.x - 2, bounds.origin.y + bounds.size.height / 2);
    g_assert_true (gtk_widget_compute_bounds (child, grid_view, &bounds));
    colors.corner = get_pixel_at (grid_view, bounds.origin.x + 4, bounds.origin.y + bounds.size.height - 4);

    return colors;
}

/* A selected item in the grid: no tile behind it, a grey plate behind the
 * icon, the name on a pill of the accent colour that hugs the text, in the
 * accent's text colour. In a window that is not active, the pill is grey
 * and the text keeps its own colour. */
static void
test_grid_selection_style (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkWidget *grid_view;
    GtkWidget *child = NULL;
    GtkWidget *label;
    GtkSelectionModel *selection;
    graphene_rect_t label_bounds, child_bounds;
    GridColors plain, selected, backdrop;
    GdkRGBA text, plain_text;
    guint32 accent = get_accent_pixel ();
    graphene_rect_t icon_bounds;
    guint32 plain_corner[2];
    guint32 corner[2];

    create_multiple_files ("g", 3);
    show_list_view (window, &slot, 4);
    nautilus_files_view_change (nautilus_window_slot_get_current_view (slot), NAUTILUS_VIEW_GRID_ID);
    ITER_CONTEXT_WHILE ((grid_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_GRID_VIEW)) == NULL ||
                        (child = gtk_widget_get_first_child (grid_view)) == NULL ||
                        gtk_widget_get_width (child) == 0);
    wait_for_frames (grid_view);
    selection = gtk_grid_view_get_model (GTK_GRID_VIEW (grid_view));
    gtk_selection_model_unselect_all (selection);
    wait_for_frames (grid_view);

    child = gtk_widget_get_first_child (grid_view);
    label = gtk_widget_get_first_child (find_by_css_class (child, "icon-ui-labels-box"));
    g_assert_true (GTK_IS_LABEL (label));
    get_text_color (label, &plain_text);
    plain = get_grid_colors (grid_view, child);
    /* The plate's top left corner, 4px out from the icon: its first pixel
     * and the one diagonally in from it. */
    g_assert_true (gtk_widget_compute_bounds (find_by_css_class (child, "nautilus-image"), grid_view, &icon_bounds));
    for (int i = 0; i < 2; i++)
    {
        plain_corner[i] = get_pixel_at (grid_view, icon_bounds.origin.x - 4 + i, icon_bounds.origin.y - 4 + i);
    }

    /* The name hugs its text. */
    g_assert_true (gtk_widget_compute_bounds (label, grid_view, &label_bounds));
    g_assert_true (gtk_widget_compute_bounds (child, grid_view, &child_bounds));
    g_assert_cmpfloat (label_bounds.size.width, <, child_bounds.size.width / 2);

    gtk_selection_model_select_item (selection, nautilus_view_cell_get_position (NAUTILUS_VIEW_CELL (find_widget (child, NAUTILUS_TYPE_VIEW_CELL))), TRUE);
    wait_for_frames (grid_view);
    selected = get_grid_colors (grid_view, child);
    g_assert_true (colors_match (selected.corner, plain.corner));
    /* The plate has corners of 5px: the outermost pixel stays clear, the
     * next one in is half covered (with 6px it was hardly touched). */
    for (int i = 0; i < 2; i++)
    {
        corner[i] = get_pixel_at (grid_view, icon_bounds.origin.x - 4 + i, icon_bounds.origin.y - 4 + i);
    }
    g_test_message ("plate corner %08x %08x, plain %08x %08x", corner[0], corner[1], plain_corner[0], plain_corner[1]);
    g_assert_true (colors_match (corner[0], plain_corner[0]));
    g_assert_cmpint (color_distance (corner[1], plain_corner[1]), >=, 8);
    g_assert_true (colors_match (selected.name, accent));
    g_assert_false (colors_match (selected.icon, plain.icon));
    g_assert_true (is_grey (selected.icon));
    get_text_color (label, &text);
    g_assert_cmpfloat_with_epsilon (text.red, 1.0, 0.01);
    g_assert_cmpfloat_with_epsilon (text.green, 1.0, 0.01);
    g_assert_cmpfloat_with_epsilon (text.blue, 1.0, 0.01);

    /* Under the pointer and while pressed, the same. */
    gtk_widget_set_state_flags (child, GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_ACTIVE, FALSE);
    wait_for_frames (grid_view);
    g_assert_true (colors_match (get_grid_colors (grid_view, child).corner, plain.corner));
    gtk_widget_unset_state_flags (child, GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_ACTIVE);

    /* The test's window is not active but not in backdrop either: set it. */
    set_backdrop (GTK_WIDGET (window), TRUE);
    backdrop = get_grid_colors (grid_view, child);
    g_assert_false (colors_match (backdrop.name, accent));
    g_assert_false (colors_match (backdrop.name, plain.name));
    g_assert_true (is_grey (backdrop.name));
    get_text_color (label, &text);
    g_assert_true (gdk_rgba_equal (&text, &plain_text));
    set_backdrop (GTK_WIDGET (window), FALSE);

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

    /* libadwaita's stylesheet, then peregrine.css above style.css, as the
     * application's startup does. */
    adw_init ();
    load_upstream_css ();
    peregrine_init ();

    g_test_add_func ("/peregrine/list-view/rows-striped",
                     test_list_rows_striped);
    g_test_add_func ("/peregrine/list-view/stripes-fill-empty-space",
                     test_list_stripes_fill_empty_space);
    g_test_add_func ("/peregrine/list-view/no-hover-highlight",
                     test_list_no_hover_highlight);
    g_test_add_func ("/peregrine/list-view/selection-joined",
                     test_list_selection_joined);
    g_test_add_func ("/peregrine/list-view/selected-no-ring",
                     test_list_selected_no_ring);
    g_test_add_func ("/peregrine/list-view/no-focus-ring",
                     test_no_focus_ring);
    g_test_add_func ("/peregrine/list-view/selection-accent",
                     test_list_selection_accent);
    g_test_add_func ("/peregrine/list-view/tree-rows-slide",
                     test_tree_rows_slide);
    g_test_add_func ("/peregrine/list-view/tree-arrow-light",
                     test_tree_arrow_light);
    g_test_add_func ("/peregrine/list-view/tree-arrow-area",
                     test_tree_arrow_area);
    g_test_add_func ("/peregrine/list-view/spring-blink",
                     test_spring_blink);
    g_test_add_func ("/peregrine/list-view/spring-whole-row",
                     test_spring_whole_row);
    g_test_add_func ("/peregrine/list-view/margins",
                     test_list_margins);
    g_test_add_func ("/peregrine/grid-view/hover-and-margins",
                     test_grid_hover_and_margins);
    g_test_add_func ("/peregrine/grid-view/selection-style",
                     test_grid_selection_style);

    return g_test_run ();
}

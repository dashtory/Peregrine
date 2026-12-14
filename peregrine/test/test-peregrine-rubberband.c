/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-rubberband"

#include <math.h>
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
#include "peregrine/peregrine-list-stripes.h"
#include "peregrine/peregrine-rubberband.h"

#define SELECTED PEREGRINE_RUBBERBAND_SELECTED_CLASS
#define UNSELECTED PEREGRINE_RUBBERBAND_UNSELECTED_CLASS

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

static guint
get_item_position (GtkWidget *item)
{
    GtkWidget *cell = find_widget (item, NAUTILUS_TYPE_VIEW_CELL);

    g_assert_nonnull (cell);

    return nautilus_view_cell_get_position (NAUTILUS_VIEW_CELL (cell));
}

/* Visible rows or grid items of @view, in widget order. */
static GPtrArray *
get_mapped_items (GtkWidget *view)
{
    GPtrArray *items = g_ptr_array_new ();
    const char *css_name = GTK_IS_GRID_VIEW (view) ? "child" : "row";

    for (GtkWidget *child = gtk_widget_get_first_child (view);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), css_name) == 0 &&
            gtk_widget_get_mapped (child))
        {
            g_ptr_array_add (items, child);
        }
    }

    return items;
}

static GtkWidget *
get_item_at (GtkWidget *view,
             guint      position)
{
    g_autoptr (GPtrArray) items = get_mapped_items (view);

    for (guint i = 0; i < items->len; i++)
    {
        if (get_item_position (items->pdata[i]) == position)
        {
            return items->pdata[i];
        }
    }

    g_assert_not_reached ();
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

static GtkSelectionModel *
get_selection (GtkWidget *view)
{
    return GTK_IS_GRID_VIEW (view) ?
           gtk_grid_view_get_model (GTK_GRID_VIEW (view)) :
           gtk_list_view_get_model (GTK_LIST_VIEW (view));
}

static NautilusFilesView *
show_view (GtkWindow           *window,
           NautilusWindowSlot **slot_out,
           guint                view_id,
           guint                n_items,
           int                  height)
{
    NautilusWindowSlot *slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    NautilusFilesView *files_view;
    GtkWidget *view = NULL;
    GtkWidget *item = NULL;

    gtk_window_set_default_size (window, 600, height);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);

    nautilus_window_slot_open_location_full (slot, tmp_location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    files_view = nautilus_window_slot_get_current_view (slot);
    if (nautilus_files_view_get_view_id (files_view) != view_id)
    {
        nautilus_files_view_change (files_view, view_id);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    if (view_id == NAUTILUS_VIEW_LIST_ID)
    {
        GtkWidget *column_view;

        ITER_CONTEXT_WHILE ((column_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_COLUMN_VIEW)) == NULL);
        view = get_list_view (column_view);
    }
    else
    {
        ITER_CONTEXT_WHILE ((view = find_widget (GTK_WIDGET (slot), GTK_TYPE_GRID_VIEW)) == NULL);
    }
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (G_LIST_MODEL (get_selection (view))) < n_items ||
                        (item = gtk_widget_get_first_child (view)) == NULL ||
                        gtk_widget_get_height (item) == 0);
    wait_for_frames (view);

    *slot_out = slot;

    return files_view;
}

static GtkWidget *
get_view (NautilusWindowSlot *slot)
{
    GtkWidget *column_view = find_widget (GTK_WIDGET (slot), GTK_TYPE_COLUMN_VIEW);

    if (column_view != NULL)
    {
        return get_list_view (column_view);
    }

    return find_widget (GTK_WIDGET (slot), GTK_TYPE_GRID_VIEW);
}

static graphene_rect_t
get_bounds (GtkWidget *view,
            guint      position)
{
    graphene_rect_t bounds;

    g_assert_true (gtk_widget_compute_bounds (get_item_at (view, position), view, &bounds));

    return bounds;
}

static double
middle_of (GtkWidget *view,
           guint      position)
{
    graphene_rect_t bounds = get_bounds (view, position);

    return bounds.origin.y + bounds.size.height / 2;
}

/* A rectangle in the list from the middle of the row at @from to @y. */
static void
drag_rows (GtkWidget       *view,
           guint            from,
           double           y,
           GdkModifierType  modifiers)
{
    peregrine_rubberband_set_for_test (view, TRUE, 20, middle_of (view, from), 20, y, modifiers);
}

static void
let_go (GtkWidget *view)
{
    peregrine_rubberband_set_for_test (view, FALSE, 0, 0, 0, 0, 0);
}

/* What every visible item shows: '+' to be selected, '-' to be unselected,
 * '.' unchanged, by position. */
static char *
get_marks (GtkWidget *view)
{
    g_autoptr (GPtrArray) items = get_mapped_items (view);
    guint n_items = g_list_model_get_n_items (G_LIST_MODEL (get_selection (view)));
    g_autofree char *marks = g_strnfill (n_items, ' ');

    for (guint i = 0; i < items->len; i++)
    {
        GtkWidget *item = items->pdata[i];
        guint position = get_item_position (item);
        gboolean selected = gtk_widget_has_css_class (item, SELECTED);
        gboolean unselected = gtk_widget_has_css_class (item, UNSELECTED);

        g_assert_false (selected && unselected);
        marks[position] = selected ? '+' : unselected ? '-' : '.';
    }

    return g_steal_pointer (&marks);
}

/* Colour of @widget's own rendering at (@x, @y), in @widget's
 * coordinates, as a native-order ARGB value, as in an active window: when
 * tests run side by side, another test's window can take the focus and
 * grey the selection. */
static guint32
get_pixel_at (GtkWidget *widget,
              int        x,
              int        y)
{
    GtkWidget *root = GTK_WIDGET (gtk_widget_get_root (widget));
    graphene_rect_t box;
    int width, height;
    g_autoptr (GdkPaintable) paintable = gtk_widget_paintable_new (widget);
    GtkSnapshot *snapshot = gtk_snapshot_new ();
    g_autoptr (GskRenderNode) node = NULL;
    g_autoptr (GskRenderer) renderer = gsk_cairo_renderer_new ();
    g_autoptr (GdkTexture) texture = NULL;
    g_autofree guint8 *pixels = NULL;
    gsize stride;

    if (gtk_widget_get_state_flags (root) & GTK_STATE_FLAG_BACKDROP)
    {
        gtk_widget_unset_state_flags (root, GTK_STATE_FLAG_BACKDROP);
        wait_for_frames (widget);
    }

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

static guint32
get_accent_pixel (void)
{
    g_autofree GdkRGBA *accent = adw_style_manager_get_accent_color_rgba (adw_style_manager_get_default ());

    return 0xffu << 24 |
           (guint32) roundf (accent->red * 255) << 16 |
           (guint32) roundf (accent->green * 255) << 8 |
           (guint32) roundf (accent->blue * 255);
}

/* Colour of a row's background next to its right end, where no cell
 * draws. */
static guint32
get_row_color (GtkWidget *view,
               guint      position)
{
    graphene_rect_t bounds = get_bounds (view, position);

    return get_pixel_at (view,
                         bounds.origin.x + bounds.size.width - 3,
                         bounds.origin.y + bounds.size.height / 2);
}

/* Positions selected in the model, as '+' and '.'. */
static char *
get_model_selection (GtkWidget *view)
{
    GtkSelectionModel *selection = get_selection (view);
    guint n_items = g_list_model_get_n_items (G_LIST_MODEL (selection));
    char *marks = g_strnfill (n_items, '.');

    for (guint i = 0; i < n_items; i++)
    {
        if (gtk_selection_model_is_selected (selection, i))
        {
            marks[i] = '+';
        }
    }

    return marks;
}

/* With no modifier, the rows under the rectangle show as selected at once,
 * and those outside it as not, as GTK will leave them; adjacent ones join.
 * Letting go clears the marks and leaves the selection to GTK. */
static void
test_list_plain (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autofree char *marks = NULL;
    g_autofree char *selected = NULL;
    GtkWidget *view;
    guint32 accent = get_accent_pixel ();
    guint32 plain_odd;

    create_multiple_files ("plain", 6);
    show_view (window, &slot, NAUTILUS_VIEW_LIST_ID, 7, 600);
    view = get_view (slot);
    wait_for_frames (view);
    plain_odd = get_row_color (view, 5);
    gtk_selection_model_select_item (get_selection (view), 5, TRUE);
    wait_for_frames (view);
    g_assert_true (colors_match (get_row_color (view, 5), accent));

    drag_rows (view, 1, middle_of (view, 3), 0);
    marks = get_marks (view);
    g_assert_cmpstr (marks, ==, ".+++.-.");
    wait_for_frames (view);
    g_assert_true (colors_match (get_row_color (view, 2), accent));
    g_assert_true (colors_match (get_row_color (view, 3), accent));
    g_assert_false (gtk_widget_has_css_class (get_item_at (view, 1), PEREGRINE_ROW_JOINS_ABOVE_CLASS));
    g_assert_true (gtk_widget_has_css_class (get_item_at (view, 1), PEREGRINE_ROW_JOINS_BELOW_CLASS));
    g_assert_true (gtk_widget_has_css_class (get_item_at (view, 2), PEREGRINE_ROW_JOINS_ABOVE_CLASS));
    g_assert_true (gtk_widget_has_css_class (get_item_at (view, 3), PEREGRINE_ROW_JOINS_ABOVE_CLASS));
    g_assert_false (gtk_widget_has_css_class (get_item_at (view, 3), PEREGRINE_ROW_JOINS_BELOW_CLASS));

    /* GTK marks the rows under its rectangle :active; that changes
     * nothing. */
    gtk_widget_set_state_flags (get_item_at (view, 2), GTK_STATE_FLAG_ACTIVE | GTK_STATE_FLAG_PRELIGHT, FALSE);
    wait_for_frames (view);
    g_assert_true (colors_match (get_row_color (view, 2), accent));
    gtk_widget_unset_state_flags (get_item_at (view, 2), GTK_STATE_FLAG_ACTIVE | GTK_STATE_FLAG_PRELIGHT);

    /* The selected row outside looks as if it were not selected. */
    g_assert_true (colors_match (get_row_color (view, 5), plain_odd));

    let_go (view);
    g_free (marks);
    marks = get_marks (view);
    g_assert_cmpstr (marks, ==, ".......");
    selected = get_model_selection (view);
    g_assert_cmpstr (selected, ==, ".....+.");
    g_assert_false (gtk_widget_has_css_class (get_item_at (view, 2), PEREGRINE_ROW_JOINS_ABOVE_CLASS));
    wait_for_frames (view);
    g_assert_false (colors_match (get_row_color (view, 2), accent));
    g_assert_true (colors_match (get_row_color (view, 5), accent));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* With Ctrl the rectangle adds, with Shift it removes, with both it
 * toggles, as gtk_list_base_apply_rubberband_selection() does on release. */
static void
test_list_modifiers (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkSelectionModel *selection;
    GtkWidget *view;
    const struct
    {
        GdkModifierType modifiers;
        const char *marks;
    } cases[] =
    {
        { 0, ".-+.." },
        { GDK_CONTROL_MASK, "..+.." },
        { GDK_SHIFT_MASK, "...-." },
        { GDK_CONTROL_MASK | GDK_SHIFT_MASK, "..+-." },
    };
    guint32 odd_plain;

    create_multiple_files ("mod", 4);
    show_view (window, &slot, NAUTILUS_VIEW_LIST_ID, 5, 600);
    view = get_view (slot);
    selection = get_selection (view);
    wait_for_frames (view);
    odd_plain = get_row_color (view, 3);
    gtk_selection_model_select_item (selection, 1, TRUE);
    gtk_selection_model_select_item (selection, 3, FALSE);
    wait_for_frames (view);

    for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
    {
        g_autofree char *marks = NULL;

        drag_rows (view, 2, middle_of (view, 3), cases[i].modifiers);
        marks = get_marks (view);
        g_assert_cmpstr (marks, ==, cases[i].marks);
    }

    /* A selected odd row to be unselected shows its stripe. */
    wait_for_frames (view);
    g_assert_true (colors_match (get_row_color (view, 3), odd_plain));
    g_assert_true (colors_match (get_row_color (view, 2), get_accent_pixel ()));

    let_go (view);
    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* Ends count, as in GTK: a rectangle reaching a row's first pixel covers
 * it; one that stops just short of a row does not. */
static void
test_list_edges (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autofree char *reaching = NULL;
    g_autofree char *short_of = NULL;
    graphene_rect_t first, second;
    GtkWidget *view;

    create_multiple_files ("edge", 3);
    show_view (window, &slot, NAUTILUS_VIEW_LIST_ID, 4, 600);
    view = get_view (slot);
    first = get_bounds (view, 1);
    second = get_bounds (view, 2);
    g_assert_cmpfloat_with_epsilon (first.origin.y + first.size.height, second.origin.y, 0.01);

    /* Downwards from row 1, to the first pixel of row 2 and to the last of
     * row 1. */
    drag_rows (view, 1, second.origin.y, 0);
    reaching = get_marks (view);
    g_assert_cmpstr (reaching, ==, ".++.");
    drag_rows (view, 1, second.origin.y - 1, 0);
    short_of = get_marks (view);
    g_assert_cmpstr (short_of, ==, ".+..");

    let_go (view);
    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* While the list scrolls under a still pointer, as GTK's autoscroll does,
 * the rectangle grows with it: rows coming into view are marked as they
 * come, and rows reused for other positions lose old marks. */
static void
test_list_scroll (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    GtkAdjustment *vadjustment;
    graphene_rect_t view_box;
    GtkWidget *view;
    double start, pointer;
    g_autoptr (GPtrArray) items = NULL;
    guint n_marked = 0;

    create_multiple_files ("scroll", 80);
    show_view (window, &slot, NAUTILUS_VIEW_LIST_ID, 81, 400);
    view = get_view (slot);
    vadjustment = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (view));
    g_assert_cmpfloat (gtk_adjustment_get_upper (vadjustment), >,
                       gtk_adjustment_get_page_size (vadjustment) + 600);
    g_assert_true (gtk_widget_compute_bounds (view, view, &view_box));

    start = middle_of (view, 1);
    pointer = view_box.origin.y + view_box.size.height / 2;
    peregrine_rubberband_set_for_test (view, TRUE, 20, start, 20, pointer, 0);
    gtk_adjustment_set_value (vadjustment, 500);
    wait_for_frames (view);

    items = get_mapped_items (view);
    for (guint i = 0; i < items->len; i++)
    {
        GtkWidget *item = items->pdata[i];
        graphene_rect_t bounds;
        gboolean covered;

        g_assert_true (gtk_widget_compute_bounds (item, view, &bounds));
        /* Both ends in content coordinates: rows above the start are gone
         * from view. */
        covered = bounds.origin.y + 500 <= pointer + 500 &&
                  bounds.origin.y + bounds.size.height + 500 > start;
        g_assert_cmpint (gtk_widget_has_css_class (item, SELECTED), ==, covered);
        g_assert_false (gtk_widget_has_css_class (item, UNSELECTED));
        n_marked += covered;
    }
    g_assert_cmpuint (n_marked, >, 2);
    g_assert_cmpuint (n_marked, <, items->len);

    let_go (view);
    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* In the tree, a rectangle over an open folder's row alone covers the
 * folder, not its items below. */
static void
test_tree_children (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GFile) dir = g_file_new_build_filename (test_get_tmp_dir (), "a_folder", NULL);
    g_autofree char *marks = NULL;
    GListModel *model;
    GtkWidget *view;
    guint dir_position = GTK_INVALID_LIST_POSITION;

    g_file_make_directory (dir, NULL, NULL);
    for (guint i = 0; i < 2; i++)
    {
        g_autofree char *name = g_strdup_printf ("inner_%u", i);
        g_autoptr (GFile) file = g_file_get_child (dir, name);
        g_autoptr (GFileOutputStream) stream = g_file_create (file, G_FILE_CREATE_NONE, NULL, NULL);
    }
    create_multiple_files ("tree", 2);
    show_view (window, &slot, NAUTILUS_VIEW_LIST_ID, 4, 600);
    view = get_view (slot);
    model = G_LIST_MODEL (get_selection (view));

    for (guint i = 0; i < g_list_model_get_n_items (model); i++)
    {
        g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, i);
        g_autoptr (NautilusViewItem) item = gtk_tree_list_row_get_item (row);
        const char *name = nautilus_file_get_name (nautilus_view_item_get_file (item));

        if (g_strcmp0 (name, "a_folder") == 0)
        {
            dir_position = i;
            gtk_tree_list_row_set_expanded (row, TRUE);
        }
    }
    g_assert_cmpuint (dir_position, ==, 0);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 6);
    /* The slide of the opening folder. */
    for (guint i = 0; i < 20; i++)
    {
        wait_for_frames (view);
    }

    drag_rows (view, 0, middle_of (view, 0) + 1, 0);
    marks = get_marks (view);
    g_assert_cmpstr (marks, ==, "+.....");

    let_go (view);
    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

/* In the grid, items show as selected as soon as the rectangle reaches
 * them, with the name on the accent pill. */
static void
test_grid (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autofree char *marks = NULL;
    graphene_rect_t first, second, label;
    GtkWidget *view;
    GtkWidget *name;

    create_multiple_files ("grid", 3);
    show_view (window, &slot, NAUTILUS_VIEW_GRID_ID, 4, 400);
    view = get_view (slot);
    first = get_bounds (view, 0);
    second = get_bounds (view, 1);
    g_assert_cmpfloat_with_epsilon (first.origin.y, second.origin.y, 0.01);

    /* From the middle of the first item to the start of the second. */
    peregrine_rubberband_set_for_test (view, TRUE,
                                       first.origin.x + first.size.width / 2,
                                       first.origin.y + first.size.height / 2,
                                       second.origin.x + 1,
                                       second.origin.y + 5,
                                       0);
    marks = get_marks (view);
    g_assert_cmpstr (marks, ==, "++..");
    wait_for_frames (view);

    name = gtk_widget_get_first_child (find_by_css_class (get_item_at (view, 1), "icon-ui-labels-box"));
    g_assert_true (gtk_widget_compute_bounds (name, view, &label));
    g_assert_true (colors_match (get_pixel_at (view, label.origin.x - 2, label.origin.y + label.size.height / 2),
                                 get_accent_pixel ()));
    name = gtk_widget_get_first_child (find_by_css_class (get_item_at (view, 2), "icon-ui-labels-box"));
    g_assert_true (gtk_widget_compute_bounds (name, view, &label));
    g_assert_false (colors_match (get_pixel_at (view, label.origin.x - 2, label.origin.y + label.size.height / 2),
                                  get_accent_pixel ()));

    let_go (view);
    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

static GtkEventController *
find_controller (GtkWidget *widget,
                 GType      type)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

        if (G_TYPE_CHECK_INSTANCE_TYPE (controller, type))
        {
            return controller;
        }
    }

    return NULL;
}

/* Whether a press at the middle of @target, inside @cell, would start a
 * selection rectangle. */
static gboolean
starts_band_at (GtkWidget *cell,
                GtkWidget *target,
                double     dx)
{
    graphene_rect_t bounds;

    g_assert_true (gtk_widget_compute_bounds (target, cell, &bounds));

    return peregrine_rubberband_press_starts_band (NAUTILUS_VIEW_CELL (cell),
                                                   GTK_GESTURE (find_controller (cell, GTK_TYPE_GESTURE_CLICK)),
                                                   bounds.origin.x + bounds.size.width / 2 + dx,
                                                   bounds.origin.y + bounds.size.height / 2);
}

/* What the file drag source of @cell makes of a drag from (@x, @y). */
static GdkContentProvider *
prepare_drag (GtkWidget *cell,
              double     x,
              double     y)
{
    GtkEventController *source = find_controller (cell, GTK_TYPE_DRAG_SOURCE);
    GdkContentProvider *content = NULL;

    g_assert_nonnull (source);
    g_signal_emit_by_name (source, "prepare", x, y, &content);

    return content;
}

/* In the list, a drag from a row off its icon draws a selection rectangle
 * instead of dragging the file: the press leaves GTK's rectangle on and the
 * file drag refuses to start. The name's text starts the rectangle too. On
 * the icon, anywhere on a selected row, and in the grid, the file is
 * dragged as before. */
static void
test_band_from_row (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (GdkContentProvider) from_date = NULL;
    g_autoptr (GdkContentProvider) from_name = NULL;
    g_autoptr (GdkContentProvider) from_icon = NULL;
    g_autoptr (GdkContentProvider) from_selected = NULL;
    NautilusFilesView *files_view;
    GtkWidget *view;
    GtkWidget *row;
    GtkWidget *name_cell = NULL;
    GtkWidget *date_cell = NULL;
    GtkWidget *grid_cell;
    GtkWidget *label;
    GtkWidget *icon;
    graphene_rect_t bounds;

    create_multiple_files ("band", 2);
    files_view = show_view (window, &slot, NAUTILUS_VIEW_LIST_ID, 3, 600);
    view = get_view (slot);
    row = get_item_at (view, 1);

    /* Cells of the row's columns, in order: name first. */
    for (GtkWidget *column = gtk_widget_get_first_child (row);
         column != NULL;
         column = gtk_widget_get_next_sibling (column))
    {
        GtkWidget *cell = find_widget (column, NAUTILUS_TYPE_VIEW_CELL);

        if (cell != NULL && name_cell == NULL)
        {
            name_cell = cell;
        }
        else if (cell != NULL && date_cell == NULL)
        {
            date_cell = cell;
        }
    }
    g_assert_nonnull (name_cell);
    g_assert_nonnull (date_cell);
    label = find_widget (name_cell, GTK_TYPE_LABEL);

    icon = find_by_css_class (name_cell, "nautilus-image");
    g_assert_false (starts_band_at (name_cell, icon, 0));
    g_assert_true (starts_band_at (name_cell, label, 0));
    g_assert_true (gtk_widget_compute_bounds (label, name_cell, &bounds));
    g_assert_true (starts_band_at (name_cell, label, bounds.size.width / 2 + 20));
    g_assert_true (starts_band_at (date_cell, date_cell, 0));

    g_assert_true (gtk_widget_compute_bounds (date_cell, date_cell, &bounds));
    from_date = prepare_drag (date_cell, bounds.size.width / 2, bounds.size.height / 2);
    g_assert_null (from_date);
    g_assert_true (gtk_widget_compute_bounds (label, name_cell, &bounds));
    from_name = prepare_drag (name_cell, bounds.origin.x + 2, bounds.origin.y + bounds.size.height / 2);
    g_assert_null (from_name);
    g_assert_true (gtk_widget_compute_bounds (icon, name_cell, &bounds));
    from_icon = prepare_drag (name_cell, bounds.origin.x + bounds.size.width / 2, bounds.origin.y + bounds.size.height / 2);
    g_assert_nonnull (from_icon);

    /* The drag from the icon selected the row: now all of it drags the
     * file. */
    g_assert_true (gtk_selection_model_is_selected (get_selection (view), 1));
    g_assert_false (starts_band_at (name_cell, label, 0));
    g_assert_true (gtk_widget_compute_bounds (label, name_cell, &bounds));
    g_assert_false (starts_band_at (name_cell, label, bounds.size.width / 2 + 20));
    g_assert_false (starts_band_at (date_cell, date_cell, 0));
    g_assert_true (gtk_widget_compute_bounds (date_cell, date_cell, &bounds));
    from_selected = prepare_drag (date_cell, bounds.size.width / 2, bounds.size.height / 2);
    g_assert_nonnull (from_selected);

    /* Another row is still not selected. */
    g_assert_true (starts_band_at (find_widget (get_item_at (view, 0), NAUTILUS_TYPE_VIEW_CELL),
                                   find_widget (find_widget (get_item_at (view, 0), NAUTILUS_TYPE_VIEW_CELL), GTK_TYPE_LABEL), 0));

    nautilus_files_view_change (files_view, NAUTILUS_VIEW_GRID_ID);
    ITER_CONTEXT_WHILE ((view = find_widget (GTK_WIDGET (slot), GTK_TYPE_GRID_VIEW)) == NULL ||
                        gtk_widget_get_first_child (view) == NULL ||
                        gtk_widget_get_width (gtk_widget_get_first_child (view)) == 0);
    wait_for_frames (view);
    grid_cell = find_widget (gtk_widget_get_first_child (view), NAUTILUS_TYPE_VIEW_CELL);
    g_assert_true (gtk_widget_compute_bounds (grid_cell, grid_cell, &bounds));
    g_assert_false (peregrine_rubberband_press_starts_band (NAUTILUS_VIEW_CELL (grid_cell),
                                                            GTK_GESTURE (find_controller (grid_cell, GTK_TYPE_GESTURE_CLICK)),
                                                            2, 2));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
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

    g_test_add_func ("/peregrine/rubberband/list-plain", test_list_plain);
    g_test_add_func ("/peregrine/rubberband/list-modifiers", test_list_modifiers);
    g_test_add_func ("/peregrine/rubberband/list-edges", test_list_edges);
    g_test_add_func ("/peregrine/rubberband/list-scroll", test_list_scroll);
    g_test_add_func ("/peregrine/rubberband/tree-children", test_tree_children);
    g_test_add_func ("/peregrine/rubberband/grid", test_grid);
    g_test_add_func ("/peregrine/rubberband/band-from-row", test_band_from_row);

    return g_test_run ();
}

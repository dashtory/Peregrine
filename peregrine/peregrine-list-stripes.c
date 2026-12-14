/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-list-stripes.h"

#define FILL_STATE_KEY "peregrine-stripes-fill"
/* Keep in step with the odd row rule in peregrine.css. */
#define STRIPE_COLOR "color-mix(in srgb, currentColor 5%, transparent)"

/* Keep in step with the rows' border-radius in peregrine.css. */
#define ROW_RADIUS 6

/* Stripes in the empty space below the last row, while all rows fit:
 * bands shaped like rows on the list's background, from a provider whose
 * one rule matches a class only this list carries. */
typedef struct
{
    GtkWidget *column_view;
    GtkWidget *list;
    GtkAdjustment *vadjustment;
    GtkAdjustment *hadjustment;
    GtkCssProvider *provider;
    char *style_class;
    char *css;
    guint idle_id;
} FillState;

/* The row widget around @cell when @cell sits in a GtkColumnView, which is
 * the list view; NULL in the grid and network views, and while unparented.
 * The hierarchy is columnview > listview > row > cell > NautilusViewCell. */
static GtkWidget *
get_column_view_row (GtkWidget *cell)
{
    GtkWidget *cell_widget = gtk_widget_get_parent (cell);
    GtkWidget *row = (cell_widget != NULL) ? gtk_widget_get_parent (cell_widget) : NULL;
    GtkWidget *list = (row != NULL) ? gtk_widget_get_parent (row) : NULL;

    if (list == NULL ||
        !GTK_IS_COLUMN_VIEW (gtk_widget_get_parent (list)) ||
        g_strcmp0 (gtk_widget_get_css_name (row), "row") != 0)
    {
        return NULL;
    }

    return row;
}

static guint
get_row_position (GtkWidget *widget)
{
    if (NAUTILUS_IS_VIEW_CELL (widget))
    {
        return nautilus_view_cell_get_position (NAUTILUS_VIEW_CELL (widget));
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        guint position = get_row_position (child);

        if (position != GTK_INVALID_LIST_POSITION)
        {
            return position;
        }
    }

    return GTK_INVALID_LIST_POSITION;
}

/* One striped band of the fill, shaped like a row: a rounded rectangle put
 * together from seven background layers, since a background's layers are
 * rectangles and gradients. A slab between the corners' rows, a strip above
 * and below it between the corners, and a quarter circle in each corner. */
static void
add_band (GString *images,
          GString *positions,
          GString *sizes,
          int      x,
          int      y,
          int      width,
          int      height)
{
    const int r = ROW_RADIUS;
    const struct
    {
        /* Where the circle's centre is in the corner's tile. */
        const char *centre;
        int x;
        int y;
    } corners[] =
    {
        { "100% 100%", x, y },
        { "0% 100%", x + width - r, y },
        { "100% 0%", x, y + height - r },
        { "0% 0%", x + width - r, y + height - r },
    };
    const struct
    {
        int x;
        int y;
        int width;
        int height;
    } boxes[] =
    {
        { x, y + r, width, height - 2 * r },
        { x + r, y, width - 2 * r, r },
        { x + r, y + height - r, width - 2 * r, r },
    };

    for (guint i = 0; i < G_N_ELEMENTS (boxes); i++)
    {
        g_string_append_printf (images, "%slinear-gradient(%s, %s)",
                                images->len > 0 ? ", " : "", STRIPE_COLOR, STRIPE_COLOR);
        g_string_append_printf (positions, "%s%dpx %dpx",
                                positions->len > 0 ? ", " : "", boxes[i].x, boxes[i].y);
        g_string_append_printf (sizes, "%s%dpx %dpx",
                                sizes->len > 0 ? ", " : "", boxes[i].width, boxes[i].height);
    }

    for (guint i = 0; i < G_N_ELEMENTS (corners); i++)
    {
        /* Half a pixel either side of the edge, as a rounded row's edge is
         * smoothed. */
        g_string_append_printf (images, ", radial-gradient(circle %dpx at %s, %s %d.5px, transparent %d.5px)",
                                r, corners[i].centre, STRIPE_COLOR, r - 1, r);
        g_string_append_printf (positions, ", %dpx %dpx", corners[i].x, corners[i].y);
        g_string_append_printf (sizes, ", %dpx %dpx", r, r);
    }
}

static char *
build_fill_css (FillState *state)
{
    GtkWidget *list = state->list;
    GtkAdjustment *vadjustment = state->vadjustment;
    GListModel *model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (state->column_view)));
    guint n_items = (model != NULL) ? g_list_model_get_n_items (model) : 0;
    graphene_rect_t bounds;

    /* Only while nothing scrolls: the background stays put when rows move. */
    if (n_items == 0 ||
        gtk_adjustment_get_upper (vadjustment) > gtk_adjustment_get_page_size (vadjustment))
    {
        return g_strdup ("");
    }

    for (GtkWidget *row = gtk_widget_get_first_child (list);
         row != NULL;
         row = gtk_widget_get_next_sibling (row))
    {
        g_autoptr (GString) images = NULL;
        g_autoptr (GString) positions = NULL;
        g_autoptr (GString) sizes = NULL;
        int list_height = gtk_widget_get_height (list);
        int x, y, width, height;

        if (g_strcmp0 (gtk_widget_get_css_name (row), "row") != 0 ||
            !gtk_widget_get_mapped (row) ||
            get_row_position (row) != n_items - 1 ||
            !gtk_widget_compute_bounds (row, list, &bounds) ||
            bounds.size.height < 1)
        {
            continue;
        }

        x = bounds.origin.x;
        y = bounds.origin.y + bounds.size.height;
        width = bounds.size.width;
        height = bounds.size.height;
        if (y >= list_height || width < 2 * ROW_RADIUS || height < 2 * ROW_RADIUS)
        {
            return g_strdup ("");
        }

        /* The bands continue the alternation: odd positions are striped.
         * Each has the last row's place, width and height, so it looks
         * like the row that would be there. */
        images = g_string_new (NULL);
        positions = g_string_new (NULL);
        sizes = g_string_new (NULL);
        for (guint position = n_items; y < list_height; position++, y += height)
        {
            if (position % 2 == 1)
            {
                add_band (images, positions, sizes, x, y, width, height);
            }
        }
        if (images->len == 0)
        {
            return g_strdup ("");
        }

        /* Widget coordinates start at the content box, hence the
         * background-origin. */
        return g_strdup_printf ("listview.%s {"
                                " background-image: %s;"
                                " background-repeat: no-repeat;"
                                " background-origin: content-box;"
                                " background-position: %s;"
                                " background-size: %s; }",
                                state->style_class, images->str, positions->str, sizes->str);
    }

    /* The last row is not laid out yet. */
    return g_strdup (state->css);
}

static gboolean
update_fill (gpointer user_data)
{
    FillState *state = user_data;
    g_autofree char *css = build_fill_css (state);

    state->idle_id = 0;

    if (g_strcmp0 (css, state->css) != 0)
    {
        gtk_css_provider_load_from_string (state->provider, css);
        g_free (state->css);
        state->css = g_steal_pointer (&css);
    }

    return G_SOURCE_REMOVE;
}

static void
schedule_fill (FillState *state)
{
    /* After the layout that changed the adjustment has placed the rows. */
    if (state->idle_id == 0)
    {
        state->idle_id = g_idle_add (update_fill, state);
    }
}

static void
fill_state_free (gpointer data)
{
    FillState *state = data;

    g_clear_handle_id (&state->idle_id, g_source_remove);
    g_signal_handlers_disconnect_by_data (state->vadjustment, state);
    g_signal_handlers_disconnect_by_data (state->hadjustment, state);
    g_object_unref (state->vadjustment);
    g_object_unref (state->hadjustment);
    gtk_style_context_remove_provider_for_display (gdk_display_get_default (),
                                                   GTK_STYLE_PROVIDER (state->provider));
    g_object_unref (state->provider);
    g_free (state->style_class);
    g_free (state->css);
    g_free (state);
}

static void
track_fill (GtkWidget *row)
{
    static guint last_id = 0;
    GtkWidget *list = gtk_widget_get_parent (row);
    GtkWidget *column_view = gtk_widget_get_parent (list);
    FillState *state;
    GtkAdjustment *vadjustment = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (column_view));
    GtkAdjustment *hadjustment = gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (column_view));

    if (g_object_get_data (G_OBJECT (column_view), FILL_STATE_KEY) != NULL ||
        vadjustment == NULL || hadjustment == NULL)
    {
        return;
    }

    state = g_new0 (FillState, 1);
    state->column_view = column_view;
    state->list = list;
    state->vadjustment = g_object_ref (vadjustment);
    state->hadjustment = g_object_ref (hadjustment);
    state->provider = gtk_css_provider_new ();
    state->style_class = g_strdup_printf ("peregrine-stripes-fill-%u", ++last_id);
    state->css = g_strdup ("");
    gtk_style_context_add_provider_for_display (gdk_display_get_default (),
                                                GTK_STYLE_PROVIDER (state->provider),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    gtk_widget_add_css_class (list, state->style_class);
    g_object_set_data_full (G_OBJECT (column_view), FILL_STATE_KEY, state, fill_state_free);

    /* Item count, zoom level, expanded folders and window height all change
     * the vertical adjustment; the width changes the horizontal one. */
    g_signal_connect_swapped (vadjustment, "changed", G_CALLBACK (schedule_fill), state);
    g_signal_connect_swapped (hadjustment, "changed", G_CALLBACK (schedule_fill), state);
    schedule_fill (state);
}

static void
update_row (NautilusViewCell *cell)
{
    GtkWidget *row = get_column_view_row (GTK_WIDGET (cell));
    guint position = nautilus_view_cell_get_position (cell);

    if (row == NULL || position == GTK_INVALID_LIST_POSITION)
    {
        return;
    }

    track_fill (row);

    /* Every cell of the row lands here; setting the class is idempotent. */
    if (position % 2 == 1)
    {
        gtk_widget_add_css_class (row, PEREGRINE_ROW_ODD_CLASS);
    }
    else
    {
        gtk_widget_remove_css_class (row, PEREGRINE_ROW_ODD_CLASS);
    }
}

/**
 * peregrine_list_stripes_track_cell:
 * @cell: a cell of the list, grid or network view
 *
 * Keeps the classes of @cell's row in step with the row's absolute
 * position: odd rows are striped, and a selected row joins its selected
 * neighbours. The view's folders also slide open and closed in the tree.
 * CSS :nth-child() cannot do this: GtkListView only creates widgets for the
 * visible rows and reuses them, so counting siblings flips the parity as the
 * list scrolls. Positions also change without a rebind when items are added
 * or removed above, hence the notify. In the grid, a selected item's name
 * hugs its text, columns keep a fixed pitch, and an item takes the pointer
 * only on its icon and its name.
 */
void
peregrine_list_stripes_track_cell (NautilusViewCell *cell)
{
    g_signal_connect (cell, "notify::position", G_CALLBACK (update_row), NULL);
    g_signal_connect (cell, "map", G_CALLBACK (update_row), NULL);
}

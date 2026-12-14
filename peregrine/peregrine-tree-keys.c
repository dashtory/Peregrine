/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include <math.h>

#include "peregrine-tree-keys.h"

#include "nautilus-view-cell.h"
#include "nautilus-view-item.h"

#define PLACE_KEY "peregrine-tree-keys-place"
/* A folder that has not told its files by then is left to itself. */
#define PLACE_TIMEOUT_MS 3000
/* How many times in a row the folder may be missing from the screen. */
#define PLACE_MAX_MISSES 4

/* GTK keeps one row where it is when rows come and go: the one at the same
 * share of the view's height as the list is scrolled, the top row at the
 * top of the list, the middle one half way down. Folders opened above that
 * row push what is before them up and out of sight, and so the folders
 * themselves. Folders should open downwards, so this holds the topmost of
 * the folders that a key opened or closed where it was, until their files
 * have come. */
typedef struct
{
    /* Not owned: this is data of the view. */
    GtkColumnView *view;
    GtkWidget *list;
    GtkTreeListRow *top;
    /* The folders whose files are awaited. */
    GPtrArray *rows;
    /* Where the top of @top's row was in the view. */
    double y;
    GdkFrameClock *clock;
    gulong layout_id;
    GListModel *model;
    gulong changed_id;
    /* Rows came or went since the folder was last put in place. */
    gboolean changed;
    guint misses;
    gint64 deadline;
} Place;

static void
place_free (gpointer data)
{
    Place *place = data;

    g_clear_signal_handler (&place->layout_id, place->clock);
    g_clear_signal_handler (&place->changed_id, place->model);
    g_clear_object (&place->clock);
    g_clear_object (&place->model);
    g_clear_object (&place->top);
    g_clear_pointer (&place->rows, g_ptr_array_unref);
    g_free (place);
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

static GtkWidget *
get_list (GtkColumnView *column_view)
{
    for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (column_view));
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "listview") == 0)
        {
            return child;
        }
    }

    return NULL;
}

/* Whether the row showing @position is on screen, and where its top is in
 * the list's visible part. */
static gboolean
get_row_y (GtkWidget *list,
           guint      position,
           double    *y)
{
    for (GtkWidget *row = gtk_widget_get_first_child (list);
         row != NULL;
         row = gtk_widget_get_next_sibling (row))
    {
        graphene_rect_t bounds;

        if (g_strcmp0 (gtk_widget_get_css_name (row), "row") == 0 &&
            gtk_widget_get_mapped (row) &&
            get_row_position (row) == position &&
            gtk_widget_compute_bounds (row, list, &bounds) &&
            bounds.origin.y + bounds.size.height > 0 &&
            bounds.origin.y < gtk_widget_get_height (list))
        {
            *y = bounds.origin.y;

            return TRUE;
        }
    }

    return FALSE;
}

static GtkAdjustment *
get_vadjustment (GtkColumnView *column_view)
{
    return gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (column_view));
}

static gboolean
place_is_awaited (Place *place)
{
    if (g_get_monotonic_time () > place->deadline)
    {
        return FALSE;
    }

    for (guint i = 0; i < place->rows->len; i++)
    {
        g_autoptr (GObject) item = gtk_tree_list_row_get_item (place->rows->pdata[i]);

        if (NAUTILUS_IS_VIEW_ITEM (item) && nautilus_view_item_get_loading (NAUTILUS_VIEW_ITEM (item)))
        {
            return TRUE;
        }
    }

    return FALSE;
}

static void
on_place_items_changed (Place *place)
{
    place->changed = TRUE;
    /* The rows move in the next layout. */
    gdk_frame_clock_request_phase (place->clock, GDK_FRAME_CLOCK_PHASE_LAYOUT);
}

/* After the window has laid its widgets out, and before it draws them: a
 * scroll from here is laid out again in the same frame. */
static void
on_place_layout (GdkFrameClock *clock,
                 Place         *place)
{
    g_autoptr (GObject) item = gtk_tree_list_row_get_item (place->top);
    GtkAdjustment *adjustment = get_vadjustment (place->view);
    double y;

    if (item == NULL || adjustment == NULL)
    {
        /* The folder is gone from the list. */
        g_object_set_data (G_OBJECT (place->view), PLACE_KEY, NULL);
        return;
    }

    if (place->changed)
    {
        guint position = gtk_tree_list_row_get_position (place->top);

        if (get_row_y (place->list, position, &y))
        {
            place->changed = FALSE;
            place->misses = 0;
            if (fabs (y - place->y) > 0.5)
            {
                gtk_adjustment_set_value (adjustment, gtk_adjustment_get_value (adjustment) + y - place->y);
                /* Laid out once more, the row is looked at again: the list
                 * may be too short to scroll that far. */
                return;
            }
        }
        else if (place->misses++ < PLACE_MAX_MISSES)
        {
            /* Out of sight: brought back first, put in place in the layout
             * that follows. */
            gtk_column_view_scroll_to (place->view, position, NULL, GTK_LIST_SCROLL_NONE, NULL);
            return;
        }
        else
        {
            place->changed = FALSE;
        }
    }

    if (!place_is_awaited (place))
    {
        g_object_set_data (G_OBJECT (place->view), PLACE_KEY, NULL);
    }
}

/* Holds @top where it is now while @rows (transfer full) open or close. */
static void
place_hold (GtkColumnView  *column_view,
            GtkTreeListRow *top,
            GPtrArray      *rows,
            double          y)
{
    GdkFrameClock *clock = gtk_widget_get_frame_clock (GTK_WIDGET (column_view));
    Place *place;

    if (clock == NULL)
    {
        g_ptr_array_unref (rows);
        return;
    }

    place = g_new0 (Place, 1);
    place->view = column_view;
    place->list = get_list (column_view);
    place->top = g_object_ref (top);
    place->rows = rows;
    place->y = y;
    place->deadline = g_get_monotonic_time () + PLACE_TIMEOUT_MS * 1000;
    place->clock = g_object_ref (clock);
    place->layout_id = g_signal_connect_after (clock, "layout", G_CALLBACK (on_place_layout), place);
    place->model = g_object_ref (G_LIST_MODEL (gtk_column_view_get_model (column_view)));
    place->changed_id = g_signal_connect_swapped (place->model, "items-changed",
                                                  G_CALLBACK (on_place_items_changed), place);
    /* Takes the place of an earlier one. */
    g_object_set_data_full (G_OBJECT (column_view), PLACE_KEY, place, place_free);
}

/**
 * peregrine_tree_keys_press:
 * @column_view: the list view's column view, shown as a tree
 * @keyval: GDK_KEY_Right or GDK_KEY_Left
 *
 * Right opens every selected folder and Left closes every selected folder,
 * not only the one the keyboard is on. (Towards the end of the line opens:
 * the keys swap in right-to-left text, as upstream's do.)
 *
 * Returns: whether a folder opened or closed. If none did (the selection
 * holds only files, or folders already in that state), the key is
 * upstream's: on a closed row or a file, Left goes to the folder around it.
 */
gboolean
peregrine_tree_keys_press (GtkColumnView *column_view,
                           guint          keyval)
{
    GtkSelectionModel *model = gtk_column_view_get_model (column_view);
    gboolean rtl = gtk_widget_get_direction (GTK_WIDGET (column_view)) == GTK_TEXT_DIR_RTL;
    gboolean expand = (keyval == GDK_KEY_Right) != rtl;
    g_autoptr (GtkBitset) selection = NULL;
    g_autoptr (GPtrArray) rows = NULL;
    GtkBitsetIter iter;
    guint position;
    GtkWidget *list;
    GtkTreeListRow *top = NULL;
    double y = 0;

    if (model == NULL)
    {
        return FALSE;
    }

    /* Rows first: opening or closing one moves the positions after it. */
    selection = gtk_selection_model_get_selection (model);
    rows = g_ptr_array_new_with_free_func (g_object_unref);
    for (gboolean valid = gtk_bitset_iter_init_first (&iter, selection, &position);
         valid;
         valid = gtk_bitset_iter_next (&iter, &position))
    {
        g_autoptr (GObject) item = g_list_model_get_item (G_LIST_MODEL (model), position);

        if (GTK_IS_TREE_LIST_ROW (item) &&
            gtk_tree_list_row_is_expandable (GTK_TREE_LIST_ROW (item)) &&
            gtk_tree_list_row_get_expanded (GTK_TREE_LIST_ROW (item)) != expand)
        {
            g_ptr_array_add (rows, g_steal_pointer (&item));
        }
    }

    if (rows->len == 0)
    {
        return FALSE;
    }

    /* The topmost of them on screen stays where it is and has the
     * keyboard: the folders open downwards from it. */
    list = get_list (column_view);
    for (guint i = 0; list != NULL && i < rows->len && top == NULL; i++)
    {
        guint row_position = gtk_tree_list_row_get_position (rows->pdata[i]);

        if (get_row_y (list, row_position, &y))
        {
            top = rows->pdata[i];
            gtk_column_view_scroll_to (column_view, row_position, NULL, GTK_LIST_SCROLL_FOCUS, NULL);
        }
    }
    if (top != NULL)
    {
        place_hold (column_view, top, g_ptr_array_ref (rows), y);
    }

    /* From the last one up, so that a folder closes before the folder
     * around it takes its row away. */
    for (guint i = rows->len; i > 0; i--)
    {
        gtk_tree_list_row_set_expanded (rows->pdata[i - 1], expand);
    }

    return TRUE;
}

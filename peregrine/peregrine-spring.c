/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-spring.h"

#include "nautilus-file.h"
#include "nautilus-global-preferences.h"
#include "nautilus-name-cell.h"
#include "nautilus-view-item.h"

/* Upstream opens a folder half a second after a drag comes to rest on it,
 * with no warning, and the user cannot tell what happens. Peregrine waits
 * longer, then blinks the folder's highlight before it opens it. The whole
 * sequence is one source, so that what stops upstream's timer (the drag
 * moving on, leaving or dropping) stops this too. */
typedef struct
{
    /* Weak: rows are recycled and rebuilt under a drag. */
    GtkWidget *widget;
    GSourceOnceFunc open;
    gpointer user_data;
    guint ticks;
} Spring;

static void
spring_set_blink (Spring   *spring,
                  gboolean  off)
{
    if (spring->widget == NULL)
    {
        return;
    }

    if (off)
    {
        gtk_widget_add_css_class (spring->widget, PEREGRINE_SPRING_BLINK_CLASS);
    }
    else
    {
        gtk_widget_remove_css_class (spring->widget, PEREGRINE_SPRING_BLINK_CLASS);
    }
}

static void
spring_free (gpointer data)
{
    Spring *spring = data;

    spring_set_blink (spring, FALSE);
    g_clear_weak_pointer (&spring->widget);
    g_free (spring);
}

static gboolean
spring_tick (gpointer data)
{
    Spring *spring = data;
    /* Rounded up to whole ticks. */
    guint delay_ticks = (PEREGRINE_SPRING_DELAY_MS + PEREGRINE_SPRING_BLINK_MS - 1) / PEREGRINE_SPRING_BLINK_MS;
    guint blink_tick;

    spring->ticks++;
    if (spring->ticks < delay_ticks)
    {
        return G_SOURCE_CONTINUE;
    }

    /* The highlight goes off and on in turns, and after the last time it
     * came back on the folder opens. */
    blink_tick = spring->ticks - delay_ticks;
    if (blink_tick < 2 * PEREGRINE_SPRING_BLINKS)
    {
        spring_set_blink (spring, blink_tick % 2 == 0);

        return G_SOURCE_CONTINUE;
    }

    spring_set_blink (spring, FALSE);
    /* May take the widget, and with it the source's id, away. */
    spring->open (spring->user_data);

    return G_SOURCE_REMOVE;
}

/**
 * peregrine_spring_add:
 * @widget: (nullable): the widget that shows the drop, a row or a grid
 *   item; %NULL if nothing is to blink
 * @open: called once the folder is to open
 * @user_data: data for @open
 *
 * Starts the wait of a spring-loaded folder: after
 * %PEREGRINE_SPRING_DELAY_MS the drop highlight of @widget blinks
 * %PEREGRINE_SPRING_BLINKS times (the class
 * %PEREGRINE_SPRING_BLINK_CLASS takes the highlight off, see peregrine.css),
 * then @open is called. As with g_timeout_add_once(), the source is gone
 * when @open runs.
 *
 * Returns: the id of the source; removing it calls the folder off and
 * leaves the highlight as it was.
 */
guint
peregrine_spring_add (GtkWidget       *widget,
                      GSourceOnceFunc  open,
                      gpointer         user_data)
{
    Spring *spring = g_new0 (Spring, 1);

    g_set_weak_pointer (&spring->widget, widget);
    spring->open = open;
    spring->user_data = user_data;

    return g_timeout_add_full (G_PRIORITY_DEFAULT, PEREGRINE_SPRING_BLINK_MS,
                               spring_tick, spring, spring_free);
}

/* The row of the column view that @cell is in, or %NULL in the grid and in
 * plain lists, where the cell is the whole item. */
static GtkWidget *
get_column_view_row (NautilusViewCell *cell)
{
    GtkWidget *parent = gtk_widget_get_parent (GTK_WIDGET (cell));
    GtkWidget *row = (parent != NULL) ? gtk_widget_get_parent (parent) : NULL;

    return (row != NULL && g_strcmp0 (gtk_widget_get_css_name (row), "row") == 0) ? row : NULL;
}

/**
 * peregrine_spring_add_for_cell:
 * @cell: a cell of the list or the grid, under a drag
 * @open: called with @cell once the folder is to open
 *
 * peregrine_spring_add() for a view's cell. In the list the row shows
 * the drop, not the cell; in the grid the cell does. Only what @open will
 * open blinks: a folder, while the user wants folders to open under a
 * drag.
 *
 * Returns: the id of the source
 */
guint
peregrine_spring_add_for_cell (NautilusViewCell *cell,
                               GSourceOnceFunc   open)
{
    g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (cell);
    NautilusFile *file = (item != NULL) ? nautilus_view_item_get_file (item) : NULL;
    GtkWidget *widget = NULL;

    if (file != NULL && nautilus_file_is_directory (file) &&
        g_settings_get_boolean (nautilus_preferences, NAUTILUS_PREFERENCES_OPEN_FOLDER_ON_DND_HOVER))
    {
        GtkWidget *row = get_column_view_row (cell);

        widget = (row != NULL) ? row : GTK_WIDGET (cell);
    }

    return peregrine_spring_add (widget, open, cell);
}

typedef struct
{
    GtkWidget *hover_target;
    GtkEventController *controller;
    /* Weak: the widget the controller is on, once the cell has a place. */
    GtkWidget *host;
} Hover;

static void
hover_free (gpointer  data,
            GClosure *closure)
{
    Hover *hover = data;

    g_clear_weak_pointer (&hover->host);
    g_object_unref (hover->controller);
    g_free (hover);
}

static void
on_hover_cell_map (NautilusViewCell *cell,
                   Hover            *hover)
{
    GtkWidget *row;
    GtkWidget *host;

    if (gtk_event_controller_get_widget (hover->controller) != NULL)
    {
        return;
    }

    row = get_column_view_row (cell);
    if (row == NULL)
    {
        host = hover->hover_target;
    }
    else if (NAUTILUS_IS_NAME_CELL (cell))
    {
        host = row;
    }
    else
    {
        /* The name cell's controller serves the whole row. */
        return;
    }

    g_set_weak_pointer (&hover->host, host);
    gtk_widget_add_controller (host, g_object_ref (hover->controller));
}

/* The row outlives a cell whose column goes away, and the controller's
 * handlers are the cell's. */
static void
on_hover_cell_destroy (NautilusViewCell *cell,
                       Hover            *hover)
{
    if (hover->host != NULL && gtk_event_controller_get_widget (hover->controller) == hover->host)
    {
        gtk_widget_remove_controller (hover->host, hover->controller);
    }
    g_clear_weak_pointer (&hover->host);
}

/**
 * peregrine_spring_attach_hover:
 * @cell: a cell of the list or the grid
 * @hover_target: the widget upstream watches a drag's rest on
 * @controller: (transfer full): the controller that watches it, with
 *   @cell's handlers connected
 *
 * Upstream puts @controller on @hover_target: in the list, the icon and
 * name of the name column and the text of the other columns, so a drag
 * resting elsewhere on a folder's row never opens the folder, though the
 * whole row shows the drop. Here a row of the list has one controller, the
 * name cell's, on the row itself, and the cells of the other columns have
 * none. Elsewhere (the grid, plain lists) it goes where upstream puts it.
 * That is known once @cell is shown, as it has no parent before.
 */
void
peregrine_spring_attach_hover (NautilusViewCell   *cell,
                               GtkWidget          *hover_target,
                               GtkEventController *controller)
{
    Hover *hover = g_new0 (Hover, 1);

    hover->hover_target = hover_target;
    hover->controller = controller;

    g_signal_connect_data (cell, "map", G_CALLBACK (on_hover_cell_map), hover, hover_free, G_CONNECT_DEFAULT);
    g_signal_connect (cell, "destroy", G_CALLBACK (on_hover_cell_destroy), hover);
}

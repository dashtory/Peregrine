/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-grid-hit.h"

#include "nautilus-grid-cell.h"
#include "nautilus-image.h"

/* In the grid an item answers the pointer only on its icon and on its
 * name; the rest of its column is empty space. GTK finds the widget
 * under the pointer with gtk_widget_pick (), which asks the children first
 * and then the widget's own contains (). So the cell's children other than
 * the icon take no pointer, and the cell, and the GtkListItemWidget around
 * it, contain only the icon's box and the name's text. Elsewhere the pick
 * reaches the grid itself, which already does everything empty space does:
 * a click clears the selection, a drag draws the selection rectangle, the
 * right button opens the folder's menu and a drop goes into the folder on
 * view. Touch follows the same rule. */

#define ICON_KEY "peregrine-grid-hit-icon"
#define NAME_KEY "peregrine-grid-hit-name"

static gboolean (*cell_contains_orig) (GtkWidget *widget,
                                       double x,
                                       double y);
static gboolean (*item_contains_orig) (GtkWidget *widget,
                                       double     x,
                                       double     y);

/* The cell a button went down on, until it comes up. GTK's click gestures
 * check on release that the pointer is still inside their widget: a press
 * on the icon that slips a pixel off it must still select the file. */
static GtkWidget *pressed_cell = NULL;
static guint clear_pressed_id = 0;

static void
set_pressed (GtkWidget *cell)
{
    g_clear_handle_id (&clear_pressed_id, g_source_remove);
    g_set_weak_pointer (&pressed_cell, cell);
}

static gboolean
clear_pressed (gpointer user_data)
{
    clear_pressed_id = 0;
    g_clear_weak_pointer (&pressed_cell);

    return G_SOURCE_REMOVE;
}

static gboolean
widget_has_point (GtkWidget *widget,
                  GtkWidget *cell,
                  double     x,
                  double     y)
{
    graphene_rect_t bounds;

    return widget != NULL &&
           gtk_widget_get_visible (widget) &&
           gtk_widget_compute_bounds (widget, cell, &bounds) &&
           graphene_rect_contains_point (&bounds, &GRAPHENE_POINT_INIT (x, y));
}

static GtkWidget *
get_name (GtkWidget *cell)
{
    return g_object_get_data (G_OBJECT (cell), NAME_KEY);
}

/* Whether (@x, @y), in @cell's coordinates, lies on the icon's box or the
 * name's text, exactly: no slack. The name's label hugs its text
 * (hug_grid_name () in peregrine-list-stripes.c). Captions and emblems do
 * not count. */
static gboolean
hits_icon_or_name (GtkWidget *cell,
                   double     x,
                   double     y)
{
    return widget_has_point (g_object_get_data (G_OBJECT (cell), ICON_KEY), cell, x, y) ||
           widget_has_point (get_name (cell), cell, x, y);
}

static gboolean
cell_contains (GtkWidget *widget,
               double     x,
               double     y)
{
    if (widget == pressed_cell || g_object_get_data (G_OBJECT (widget), ICON_KEY) == NULL)
    {
        return cell_contains_orig (widget, x, y);
    }

    return cell_contains_orig (widget, x, y) && hits_icon_or_name (widget, x, y);
}

/* GtkListItemWidget is private to GTK and serves every list of the
 * application: only those around a grid cell change. */
static gboolean
item_contains (GtkWidget *widget,
               double     x,
               double     y)
{
    GtkWidget *cell = gtk_widget_get_first_child (widget);
    graphene_point_t point;

    if (!NAUTILUS_IS_GRID_CELL (cell) || cell == pressed_cell ||
        g_object_get_data (G_OBJECT (cell), ICON_KEY) == NULL)
    {
        return item_contains_orig (widget, x, y);
    }

    return item_contains_orig (widget, x, y) &&
           gtk_widget_compute_point (widget, cell, &GRAPHENE_POINT_INIT (x, y), &point) &&
           hits_icon_or_name (cell, point.x, point.y);
}

/* Sees a press and its release before any gesture, and whether or not a
 * gesture claims them. The flag goes in an idle after the release, once
 * every gesture has handled it. */
static gboolean
on_cell_event (GtkEventControllerLegacy *controller,
               GdkEvent                 *event,
               gpointer                  user_data)
{
    GtkWidget *cell = gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (controller));

    switch (gdk_event_get_event_type (event))
    {
        case GDK_BUTTON_PRESS:
        case GDK_TOUCH_BEGIN:
        {
            set_pressed (cell);
        }
        break;

        case GDK_BUTTON_RELEASE:
        case GDK_TOUCH_END:
        case GDK_TOUCH_CANCEL:
        case GDK_GRAB_BROKEN:
        {
            if (clear_pressed_id == 0)
            {
                clear_pressed_id = g_idle_add (clear_pressed, NULL);
            }
        }
        break;

        default:
        {
        }
        break;
    }

    return GDK_EVENT_PROPAGATE;
}

/* A file dragged away takes the release with it. */
static void
on_drag_begin (GtkDragSource *source,
               GdkDrag       *drag,
               GtkWidget     *cell)
{
    if (pressed_cell == cell)
    {
        clear_pressed (NULL);
    }
}

static void
on_cell_unmap (GtkWidget *cell)
{
    if (pressed_cell == cell)
    {
        clear_pressed (NULL);
    }
}

/* The name's label no longer gets the pointer, so the cell shows the full
 * name of a shortened one, as upstream's on_label_query_tooltip () did. */
static gboolean
on_cell_query_tooltip (GtkWidget  *cell,
                       int         x,
                       int         y,
                       gboolean    keyboard_mode,
                       GtkTooltip *tooltip,
                       gpointer    user_data)
{
    GtkWidget *name = get_name (cell);

    if (keyboard_mode || !widget_has_point (name, cell, x, y) ||
        !pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (name))))
    {
        return FALSE;
    }

    gtk_tooltip_set_text (tooltip, gtk_label_get_text (GTK_LABEL (name)));

    return TRUE;
}

static void
install_item_contains (GtkWidget *cell)
{
    GtkWidget *item = gtk_widget_get_parent (cell);
    GtkWidgetClass *klass;

    if (item == NULL)
    {
        return;
    }

    klass = GTK_WIDGET_GET_CLASS (item);
    if (klass->contains != item_contains)
    {
        item_contains_orig = klass->contains;
        klass->contains = item_contains;
    }
}

static GtkWidget *
find_name (GtkWidget *cell)
{
    for (GtkWidget *child = gtk_widget_get_first_child (cell);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *label = gtk_widget_get_first_child (child);

        if (gtk_widget_has_css_class (child, "icon-ui-labels-box") && GTK_IS_LABEL (label))
        {
            return label;
        }
    }

    return NULL;
}

static void
find_drag_source (GtkWidget *cell)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (cell);

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (GTK_IS_DRAG_SOURCE (controller))
        {
            g_signal_connect_object (controller, "drag-begin", G_CALLBACK (on_drag_begin), cell, 0);
        }
    }
}

static void
on_cell_map (GtkWidget *cell)
{
    if (g_object_get_data (G_OBJECT (cell), ICON_KEY) != NULL)
    {
        install_item_contains (cell);
        return;
    }

    /* The cell's children and controllers are all in place by now. */
    for (GtkWidget *child = gtk_widget_get_first_child (cell);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (NAUTILUS_IS_IMAGE (child))
        {
            g_object_set_data (G_OBJECT (cell), ICON_KEY, child);
        }
        else
        {
            gtk_widget_set_can_target (child, FALSE);
        }
    }
    g_object_set_data (G_OBJECT (cell), NAME_KEY, find_name (cell));
    find_drag_source (cell);
    install_item_contains (cell);
}

/**
 * peregrine_grid_hit_track_cell:
 * @cell: a cell of the grid view
 *
 * Makes @cell take the pointer only on its icon and its name. The list
 * keeps whole rows.
 */
void
peregrine_grid_hit_track_cell (NautilusViewCell *cell)
{
    GtkWidgetClass *klass = GTK_WIDGET_GET_CLASS (cell);
    GtkEventController *controller;

    if (klass->contains != cell_contains)
    {
        cell_contains_orig = klass->contains;
        klass->contains = cell_contains;
    }

    controller = gtk_event_controller_legacy_new ();
    gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
    g_signal_connect (controller, "event", G_CALLBACK (on_cell_event), NULL);
    gtk_widget_add_controller (GTK_WIDGET (cell), controller);

    gtk_widget_set_has_tooltip (GTK_WIDGET (cell), TRUE);
    g_signal_connect (cell, "query-tooltip", G_CALLBACK (on_cell_query_tooltip), NULL);
    g_signal_connect (cell, "map", G_CALLBACK (on_cell_map), NULL);
    g_signal_connect (cell, "unmap", G_CALLBACK (on_cell_unmap), NULL);
}

void
peregrine_grid_hit_set_pressed_for_test (GtkWidget *cell)
{
    if (cell != NULL)
    {
        set_pressed (cell);
    }
    else
    {
        clear_pressed (NULL);
    }
}

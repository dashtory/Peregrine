/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-rubberband.h"

#include "peregrine-list-stripes.h"
#include "nautilus-image.h"
#include "nautilus-list-base.h"
#include "nautilus-name-cell.h"

#define STATE_KEY "peregrine-rubberband"

/* GTK's rubberband (gtklistbase.c) selects the items under the rectangle
 * only when it is let go, and keeps its state private. While it is dragged,
 * this follows the same events and marks the items the rectangle will
 * select or unselect by the same rules, so they show it at once. Nothing is
 * written to the selection model: GTK changes it on release relative to the
 * selection it sees then, and with Ctrl or Shift a live change would be
 * applied twice. */
typedef struct
{
    GtkWidget *view;
    GtkEventController *events;
    GtkEventController *keys;
    GtkAdjustment *hadjustment;
    GtkAdjustment *vadjustment;

    /* The press, in content coordinates: the view's plus the scroll. */
    gboolean pressed;
    double start_x;
    double start_y;
    /* The pointer, in the view's coordinates. */
    double x;
    double y;
    GdkModifierType modifiers;

    /* The rectangle shows, so items are marked. */
    gboolean active;
    gboolean for_test;
    GdkFrameClock *clock;
    gulong layout_id;
} RubberbandState;

static GtkSelectionModel *
get_selection (RubberbandState *state)
{
    return GTK_IS_GRID_VIEW (state->view) ?
           gtk_grid_view_get_model (GTK_GRID_VIEW (state->view)) :
           gtk_list_view_get_model (GTK_LIST_VIEW (state->view));
}

static const char *
get_item_css_name (RubberbandState *state)
{
    return GTK_IS_GRID_VIEW (state->view) ? "child" : "row";
}

static guint
get_item_position (GtkWidget *widget)
{
    if (NAUTILUS_IS_VIEW_CELL (widget))
    {
        return nautilus_view_cell_get_position (NAUTILUS_VIEW_CELL (widget));
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        guint position = get_item_position (child);

        if (position != GTK_INVALID_LIST_POSITION)
        {
            return position;
        }
    }

    return GTK_INVALID_LIST_POSITION;
}

/* GTK adds the rectangle's widget once the pointer has moved far enough,
 * and removes it on release, after applying the selection. */
static gboolean
rectangle_shows (RubberbandState *state)
{
    for (GtkWidget *child = gtk_widget_get_first_child (state->view);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "rubberband") == 0)
        {
            return TRUE;
        }
    }

    return FALSE;
}

static double
get_scroll (GtkAdjustment *adjustment)
{
    return (adjustment != NULL) ? gtk_adjustment_get_value (adjustment) : 0;
}

/* Whether the rectangle covers @item, by GTK's rules: in the list, a row
 * whose height meets the rectangle's (gtk_list_view_get_items_in_rect); in
 * the grid, an item whose area meets it. The rectangle runs from the press
 * to the pointer, ends included. */
static gboolean
covers (RubberbandState *state,
        GtkWidget       *item)
{
    double scroll_x = get_scroll (state->hadjustment);
    double scroll_y = get_scroll (state->vadjustment);
    double x = state->x + scroll_x;
    double y = state->y + scroll_y;
    double min_y = MIN (state->start_y, y);
    double max_y = MAX (state->start_y, y);
    graphene_rect_t bounds;
    double top;

    if (!gtk_widget_compute_bounds (item, state->view, &bounds))
    {
        return FALSE;
    }

    top = bounds.origin.y + scroll_y;
    if (top > max_y || top + bounds.size.height <= min_y)
    {
        return FALSE;
    }

    if (GTK_IS_GRID_VIEW (state->view))
    {
        double left = bounds.origin.x + scroll_x;

        return left <= MAX (state->start_x, x) &&
               left + bounds.size.width > MIN (state->start_x, x);
    }

    return TRUE;
}

/* What GTK will make of @selected under the rectangle on release
 * (gtk_list_base_apply_rubberband_selection): with no modifier it selects
 * what it covers and nothing else; Ctrl adds, Shift removes, both toggle. */
static gboolean
get_outcome (RubberbandState *state,
             gboolean         selected,
             gboolean         covered)
{
    gboolean modify = (state->modifiers & GDK_CONTROL_MASK) != 0;
    gboolean extend = (state->modifiers & GDK_SHIFT_MASK) != 0;

    if (modify && extend)
    {
        return selected != covered;
    }
    else if (modify)
    {
        return selected || covered;
    }
    else if (extend)
    {
        return selected && !covered;
    }

    return covered;
}

static void
set_class (GtkWidget  *widget,
           const char *style_class,
           gboolean    present)
{
    if (present)
    {
        gtk_widget_add_css_class (widget, style_class);
    }
    else
    {
        gtk_widget_remove_css_class (widget, style_class);
    }
}

static void
mark_item (RubberbandState *state,
           GtkWidget       *item,
           guint            position)
{
    GtkSelectionModel *selection = get_selection (state);
    gboolean selected = FALSE;
    gboolean outcome = FALSE;

    if (state->active && selection != NULL && position != GTK_INVALID_LIST_POSITION &&
        position < g_list_model_get_n_items (G_LIST_MODEL (selection)))
    {
        selected = gtk_selection_model_is_selected (selection, position);
        outcome = get_outcome (state, selected, covers (state, item));
    }

    set_class (item, PEREGRINE_RUBBERBAND_SELECTED_CLASS, state->active && outcome && !selected);
    set_class (item, PEREGRINE_RUBBERBAND_UNSELECTED_CLASS, state->active && !outcome && selected);
}

static void
mark_items (RubberbandState *state)
{
    const char *css_name = get_item_css_name (state);

    for (GtkWidget *item = gtk_widget_get_first_child (state->view);
         item != NULL;
         item = gtk_widget_get_next_sibling (item))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (item), css_name) == 0)
        {
            mark_item (state, item, get_item_position (item));
        }
    }

    if (GTK_IS_LIST_VIEW (state->view))
    {
        peregrine_list_stripes_update_joins (state->view);
    }
}

static void
update (RubberbandState *state)
{
    gboolean was_active = state->active;

    if (!state->for_test)
    {
        state->active = rectangle_shows (state);
    }

    if (state->active || was_active)
    {
        mark_items (state);
    }
}

static void
on_layout (GdkFrameClock   *clock,
           RubberbandState *state)
{
    g_clear_signal_handler (&state->layout_id, state->clock);
    g_clear_object (&state->clock);
    update (state);
}

/* After GTK has handled the event that brought this, and the rows have
 * their places for the current scroll: in the layout phase of the frame,
 * after the window's own layout. The marks show in the next frame. */
static void
schedule_update (RubberbandState *state)
{
    GdkFrameClock *clock = gtk_widget_get_frame_clock (state->view);

    if (state->layout_id != 0)
    {
        return;
    }

    if (clock == NULL)
    {
        update (state);
        return;
    }

    state->clock = g_object_ref (clock);
    state->layout_id = g_signal_connect_after (clock, "layout", G_CALLBACK (on_layout), state);
    gdk_frame_clock_request_phase (clock, GDK_FRAME_CLOCK_PHASE_LAYOUT);
}

static void
get_event_position (RubberbandState *state,
                    GdkEvent        *event,
                    double          *x,
                    double          *y)
{
    GtkNative *native = gtk_widget_get_native (state->view);
    double surface_x, surface_y;
    double native_x, native_y;
    graphene_point_t point;

    gdk_event_get_position (event, &surface_x, &surface_y);
    gtk_native_get_surface_transform (native, &native_x, &native_y);
    if (!gtk_widget_compute_point (GTK_WIDGET (native), state->view,
                                   &GRAPHENE_POINT_INIT (surface_x - native_x, surface_y - native_y),
                                   &point))
    {
        point = GRAPHENE_POINT_INIT (0, 0);
    }

    *x = point.x;
    *y = point.y;
}

/* Sees every event before GTK's rubberband gesture, which sits on the same
 * view, and lets it through. A gesture of its own would be denied as soon
 * as GTK's claims the drag. */
static gboolean
on_event (GtkEventControllerLegacy *controller,
          GdkEvent                 *event,
          RubberbandState          *state)
{
    GdkEventType type = gdk_event_get_event_type (event);

    if (state->for_test)
    {
        return GDK_EVENT_PROPAGATE;
    }

    if (type == GDK_BUTTON_PRESS && gdk_button_event_get_button (event) == GDK_BUTTON_PRIMARY)
    {
        get_event_position (state, event, &state->x, &state->y);
        state->start_x = state->x + get_scroll (state->hadjustment);
        state->start_y = state->y + get_scroll (state->vadjustment);
        state->modifiers = gdk_event_get_modifier_state (event);
        state->pressed = TRUE;
    }
    else if (state->pressed && type == GDK_MOTION_NOTIFY)
    {
        get_event_position (state, event, &state->x, &state->y);
        state->modifiers = gdk_event_get_modifier_state (event);
        schedule_update (state);
    }
    else if (state->pressed &&
             ((type == GDK_BUTTON_RELEASE && gdk_button_event_get_button (event) == GDK_BUTTON_PRIMARY) ||
              type == GDK_GRAB_BROKEN))
    {
        state->pressed = FALSE;
        schedule_update (state);
    }

    return GDK_EVENT_PROPAGATE;
}

/* Ctrl or Shift pressed or let go while the pointer stays put. Keys go to
 * the focus, which is the view's parent after a press on the background. */
static gboolean
on_modifiers (GtkEventControllerKey *controller,
              GdkModifierType        modifiers,
              RubberbandState       *state)
{
    if (state->pressed && !state->for_test)
    {
        state->modifiers = modifiers;
        schedule_update (state);
    }

    return GDK_EVENT_PROPAGATE;
}

static void
on_scroll (RubberbandState *state)
{
    if (state->active)
    {
        schedule_update (state);
    }
}

static void
track_adjustment (RubberbandState  *state,
                  GtkAdjustment   **slot,
                  GtkAdjustment    *adjustment)
{
    if (*slot == adjustment)
    {
        return;
    }

    if (*slot != NULL)
    {
        g_signal_handlers_disconnect_by_data (*slot, state);
        g_clear_object (slot);
    }

    if (adjustment != NULL)
    {
        *slot = g_object_ref (adjustment);
        g_signal_connect_swapped (adjustment, "value-changed", G_CALLBACK (on_scroll), state);
    }
}

static void
track_adjustments (RubberbandState *state)
{
    track_adjustment (state, &state->hadjustment,
                      gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (state->view)));
    track_adjustment (state, &state->vadjustment,
                      gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (state->view)));
}

static void
state_free (gpointer data)
{
    RubberbandState *state = data;

    if (state->layout_id != 0)
    {
        g_signal_handler_disconnect (state->clock, state->layout_id);
    }
    g_clear_object (&state->clock);
    track_adjustment (state, &state->hadjustment, NULL);
    track_adjustment (state, &state->vadjustment, NULL);
    g_signal_handlers_disconnect_by_data (state->view, state);
    /* The view may outlive its list base's controllers. */
    if (state->keys != NULL)
    {
        g_object_remove_weak_pointer (G_OBJECT (state->keys), (gpointer *) &state->keys);
        if (gtk_event_controller_get_widget (state->keys) != NULL)
        {
            gtk_widget_remove_controller (gtk_event_controller_get_widget (state->keys), state->keys);
        }
    }
    g_free (state);
}

/* The list (inside the column view) or grid that @item sits in. */
static GtkWidget *
get_view (GtkWidget *item)
{
    GtkWidget *view = gtk_widget_get_parent (item);

    if (GTK_IS_GRID_VIEW (view) ||
        (GTK_IS_LIST_VIEW (view) && GTK_IS_COLUMN_VIEW (gtk_widget_get_parent (view))))
    {
        return view;
    }

    return NULL;
}

static RubberbandState *
get_state (GtkWidget *view)
{
    RubberbandState *state = g_object_get_data (G_OBJECT (view), STATE_KEY);
    GtkWidget *list_base;

    if (state != NULL)
    {
        return state;
    }

    state = g_new0 (RubberbandState, 1);
    state->view = view;
    g_object_set_data_full (G_OBJECT (view), STATE_KEY, state, state_free);

    state->events = gtk_event_controller_legacy_new ();
    gtk_event_controller_set_propagation_phase (state->events, GTK_PHASE_CAPTURE);
    g_signal_connect (state->events, "event", G_CALLBACK (on_event), state);
    gtk_widget_add_controller (view, state->events);

    list_base = gtk_widget_get_ancestor (view, NAUTILUS_TYPE_LIST_BASE);
    if (list_base != NULL)
    {
        state->keys = gtk_event_controller_key_new ();
        g_object_add_weak_pointer (G_OBJECT (state->keys), (gpointer *) &state->keys);
        gtk_event_controller_set_propagation_phase (state->keys, GTK_PHASE_CAPTURE);
        g_signal_connect (state->keys, "modifiers", G_CALLBACK (on_modifiers), state);
        gtk_widget_add_controller (list_base, state->keys);
    }

    g_signal_connect_swapped (view, "notify::hadjustment", G_CALLBACK (track_adjustments), state);
    g_signal_connect_swapped (view, "notify::vadjustment", G_CALLBACK (track_adjustments), state);
    track_adjustments (state);

    return state;
}

/* The row or grid item widget around @cell, or NULL. */
static GtkWidget *
get_item (GtkWidget *cell)
{
    for (GtkWidget *widget = cell; widget != NULL; widget = gtk_widget_get_parent (widget))
    {
        if (get_view (widget) != NULL)
        {
            return widget;
        }
    }

    return NULL;
}

/* Rows and items are recycled as the view scrolls, and change position
 * without a rebind when items come or go above them. */
static void
update_cell (NautilusViewCell *cell)
{
    GtkWidget *item = get_item (GTK_WIDGET (cell));
    RubberbandState *state;

    if (item == NULL)
    {
        return;
    }

    state = get_state (get_view (item));
    if (state->active ||
        gtk_widget_has_css_class (item, PEREGRINE_RUBBERBAND_SELECTED_CLASS) ||
        gtk_widget_has_css_class (item, PEREGRINE_RUBBERBAND_UNSELECTED_CLASS))
    {
        mark_item (state, item, nautilus_view_cell_get_position (cell));
        /* Its neighbours join it by their marks, which may still be those
         * of the items they showed before. */
        schedule_update (state);
    }
}

/**
 * peregrine_rubberband_track_cell:
 * @cell: a cell of the list, grid or network view
 *
 * Shows the selection a dragged selection rectangle will make on @cell's
 * row or item while the rectangle is dragged. Sets the view up the first
 * time.
 */
void
peregrine_rubberband_track_cell (NautilusViewCell *cell)
{
    g_signal_connect (cell, "notify::position", G_CALLBACK (update_cell), NULL);
    g_signal_connect (cell, "map", G_CALLBACK (update_cell), NULL);
}

/**
 * peregrine_rubberband_is_selected:
 * @view: the list or grid
 * @selection: @view's selection model
 * @position: an item's position
 *
 * Returns: whether the item at @position shows as selected: as the
 * dragged selection rectangle will leave it, or as it is.
 */
gboolean
peregrine_rubberband_is_selected (GtkWidget         *view,
                                  GtkSelectionModel *selection,
                                  guint              position)
{
    RubberbandState *state = g_object_get_data (G_OBJECT (view), STATE_KEY);
    gboolean selected = gtk_selection_model_is_selected (selection, position);

    if (state != NULL && state->active)
    {
        for (GtkWidget *item = gtk_widget_get_first_child (view);
             item != NULL;
             item = gtk_widget_get_next_sibling (item))
        {
            if (gtk_widget_has_css_class (item, PEREGRINE_RUBBERBAND_SELECTED_CLASS) ||
                gtk_widget_has_css_class (item, PEREGRINE_RUBBERBAND_UNSELECTED_CLASS))
            {
                if (get_item_position (item) == position)
                {
                    return !selected;
                }
            }
        }
    }

    return selected;
}

/**
 * peregrine_rubberband_press_starts_band:
 * @cell: a cell of the list, grid or network view
 * @gesture: the gesture on @cell that saw the press
 * @x: where, in @cell's coordinates
 * @y: where, in @cell's coordinates
 *
 * In the list, a drag that starts on a row but off its icon draws a
 * selection rectangle, and so does one from the name's text; one that
 * starts on the icon drags the file. A selected row is dragged from
 * anywhere on it, so what a rectangle has selected can be picked up at
 * once. Upstream turns the rectangle off on any press on a row, so in a
 * full folder there was nearly nowhere to start it. Touch keeps upstream's
 * way: a drag along rows scrolls.
 *
 * Returns: whether a drag from (@x, @y) draws a selection rectangle
 * instead of dragging the file.
 */
gboolean
peregrine_rubberband_press_starts_band (NautilusViewCell *cell,
                                        GtkGesture       *gesture,
                                        double            x,
                                        double            y)
{
    GdkDevice *device = gtk_event_controller_get_current_event_device (GTK_EVENT_CONTROLLER (gesture));
    GtkWidget *item = get_item (GTK_WIDGET (cell));
    GtkWidget *view = (item != NULL) ? get_view (item) : NULL;
    GtkSelectionModel *selection;
    guint position = nautilus_view_cell_get_position (cell);
    gboolean on_icon = FALSE;
    gboolean starts_band;

    if (view == NULL || !GTK_IS_LIST_VIEW (view) ||
        (device != NULL && gdk_device_get_source (device) == GDK_SOURCE_TOUCHSCREEN))
    {
        return FALSE;
    }

    selection = gtk_list_view_get_model (GTK_LIST_VIEW (view));

    for (GtkWidget *widget = gtk_widget_pick (GTK_WIDGET (cell), x, y, GTK_PICK_DEFAULT);
         widget != NULL && widget != GTK_WIDGET (cell);
         widget = gtk_widget_get_parent (widget))
    {
        if (NAUTILUS_IS_IMAGE (widget))
        {
            on_icon = TRUE;
            break;
        }
    }

    starts_band = !on_icon &&
                  !(selection != NULL && position != GTK_INVALID_LIST_POSITION &&
                    gtk_selection_model_is_selected (selection, position));

    g_debug ("press on %s at %.0f,%.0f (position %u, device source %d): %s",
             G_OBJECT_TYPE_NAME (cell), x, y, position,
             (device != NULL) ? (int) gdk_device_get_source (device) : -1,
             starts_band ? "selection rectangle" : "file drag");

    return starts_band;
}

void
peregrine_rubberband_set_for_test (GtkWidget       *view,
                                   gboolean         active,
                                   double           start_x,
                                   double           start_y,
                                   double           x,
                                   double           y,
                                   GdkModifierType  modifiers)
{
    RubberbandState *state = get_state (view);

    state->for_test = TRUE;
    state->active = active;
    state->pressed = active;
    state->start_x = start_x + get_scroll (state->hadjustment);
    state->start_y = start_y + get_scroll (state->vadjustment);
    state->x = x;
    state->y = y;
    state->modifiers = modifiers;
    mark_items (state);
    if (!active)
    {
        state->for_test = FALSE;
    }
}

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine-sidebar"

#include <config.h>

#include "peregrine-sidebar-resize.h"

#include <math.h>

#include "peregrine-preferences.h"

#define RESIZE_KEY "peregrine-sidebar-resize"
/* How far the edge takes a press: into the sidebar, and out of it (where
 * the content starts with its own margin). */
#define ZONE_INSIDE 2
#define ZONE_OUTSIDE 3
/* From the window's edge, when the sidebar is hidden. */
#define ZONE_HIDDEN 4

/* AdwOverlaySplitView has no handle. The window's split view keeps its
 * fixed width, min = max, and the controllers here change it; each window
 * has its own, and new windows take the last one set. */
typedef struct
{
    AdwOverlaySplitView *split_view;
    GtkGesture *gesture;
    int width;
    /* The width at the press, 0 if the sidebar was hidden. */
    int start_width;
    /* The window's width at the press, shown or not. */
    int width_before;
    gboolean dragging;
    gboolean in_zone;
} Resize;

static Resize *
get_resize (AdwOverlaySplitView *split_view)
{
    return g_object_get_data (G_OBJECT (split_view), RESIZE_KEY);
}

static gboolean
sidebar_on_right (Resize *resize)
{
    gboolean rtl = gtk_widget_get_direction (GTK_WIDGET (resize->split_view)) == GTK_TEXT_DIR_RTL;
    gboolean end = adw_overlay_split_view_get_sidebar_position (resize->split_view) == GTK_PACK_END;

    return rtl != end;
}

/* How far @x lies from the sidebar's edge, away from the sidebar. */
static double
distance_from_edge (Resize *resize,
                    double  x)
{
    gboolean shown = adw_overlay_split_view_get_show_sidebar (resize->split_view);
    int edge = shown ? resize->width : 0;

    if (sidebar_on_right (resize))
    {
        return gtk_widget_get_width (GTK_WIDGET (resize->split_view)) - edge - x;
    }

    return x - edge;
}

static gboolean
in_zone (Resize *resize,
         double  x)
{
    double distance;

    /* A narrow window's sidebar slides over the content: no handle. */
    if (adw_overlay_split_view_get_collapsed (resize->split_view))
    {
        return FALSE;
    }

    distance = distance_from_edge (resize, x);

    if (!adw_overlay_split_view_get_show_sidebar (resize->split_view))
    {
        return distance >= 0 && distance <= ZONE_HIDDEN;
    }

    return distance >= -ZONE_INSIDE && distance <= ZONE_OUTSIDE;
}

static void
set_width (Resize *resize,
           int     width)
{
    resize->width = width;
    adw_overlay_split_view_set_min_sidebar_width (resize->split_view, width);
    adw_overlay_split_view_set_max_sidebar_width (resize->split_view, width);
}

static void
update_cursor (Resize *resize)
{
    gtk_widget_set_cursor_from_name (GTK_WIDGET (resize->split_view),
                                     resize->in_zone || resize->dragging ? "col-resize" : NULL);
}

static gboolean
resize_begin (Resize *resize,
              double  x)
{
    if (!in_zone (resize, x))
    {
        return FALSE;
    }

    resize->dragging = TRUE;
    resize->width_before = resize->width;
    resize->start_width = adw_overlay_split_view_get_show_sidebar (resize->split_view) ? resize->width : 0;
    update_cursor (resize);
    g_debug ("resize from %.0f, sidebar %d wide", x, resize->start_width);

    return TRUE;
}

/* The width follows the pointer between the limits; past the minimum it
 * holds, until the pointer leaves less than half of it, and then the
 * sidebar hides. Back over that line, it shows again. */
static void
resize_update (Resize *resize,
               double  offset_x)
{
    double wanted;

    if (!resize->dragging)
    {
        return;
    }

    wanted = resize->start_width + (sidebar_on_right (resize) ? -offset_x : offset_x);

    if (wanted < PEREGRINE_SIDEBAR_HIDE_WIDTH)
    {
        adw_overlay_split_view_set_show_sidebar (resize->split_view, FALSE);
        return;
    }

    set_width (resize, CLAMP ((int) round (wanted),
                              PEREGRINE_SIDEBAR_MIN_WIDTH,
                              PEREGRINE_SIDEBAR_MAX_WIDTH));
    adw_overlay_split_view_set_show_sidebar (resize->split_view, TRUE);
}

/* A sidebar hidden by the drag keeps the width it had before it, which
 * passed the minimum on its way, and the key: F9 brings it back as it
 * was. */
static void
resize_end (Resize *resize)
{
    gboolean shown;

    if (!resize->dragging)
    {
        return;
    }

    resize->dragging = FALSE;
    update_cursor (resize);
    shown = adw_overlay_split_view_get_show_sidebar (resize->split_view);

    if (shown)
    {
        g_settings_set_int (peregrine_preferences_get (),
                            PEREGRINE_PREFERENCES_SIDEBAR_WIDTH, resize->width);
    }
    else
    {
        set_width (resize, resize->width_before);
    }

    g_debug ("resize ends: sidebar %s, %d wide", shown ? "shown" : "hidden", resize->width);
}

static void
on_drag_begin (GtkGestureDrag *gesture,
               double          start_x,
               double          start_y,
               gpointer        user_data)
{
    Resize *resize = user_data;

    if (gtk_gesture_single_get_current_button (GTK_GESTURE_SINGLE (gesture)) != GDK_BUTTON_PRIMARY ||
        !resize_begin (resize, start_x))
    {
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_DENIED);
        return;
    }

    gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
}

static void
on_drag_update (GtkGestureDrag *gesture,
                double          offset_x,
                double          offset_y,
                gpointer        user_data)
{
    resize_update (user_data, offset_x);
}

static void
on_drag_end (GtkGestureDrag *gesture,
             double          offset_x,
             double          offset_y,
             gpointer        user_data)
{
    resize_end (user_data);
}

static void
on_motion (GtkEventControllerMotion *controller,
           double                    x,
           double                    y,
           gpointer                  user_data)
{
    Resize *resize = user_data;
    gboolean now_in_zone = in_zone (resize, x);

    if (now_in_zone != resize->in_zone)
    {
        resize->in_zone = now_in_zone;
        update_cursor (resize);
    }
}

static void
on_leave (GtkEventControllerMotion *controller,
          gpointer                  user_data)
{
    Resize *resize = user_data;

    if (resize->in_zone)
    {
        resize->in_zone = FALSE;
        update_cursor (resize);
    }
}

/**
 * peregrine_sidebar_resize_attach:
 * @split_view: the window's split view
 *
 * Gives @split_view's sidebar the width last set in any window, in
 * pixels (the width does not follow the text size; a narrow window's
 * breakpoint sets pixels too and restores this when it lifts), and lets
 * its edge be dragged.
 */
void
peregrine_sidebar_resize_attach (AdwOverlaySplitView *split_view)
{
    Resize *resize = g_new0 (Resize, 1);
    GtkEventController *motion;

    g_return_if_fail (get_resize (split_view) == NULL);

    resize->split_view = split_view;
    g_object_set_data_full (G_OBJECT (split_view), RESIZE_KEY, resize, g_free);

    adw_overlay_split_view_set_sidebar_width_unit (split_view, ADW_LENGTH_UNIT_PX);
    set_width (resize, g_settings_get_int (peregrine_preferences_get (),
                                           PEREGRINE_PREFERENCES_SIDEBAR_WIDTH));

    /* Before the children, so a press on the edge never reaches the list
     * or the sidebar's rows; anywhere else the gesture steps aside. */
    resize->gesture = gtk_gesture_drag_new ();
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (resize->gesture), 0);
    gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (resize->gesture), GTK_PHASE_CAPTURE);
    g_signal_connect (resize->gesture, "drag-begin", G_CALLBACK (on_drag_begin), resize);
    g_signal_connect (resize->gesture, "drag-update", G_CALLBACK (on_drag_update), resize);
    g_signal_connect (resize->gesture, "drag-end", G_CALLBACK (on_drag_end), resize);
    gtk_widget_add_controller (GTK_WIDGET (split_view), GTK_EVENT_CONTROLLER (resize->gesture));

    motion = gtk_event_controller_motion_new ();
    gtk_event_controller_set_propagation_phase (motion, GTK_PHASE_CAPTURE);
    g_signal_connect (motion, "enter", G_CALLBACK (on_motion), resize);
    g_signal_connect (motion, "motion", G_CALLBACK (on_motion), resize);
    g_signal_connect (motion, "leave", G_CALLBACK (on_leave), resize);
    gtk_widget_add_controller (GTK_WIDGET (split_view), motion);
}

gboolean
peregrine_sidebar_resize_begin_for_test (AdwOverlaySplitView *split_view,
                                         double               x,
                                         double               y)
{
    return resize_begin (get_resize (split_view), x);
}

void
peregrine_sidebar_resize_update_for_test (AdwOverlaySplitView *split_view,
                                          double               offset_x)
{
    resize_update (get_resize (split_view), offset_x);
}

void
peregrine_sidebar_resize_end_for_test (AdwOverlaySplitView *split_view)
{
    resize_end (get_resize (split_view));
}

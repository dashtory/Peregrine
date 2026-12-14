/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-smooth-scroll.h"

#include "peregrine-preferences.h"

#include <adwaita.h>
#include <math.h>

#define STATE_KEY "peregrine-smooth-scroll"
/* Each frame the glide covers a share of what is left of the way: after
 * this long, 63% of it. It starts at full speed with the notch and slows
 * down as it arrives. */
#define TIME_CONSTANT_MS 40.0
/* The slowest it goes, in pixels per millisecond, so that the last pixels
 * do not creep. */
#define MIN_SPEED 0.12
/* Until the frame clock has told the time between two frames. */
#define FIRST_FRAME_MS 16.0

/* GTK moves a scrolled window by a whole step at once for each notch of a
 * mouse wheel (scrolled_window_scroll () in gtkscrolledwindow.c); only
 * touchpads and touchscreens, which report distances, scroll smoothly.
 * This takes the wheel's notches before GTK does and glides the same
 * distance. */
typedef struct
{
    GtkAdjustment *adjustment;
    /* Where the glide ends. */
    double target;
    /* What the glide last set: another value means something else has
     * scrolled meanwhile, and the glide gives way. */
    double last;
    gboolean gliding;
} Axis;

typedef struct
{
    GtkScrolledWindow *window;
    Axis axes[2];
    guint tick_id;
    /* The frame clock's time at the last step, 0 before the first. */
    gint64 frame_time;
} SmoothScroll;

static void
axis_stop (Axis *axis)
{
    axis->gliding = FALSE;
    g_clear_object (&axis->adjustment);
}

static void
smooth_scroll_free (gpointer data)
{
    SmoothScroll *self = data;

    /* The widget has dropped its tick callbacks by now. */
    axis_stop (&self->axes[GTK_ORIENTATION_HORIZONTAL]);
    axis_stop (&self->axes[GTK_ORIENTATION_VERTICAL]);
    g_free (self);
}

/* Moves @axis on by @elapsed milliseconds. */
static void
axis_step (Axis   *axis,
           double  elapsed)
{
    double value;
    double left;
    double step;

    if (!axis->gliding)
    {
        return;
    }

    value = gtk_adjustment_get_value (axis->adjustment);
    if (fabs (value - axis->last) > 0.5)
    {
        /* The scrollbar, a key or the view itself moved it. */
        axis_stop (axis);
        return;
    }

    left = axis->target - axis->last;
    step = MAX (fabs (left) * (1 - exp (-elapsed / TIME_CONSTANT_MS)), MIN_SPEED * elapsed);
    if (step >= fabs (left) - 0.5)
    {
        gtk_adjustment_set_value (axis->adjustment, axis->target);
        axis_stop (axis);
        return;
    }

    axis->last += (left > 0) ? step : -step;
    gtk_adjustment_set_value (axis->adjustment, axis->last);
    if (fabs (gtk_adjustment_get_value (axis->adjustment) - axis->last) > 0.5)
    {
        /* The range shrank under the glide. */
        axis_stop (axis);
    }
}

static gboolean
on_tick (GtkWidget     *widget,
         GdkFrameClock *clock,
         gpointer       user_data)
{
    SmoothScroll *self = user_data;
    gint64 now = gdk_frame_clock_get_frame_time (clock);
    double elapsed = (self->frame_time == 0) ? FIRST_FRAME_MS : (now - self->frame_time) / 1000.0;

    self->frame_time = now;
    /* A frame may come late, but the glide does not jump for it. */
    elapsed = CLAMP (elapsed, 1, 4 * FIRST_FRAME_MS);

    axis_step (&self->axes[GTK_ORIENTATION_HORIZONTAL], elapsed);
    axis_step (&self->axes[GTK_ORIENTATION_VERTICAL], elapsed);

    if (self->axes[GTK_ORIENTATION_HORIZONTAL].gliding || self->axes[GTK_ORIENTATION_VERTICAL].gliding)
    {
        return G_SOURCE_CONTINUE;
    }

    self->tick_id = 0;

    return G_SOURCE_REMOVE;
}

static gboolean
scroll_axis (SmoothScroll   *self,
             GtkOrientation  orientation,
             double          delta)
{
    Axis *axis = &self->axes[orientation];
    GtkAdjustment *adjustment = (orientation == GTK_ORIENTATION_HORIZONTAL) ?
                                gtk_scrolled_window_get_hadjustment (self->window) :
                                gtk_scrolled_window_get_vadjustment (self->window);
    double value;
    double lower;
    double upper;
    double page_size;
    double start;
    double end;

    if (delta == 0 || adjustment == NULL)
    {
        return FALSE;
    }

    value = gtk_adjustment_get_value (adjustment);
    lower = gtk_adjustment_get_lower (adjustment);
    page_size = gtk_adjustment_get_page_size (adjustment);
    upper = gtk_adjustment_get_upper (adjustment) - page_size;
    if (upper <= lower)
    {
        return FALSE;
    }

    if (axis->gliding && (axis->adjustment != adjustment || fabs (value - axis->last) > 0.5))
    {
        axis_stop (axis);
    }

    /* Notches that come during a glide add up, so a spun wheel goes as far
     * as it would in steps. A notch against the glide turns it round from
     * where it is: what was left of the way is dropped, or the list would
     * go on in the old direction until the notches cancelled out. */
    start = (axis->gliding && (axis->target - value) * delta > 0) ? axis->target : value;
    /* GTK's step for a notch. */
    end = CLAMP (start + delta * pow (page_size, 2.0 / 3.0), lower, upper);
    if (!axis->gliding && end == value)
    {
        /* At the end already, and the notch is taken all the same. Left to
         * GTK, the scrolled window counts it as a pull beyond the end and
         * springs back from there, longer with every notch; while it does,
         * it holds the list at the end against a notch the other way. */
        return TRUE;
    }

    if (!adw_get_enable_animations (GTK_WIDGET (self->window)))
    {
        /* The same jump as GTK's step. */
        axis_stop (axis);
        gtk_adjustment_set_value (adjustment, end);

        return TRUE;
    }

    g_set_object (&axis->adjustment, adjustment);
    axis->target = end;
    axis->last = value;
    axis->gliding = TRUE;

    if (self->tick_id == 0)
    {
        self->frame_time = 0;
        self->tick_id = gtk_widget_add_tick_callback (GTK_WIDGET (self->window), on_tick, self, NULL);
    }

    return TRUE;
}

/**
 * peregrine_smooth_scroll_wheel:
 * @scrolled_window: a scrolled window set up with peregrine_smooth_scroll_attach()
 * @delta_x: notches of the wheel across
 * @delta_y: notches of the wheel down
 *
 * Glides @scrolled_window as far as GTK would jump for these notches.
 *
 * Returns: whether it took them, which it also does at the end of the
 * list, where they move nothing; if not (the setting is off, or the content
 * fits and there is nowhere to scroll), GTK's own handling should go on.
 */
gboolean
peregrine_smooth_scroll_wheel (GtkScrolledWindow *scrolled_window,
                               double             delta_x,
                               double             delta_y)
{
    SmoothScroll *self = g_object_get_data (G_OBJECT (scrolled_window), STATE_KEY);
    gboolean scrolled;

    if (self == NULL ||
        !g_settings_get_boolean (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SMOOTH_SCROLLING))
    {
        return FALSE;
    }

    scrolled = scroll_axis (self, GTK_ORIENTATION_HORIZONTAL, delta_x);
    scrolled |= scroll_axis (self, GTK_ORIENTATION_VERTICAL, delta_y);

    return scrolled;
}

static gboolean
on_scroll (GtkEventControllerScroll *controller,
           double                    delta_x,
           double                    delta_y,
           gpointer                  user_data)
{
    GtkScrolledWindow *scrolled_window = user_data;
    GdkModifierType modifiers = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (controller));
    gboolean scrolled;

    /* Touchpads report distances and are smooth already; Ctrl and the
     * wheel zooms the view. */
    if (gtk_event_controller_scroll_get_unit (controller) != GDK_SCROLL_UNIT_WHEEL ||
        (modifiers & GDK_CONTROL_MASK) != 0)
    {
        return GDK_EVENT_PROPAGATE;
    }

    /* As GTK: Shift turns the wheel sideways. */
    if ((modifiers & GDK_SHIFT_MASK) != 0)
    {
        scrolled = peregrine_smooth_scroll_wheel (scrolled_window, delta_y, delta_x);
    }
    else
    {
        scrolled = peregrine_smooth_scroll_wheel (scrolled_window, delta_x, delta_y);
    }

    g_debug ("wheel %.2f,%.2f on %s at %.0f: %s", delta_x, delta_y,
             G_OBJECT_TYPE_NAME (gtk_scrolled_window_get_child (scrolled_window)),
             gtk_adjustment_get_value (gtk_scrolled_window_get_vadjustment (scrolled_window)),
             scrolled ? "taken" : "left to GTK");

    return scrolled ? GDK_EVENT_STOP : GDK_EVENT_PROPAGATE;
}

/**
 * peregrine_smooth_scroll_attach:
 * @scrolled_window: a scrolled window
 *
 * Makes a mouse wheel scroll @scrolled_window smoothly while the
 * "smooth-scrolling" key is on. Safe to call again.
 */
void
peregrine_smooth_scroll_attach (GtkScrolledWindow *scrolled_window)
{
    SmoothScroll *self;
    GtkEventController *controller;

    g_return_if_fail (GTK_IS_SCROLLED_WINDOW (scrolled_window));

    if (g_object_get_data (G_OBJECT (scrolled_window), STATE_KEY) != NULL)
    {
        return;
    }

    self = g_new0 (SmoothScroll, 1);
    self->window = scrolled_window;
    g_object_set_data_full (G_OBJECT (scrolled_window), STATE_KEY, self, smooth_scroll_free);

    /* In the capture phase, so the notch is taken before the scrolled
     * window's own handler in the bubble phase jumps. */
    controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
    g_signal_connect (controller, "scroll", G_CALLBACK (on_scroll), scrolled_window);
    gtk_widget_add_controller (GTK_WIDGET (scrolled_window), controller);
}

static void
attach_to_ancestor (GtkWidget *widget)
{
    GtkWidget *scrolled_window = gtk_widget_get_ancestor (widget, GTK_TYPE_SCROLLED_WINDOW);

    if (scrolled_window != NULL)
    {
        peregrine_smooth_scroll_attach (GTK_SCROLLED_WINDOW (scrolled_window));
    }
}

/**
 * peregrine_smooth_scroll_track:
 * @widget: a widget that will sit in a scrolled window
 *
 * Sets up the scrolled window around @widget, once @widget is shown in it.
 */
void
peregrine_smooth_scroll_track (GtkWidget *widget)
{
    g_signal_connect (widget, "map", G_CALLBACK (attach_to_ancestor), NULL);
}

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include <adwaita.h>
#include <math.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-preferences.h"
#include "peregrine/peregrine-smooth-scroll.h"

#define PAGE 300
#define CONTENT 3000

static void
set_gtk_animations (gboolean enabled)
{
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", enabled, NULL);
}

/* A shown scrolled window PAGE high over CONTENT of content. */
static GtkScrolledWindow *
show_scrolled_window (GtkWindow **window)
{
    GtkWidget *scrolled_window = gtk_scrolled_window_new ();
    GtkWidget *content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled_window));

    gtk_widget_set_size_request (content, 200, CONTENT);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled_window), content);

    *window = GTK_WINDOW (gtk_window_new ());
    gtk_window_set_decorated (*window, FALSE);
    gtk_window_set_default_size (*window, 200, PAGE);
    gtk_window_set_child (*window, scrolled_window);
    gtk_window_present (*window);

    while (gtk_adjustment_get_page_size (adjustment) != PAGE ||
           gtk_adjustment_get_upper (adjustment) != CONTENT)
    {
        g_main_context_iteration (NULL, TRUE);
    }

    return GTK_SCROLLED_WINDOW (scrolled_window);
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

/* Lets frames pass until @adjustment has stayed put for a while; notes
 * whether it was ever strictly between @from and @to. */
static gboolean
settle (GtkAdjustment *adjustment,
        double         from,
        double         to)
{
    gint64 last_change = g_get_monotonic_time ();
    double last = gtk_adjustment_get_value (adjustment);
    gboolean between = FALSE;

    while (g_get_monotonic_time () - last_change < 400 * 1000)
    {
        double value;

        g_main_context_iteration (NULL, FALSE);
        value = gtk_adjustment_get_value (adjustment);
        if (value != last)
        {
            last = value;
            last_change = g_get_monotonic_time ();
        }
        if (value > MIN (from, to) + 1 && value < MAX (from, to) - 1)
        {
            between = TRUE;
        }
        g_usleep (2000);
    }

    return between;
}

/* A notch of the wheel goes GTK's step, but through the places between;
 * notches during the glide add up; the ends stop it. */
static void
test_glide (void)
{
    GtkWindow *window;
    GtkScrolledWindow *scrolled_window = show_scrolled_window (&window);
    GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (scrolled_window);
    double step = pow (PAGE, 2.0 / 3.0);

    set_gtk_animations (TRUE);
    peregrine_smooth_scroll_attach (scrolled_window);
    peregrine_smooth_scroll_attach (scrolled_window);

    /* At the top a notch up moves nothing, and is not GTK's either (see
     * the test of the edge). */
    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, -1));
    g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), ==, 0);

    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), <, step - 1);
    g_assert_true (settle (adjustment, 0, step));
    g_assert_cmpfloat_with_epsilon (gtk_adjustment_get_value (adjustment), step, 0.01);

    /* Three notches at once, as from a spun wheel. */
    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    g_assert_true (settle (adjustment, step, 4 * step));
    g_assert_cmpfloat_with_epsilon (gtk_adjustment_get_value (adjustment), 4 * step, 0.01);

    /* Back past the top: it stops there. */
    for (guint i = 0; i < 6; i++)
    {
        peregrine_smooth_scroll_wheel (scrolled_window, 0, -1);
    }
    settle (adjustment, 0, 4 * step);
    g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), ==, 0);

    /* Something else scrolls during a glide: the glide gives way. */
    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    gtk_adjustment_set_value (adjustment, 1000);
    settle (adjustment, 1000, 1000);
    g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), ==, 1000);

    gtk_window_destroy (window);
}

/* A notch against a glide turns it round at once, from where it is: what
 * was left of the way is dropped, so the list never goes on in the old
 * direction, however far the wheel was spun before. */
static void
test_reverse (void)
{
    GtkWindow *window;
    GtkScrolledWindow *scrolled_window = show_scrolled_window (&window);
    GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (scrolled_window);
    double step = pow (PAGE, 2.0 / 3.0);
    gint64 last_change;
    double turn;
    double last;
    double peak;

    set_gtk_animations (TRUE);
    peregrine_smooth_scroll_attach (scrolled_window);

    for (guint i = 0; i < 8; i++)
    {
        g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    }
    /* Under way, with most of the eight steps still ahead. */
    while (gtk_adjustment_get_value (adjustment) < step)
    {
        g_main_context_iteration (NULL, TRUE);
    }
    turn = gtk_adjustment_get_value (adjustment);
    g_assert_cmpfloat (turn, <, 5 * step);

    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, -1));
    peak = last = turn;
    last_change = g_get_monotonic_time ();
    while (g_get_monotonic_time () - last_change < 400 * 1000)
    {
        double value;

        g_main_context_iteration (NULL, FALSE);
        value = gtk_adjustment_get_value (adjustment);
        if (value != last)
        {
            last = value;
            last_change = g_get_monotonic_time ();
        }
        peak = MAX (peak, value);
        g_usleep (2000);
    }

    g_assert_cmpfloat (peak, <=, turn + 0.5);
    g_assert_cmpfloat_with_epsilon (gtk_adjustment_get_value (adjustment), turn - step, 0.01);

    /* On in the new direction, notches add up again. */
    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    settle (adjustment, turn - step, turn + step);
    g_assert_cmpfloat_with_epsilon (gtk_adjustment_get_value (adjustment), turn + step, 0.01);

    gtk_window_destroy (window);
}

/* With the key off the wheel is GTK's; without animations the glide is a
 * jump of the same length. */
/* At the end of the list a notch further on is still Peregrine's, though
 * it moves nothing: GTK would take it for a pull beyond the end, spring
 * back from it and meanwhile undo a notch the other way. That notch then
 * moves the list at once. */
static void
test_reverse_at_edge (void)
{
    GtkWindow *window;
    GtkScrolledWindow *scrolled_window = show_scrolled_window (&window);
    GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (scrolled_window);
    double bottom = CONTENT - PAGE;
    g_autoptr (GtkWidget) empty = NULL;
    gint64 start;
    guint frames;
    guint tick_id;

    set_gtk_animations (TRUE);
    peregrine_smooth_scroll_attach (scrolled_window);

    for (double end = 0; end <= 1; end++)
    {
        double edge = end * bottom;
        double outwards = (end == 0) ? -1 : 1;

        gtk_adjustment_set_value (adjustment, edge);
        for (guint i = 0; i < 5; i++)
        {
            g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, outwards));
        }
        settle (adjustment, edge, edge);
        g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), ==, edge);

        g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, -outwards));
        frames = 0;
        tick_id = gtk_widget_add_tick_callback (GTK_WIDGET (window), count_frame, &frames, NULL);
        start = g_get_monotonic_time ();
        while (gtk_adjustment_get_value (adjustment) == edge &&
               g_get_monotonic_time () - start < 5 * 1000 * 1000)
        {
            g_main_context_iteration (NULL, TRUE);
        }
        gtk_widget_remove_tick_callback (GTK_WIDGET (window), tick_id);
        /* Within the first frames, counted on the window's own clock: a
         * covered window gets fewer of them, not slower motion in each. */
        g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), !=, edge);
        g_assert_cmpuint (frames, <=, 3);
        settle (adjustment, edge, edge);
        g_assert_cmpfloat (fabs (gtk_adjustment_get_value (adjustment) - edge), >, 10);
    }

    gtk_window_destroy (window);

    /* With nowhere to scroll there is no end to be at: the notch is
     * GTK's. */
    empty = g_object_ref_sink (gtk_scrolled_window_new ());
    peregrine_smooth_scroll_attach (GTK_SCROLLED_WINDOW (empty));
    g_assert_false (peregrine_smooth_scroll_wheel (GTK_SCROLLED_WINDOW (empty), 0, 1));
    set_gtk_animations (TRUE);
}

static void
test_off (void)
{
    GtkWindow *window;
    GtkScrolledWindow *scrolled_window = show_scrolled_window (&window);
    GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (scrolled_window);
    GSettings *settings = peregrine_preferences_get ();
    double step = pow (PAGE, 2.0 / 3.0);

    /* Not set up. */
    g_assert_false (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));

    peregrine_smooth_scroll_attach (scrolled_window);

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_SMOOTH_SCROLLING, FALSE);
    g_assert_false (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    g_assert_false (settle (adjustment, 0, step));
    g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), ==, 0);
    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_SMOOTH_SCROLLING, TRUE);

    set_gtk_animations (FALSE);
    g_assert_true (peregrine_smooth_scroll_wheel (scrolled_window, 0, 1));
    g_assert_cmpfloat_with_epsilon (gtk_adjustment_get_value (adjustment), step, 0.01);
    set_gtk_animations (TRUE);

    gtk_window_destroy (window);
}

int
main (int   argc,
      char *argv[])
{
    gtk_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    adw_init ();

    g_assert_true (g_settings_get_boolean (peregrine_preferences_get (),
                                           PEREGRINE_PREFERENCES_SMOOTH_SCROLLING));

    g_test_add_func ("/peregrine/smooth-scroll/glide", test_glide);
    g_test_add_func ("/peregrine/smooth-scroll/reverse", test_reverse);
    g_test_add_func ("/peregrine/smooth-scroll/reverse-at-edge", test_reverse_at_edge);
    g_test_add_func ("/peregrine/smooth-scroll/off", test_off);

    return g_test_run ();
}

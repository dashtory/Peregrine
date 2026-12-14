/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include <gtk/gtk.h>

#include "peregrine/peregrine-spring.h"

#define WHOLE_MS (PEREGRINE_SPRING_DELAY_MS + \
                  2 * PEREGRINE_SPRING_BLINKS * PEREGRINE_SPRING_BLINK_MS)

typedef struct
{
    GtkWidget *widget;
    gint64 start;
    /* Times the highlight went off, and when it first did. */
    guint blinks;
    gint64 first_blink;
    gint64 opened;
    gboolean blinking_when_opened;
} Watch;

static void
on_classes (GtkWidget  *widget,
            GParamSpec *pspec,
            Watch      *watch)
{
    if (gtk_widget_has_css_class (widget, PEREGRINE_SPRING_BLINK_CLASS))
    {
        if (watch->blinks == 0)
        {
            watch->first_blink = g_get_monotonic_time ();
        }
        watch->blinks++;
    }
}

static void
on_open (gpointer user_data)
{
    Watch *watch = user_data;

    watch->opened = g_get_monotonic_time ();
    watch->blinking_when_opened = gtk_widget_has_css_class (watch->widget, PEREGRINE_SPRING_BLINK_CLASS);
}

static void
wait_ms (guint ms)
{
    gint64 end = g_get_monotonic_time () + ms * 1000;

    while (g_get_monotonic_time () < end)
    {
        g_main_context_iteration (NULL, FALSE);
        g_usleep (1000);
    }
}

/* A folder under a resting drag waits longer than upstream's half second,
 * blinks three times and then opens. */
static void
test_blinks_then_opens (void)
{
    g_autoptr (GtkWidget) widget = g_object_ref_sink (gtk_label_new ("folder"));
    Watch watch = { .widget = widget, .start = g_get_monotonic_time () };

    g_signal_connect (widget, "notify::css-classes", G_CALLBACK (on_classes), &watch);
    g_assert_cmpuint (peregrine_spring_add (widget, on_open, &watch), >, 0);

    /* Upstream opened by now. */
    wait_ms (550);
    g_assert_cmpint (watch.opened, ==, 0);
    g_assert_cmpuint (watch.blinks, ==, 0);

    wait_ms (WHOLE_MS - 550 + 300);
    g_assert_cmpuint (watch.blinks, ==, PEREGRINE_SPRING_BLINKS);
    g_assert_cmpint (watch.first_blink - watch.start, >=, (PEREGRINE_SPRING_DELAY_MS - 20) * 1000);
    g_assert_cmpint (watch.opened, >, 0);
    g_assert_cmpint (watch.opened - watch.start, >=, (WHOLE_MS - 20) * 1000);
    /* It opens lit, and stays so. */
    g_assert_false (watch.blinking_when_opened);
    g_assert_false (gtk_widget_has_css_class (widget, PEREGRINE_SPRING_BLINK_CLASS));
}

/* The drag moves on in the middle of a blink: nothing opens, and the
 * highlight is back for whatever is under the drag next. */
static void
test_called_off (void)
{
    g_autoptr (GtkWidget) widget = g_object_ref_sink (gtk_label_new ("folder"));
    Watch watch = { .widget = widget, .start = g_get_monotonic_time () };
    guint id;

    g_signal_connect (widget, "notify::css-classes", G_CALLBACK (on_classes), &watch);
    id = peregrine_spring_add (widget, on_open, &watch);

    while (!gtk_widget_has_css_class (widget, PEREGRINE_SPRING_BLINK_CLASS))
    {
        g_main_context_iteration (NULL, TRUE);
    }
    g_source_remove (id);
    g_assert_false (gtk_widget_has_css_class (widget, PEREGRINE_SPRING_BLINK_CLASS));

    wait_ms (WHOLE_MS);
    g_assert_cmpint (watch.opened, ==, 0);
    g_assert_cmpuint (watch.blinks, ==, 1);
}

/* The row goes away under the drag, as recycled rows do: the wait goes on
 * without it. Nothing blinks either when there is nothing to open. */
static void
test_without_widget (void)
{
    GtkWidget *widget = g_object_ref_sink (gtk_label_new ("folder"));
    g_autoptr (GtkWidget) other = g_object_ref_sink (gtk_label_new ("file"));
    Watch watch = { .widget = other, .start = g_get_monotonic_time () };
    Watch none = { .widget = other, .start = g_get_monotonic_time () };

    g_signal_connect (other, "notify::css-classes", G_CALLBACK (on_classes), &none);
    peregrine_spring_add (widget, on_open, &watch);
    peregrine_spring_add (NULL, on_open, &none);
    g_object_unref (widget);

    wait_ms (WHOLE_MS + 300);
    g_assert_cmpint (watch.opened, >, 0);
    g_assert_cmpint (none.opened, >, 0);
    g_assert_cmpuint (none.blinks, ==, 0);
}

int
main (int   argc,
      char *argv[])
{
    gtk_test_init (&argc, &argv, NULL);

    g_test_add_func ("/peregrine/spring/blinks-then-opens", test_blinks_then_opens);
    g_test_add_func ("/peregrine/spring/called-off", test_called_off);
    g_test_add_func ("/peregrine/spring/without-widget", test_without_widget);

    return g_test_run ();
}

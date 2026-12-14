/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * In the flatpak, the desktop's appearance settings come through the
 * portal: libgxdp's bindings of GTK's settings to GSettings, which the
 * sandbox fills with the schemas' defaults, are taken off.
 */

#include <config.h>

#include <gtk/gtk.h>

#include "peregrine/peregrine-system-settings.h"

static char *
get_string (GtkSettings *settings,
            const char  *name)
{
    char *value = NULL;

    g_object_get (settings, name, &value, NULL);

    return value;
}

/* As libgxdp's init_settings () does. */
static void
bind_like_libgxdp (GSettings   *gsettings,
                   const char  *key,
                   GtkSettings *settings,
                   const char  *name)
{
    g_settings_bind (gsettings, key, settings, name, G_SETTINGS_BIND_GET);
}

static void
check_follows_display (const char *schema,
                       const char *key,
                       const char *name,
                       const char *bound_value,
                       const char *later_value)
{
    GtkSettings *settings = gtk_settings_get_default ();
    g_autoptr (GSettings) gsettings = g_settings_new (schema);
    g_autofree char *display_value = get_string (settings, name);
    g_autofree char *after = NULL;
    g_autofree char *later = NULL;
    g_autofree char *bound = NULL;

    g_settings_set_string (gsettings, key, bound_value);
    bind_like_libgxdp (gsettings, key, settings, name);
    bound = get_string (settings, name);
    g_assert_cmpstr (bound, ==, bound_value);

    peregrine_system_settings_follow_display (settings);

    after = get_string (settings, name);
    g_test_message ("%s: display %s, bound %s, after %s", name, display_value, bound, after);
    g_assert_cmpstr (after, ==, display_value);

    /* The key no longer reaches GTK. */
    g_settings_set_string (gsettings, key, later_value);
    later = get_string (settings, name);
    g_assert_cmpstr (later, ==, display_value);

    g_settings_reset (gsettings, key);
}

static void
test_icon_theme (void)
{
    check_follows_display ("org.gnome.desktop.interface", "icon-theme", "gtk-icon-theme-name",
                           "BoundTheme", "LaterTheme");
}

static void
test_font (void)
{
    check_follows_display ("org.gnome.desktop.interface", "font-name", "gtk-font-name",
                           "Bound Sans 17", "Later Sans 19");
}

static void
test_title_bar_buttons (void)
{
    check_follows_display ("org.gnome.desktop.wm.preferences", "button-layout", "gtk-decoration-layout",
                           "close,minimize:", "menu:");
}

int
main (int   argc,
      char *argv[])
{
    g_setenv ("GSETTINGS_BACKEND", "memory", TRUE);
    gtk_test_init (&argc, &argv, NULL);

    g_test_add_func ("/peregrine/system-settings/icon-theme", test_icon_theme);
    g_test_add_func ("/peregrine/system-settings/font", test_font);
    g_test_add_func ("/peregrine/system-settings/title-bar-buttons", test_title_bar_buttons);

    return g_test_run ();
}

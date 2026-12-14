/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * In the flatpak, the desktop's keys that Nautilus reads itself (the clock
 * format, the Trash's privacy keys) come from the Settings portal. A fake
 * portal runs on a test bus in its own thread, as the real one answers from
 * another process while Nautilus waits.
 */

#include <config.h>

#include <gdesktop-enums.h>
#include <glib.h>
#include <string.h>

#include <test-utilities.h>

#include <nautilus-date-utilities.h>
#include <nautilus-global-preferences.h>

#include "peregrine/peregrine-desktop-keys.h"

#define PORTAL_BUS_NAME "org.freedesktop.portal.Desktop"
#define PORTAL_OBJECT_PATH "/org/freedesktop/portal/desktop"
#define PORTAL_SETTINGS_INTERFACE "org.freedesktop.portal.Settings"

static const char portal_xml[] =
    "<node>"
    "  <interface name='org.freedesktop.portal.Settings'>"
    "    <method name='ReadAll'>"
    "      <arg type='as' name='namespaces' direction='in'/>"
    "      <arg type='a{sa{sv}}' name='value' direction='out'/>"
    "    </method>"
    "    <signal name='SettingChanged'>"
    "      <arg type='s' name='namespace'/>"
    "      <arg type='s' name='key'/>"
    "      <arg type='v' name='value'/>"
    "    </signal>"
    "  </interface>"
    "</node>";

/* What the desktop holds: the opposite of the schemas' defaults, and two
 * values the schema would not take. No "org.gnome.desktop.lockdown". */
static const char portal_values[] =
    "{"
    "  'org.gnome.desktop.interface': {"
    "    'clock-format': <'24h'>,"
    "    'cursor-size': <'big'>,"
    "    'no-such-key': <1>"
    "  },"
    "  'org.gnome.desktop.privacy': {"
    "    'old-files-age': <uint32 7>,"
    "    'remove-old-trash-files': <true>"
    "  }"
    "}";

static GDBusConnection *portal_connection;
static GMainLoop *portal_loop;
static gint portal_ready;

static void
on_portal_method_call (GDBusConnection       *connection,
                       const char            *sender,
                       const char            *object_path,
                       const char            *interface_name,
                       const char            *method_name,
                       GVariant              *parameters,
                       GDBusMethodInvocation *invocation,
                       gpointer               user_data)
{
    g_autoptr (GVariant) values = g_variant_parse (G_VARIANT_TYPE ("a{sa{sv}}"),
                                                   portal_values, NULL, NULL, NULL);
    g_autofree const char **namespaces = NULL;
    GVariantBuilder builder;
    GVariantIter iter;
    const char *name;
    GVariant *keys;

    g_assert_cmpstr (method_name, ==, "ReadAll");
    g_variant_get (parameters, "(^a&s)", &namespaces);

    g_variant_builder_init (&builder, G_VARIANT_TYPE ("a{sa{sv}}"));
    g_variant_iter_init (&iter, values);
    while (g_variant_iter_next (&iter, "{&s@a{sv}}", &name, &keys))
    {
        if (g_strv_contains (namespaces, name))
        {
            g_variant_builder_add (&builder, "{s@a{sv}}", name, keys);
        }
        g_variant_unref (keys);
    }

    g_dbus_method_invocation_return_value (invocation,
                                           g_variant_new ("(a{sa{sv}})", &builder));
}

static const GDBusInterfaceVTable portal_vtable = { .method_call = on_portal_method_call };

static gpointer
run_portal (gpointer address)
{
    g_autoptr (GMainContext) context = g_main_context_new ();
    g_autoptr (GDBusNodeInfo) node = g_dbus_node_info_new_for_xml (portal_xml, NULL);
    g_autoptr (GVariant) reply = NULL;

    g_main_context_push_thread_default (context);

    portal_connection =
        g_dbus_connection_new_for_address_sync (address,
                                                G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                                G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
                                                NULL, NULL, NULL);
    g_assert_nonnull (portal_connection);
    g_assert_cmpuint (g_dbus_connection_register_object (portal_connection, PORTAL_OBJECT_PATH,
                                                         node->interfaces[0], &portal_vtable,
                                                         NULL, NULL, NULL), >, 0);
    reply = g_dbus_connection_call_sync (portal_connection, "org.freedesktop.DBus",
                                         "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                         "RequestName",
                                         g_variant_new ("(su)", PORTAL_BUS_NAME, 0),
                                         G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NONE,
                                         -1, NULL, NULL);
    g_assert_nonnull (reply);

    portal_loop = g_main_loop_new (context, FALSE);
    g_atomic_int_set (&portal_ready, 1);
    g_main_loop_run (portal_loop);

    g_main_context_pop_thread_default (context);

    return NULL;
}

static GDBusConnection *
get_bus (void)
{
    static GTestDBus *test_bus;
    static GDBusConnection *bus;

    if (bus == NULL)
    {
        test_bus = g_test_dbus_new (G_TEST_DBUS_NONE);
        g_test_dbus_up (test_bus);
        /* A connection of its own: the shared session bus may already be
         * the real one when the tests run in the flatpak's build sandbox. */
        bus = g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (test_bus),
                                                      G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                                      G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
                                                      NULL, NULL, NULL);
        g_assert_nonnull (bus);
        g_thread_unref (g_thread_new ("fake-portal", run_portal,
                                      (gpointer) g_test_dbus_get_bus_address (test_bus)));
        while (!g_atomic_int_get (&portal_ready))
        {
            g_usleep (1000);
        }
    }

    /* The bus lives as long as the process; GTestDBus ends its daemon when
     * the process exits. */
    return bus;
}

static char *
afternoon_date (void)
{
    g_autoptr (GTimeZone) zone = g_time_zone_new_local ();
    g_autoptr (GDateTime) date = g_date_time_new (zone, 2024, 3, 5, 14, 5, 0);

    return nautilus_date_to_str (date, FALSE);
}

/* The portal's SettingChanged is matched by the portal's name; its owner
 * is learnt after the subscription, so the signal is sent until it lands. */
static void
change_until (const char *key,
              GVariant   *value,
              GSettings  *settings,
              int         wanted_clock_format)
{
    g_autoptr (GVariant) owned = g_variant_ref_sink (value);

    for (guint i = 0; i < 200; i++)
    {
        if (g_settings_get_enum (settings, "clock-format") == wanted_clock_format)
        {
            return;
        }

        g_dbus_connection_emit_signal (portal_connection, NULL, PORTAL_OBJECT_PATH,
                                       PORTAL_SETTINGS_INTERFACE, "SettingChanged",
                                       g_variant_new ("(ss@v)", "org.gnome.desktop.interface",
                                                      key, g_variant_new_variant (owned)),
                                       NULL);
        for (guint j = 0; j < 20; j++)
        {
            g_main_context_iteration (NULL, FALSE);
            g_usleep (1000);
        }
    }

    g_assert_cmpint (g_settings_get_enum (settings, "clock-format"), ==, wanted_clock_format);
}

/* Dates show the desktop's 24-hour clock, which the sandbox's GSettings
 * does not know. */
static void
test_clock_from_portal (void)
{
    g_autofree char *date = NULL;

    nautilus_global_preferences_init ();
    /* As in the sandbox, where GSettings gives the schema's default, which
     * differs from the desktop's value. */
    g_settings_set_enum (gnome_interface_preferences, "clock-format", G_DESKTOP_CLOCK_FORMAT_12H);

    peregrine_desktop_keys_follow_portal (get_bus (),
                                          &gnome_interface_preferences,
                                          &gnome_privacy_preferences);
    nautilus_date_setup_preferences ();

    date = afternoon_date ();
    g_test_message ("date: %s", date);
    g_assert_nonnull (strstr (date, "14:05"));
    g_assert_true (peregrine_desktop_keys_uses_24_hour_clock ());

    /* Values the schema would not take are left out. */
    g_assert_cmpint (g_settings_get_int (gnome_interface_preferences, "cursor-size"), ==, 24);
}

/* A change on the desktop reaches the views while Nautilus runs, through
 * the handlers upstream connected to the settings. */
static void
test_live_change (void)
{
    g_autofree char *date = NULL;

    change_until ("clock-format", g_variant_new_string ("12h"),
                  gnome_interface_preferences, G_DESKTOP_CLOCK_FORMAT_12H);

    date = afternoon_date ();
    g_test_message ("date: %s", date);
    g_assert_null (strstr (date, "14:05"));
    g_assert_nonnull (strstr (date, "2:05"));
    g_assert_false (peregrine_desktop_keys_uses_24_hour_clock ());

    change_until ("clock-format", g_variant_new_string ("24h"),
                  gnome_interface_preferences, G_DESKTOP_CLOCK_FORMAT_24H);
}

/* The Trash banner's keys. */
static void
test_privacy (void)
{
    g_assert_cmpuint (g_settings_get_uint (gnome_privacy_preferences, "old-files-age"), ==, 7);
    g_assert_true (g_settings_get_boolean (gnome_privacy_preferences, "remove-old-trash-files"));
}

/* Without the namespace in the portal, the settings stay as they were. */
static void
test_no_namespace (void)
{
    g_autoptr (GSettings) lockdown = g_settings_new ("org.gnome.desktop.lockdown");
    g_autoptr (GSettings) interface = g_settings_new ("org.gnome.desktop.interface");
    GSettings *kept = lockdown;
    GSettings *replaced = interface;

    g_assert_null (peregrine_desktop_keys_new_from_portal (get_bus (),
                                                           "org.gnome.desktop.lockdown"));

    peregrine_desktop_keys_follow_portal (get_bus (), &replaced, &kept);
    g_assert_true (kept == lockdown);
    g_assert_true (replaced != interface);
    g_assert_cmpint (g_settings_get_enum (replaced, "clock-format"), ==, G_DESKTOP_CLOCK_FORMAT_24H);

    /* follow_portal took the old one's reference. */
    (void) g_steal_pointer (&interface);
    g_object_unref (replaced);
}

int
main (int   argc,
      char *argv[])
{
    test_isolate_user_dirs ();
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/peregrine/desktop-keys/clock-from-portal", test_clock_from_portal);
    g_test_add_func ("/peregrine/desktop-keys/live-change", test_live_change);
    g_test_add_func ("/peregrine/desktop-keys/privacy", test_privacy);
    g_test_add_func ("/peregrine/desktop-keys/no-namespace", test_no_namespace);

    return g_test_run ();
}

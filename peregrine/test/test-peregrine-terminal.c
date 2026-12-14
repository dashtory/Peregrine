/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Tests of Open in Terminal: which terminal is the default, and the D-Bus
 * way the flatpak uses. The way outside a sandbox is tested on a files view
 * in test-peregrine-terminal-view.c.
 */

#include <config.h>

#include <glib.h>

#include <test-utilities.h>

#include <nautilus-file.h>
#include <nautilus-file-utilities.h>

#include "peregrine/peregrine-terminal.h"

static void
write_file (const char *dir,
            const char *name,
            const char *contents)
{
    g_autofree char *path = g_build_filename (dir, name, NULL);

    g_assert_true (g_mkdir_with_parents (dir, 0755) == 0);
    g_assert_true (g_file_set_contents (path, contents, -1, NULL));
}

/* xdg-terminal-exec's order: config folders before data folders, the
 * desktop's own list before the common one, actions stripped, comments and
 * directives skipped, and an entry starting with "-" left out everywhere. */
static void
test_preferred (void)
{
    g_autofree char *config = g_build_filename (test_get_tmp_dir (), "config", NULL);
    g_autofree char *data = g_build_filename (test_get_tmp_dir (), "data", NULL);
    const char *config_dirs[] = { config, NULL };
    const char *data_dirs[] = { data, NULL };
    const char *desktops[] = { "ubuntu", "gnome", NULL };
    const char *expected[] =
    {
        "kitty.desktop",
        "org.gnome.Ptyxis.desktop",
        "org.gnome.Terminal.desktop",
        NULL
    };
    g_auto (GStrv) preferred = NULL;

    write_file (config, "xdg-terminals.list",
                "# mine\n"
                "-org.gnome.Console.desktop\n"
                "kitty.desktop\n");
    write_file (data, "ubuntu-xdg-terminals.list",
                "org.gnome.Ptyxis.desktop:new-window\n");
    write_file (data, "gnome-xdg-terminals.list",
                "  org.gnome.Ptyxis.desktop  \n\n");
    write_file (data, "xdg-terminals.list",
                "/execarg_default:org.gnome.Terminal.desktop:--\n"
                "org.gnome.Console.desktop\n"
                "+org.gnome.Terminal.desktop\n");

    preferred = peregrine_terminal_read_preferred (config_dirs, data_dirs, desktops);

    g_assert_cmpstrv (preferred, expected);

    test_clear_tmp_dir ();
}

static void
test_pick (void)
{
    g_autoptr (GHashTable) reachable = g_hash_table_new (g_str_hash, g_str_equal);
    const char *ptyxis_first[] = { "kitty.desktop", "org.gnome.Ptyxis.desktop", NULL };
    const char *console_first[] = { "org.gnome.Console.desktop", NULL };
    const char *kitty[] = { "kitty.desktop", NULL };

    g_assert_null (peregrine_terminal_pick_bus_name (ptyxis_first, reachable));

    g_hash_table_add (reachable, (gpointer) "org.gnome.Console");
    g_hash_table_add (reachable, (gpointer) "org.gnome.Ptyxis");

    /* The default one when it can be reached. */
    g_assert_cmpstr (peregrine_terminal_pick_bus_name (ptyxis_first, reachable),
                     ==, "org.gnome.Ptyxis");
    g_assert_cmpstr (peregrine_terminal_pick_bus_name (console_first, reachable),
                     ==, "org.gnome.Console");

    /* Else any that can: better than no item at all. */
    g_assert_cmpstr (peregrine_terminal_pick_bus_name (kitty, reachable),
                     ==, "org.gnome.Ptyxis");
    g_assert_cmpstr (peregrine_terminal_pick_bus_name (NULL, reachable),
                     ==, "org.gnome.Ptyxis");

    g_hash_table_remove (reachable, "org.gnome.Ptyxis");
    g_assert_cmpstr (peregrine_terminal_pick_bus_name (ptyxis_first, reachable),
                     ==, "org.gnome.Console");
}

static const char application_xml[] =
    "<node>"
    "  <interface name='org.freedesktop.Application'>"
    "    <method name='Open'>"
    "      <arg type='as' name='uris' direction='in'/>"
    "      <arg type='a{sv}' name='platform_data' direction='in'/>"
    "    </method>"
    "  </interface>"
    "</node>";

static void
on_method_call (GDBusConnection       *connection,
                const char            *sender,
                const char            *object_path,
                const char            *interface_name,
                const char            *method_name,
                GVariant              *parameters,
                GDBusMethodInvocation *invocation,
                gpointer               user_data)
{
    char **received = user_data;
    g_autofree const char **uris = NULL;
    g_autoptr (GVariant) platform_data = NULL;

    g_assert_cmpstr (method_name, ==, "Open");
    g_variant_get (parameters, "(^a&s@a{sv})", &uris, &platform_data);
    g_assert_cmpuint (g_strv_length ((char **) uris), ==, 1);

    *received = g_strdup (uris[0]);
    g_dbus_method_invocation_return_value (invocation, NULL);
}

static const GDBusInterfaceVTable application_vtable = { .method_call = on_method_call };

/* In the flatpak: a Ptyxis on the bus is found, and gets the folder through
 * org.freedesktop.Application.Open, as GNOME Console did upstream. */
static void
test_dbus_open (void)
{
    g_autoptr (GTestDBus) test_bus = g_test_dbus_new (G_TEST_DBUS_NONE);
    g_autoptr (GDBusConnection) connection = NULL;
    g_autoptr (GDBusNodeInfo) node = g_dbus_node_info_new_for_xml (application_xml, NULL);
    g_autoptr (GFile) location = g_file_new_build_filename (test_get_tmp_dir (), "Some Folder", NULL);
    g_autoptr (NautilusFile) folder = NULL;
    g_autoptr (NautilusFile) starred = nautilus_file_get_by_uri ("starred:///");
    g_autofree char *expected_uri = g_file_get_uri (location);
    g_autofree char *received = NULL;
    guint registration;
    guint owner;

    g_test_dbus_up (test_bus);
    g_assert_true (g_file_make_directory_with_parents (location, NULL, NULL));
    folder = nautilus_file_get (location);

    peregrine_terminal_set_sandboxed_for_testing (TRUE);
    peregrine_terminal_init ();
    g_assert_false (peregrine_terminal_has_dbus_terminal ());

    connection = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
    registration = g_dbus_connection_register_object (connection, "/org/gnome/Ptyxis",
                                                      node->interfaces[0],
                                                      &application_vtable,
                                                      &received, NULL, NULL);
    g_assert_cmpuint (registration, >, 0);
    owner = g_bus_own_name_on_connection (connection, "org.gnome.Ptyxis",
                                          G_BUS_NAME_OWNER_FLAGS_NONE,
                                          NULL, NULL, NULL, NULL);

    ITER_CONTEXT_WHILE (!peregrine_terminal_has_dbus_terminal ());
    g_assert_true (peregrine_terminal_can_open (folder));
    /* Trash, Recent, Starred and search results have no folder on disk. */
    g_assert_false (peregrine_terminal_can_open (starred));

    peregrine_terminal_open (folder, NULL);
    ITER_CONTEXT_WHILE (received == NULL);
    g_assert_cmpstr (received, ==, expected_uri);

    /* Gone from the bus, so no item. */
    g_bus_unown_name (owner);
    ITER_CONTEXT_WHILE (peregrine_terminal_has_dbus_terminal ());
    g_assert_false (peregrine_terminal_can_open (folder));

    g_dbus_connection_unregister_object (connection, registration);
    test_clear_tmp_dir ();
    /* Peregrine holds the session bus for the life of the app, so the test
     * bus cannot be taken down; GTestDBus ends its daemon when the process
     * exits. */
    (void) g_steal_pointer (&test_bus);
}

int
main (int   argc,
      char *argv[])
{
    test_isolate_user_dirs ();
    g_test_init (&argc, &argv, NULL);
    nautilus_ensure_extension_points ();

    g_test_add_func ("/peregrine/terminal/preferred", test_preferred);
    g_test_add_func ("/peregrine/terminal/pick", test_pick);
    g_test_add_func ("/peregrine/terminal/dbus-open", test_dbus_open);

    return g_test_run ();
}

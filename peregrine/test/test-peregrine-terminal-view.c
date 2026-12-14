/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Open in Terminal on a files view. Outside a sandbox the folder's terminal
 * starts through xdg-terminal-exec, whichever terminal is the default.
 * Upstream offered the item only when GNOME Console was on the bus, so on a
 * system with another terminal it was hidden.
 */

#include <config.h>

#include <glib/gstdio.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"

/* Writes where it was started and its arguments, one per line. */
static const char fake_terminal[] =
    "#!/bin/sh\n"
    "{ pwd; for arg in \"$@\"; do echo \"$arg\"; done; } > \"$FAKE_TERMINAL_LOG.part\"\n"
    "mv \"$FAKE_TERMINAL_LOG.part\" \"$FAKE_TERMINAL_LOG\"\n";

static char *fake_bin;
static char *fake_script;
static char *fake_log;

static void
wait_for_location (NautilusWindowSlot *slot,
                   GFile              *location)
{
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_location (slot) == NULL ||
                        !g_file_equal (nautilus_window_slot_get_location (slot), location));
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (nautilus_window_slot_get_current_view (slot)));
}

static void
test_open_current_folder (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_build_filename (test_get_tmp_dir (), "Some Folder", NULL);
    g_autofree char *path = g_file_get_path (location);
    g_autofree char *dir_arg = g_strconcat ("--dir=", path, NULL);
    g_autofree char *log = NULL;
    g_auto (GStrv) lines = NULL;
    NautilusFilesView *view;
    GActionGroup *actions;

    g_assert_true (g_file_make_directory_with_parents (location, NULL, NULL));

    gtk_window_set_default_size (window, 600, 400);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);
    nautilus_window_slot_open_location_full (slot, location, NULL);
    wait_for_location (slot, location);

    view = nautilus_window_slot_get_current_view (slot);
    actions = nautilus_files_view_get_private_action_group (view);
    g_assert_true (g_action_group_get_action_enabled (actions, "current-directory-console"));

    /* The menu item and Ctrl+. */
    g_action_group_activate_action (actions, "current-directory-console", NULL);
    ITER_CONTEXT_WHILE (!g_file_test (fake_log, G_FILE_TEST_EXISTS));

    g_assert_true (g_file_get_contents (fake_log, &log, NULL, NULL));
    lines = g_strsplit (log, "\n", -1);
    g_assert_cmpstr (lines[0], ==, path);
    g_assert_cmpstr (lines[1], ==, dir_arg);
    g_assert_cmpstr (lines[2], ==, "");

    gtk_window_destroy (window);
    g_unlink (fake_log);
    test_clear_tmp_dir ();
}

static void
install_fake_terminal (void)
{
    g_autofree char *search_path = NULL;

    fake_bin = g_dir_make_tmp ("peregrine-terminal-bin-XXXXXX", NULL);
    g_assert_nonnull (fake_bin);
    fake_script = g_build_filename (fake_bin, "xdg-terminal-exec", NULL);
    g_assert_true (g_file_set_contents (fake_script, fake_terminal, -1, NULL));
    g_assert_cmpint (g_chmod (fake_script, 0755), ==, 0);

    fake_log = g_build_filename (fake_bin, "started", NULL);
    g_setenv ("FAKE_TERMINAL_LOG", fake_log, TRUE);

    search_path = g_strconcat (fake_bin, ":", g_getenv ("PATH"), NULL);
    g_setenv ("PATH", search_path, TRUE);
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;
    g_autoptr (GTestDBus) test_bus = NULL;
    int result;

    test_isolate_user_dirs ();
    gtk_test_init (&argc, &argv, NULL);

    if (nautilus_application_is_sandboxed ())
    {
        g_message ("view tests don't work inside a sandbox.");

        return 77;
    }

    /* A bus of our own, so a terminal on the host's bus plays no part. */
    test_bus = g_test_dbus_new (G_TEST_DBUS_NONE);
    g_test_dbus_up (test_bus);
    install_fake_terminal ();

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    adw_init ();
    peregrine_init ();

    g_test_add_func ("/peregrine/terminal/open-current-folder", test_open_current_folder);

    result = g_test_run ();

    g_unlink (fake_script);
    g_rmdir (fake_bin);
    /* The app holds the session bus to the end, so the test bus is not taken
     * down; GTestDBus ends its daemon when the process exits. */
    (void) g_steal_pointer (&test_bus);

    return result;
}

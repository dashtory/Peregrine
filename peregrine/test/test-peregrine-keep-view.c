/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"

static void
wait_for_location (NautilusWindowSlot *slot,
                   GFile              *location)
{
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_location (slot) == NULL ||
                        !g_file_equal (nautilus_window_slot_get_location (slot), location));
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (nautilus_window_slot_get_current_view (slot)));
}

static guint
get_view_id (NautilusWindowSlot *slot)
{
    return nautilus_files_view_get_view_id (nautilus_window_slot_get_current_view (slot));
}

/* A window switched to the list stays a list when it goes into a folder,
 * back out, and in a tab opened afterwards. */
static void
test_view_kept_into_folder (void)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (NautilusWindowSlot) other = NULL;
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) dir = g_file_get_child (location, "view_dir");
    g_autoptr (GFile) inner = g_file_get_child (dir, "inner_dir");

    g_assert_true (g_file_make_directory (dir, NULL, NULL));
    g_assert_true (g_file_make_directory (inner, NULL, NULL));

    gtk_window_set_default_size (window, 600, 400);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);
    nautilus_window_slot_open_location_full (slot, location, NULL);
    wait_for_location (slot, location);
    /* Peregrine's default. */
    g_assert_cmpuint (get_view_id (slot), ==, NAUTILUS_VIEW_GRID_ID);

    /* The toolbar's button. */
    g_assert_true (gtk_widget_activate_action (GTK_WIDGET (slot), "slot.files-view-mode-toggle", NULL));
    g_assert_cmpuint (get_view_id (slot), ==, NAUTILUS_VIEW_LIST_ID);

    nautilus_window_slot_open_location_full (slot, dir, NULL);
    wait_for_location (slot, dir);
    g_assert_cmpuint (get_view_id (slot), ==, NAUTILUS_VIEW_LIST_ID);

    nautilus_window_slot_open_location_full (slot, inner, NULL);
    wait_for_location (slot, inner);
    g_assert_cmpuint (get_view_id (slot), ==, NAUTILUS_VIEW_LIST_ID);

    g_assert_true (gtk_widget_activate_action (GTK_WIDGET (slot), "slot.back", NULL));
    wait_for_location (slot, dir);
    g_assert_cmpuint (get_view_id (slot), ==, NAUTILUS_VIEW_LIST_ID);

    /* A tab opened now. */
    other = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    gtk_window_set_child (window, GTK_WIDGET (other));
    nautilus_window_slot_open_location_full (other, inner, NULL);
    wait_for_location (other, inner);
    g_assert_cmpuint (get_view_id (other), ==, NAUTILUS_VIEW_LIST_ID);

    gtk_window_destroy (window);
    g_settings_reset (nautilus_preferences, NAUTILUS_PREFERENCES_DEFAULT_FOLDER_VIEWER);
    test_clear_tmp_dir ();
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;

    test_isolate_user_dirs ();
    gtk_test_init (&argc, &argv, NULL);

    if (nautilus_application_is_sandboxed ())
    {
        g_message ("view tests don't work inside a sandbox.");

        return 77;
    }

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    adw_init ();
    peregrine_init ();

    g_test_add_func ("/peregrine/window-slot/view-kept-into-folder",
                     test_view_kept_into_folder);

    return g_test_run ();
}

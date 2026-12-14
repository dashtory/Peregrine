/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-enums.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"

/* "Reset Size" (Ctrl+0) returns each view to its default size, the same one
 * a new user gets from peregrine/data/peregrine.gschema.override: icons of
 * 64px in the grid, rows with icons of 16px in the list. */
static void
check_zoom_standard (guint view_id,
                     int   standard_level,
                     guint standard_icon_size)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    NautilusFilesView *files_view;
    NautilusListBase *list_base;
    guint icon_size;

    gtk_window_set_default_size (window, 600, 400);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);
    nautilus_window_slot_open_location_full (slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    files_view = nautilus_window_slot_get_current_view (slot);
    if (nautilus_files_view_get_view_id (files_view) != view_id)
    {
        nautilus_files_view_change (files_view, view_id);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));
    list_base = nautilus_files_view_get_private_list_base (files_view);

    /* Through the view's action, which also enables "Reset Size". */
    g_assert_true (gtk_widget_activate_action (GTK_WIDGET (files_view), "view.zoom-in", NULL));
    g_assert_cmpint (nautilus_list_base_get_zoom_level (list_base), !=, standard_level);

    g_assert_true (gtk_widget_activate_action (GTK_WIDGET (files_view), "view.zoom-standard", NULL));
    g_assert_cmpint (nautilus_list_base_get_zoom_level (list_base), ==, standard_level);
    g_object_get (list_base, "icon-size", &icon_size, NULL);
    g_assert_cmpuint (icon_size, ==, standard_icon_size);

    gtk_window_destroy (window);
    g_settings_reset (nautilus_icon_view_preferences, NAUTILUS_PREFERENCES_ICON_VIEW_DEFAULT_ZOOM_LEVEL);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_ZOOM_LEVEL);
    test_clear_tmp_dir ();
}

static void
test_grid (void)
{
    check_zoom_standard (NAUTILUS_VIEW_GRID_ID,
                         NAUTILUS_GRID_ZOOM_LEVEL_SMALL_PLUS,
                         NAUTILUS_GRID_ICON_SIZE_SMALL_PLUS);
}

static void
test_list (void)
{
    check_zoom_standard (NAUTILUS_VIEW_LIST_ID,
                         NAUTILUS_LIST_ZOOM_LEVEL_SMALL,
                         NAUTILUS_LIST_ICON_SIZE_SMALL);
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

    g_test_add_func ("/peregrine/zoom/standard-grid", test_grid);
    g_test_add_func ("/peregrine/zoom/standard-list", test_list);

    return g_test_run ();
}

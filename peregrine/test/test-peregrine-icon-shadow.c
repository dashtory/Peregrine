/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File icons in the list and the grid have no drop shadow: upstream's
 * blurred shadow made light and small icons look soft.
 */

#include <config.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-image.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"

static GtkWidget *
find_widget (GtkWidget *widget,
             GType      type)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type) && gtk_widget_get_mapped (widget))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_widget (child, type);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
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

static void
wait_for_frames (GtkWidget *widget)
{
    guint frames = 0;
    guint id = gtk_widget_add_tick_callback (widget, count_frame, &frames, NULL);

    ITER_CONTEXT_WHILE (frames < 3);
    gtk_widget_remove_tick_callback (widget, id);
}

/* AdwApplication loads upstream's style.css at startup, which tests skip;
 * the shadow comes from it. */
static void
load_upstream_css (void)
{
    g_autoptr (GtkCssProvider) provider = gtk_css_provider_new ();

    gtk_css_provider_load_from_resource (provider, "/org/gnome/nautilus/style.css");
    gtk_style_context_add_provider_for_display (gdk_display_get_default (),
                                                GTK_STYLE_PROVIDER (provider),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

/* Whether drawing @widget casts a shadow: a CSS drop-shadow filter becomes
 * a shadow node. (A box-shadow, such as a selected icon's plate, is an
 * outset-shadow node.) */
static gboolean
draws_shadow (GtkWidget *widget)
{
    g_autoptr (GdkPaintable) paintable = gtk_widget_paintable_new (widget);
    GtkSnapshot *snapshot = gtk_snapshot_new ();
    g_autoptr (GskRenderNode) node = NULL;
    g_autoptr (GBytes) bytes = NULL;
    g_autoptr (GRegex) regex = g_regex_new ("(^|\\s)shadow \\{", G_REGEX_MULTILINE, 0, NULL);

    gdk_paintable_snapshot (paintable, snapshot,
                            gtk_widget_get_width (widget), gtk_widget_get_height (widget));
    node = gtk_snapshot_free_to_node (snapshot);
    g_assert_nonnull (node);
    bytes = gsk_render_node_serialize (node);

    return g_regex_match (regex, g_bytes_get_data (bytes, NULL), 0, NULL);
}

static void
check_view (guint view_id)
{
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    NautilusWindowSlot *slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) folder = g_file_get_child (location, "folder");
    NautilusFilesView *view;
    GtkWidget *icon = NULL;

    g_assert_true (g_file_make_directory (folder, NULL, NULL));

    gtk_window_set_default_size (window, 600, 400);
    gtk_window_set_child (window, GTK_WIDGET (slot));
    gtk_window_present (window);

    nautilus_window_slot_open_location_full (slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    view = nautilus_window_slot_get_current_view (slot);
    if (nautilus_files_view_get_view_id (view) != view_id)
    {
        nautilus_files_view_change (view, view_id);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (view));
    ITER_CONTEXT_WHILE ((icon = find_widget (GTK_WIDGET (slot), NAUTILUS_TYPE_IMAGE)) == NULL);
    wait_for_frames (icon);

    g_assert_false (draws_shadow (icon));

    gtk_window_destroy (window);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

static void
test_list (void)
{
    check_view (NAUTILUS_VIEW_LIST_ID);
}

static void
test_grid (void)
{
    check_view (NAUTILUS_VIEW_GRID_ID);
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
    load_upstream_css ();
    peregrine_init ();

    g_test_add_func ("/peregrine/icon-shadow/list", test_list);
    g_test_add_func ("/peregrine/icon-shadow/grid", test_grid);

    return g_test_run ();
}

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pin to Sidebar in the files view's context menu: offered when every
 * selected item is a folder not in the sidebar yet; the folders become
 * bookmarks at the end of Favorites.
 */

#include <config.h>

#include <test-utilities.h>

#include <glib/gstdio.h>

#include <nautilus-application.h>
#include <nautilus-bookmark.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-name-cell.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"

static GtkWidget *
find_widget (GtkWidget *widget,
             GType      type)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type))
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

static char *
path_of (const char *name)
{
    return g_build_filename (test_get_tmp_dir (), name, NULL);
}

static void
make_file (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_true (g_file_set_contents (path, name, -1, NULL));
}

static void
make_folder (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_cmpint (g_mkdir (path, 0755), ==, 0);
}

static gboolean
count_frame (GtkWidget     *widget,
             GdkFrameClock *clock,
             gpointer       user_data)
{
    (*(guint *) user_data)++;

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

typedef struct
{
    GtkWindow *window;
    NautilusWindowSlot *slot;
    NautilusFilesView *view;
    NautilusListBase *list_base;
} Fixture;

/* A folder with alpha.txt and the folders beta and delta, shown in the
 * list. */
static void
fixture_open (Fixture *f)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());

    make_file ("alpha.txt");
    make_folder ("beta");
    make_folder ("delta");

    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    /* Opens in the list at once: a view switched away from would still
     * follow the slot's "active" with no window. */
    g_settings_set_enum (nautilus_preferences, NAUTILUS_PREFERENCES_DEFAULT_FOLDER_VIEWER, NAUTILUS_VIEW_LIST_ID);
    f->window = GTK_WINDOW (gtk_window_new ());
    f->slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    gtk_window_set_default_size (f->window, 700, 400);
    gtk_window_set_child (f->window, GTK_WIDGET (f->slot));
    gtk_window_present (f->window);

    nautilus_window_slot_open_location_full (f->slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (f->slot) == NULL);
    f->view = nautilus_window_slot_get_current_view (f->slot);
    g_assert_cmpuint (nautilus_files_view_get_view_id (f->view), ==, NAUTILUS_VIEW_LIST_ID);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (f->view));
    ITER_CONTEXT_WHILE ((f->list_base = NAUTILUS_LIST_BASE (find_widget (GTK_WIDGET (f->slot),
                                                                         NAUTILUS_TYPE_LIST_BASE))) == NULL);
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (f->list_base), NAUTILUS_TYPE_NAME_CELL) == NULL);
    /* An inactive view keeps its context menu as first built. Only once the
     * list is in the window: the view puts its actions on the window. */
    nautilus_window_slot_set_active (f->slot, TRUE);
    wait_for_frames (GTK_WIDGET (f->list_base));
}

static void
fixture_close (Fixture *f)
{
    nautilus_window_slot_set_active (f->slot, FALSE);
    gtk_window_destroy (f->window);
    g_object_unref (f->slot);
    g_settings_reset (nautilus_preferences, NAUTILUS_PREFERENCES_DEFAULT_FOLDER_VIEWER);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

static NautilusFile *
get_file (const char *name)
{
    g_autofree char *path = path_of (name);
    g_autoptr (GFile) location = g_file_new_for_path (path);

    return nautilus_file_get (location);
}

static void
select_files (Fixture     *f,
              const char **names)
{
    g_autolist (NautilusFile) selection = NULL;
    g_autolist (NautilusFile) selected = NULL;

    for (guint i = 0; names != NULL && names[i] != NULL; i++)
    {
        selection = g_list_append (selection, get_file (names[i]));
    }

    nautilus_files_view_set_selection (f->view, selection, NAUTILUS_SELECTION_SOURCE_MANUAL);
    selected = nautilus_files_view_get_selection (f->view);
    g_assert_cmpuint (g_list_length (selected), ==, g_list_length (selection));
}

static gboolean
is_enabled (Fixture *f)
{
    GActionGroup *actions = nautilus_files_view_get_private_action_group (f->view);

    g_assert_true (g_action_group_has_action (actions, "add-to-sidebar"));

    return g_action_group_get_action_enabled (actions, "add-to-sidebar");
}

static GFile *
location_of (const char *name)
{
    g_autofree char *path = path_of (name);

    return g_file_new_for_path (path);
}

/* Not with a file selected; two folders go to the end of Favorites in
 * order, and then it is not offered for them again until one is removed. */
static void
test_add_folders (void)
{
    Fixture f = { 0 };
    NautilusBookmarkList *bookmarks = nautilus_application_get_bookmarks (nautilus_application_get_default ());
    g_autoptr (GFile) beta = NULL;
    g_autoptr (GFile) delta = NULL;
    GList *all;
    guint n_before;

    fixture_open (&f);
    beta = location_of ("beta");
    delta = location_of ("delta");
    n_before = g_list_length (nautilus_bookmark_list_get_all (bookmarks));

    select_files (&f, (const char *[]) { "alpha.txt", "beta", NULL });
    g_assert_false (is_enabled (&f));

    select_files (&f, (const char *[]) { "beta", "delta", NULL });
    g_assert_true (is_enabled (&f));
    g_action_group_activate_action (nautilus_files_view_get_private_action_group (f.view), "add-to-sidebar", NULL);

    all = nautilus_bookmark_list_get_all (bookmarks);
    g_assert_cmpuint (g_list_length (all), ==, n_before + 2);
    g_assert_true (g_file_equal (nautilus_bookmark_get_location (g_list_nth_data (all, n_before)), beta));
    g_assert_true (g_file_equal (nautilus_bookmark_get_location (g_list_nth_data (all, n_before + 1)), delta));

    /* The menu follows the bookmarks with the selection unchanged. */
    g_assert_false (is_enabled (&f));
    nautilus_bookmark_list_remove (bookmarks, delta);
    g_assert_true (is_enabled (&f));

    nautilus_bookmark_list_remove (bookmarks, beta);
    fixture_close (&f);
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

    g_test_add_func ("/peregrine/add-to-sidebar/folders", test_add_folders);

    return g_test_run ();
}

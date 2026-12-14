/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-directory.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-view-item.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"

/* Changes to the list view's tree, moves by drag and drop as the user
 * does them: each file shows once, under the folder it is in, whatever was
 * open; the tree slides only when a folder opens or closes. */

typedef struct
{
    GtkWindow *window;
    NautilusWindowSlot *slot;
    GtkWidget *column_view;
    GtkWidget *list_base;
    GListModel *model;
    GFile *location;
} Fixture;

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

static GFile *
child_of (GFile      *parent,
          const char *path)
{
    return g_file_resolve_relative_path (parent, path);
}

/* The rows showing the file at @path, and the location of the folder the
 * last of them is in (NULL at the top). */
static guint
count_rows (Fixture     *fixture,
            const char  *path,
            GFile      **parent_out)
{
    g_autoptr (GFile) location = child_of (fixture->location, path);
    g_autoptr (NautilusFile) file = nautilus_file_get (location);
    guint count = 0;

    if (parent_out != NULL)
    {
        *parent_out = NULL;
    }
    for (guint i = 0; i < g_list_model_get_n_items (fixture->model); i++)
    {
        g_autoptr (GtkTreeListRow) row = g_list_model_get_item (fixture->model, i);
        g_autoptr (NautilusViewItem) item = gtk_tree_list_row_get_item (row);

        if (nautilus_view_item_get_file (item) == file)
        {
            g_autoptr (GtkTreeListRow) parent = gtk_tree_list_row_get_parent (row);

            count++;
            if (parent_out != NULL)
            {
                g_clear_object (parent_out);
                if (parent != NULL)
                {
                    g_autoptr (NautilusViewItem) parent_item = gtk_tree_list_row_get_item (parent);

                    *parent_out = nautilus_file_get_location (nautilus_view_item_get_file (parent_item));
                }
            }
        }
    }

    return count;
}

static GtkTreeListRow *
find_row (Fixture    *fixture,
          const char *path)
{
    g_autoptr (GFile) location = child_of (fixture->location, path);
    g_autoptr (NautilusFile) file = nautilus_file_get (location);

    for (guint i = 0; i < g_list_model_get_n_items (fixture->model); i++)
    {
        g_autoptr (GtkTreeListRow) row = g_list_model_get_item (fixture->model, i);
        g_autoptr (NautilusViewItem) item = gtk_tree_list_row_get_item (row);

        if (nautilus_view_item_get_file (item) == file)
        {
            return g_steal_pointer (&row);
        }
    }

    return NULL;
}

/* Opens the folder at @path in the tree, as its arrow does, and waits for
 * its @n_items to show. */
static void
set_expanded (Fixture    *fixture,
              const char *path,
              gboolean    expanded,
              guint       n_items)
{
    g_autoptr (GtkTreeListRow) row = NULL;

    ITER_CONTEXT_WHILE ((row = find_row (fixture, path)) == NULL);
    gtk_tree_list_row_set_expanded (row, expanded);
    if (expanded)
    {
        ITER_CONTEXT_WHILE (gtk_tree_list_row_get_child_row (row, n_items - 1) == NULL);
    }
    wait_for_frames (fixture->column_view);
}

/* @path shows once, under @parent ("" for the top). */
static void
assert_shown_in (Fixture    *fixture,
                 const char *path,
                 const char *parent)
{
    g_autoptr (GFile) shown_parent = NULL;
    guint count = count_rows (fixture, path, &shown_parent);

    if (count != 1)
    {
        g_error ("%s shows in %u rows", path, count);
    }
    if (*parent == '\0')
    {
        g_assert_null (shown_parent);
    }
    else
    {
        g_autoptr (GFile) expected = child_of (fixture->location, parent);

        g_assert_nonnull (shown_parent);
        if (!g_file_equal (shown_parent, expected))
        {
            g_autofree char *shown = g_file_get_path (shown_parent);

            g_error ("%s shows under %s, not %s", path, shown, parent);
        }
    }
}

static void
assert_not_shown (Fixture    *fixture,
                  const char *path)
{
    guint count = count_rows (fixture, path, NULL);

    if (count != 0)
    {
        g_error ("%s still shows in %u rows", path, count);
    }
}

static void
fixture_set_up (Fixture     *fixture,
                const char **hierarchy)
{
    NautilusFilesView *files_view;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", TRUE, NULL);

    fixture->location = g_file_new_for_path (test_get_tmp_dir ());
    file_hierarchy_create ((GStrv) hierarchy, "");

    fixture->window = GTK_WINDOW (gtk_window_new ());
    fixture->slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    gtk_window_set_default_size (fixture->window, 600, 800);
    gtk_window_set_child (fixture->window, GTK_WIDGET (g_object_ref (fixture->slot)));
    gtk_window_present (fixture->window);
    nautilus_window_slot_open_location_full (fixture->slot, fixture->location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (fixture->slot) == NULL);
    files_view = nautilus_window_slot_get_current_view (fixture->slot);
    if (nautilus_files_view_get_view_id (files_view) != NAUTILUS_VIEW_LIST_ID)
    {
        nautilus_files_view_change (files_view, NAUTILUS_VIEW_LIST_ID);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));
    ITER_CONTEXT_WHILE ((fixture->column_view = find_widget (GTK_WIDGET (fixture->slot),
                                                             GTK_TYPE_COLUMN_VIEW)) == NULL);
    fixture->list_base = find_widget (GTK_WIDGET (fixture->slot), NAUTILUS_TYPE_LIST_BASE);
    fixture->model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (fixture->column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (fixture->model) == 0);
    wait_for_frames (fixture->column_view);
}

static void
fixture_tear_down (Fixture *fixture)
{
    gtk_window_destroy (fixture->window);
    g_clear_object (&fixture->slot);
    g_clear_object (&fixture->location);
    test_clear_tmp_dir ();
}

/* Open folders deleted from outside (a terminal, another app): their rows
 * go, nested ones included. The view looked up the store of a folder's
 * rows by its file, which can be a new object once the folder is gone, so
 * their rows stayed. */
static void
test_tree_delete_open_folders (void)
{
    /* Several, as the order the view takes their removals in varies. */
    const char *hierarchy[] =
    {
        "d1/", "d1/f", "d1/inner/", "d1/inner/f",
        "d2/", "d2/f", "d2/g",
        "d3/", "d3/f", "d3/inner/", "d3/inner/f",
        "d4/", "d4/f",
        "d5/", "d5/f", "d5/g",
        "d6/", "d6/f",
        "top1",
        NULL
    };
    Fixture fixture = { 0 };
    g_autoptr (GString) command = g_string_new ("rm -rf");

    fixture_set_up (&fixture, hierarchy);

    for (guint i = 1; i <= 6; i++)
    {
        g_autofree char *dir = g_strdup_printf ("d%u", i);
        g_autofree char *inner = g_strdup_printf ("d%u/inner", i);

        set_expanded (&fixture, dir, TRUE, 1);
        if (i == 1 || i == 3)
        {
            set_expanded (&fixture, inner, TRUE, 1);
        }
        g_string_append_printf (command, " %s/%s", g_file_peek_path (fixture.location), dir);
    }

    g_assert_true (g_spawn_command_line_sync (command->str, NULL, NULL, NULL, NULL));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (fixture.model) != 1);
    for (guint i = 0; i < 10; i++)
    {
        wait_for_frames (fixture.column_view);
    }

    assert_shown_in (&fixture, "top1", "");
    assert_not_shown (&fixture, "d1/inner/f");
    assert_not_shown (&fixture, "d2/g");

    fixture_tear_down (&fixture);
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
        g_message ("list view tests don't work inside a sandbox.");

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

    g_test_add_func ("/peregrine/list-view/tree-delete-open-folders",
                     test_tree_delete_open_folders);

    return g_test_run ();
}

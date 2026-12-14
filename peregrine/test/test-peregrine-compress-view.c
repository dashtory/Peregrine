/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Compress and extract in the view, without asking for a name.
 * "Compress “name”" makes "name.zip" beside the items at once and selects
 * it; several items make "Archive.zip", then "Archive 2.zip". Opening an
 * archive extracts it beside itself. Upstream had only "Compress…", which
 * asks in a dialog (it stays in the menu), and opened archives in the
 * default application unless that was itself.
 */

#include <config.h>

#include <test-utilities.h>

#include <glib/gstdio.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-list-base-private.h>
#include <nautilus-name-cell.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-view-model.h>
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
exists (const char *name)
{
    g_autofree char *path = path_of (name);

    return g_file_test (path, G_FILE_TEST_EXISTS);
}

static void
remove_file (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_cmpint (g_remove (path), ==, 0);
}

/* A zip starts with a local file header, "PK\3\4". */
static gboolean
is_zip (const char *name)
{
    g_autofree char *path = path_of (name);
    g_autofree char *contents = NULL;
    gsize length = 0;

    return g_file_get_contents (path, &contents, &length, NULL) &&
           length > 4 && memcmp (contents, "PK\003\004", 4) == 0;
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

/* A folder with alpha.txt, gamma.txt and the folder beta (b1.txt), shown
 * in the list. */
static void
fixture_open (Fixture *f)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());

    make_file ("alpha.txt");
    make_file ("gamma.txt");
    make_folder ("beta");
    make_file ("beta/b1.txt");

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
is_only_selected (Fixture    *f,
                  const char *name)
{
    g_autolist (NautilusFile) selected = nautilus_files_view_get_selection (f->view);
    g_autoptr (NautilusFile) file = get_file (name);

    return selected != NULL && selected->next == NULL && selected->data == file;
}

static void
activate (Fixture    *f,
          const char *action)
{
    GActionGroup *actions = nautilus_files_view_get_private_action_group (f->view);

    g_assert_true (g_action_group_has_action (actions, action));
    g_assert_true (g_action_group_get_action_enabled (actions, action));
    g_action_group_activate_action (actions, action, NULL);
}

static gboolean
in_view (Fixture    *f,
         const char *name)
{
    g_autoptr (NautilusFile) file = get_file (name);

    return nautilus_view_model_get_item_for_file (nautilus_files_view_get_private_model (f->view), file) != NULL;
}

/* The label of the item for @action in @model and its sections. */
static char *
find_label (GMenuModel *model,
            const char *action)
{
    for (int i = 0; i < g_menu_model_get_n_items (model); i++)
    {
        g_autofree char *item_action = NULL;
        g_autoptr (GMenuLinkIter) links = NULL;

        if (g_menu_model_get_item_attribute (model, i, "action", "s", &item_action) &&
            g_strcmp0 (item_action, action) == 0)
        {
            char *label = NULL;

            g_menu_model_get_item_attribute (model, i, "label", "s", &label);
            return label;
        }

        links = g_menu_model_iterate_item_links (model, i);
        while (g_menu_link_iter_next (links))
        {
            g_autoptr (GMenuModel) link = g_menu_link_iter_get_value (links);
            char *label = find_label (link, action);

            if (label != NULL)
            {
                return label;
            }
        }
    }

    return NULL;
}

/* The selection's context menu, as a right click or the Menu key opens it. */
static char *
menu_label (Fixture    *f,
            const char *action)
{
    GtkWidget *popover;
    char *label;

    activate (f, "popup-menu");
    ITER_CONTEXT_WHILE ((popover = find_widget (GTK_WIDGET (f->view), GTK_TYPE_POPOVER_MENU)) == NULL);
    label = find_label (gtk_popover_menu_get_menu_model (GTK_POPOVER_MENU (popover)), action);
    gtk_popover_popdown (GTK_POPOVER (popover));

    return label;
}

/* One file: "alpha.txt.zip" beside it at once, a real zip, selected. */
static void
test_compress_one (void)
{
    Fixture f = { 0 };

    fixture_open (&f);
    select_files (&f, (const char *[]) { "alpha.txt", NULL });
    activate (&f, "compress-zip");

    ITER_CONTEXT_WHILE (!is_only_selected (&f, "alpha.txt.zip"));
    ITER_CONTEXT_WHILE (!is_zip ("alpha.txt.zip")); /* written after it shows */
    g_assert_true (exists ("alpha.txt"));

    fixture_close (&f);
}

/* Several items: "Archive.zip", then "Archive 2.zip". */
static void
test_compress_several (void)
{
    Fixture f = { 0 };

    fixture_open (&f);
    select_files (&f, (const char *[]) { "alpha.txt", "beta", NULL });
    activate (&f, "compress-zip");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "Archive.zip"));

    select_files (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    activate (&f, "compress-zip");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "Archive 2.zip"));
    ITER_CONTEXT_WHILE (!is_zip ("Archive 2.zip")); /* written after it shows */

    fixture_close (&f);
}

/* In the tree, items inside an open folder are compressed into it. */
static void
test_compress_in_tree (void)
{
    Fixture f = { 0 };
    GtkWidget *column_view;
    GListModel *model;
    g_autoptr (GtkTreeListRow) row = NULL;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    fixture_open (&f);
    make_file ("beta/b2.txt");

    column_view = find_widget (GTK_WIDGET (f.list_base), GTK_TYPE_COLUMN_VIEW);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 3);
    /* Folders first: beta is the first row. */
    row = g_list_model_get_item (model, 0);
    gtk_tree_list_row_set_expanded (row, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 5);

    select_files (&f, (const char *[]) { "beta/b1.txt", "beta/b2.txt", NULL });
    activate (&f, "compress-zip");

    ITER_CONTEXT_WHILE (!exists ("beta/Archive.zip"));
    g_assert_false (exists ("Archive.zip"));

    fixture_close (&f);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
}

/* Peregrine's label, with upstream's "Compress…" below it. */
static void
test_menu_labels (void)
{
    Fixture f = { 0 };
    g_autofree char *one = NULL;
    g_autofree char *two = NULL;
    g_autofree char *dialog = NULL;

    fixture_open (&f);
    select_files (&f, (const char *[]) { "alpha.txt", NULL });
    one = menu_label (&f, "view.compress-zip");
    g_assert_cmpstr (one, ==, "Compress “alpha.txt”");
    dialog = menu_label (&f, "view.compress");
    g_assert_nonnull (dialog);

    select_files (&f, (const char *[]) { "alpha.txt", "beta", NULL });
    two = menu_label (&f, "view.compress-zip");
    g_assert_cmpstr (two, ==, "Compress 2 Items");

    fixture_close (&f);
}

/* Opening an archive extracts it beside itself: one item as it is, under
 * "name 2" when the name is taken; several into a folder named after the
 * archive. */
static void
test_open_extracts (void)
{
    Fixture f = { 0 };
    g_autoptr (NautilusFile) one = NULL;
    g_autoptr (NautilusFile) several = NULL;

    fixture_open (&f);
    select_files (&f, (const char *[]) { "gamma.txt", NULL });
    activate (&f, "compress-zip");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "gamma.txt.zip"));
    select_files (&f, (const char *[]) { "alpha.txt", "beta", NULL });
    activate (&f, "compress-zip");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "Archive.zip"));

    remove_file ("gamma.txt");
    ITER_CONTEXT_WHILE (in_view (&f, "gamma.txt"));
    one = get_file ("gamma.txt.zip");
    nautilus_files_view_activate_file (f.view, one, 0);
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "gamma.txt"));

    nautilus_files_view_activate_file (f.view, one, 0);
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "gamma 2.txt"));

    several = get_file ("Archive.zip");
    nautilus_files_view_activate_file (f.view, several, 0);
    ITER_CONTEXT_WHILE (!exists ("Archive/alpha.txt") || !exists ("Archive/beta/b1.txt"));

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

    g_test_add_func ("/peregrine/compress-view/one", test_compress_one);
    g_test_add_func ("/peregrine/compress-view/several", test_compress_several);
    g_test_add_func ("/peregrine/compress-view/tree", test_compress_in_tree);
    g_test_add_func ("/peregrine/compress-view/menu-labels", test_menu_labels);
    g_test_add_func ("/peregrine/compress-view/open-extracts", test_open_extracts);

    return g_test_run ();
}

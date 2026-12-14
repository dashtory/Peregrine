/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-sidebar-model"

#include <test-utilities.h>

#include <nautilus-bookmark-list.h>
#include <nautilus-file-utilities.h>
#include <nautilus-scheme.h>

#include "peregrine/peregrine-computer-directory.h"
#include "peregrine/peregrine-sidebar-model.h"

static void
test_classify_drive (void)
{
    /* is_network, media_removable, external */
    g_assert_cmpint (peregrine_sidebar_classify_drive (FALSE, FALSE, FALSE), ==, PEREGRINE_SIDEBAR_DRIVE_INTERNAL);
    g_assert_cmpint (peregrine_sidebar_classify_drive (FALSE, FALSE, TRUE), ==, PEREGRINE_SIDEBAR_DRIVE_EXTERNAL);
    g_assert_cmpint (peregrine_sidebar_classify_drive (FALSE, TRUE, TRUE), ==, PEREGRINE_SIDEBAR_DRIVE_REMOVABLE);
    g_assert_cmpint (peregrine_sidebar_classify_drive (FALSE, TRUE, FALSE), ==, PEREGRINE_SIDEBAR_DRIVE_REMOVABLE);
    g_assert_cmpint (peregrine_sidebar_classify_drive (TRUE, TRUE, TRUE), ==, PEREGRINE_SIDEBAR_DRIVE_SERVER);

    /* The nicks are the values of the settings key. */
    g_assert_cmpstr (peregrine_sidebar_drive_kind_to_string (PEREGRINE_SIDEBAR_DRIVE_INTERNAL), ==, "internal");
    g_assert_cmpstr (peregrine_sidebar_drive_kind_to_string (PEREGRINE_SIDEBAR_DRIVE_EXTERNAL), ==, "external");
    g_assert_cmpstr (peregrine_sidebar_drive_kind_to_string (PEREGRINE_SIDEBAR_DRIVE_REMOVABLE), ==, "removable");
    g_assert_cmpstr (peregrine_sidebar_drive_kind_to_string (PEREGRINE_SIDEBAR_DRIVE_SERVER), ==, "server");
    g_assert_null (peregrine_sidebar_drive_kind_to_string (PEREGRINE_SIDEBAR_DRIVE_NONE));
}

static int
find_id (GListModel *items,
         const char *id)
{
    for (guint i = 0; i < g_list_model_get_n_items (items); i++)
    {
        g_autoptr (PeregrineSidebarItem) item = g_list_model_get_item (items, i);

        if (g_strcmp0 (peregrine_sidebar_item_get_id (item), id) == 0)
        {
            return i;
        }
    }

    return -1;
}

static PeregrineSidebarItem *
get_item_by_id (GListModel *items,
                const char *id)
{
    int position = find_id (items, id);

    g_assert_cmpint (position, >=, 0);

    return g_list_model_get_item (items, position);
}

static void
test_sections (void)
{
    g_autoptr (NautilusBookmarkList) bookmarks = nautilus_bookmark_list_new ();
    g_autoptr (PeregrineSidebarModel) model = NULL;
    g_autoptr (GFile) first = g_file_new_build_filename (test_get_tmp_dir (), "first", NULL);
    g_autoptr (GFile) second = g_file_new_build_filename (test_get_tmp_dir (), "second", NULL);
    g_autofree char *first_uri = g_file_get_uri (first);
    g_autofree char *second_uri = g_file_get_uri (second);
    g_autofree char *first_id = g_strconcat ("bookmark:", first_uri, NULL);
    g_autofree char *second_id = g_strconcat ("bookmark:", second_uri, NULL);
    g_autofree char *trash_scheme = NULL;
    g_autoptr (PeregrineSidebarItem) home = NULL;
    g_autoptr (PeregrineSidebarItem) trash = NULL;
    g_autoptr (PeregrineSidebarItem) bookmark = NULL;
    g_autoptr (PeregrineSidebarItem) network = NULL;
    g_autoptr (PeregrineSidebarItem) header = NULL;
    g_autoptr (GFile) home_location = g_file_new_for_path (g_get_home_dir ());
    GListModel *items;
    guint n_items;

    g_assert_true (g_file_make_directory (first, NULL, NULL));
    g_assert_true (g_file_make_directory (second, NULL, NULL));

    model = peregrine_sidebar_model_new (bookmarks);
    items = peregrine_sidebar_model_get_items (model);

    nautilus_bookmark_list_add (bookmarks, first, -1);
    nautilus_bookmark_list_add (bookmarks, second, -1);
    ITER_CONTEXT_WHILE (find_id (items, second_id) < 0);

    g_assert_cmpint (find_id (items, "starred"), <, find_id (items, "home"));
    g_assert_cmpint (find_id (items, "home"), <, find_id (items, "trash"));
    g_assert_cmpint (find_id (items, "trash"), <, find_id (items, "header:favorites"));
    if (find_id (items, "recent") >= 0)
    {
        g_assert_cmpint (find_id (items, "recent"), ==, 0);
    }
    else
    {
        g_assert_cmpint (find_id (items, "starred"), ==, 0);
    }

    g_assert_cmpint (find_id (items, "header:favorites") + 1, ==, find_id (items, first_id));
    g_assert_cmpint (find_id (items, first_id) + 1, ==, find_id (items, second_id));
    g_assert_cmpint (find_id (items, second_id) + 1, ==, find_id (items, "header:locations"));

    /* Locations: drives of this machine, then the network, last. */
    n_items = g_list_model_get_n_items (items);
    g_assert_cmpint (find_id (items, "network"), ==, n_items - 1);

    home = get_item_by_id (items, "home");
    g_assert_cmpint (peregrine_sidebar_item_get_section (home), ==, PEREGRINE_SIDEBAR_SECTION_DEFAULT);
    g_assert_true (g_file_equal (peregrine_sidebar_item_get_location (home), home_location));

    trash = get_item_by_id (items, "trash");
    trash_scheme = g_file_get_uri_scheme (peregrine_sidebar_item_get_location (trash));
    g_assert_cmpstr (trash_scheme, ==, SCHEME_TRASH);

    bookmark = get_item_by_id (items, first_id);
    g_assert_cmpint (peregrine_sidebar_item_get_kind (bookmark), ==, PEREGRINE_SIDEBAR_ITEM_BOOKMARK);
    g_assert_cmpint (peregrine_sidebar_item_get_section (bookmark), ==, PEREGRINE_SIDEBAR_SECTION_FAVORITES);
    g_assert_cmpstr (peregrine_sidebar_item_get_label (bookmark), ==, "first");
    g_assert_true (g_file_equal (peregrine_sidebar_item_get_location (bookmark), first));

    network = get_item_by_id (items, "network");
    g_assert_cmpint (peregrine_sidebar_item_get_section (network), ==, PEREGRINE_SIDEBAR_SECTION_LOCATIONS);
    g_assert_cmpint (peregrine_sidebar_item_get_drive_kind (network), ==, PEREGRINE_SIDEBAR_DRIVE_NONE);

    header = get_item_by_id (items, "header:locations");
    g_assert_cmpint (peregrine_sidebar_item_get_kind (header), ==, PEREGRINE_SIDEBAR_ITEM_HEADER);
    g_assert_null (peregrine_sidebar_item_get_location (header));

    /* Removing a bookmark follows. */
    nautilus_bookmark_list_remove (bookmarks, first);
    ITER_CONTEXT_WHILE (find_id (items, first_id) >= 0);
    g_assert_cmpint (find_id (items, second_id), >=, 0);

    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

/* The computer comes first in Locations, under its name. */
static void
test_computer_item (void)
{
    g_autoptr (NautilusBookmarkList) bookmarks = nautilus_bookmark_list_new ();
    g_autoptr (PeregrineSidebarModel) model = peregrine_sidebar_model_new (bookmarks);
    GListModel *items = peregrine_sidebar_model_get_items (model);
    g_autoptr (PeregrineSidebarItem) computer = NULL;
    g_autofree char *uri = NULL;

    g_assert_cmpint (find_id (items, "computer"), ==, find_id (items, "header:locations") + 1);

    computer = get_item_by_id (items, "computer");
    g_assert_cmpint (peregrine_sidebar_item_get_kind (computer), ==, PEREGRINE_SIDEBAR_ITEM_PLACE);
    g_assert_cmpint (peregrine_sidebar_item_get_section (computer), ==, PEREGRINE_SIDEBAR_SECTION_LOCATIONS);
    g_assert_cmpint (peregrine_sidebar_item_get_drive_kind (computer), ==, PEREGRINE_SIDEBAR_DRIVE_NONE);
    g_assert_cmpstr (peregrine_sidebar_item_get_label (computer), ==, g_get_host_name ());
    uri = g_file_get_uri (peregrine_sidebar_item_get_location (computer));
    g_assert_cmpstr (uri, ==, PEREGRINE_COMPUTER_VIEW_URI);

    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
}

int
main (int   argc,
      char *argv[])
{
    test_isolate_user_dirs ();
    g_test_init (&argc, &argv, NULL);
    nautilus_ensure_extension_points ();

    g_test_add_func ("/peregrine/sidebar-model/classify-drive", test_classify_drive);
    g_test_add_func ("/peregrine/sidebar-model/sections", test_sections);
    g_test_add_func ("/peregrine/sidebar-model/computer-item", test_computer_item);

    return g_test_run ();
}

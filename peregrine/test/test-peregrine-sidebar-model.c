/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-sidebar-model"

#include <glib/gstdio.h>

#include <test-utilities.h>

#include <nautilus-bookmark.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-scheme.h>

#include "peregrine/peregrine-add-to-sidebar.h"
#include "peregrine/peregrine-computer-directory.h"
#include "peregrine/peregrine-preferences.h"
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

    /* Favorites, one list: with no saved order, Recent, Starred, Home and
     * Trash first, in that order, then the bookmarks in theirs. Recent
     * depends on GVfs, the rest is always there. */
    g_assert_cmpint (find_id (items, "header:favorites"), ==, 0);
    g_assert_cmpint (find_id (items, "starred"), <, find_id (items, "home"));
    g_assert_cmpint (find_id (items, "home"), <, find_id (items, "trash"));
    if (find_id (items, "recent") >= 0)
    {
        g_assert_cmpint (find_id (items, "recent"), ==, 1);
    }
    else
    {
        g_assert_cmpint (find_id (items, "starred"), ==, 1);
    }
    g_assert_cmpint (find_id (items, "trash") + 1, ==, find_id (items, first_id));
    g_assert_cmpint (find_id (items, first_id) + 1, ==, find_id (items, second_id));
    g_assert_cmpint (find_id (items, second_id) + 1, ==, find_id (items, "header:locations"));

    /* Locations: drives of this machine, then the network, last. */
    n_items = g_list_model_get_n_items (items);
    g_assert_cmpint (find_id (items, "network"), ==, n_items - 1);

    home = get_item_by_id (items, "home");
    g_assert_cmpint (peregrine_sidebar_item_get_section (home), ==, PEREGRINE_SIDEBAR_SECTION_FAVORITES);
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

/* Points the XDG Documents folder at a new folder under the test's temporary
 * directory, and Music at the home folder, which disables it. Returns the
 * Documents folder. */
static GFile *
set_up_user_dirs (void)
{
    g_autofree char *documents = g_build_filename (test_get_tmp_dir (), "Docs", NULL);
    g_autofree char *dirs_file = g_build_filename (g_get_user_config_dir (), "user-dirs.dirs", NULL);
    g_autofree char *contents = g_strdup_printf ("XDG_DOCUMENTS_DIR=\"%s\"\nXDG_MUSIC_DIR=\"$HOME/\"\n", documents);

    g_mkdir_with_parents (documents, 0700);
    g_assert_true (g_file_set_contents (dirs_file, contents, -1, NULL));
    g_reload_user_special_dirs_cache ();

    return g_file_new_for_path (documents);
}

/* The XDG folders are the sidebar's system folders; one set to the home
 * folder is not. */
static void
test_system_folders (void)
{
    g_autoptr (GFile) documents = set_up_user_dirs ();
    g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());
    g_autoptr (GFile) other = g_file_new_build_filename (test_get_tmp_dir (), "other", NULL);
    g_autoptr (GPtrArray) folders = peregrine_sidebar_get_system_folders ();
    g_autofree char *home_id = peregrine_sidebar_get_folder_id (home);
    g_autofree char *documents_id = peregrine_sidebar_get_folder_id (documents);
    g_autofree char *documents_uri = g_file_get_uri (documents);
    g_autofree char *expected_id = g_strconcat ("bookmark:", documents_uri, NULL);

    g_assert_true (peregrine_sidebar_is_system_folder (documents));
    g_assert_false (peregrine_sidebar_is_system_folder (home));
    g_assert_false (peregrine_sidebar_is_system_folder (other));
    for (guint i = 0; i < folders->len; i++)
    {
        g_assert_false (g_file_equal (folders->pdata[i], home));
    }

    g_assert_cmpstr (home_id, ==, "home");
    g_assert_cmpstr (documents_id, ==, expected_id);

    test_clear_tmp_dir ();
}

/* Ordinary bookmarks that were hidden show again; hidden system folders,
 * built-in items and drives stay hidden. */
static void
test_forget_hidden_bookmarks (void)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (GFile) documents = set_up_user_dirs ();
    g_autofree char *documents_id = peregrine_sidebar_get_folder_id (documents);
    const char *hidden[] = { "bookmark:file:///tmp/ordinary", documents_id, "trash", "volume:1234", NULL };
    const char *expected[] = { documents_id, "trash", "volume:1234", NULL };
    g_auto (GStrv) result = NULL;

    g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, hidden);
    peregrine_sidebar_forget_hidden_bookmarks ();
    result = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_assert_true (g_strv_equal ((const char * const *) result, expected));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    test_clear_tmp_dir ();
}

static void
on_file_ready (NautilusFile *file,
               gpointer      user_data)
{
    *(gboolean *) user_data = TRUE;
}

static NautilusFile *
get_ready_file (GFile *location)
{
    NautilusFile *file = nautilus_file_get (location);
    gboolean ready = FALSE;

    nautilus_file_call_when_ready (file, NAUTILUS_ATTRIBUTE_INFO, on_file_ready, &ready);
    ITER_CONTEXT_WHILE (!ready);

    return file;
}

static gboolean
is_hidden (const char *id)
{
    g_auto (GStrv) hidden = g_settings_get_strv (peregrine_preferences_get (),
                                                 PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);

    return g_strv_contains ((const char * const *) hidden, id);
}

/* Pin to Sidebar: folders only; a new bookmark at the end, a removed
 * system folder or Home shown again; nothing when all are there. */
static void
test_add_to_sidebar (void)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (GFile) documents = set_up_user_dirs ();
    g_autoptr (GFile) first = g_file_new_build_filename (test_get_tmp_dir (), "first", NULL);
    g_autoptr (GFile) second = g_file_new_build_filename (test_get_tmp_dir (), "second", NULL);
    g_autoptr (GFile) plain = g_file_new_build_filename (test_get_tmp_dir (), "plain.txt", NULL);
    g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());
    g_autofree char *documents_id = peregrine_sidebar_get_folder_id (documents);
    const char *hidden[] = { documents_id, "home", NULL };
    g_autofree char *bookmarks_file = g_build_filename (g_get_user_config_dir (), "gtk-3.0", "bookmarks", NULL);
    g_autoptr (NautilusBookmarkList) bookmarks = NULL;
    g_autoptr (NautilusFile) first_file = NULL;
    g_autoptr (NautilusFile) second_file = NULL;
    g_autoptr (NautilusFile) plain_file = NULL;
    g_autoptr (NautilusFile) documents_file = NULL;
    g_autoptr (NautilusFile) home_file = NULL;
    g_autoptr (GList) folders = NULL;
    g_autoptr (GList) with_plain = NULL;
    GList *all;

    /* Start from no bookmarks: the list loads its file asynchronously. */
    g_unlink (bookmarks_file);
    bookmarks = nautilus_bookmark_list_new ();
    /* Start from no bookmarks: the list loads its file asynchronously. */
    g_unlink (bookmarks_file);
    bookmarks = nautilus_bookmark_list_new ();
    g_assert_true (g_file_make_directory (first, NULL, NULL));
    g_assert_true (g_file_make_directory (second, NULL, NULL));
    g_assert_true (g_file_set_contents (g_file_peek_path (plain), "", -1, NULL));
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    nautilus_bookmark_list_add (bookmarks, first, -1);
    nautilus_bookmark_list_add (bookmarks, documents, -1);
    g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, hidden);

    first_file = get_ready_file (first);
    second_file = get_ready_file (second);
    plain_file = get_ready_file (plain);
    documents_file = get_ready_file (documents);
    home_file = get_ready_file (home);

    /* Not for files; not when every folder is there already. */
    with_plain = g_list_append (g_list_append (NULL, second_file), plain_file);
    g_assert_false (peregrine_add_to_sidebar_possible (bookmarks, with_plain));
    folders = g_list_append (NULL, first_file);
    g_assert_false (peregrine_add_to_sidebar_possible (bookmarks, folders));

    folders = g_list_append (folders, second_file);
    folders = g_list_append (folders, documents_file);
    folders = g_list_append (folders, home_file);
    g_assert_true (peregrine_add_to_sidebar_possible (bookmarks, folders));
    peregrine_add_to_sidebar (bookmarks, folders);

    /* The new folder goes last; Documents and Home are shown again. */
    all = nautilus_bookmark_list_get_all (bookmarks);
    g_assert_cmpuint (g_list_length (all), ==, 3);
    g_assert_true (g_file_equal (nautilus_bookmark_get_location (g_list_last (all)->data), second));
    g_assert_false (is_hidden (documents_id));
    g_assert_false (is_hidden ("home"));
    g_assert_false (peregrine_add_to_sidebar_possible (bookmarks, folders));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

/* The rule for Locations: mounted, kind on, not removed. The computer view
 * lists the rest. */
static void
test_lists (void)
{
    const char *kinds[] = { "internal", NULL };

    g_assert_true (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_EXTERNAL, TRUE, FALSE, kinds));
    g_assert_false (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_EXTERNAL, FALSE, FALSE, kinds));
    g_assert_false (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_EXTERNAL, TRUE, TRUE, kinds));
    g_assert_false (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_INTERNAL, TRUE, FALSE, kinds));
    g_assert_true (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_INTERNAL, TRUE, FALSE, NULL));
    g_assert_true (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_CLOUD, TRUE, FALSE, kinds));
    g_assert_true (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_SERVER, TRUE, FALSE, kinds));
    /* Not drives: only removing takes them out. */
    g_assert_true (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_NONE, TRUE, FALSE, kinds));
    g_assert_false (peregrine_sidebar_lists (PEREGRINE_SIDEBAR_DRIVE_NONE, TRUE, TRUE, kinds));
}

/* A drive goes to Locations exactly when Locations lists it, to Other
 * Drives otherwise. */
static void
test_section_for_drive (void)
{
    const char *kinds[] = { "internal", NULL };

    g_assert_cmpint (peregrine_sidebar_section_for_drive (PEREGRINE_SIDEBAR_DRIVE_EXTERNAL, TRUE, FALSE, kinds),
                     ==, PEREGRINE_SIDEBAR_SECTION_LOCATIONS);
    g_assert_cmpint (peregrine_sidebar_section_for_drive (PEREGRINE_SIDEBAR_DRIVE_EXTERNAL, FALSE, FALSE, kinds),
                     ==, PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES);
    g_assert_cmpint (peregrine_sidebar_section_for_drive (PEREGRINE_SIDEBAR_DRIVE_EXTERNAL, TRUE, TRUE, kinds),
                     ==, PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES);
    g_assert_cmpint (peregrine_sidebar_section_for_drive (PEREGRINE_SIDEBAR_DRIVE_INTERNAL, TRUE, FALSE, kinds),
                     ==, PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES);
    g_assert_cmpint (peregrine_sidebar_section_for_drive (PEREGRINE_SIDEBAR_DRIVE_INTERNAL, FALSE, FALSE, kinds),
                     ==, PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES);
    g_assert_cmpint (peregrine_sidebar_section_for_drive (PEREGRINE_SIDEBAR_DRIVE_SERVER, TRUE, FALSE, kinds),
                     ==, PEREGRINE_SIDEBAR_SECTION_LOCATIONS);
}

static void
assert_order (const char * const *ids,
              const char * const *saved,
              const char         *expected)
{
    g_auto (GStrv) order = peregrine_sidebar_order_favorites (ids, saved);
    g_autofree char *joined = g_strjoinv (" ", order);

    g_assert_cmpstr (joined, ==, expected);
}

/* The saved order of Favorites, with what is missing from it in its usual
 * place: a system item where it was, a bookmark last. */
static void
test_favorites_order (void)
{
    const char *ids[] = { "recent", "starred", "home", "trash", "bookmark:a", "bookmark:b", NULL };
    const char *no_recent[] = { "starred", "home", "trash", "bookmark:a", "bookmark:b", NULL };

    /* Nothing saved: the usual order. */
    assert_order (ids, NULL, "recent starred home trash bookmark:a bookmark:b");
    assert_order (ids, (const char *[]) { NULL }, "recent starred home trash bookmark:a bookmark:b");

    /* Saved, with ids that are gone left out. */
    assert_order (ids,
                  (const char *[]) { "bookmark:b", "trash", "gone", "bookmark:a", "home", "starred", "recent", NULL },
                  "bookmark:b trash bookmark:a home starred recent");

    /* Recent, back when the system keeps recent files again, goes before
     * what followed it; a bookmark another app added goes last. */
    assert_order (ids,
                  (const char *[]) { "bookmark:a", "starred", "home", "trash", NULL },
                  "bookmark:a recent starred home trash bookmark:b");
    /* Two missing in a row keep their order. */
    assert_order (ids,
                  (const char *[]) { "home", "trash", "bookmark:a", "bookmark:b", NULL },
                  "recent starred home trash bookmark:a bookmark:b");
    /* Without Recent in the system, its saved place is skipped. */
    assert_order (no_recent,
                  (const char *[]) { "trash", "recent", "home", NULL },
                  "trash starred home bookmark:a bookmark:b");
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
    g_test_add_func ("/peregrine/sidebar-model/system-folders", test_system_folders);
    g_test_add_func ("/peregrine/sidebar-model/forget-hidden-bookmarks", test_forget_hidden_bookmarks);
    g_test_add_func ("/peregrine/sidebar-model/add-to-sidebar", test_add_to_sidebar);
    g_test_add_func ("/peregrine/sidebar-model/lists", test_lists);
    g_test_add_func ("/peregrine/sidebar-model/section-for-drive", test_section_for_drive);
    g_test_add_func ("/peregrine/sidebar-model/favorites-order", test_favorites_order);

    return g_test_run ();
}

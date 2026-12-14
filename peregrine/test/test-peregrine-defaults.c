/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include <gio/gio.h>
#include <glib.h>

#include "nautilus-enums.h"
#include "nautilus-global-preferences.h"

#include "peregrine/peregrine-preferences.h"

static GSettings *preferences;
static GSettings *list_view_preferences;
static GSettings *icon_view_preferences;

/* Pins the defaults that peregrine/data/peregrine.gschema.override changes,
 * and the defaults of Peregrine's own keys. The tests run with the memory
 * backend, so every value read here is a default. */

static void
assert_strv (GSettings  *settings,
             const char *key,
             const char *expected[])
{
    g_auto (GStrv) value = g_settings_get_strv (settings, key);

    g_assert_cmpstrv (value, expected);
}

static void
test_default_folder_viewer (void)
{
    g_autofree char *viewer = g_settings_get_string (preferences,
                                                     NAUTILUS_PREFERENCES_DEFAULT_FOLDER_VIEWER);

    g_assert_cmpstr (viewer, ==, "icon-view");
}

static void
test_list_view_tree (void)
{
    g_assert_true (g_settings_get_boolean (list_view_preferences,
                                           NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE));
}

static void
test_list_view_columns (void)
{
    const char *visible[] =
    {
        "name", "date_modified", "size", "type", NULL
    };
    const char *order[] =
    {
        "name", "date_modified", "size", "type", "owner", "group",
        "permissions", "mime_type", "where", "date_modified_with_time",
        "date_accessed", "date_created", "recency", "starred", NULL
    };

    assert_strv (list_view_preferences,
                 NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_VISIBLE_COLUMNS, visible);
    assert_strv (list_view_preferences,
                 NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_COLUMN_ORDER, order);
}

/* The default sizes: icons of 64px in the grid, small rows in the list. */
static void
test_icon_view_zoom (void)
{
    g_assert_cmpint (g_settings_get_enum (icon_view_preferences,
                                          NAUTILUS_PREFERENCES_ICON_VIEW_DEFAULT_ZOOM_LEVEL),
                     ==, NAUTILUS_GRID_ZOOM_LEVEL_SMALL_PLUS);
}

static void
test_list_view_zoom (void)
{
    g_assert_cmpint (g_settings_get_enum (list_view_preferences,
                                          NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_ZOOM_LEVEL),
                     ==, NAUTILUS_LIST_ZOOM_LEVEL_SMALL);
}

static void
test_own_sidebar (void)
{
    g_assert_true (g_settings_get_boolean (peregrine_preferences_get (),
                                           PEREGRINE_PREFERENCES_OWN_SIDEBAR));
}

static void
test_animations (void)
{
    g_assert_true (g_settings_get_boolean (peregrine_preferences_get (),
                                           PEREGRINE_PREFERENCES_ANIMATIONS));
}

int
main (int   argc,
      char *argv[])
{
    int result;

    g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    preferences = g_settings_new (SETTINGS_SCHEMA_ID ".preferences");
    list_view_preferences = g_settings_new (SETTINGS_SCHEMA_ID ".list-view");
    icon_view_preferences = g_settings_new (SETTINGS_SCHEMA_ID ".icon-view");

    g_test_add_func ("/peregrine/defaults/default-folder-viewer", test_default_folder_viewer);
    g_test_add_func ("/peregrine/defaults/list-view-tree", test_list_view_tree);
    g_test_add_func ("/peregrine/defaults/list-view-columns", test_list_view_columns);
    g_test_add_func ("/peregrine/defaults/icon-view-zoom", test_icon_view_zoom);
    g_test_add_func ("/peregrine/defaults/list-view-zoom", test_list_view_zoom);
    g_test_add_func ("/peregrine/defaults/own-sidebar", test_own_sidebar);
    g_test_add_func ("/peregrine/defaults/animations", test_animations);

    result = g_test_run ();

    g_object_unref (preferences);
    g_object_unref (list_view_preferences);
    g_object_unref (icon_view_preferences);

    return result;
}

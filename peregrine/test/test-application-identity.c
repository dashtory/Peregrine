/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include <gio/gio.h>
#include <glib.h>

#include "src/nautilus-file-utilities.h"

/* Every identity name comes from meson.build. These checks catch a renamed
 * identity that leaves one of its consumers behind. */

static char *
dots_to_slashes (const char *name)
{
    g_auto (GStrv) parts = g_strsplit (name, ".", -1);
    g_autofree char *joined = g_strjoinv ("/", parts);

    return g_strconcat ("/", joined, NULL);
}

static void
test_settings_schemas (void)
{
    const char *children[] =
    {
        "preferences", "compression", "icon-view", "list-view", "window-state"
    };
    GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
    g_autofree char *base_path = dots_to_slashes (SETTINGS_SCHEMA_ID);

    g_assert_nonnull (source);

    for (guint i = 0; i < G_N_ELEMENTS (children); i++)
    {
        g_autofree char *id = g_strconcat (SETTINGS_SCHEMA_ID ".", children[i], NULL);
        g_autofree char *expected_path = g_strconcat (base_path, "/", children[i], "/", NULL);
        g_autoptr (GSettingsSchema) schema = g_settings_schema_source_lookup (source, id, TRUE);

        g_assert_nonnull (schema);
        g_assert_cmpstr (g_settings_schema_get_path (schema), ==, expected_path);
    }
}

static void
test_dbus_object_path (void)
{
    g_autofree char *app_path = dots_to_slashes (APPLICATION_ID);
    g_autofree char *expected = NULL;

    g_assert_true (g_variant_is_object_path (DBUS_OBJECT_PATH));
    g_assert_true (g_variant_is_object_path (DBUS_OBJECT_PATH PROFILE "/FileOperations2"));

    /* GApplication exports its own objects under the app ID's path. Ours
     * share the root, so a rename moves both. */
    expected = g_strcmp0 (PROFILE, "") == 0 ?
               g_strdup (DBUS_OBJECT_PATH) :
               g_strconcat (DBUS_OBJECT_PATH, "/", PROFILE, NULL);
    g_assert_cmpstr (app_path, ==, expected);
}

static void
test_user_directory (void)
{
    g_autofree char *directory = nautilus_get_user_directory ();
    g_autofree char *expected = g_build_filename (g_get_user_config_dir (),
                                                  USER_DIRECTORY_NAME,
                                                  NULL);

    g_assert_cmpstr (directory, ==, expected);
    g_assert_true (g_file_test (directory, G_FILE_TEST_IS_DIR));
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

    g_test_add_func ("/application-identity/settings-schemas",
                     test_settings_schemas);
    g_test_add_func ("/application-identity/dbus-object-path",
                     test_dbus_object_path);
    g_test_add_func ("/application-identity/user-directory",
                     test_user_directory);

    return g_test_run ();
}

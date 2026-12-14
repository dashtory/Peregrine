/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include <gio/gio.h>
#include <glib.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-preferences.h"

static void
test_peregrine_schema (void)
{
    GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
    g_autoptr (GSettingsSchema) schema = NULL;
    g_auto (GStrv) parts = g_strsplit (SETTINGS_SCHEMA_ID, ".", -1);
    g_autofree char *joined = g_strjoinv ("/", parts);
    g_autofree char *expected_path = g_strconcat ("/", joined, "/extra/", NULL);

    schema = g_settings_schema_source_lookup (source, SETTINGS_SCHEMA_ID ".extra", TRUE);

    g_assert_nonnull (schema);
    g_assert_cmpstr (g_settings_schema_get_path (schema), ==, expected_path);
}

static void
test_peregrine_preferences (void)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (GSettingsSchema) schema = NULL;

    g_assert_nonnull (settings);
    g_assert_true (settings == peregrine_preferences_get ());

    g_object_get (settings, "settings-schema", &schema, NULL);
    g_assert_cmpstr (g_settings_schema_get_id (schema), ==, SETTINGS_SCHEMA_ID ".extra");
}

static void
test_peregrine_resources (void)
{
    g_autoptr (GBytes) css = NULL;

    peregrine_register_resource ();
    css = g_resources_lookup_data ("/io/github/dashtory/Peregrine/peregrine.css",
                                   G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);

    g_assert_nonnull (css);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

    g_test_add_func ("/peregrine/settings/schema", test_peregrine_schema);
    g_test_add_func ("/peregrine/settings/preferences", test_peregrine_preferences);
    g_test_add_func ("/peregrine/resources/css", test_peregrine_resources);

    return g_test_run ();
}

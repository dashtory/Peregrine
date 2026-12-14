/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-extensions.h"

#include <gmodule.h>

/* Nautilus's own extensions, under their names in its releases. Peregrine
 * builds its versions of them. */
static const char * const stock_modules[] =
{
    "libnautilus-audio-video-properties." G_MODULE_SUFFIX,
    "libnautilus-image-properties." G_MODULE_SUFFIX,
    "libtotem-properties-page." G_MODULE_SUFFIX,
    NULL
};

GStrv
peregrine_extensions_list_modules (const char * const *dirs,
                                   const char * const *replaced)
{
    g_autoptr (GStrvBuilder) modules = g_strv_builder_new ();
    g_autoptr (GHashTable) taken = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

    for (const char * const *dir = dirs; *dir != NULL; dir++)
    {
        g_autoptr (GDir) handle = g_dir_open (*dir, 0, NULL);
        g_autoptr (GPtrArray) names = g_ptr_array_new_with_free_func (g_free);
        const char *name;

        if (dir == dirs + 1)
        {
            /* Past Peregrine's own directory, whether it was there or not. */
            for (const char * const *other = replaced; *other != NULL; other++)
            {
                g_hash_table_add (taken, g_strdup (*other));
            }
        }

        if (handle == NULL)
        {
            continue;
        }

        while ((name = g_dir_read_name (handle)) != NULL)
        {
            if (g_str_has_suffix (name, "." G_MODULE_SUFFIX) &&
                !g_hash_table_contains (taken, name))
            {
                g_ptr_array_add (names, g_strdup (name));
            }
        }

        g_ptr_array_sort_values (names, (GCompareFunc) g_strcmp0);

        for (guint i = 0; i < names->len; i++)
        {
            name = g_ptr_array_index (names, i);
            g_strv_builder_take (modules, g_build_filename (*dir, name, NULL));
            g_hash_table_add (taken, g_strdup (name));
        }
    }

    return g_strv_builder_end (modules);
}

void
peregrine_extensions_load (PeregrineExtensionsLoadFunc load)
{
    const char * const dirs[] = { PEREGRINE_EXTENSIONDIR, NAUTILUS_EXTENSIONDIR, NULL };
    g_auto (GStrv) modules = peregrine_extensions_list_modules (dirs, stock_modules);

    for (char **module = modules; *module != NULL; module++)
    {
        load (*module);
    }
}

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The list of extension modules to load from Peregrine's directory and the
 * system's: the order, names taken by Peregrine's directory, modules it
 * replaces under other names, files that are not modules and directories
 * that are not there.
 */

#include <config.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "peregrine/peregrine-extensions.h"

static char *
make_dir (const char         *root,
          const char         *name,
          const char * const *files)
{
    char *dir = g_build_filename (root, name, NULL);

    g_assert_cmpint (g_mkdir (dir, 0700), ==, 0);
    for (const char * const *file = files; *file != NULL; file++)
    {
        g_autofree char *path = g_build_filename (dir, *file, NULL);
        g_assert_true (g_file_set_contents (path, "", 0, NULL));
    }

    return dir;
}

static void
assert_modules (const char * const *dirs,
                const char * const *replaced,
                const char * const *expected)
{
    g_auto (GStrv) modules = peregrine_extensions_list_modules (dirs, replaced);
    g_autofree char *got = g_strjoinv ("\n", modules);
    g_autofree char *want = g_strjoinv ("\n", (char **) expected);

    g_assert_cmpstr (got, ==, want);
}

static void
test_order_and_names_taken (void)
{
    g_autofree char *root = g_dir_make_tmp ("peregrine-extensions-XXXXXX", NULL);
    const char * const own_files[] = { "libz-properties.so", "libimage-properties.so", "libmedia.so", NULL };
    const char * const system_files[] =
    {
        "libterminal.so", "libimage-properties.so", "README", "libpython.so.1", "libcloud.so",
        "libold-media.so", NULL
    };
    const char * const replaced[] = { "libold-media.so", "libmedia.so", "libz-properties.so", NULL };
    g_autofree char *own = make_dir (root, "own", own_files);
    g_autofree char *system = make_dir (root, "system", system_files);
    g_autofree char *own_image = g_build_filename (own, "libimage-properties.so", NULL);
    g_autofree char *own_media = g_build_filename (own, "libmedia.so", NULL);
    g_autofree char *own_z = g_build_filename (own, "libz-properties.so", NULL);
    g_autofree char *system_cloud = g_build_filename (system, "libcloud.so", NULL);
    g_autofree char *system_terminal = g_build_filename (system, "libterminal.so", NULL);
    const char * const dirs[] = { own, system, NULL };
    const char * const expected[] = { own_image, own_media, own_z, system_cloud, system_terminal, NULL };

    assert_modules (dirs, replaced, expected);
}

static void
test_missing_dirs (void)
{
    g_autofree char *root = g_dir_make_tmp ("peregrine-extensions-XXXXXX", NULL);
    const char * const files[] = { "libterminal.so", NULL };
    g_autofree char *system = make_dir (root, "system", files);
    g_autofree char *own = g_build_filename (root, "own", NULL);
    g_autofree char *terminal = g_build_filename (system, "libterminal.so", NULL);
    const char * const dirs[] = { own, system, NULL };
    const char * const expected[] = { terminal, NULL };
    const char * const none[] = { own, NULL };
    const char * const nothing[] = { NULL };
    const char * const replaced[] = { "libterminal.so", NULL };

    /* With nothing in Peregrine's directory to load, it still replaces. */
    assert_modules (dirs, replaced, nothing);
    assert_modules (dirs, nothing, expected);
    assert_modules (none, replaced, nothing);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/peregrine/extensions/order-and-names-taken", test_order_and_names_taken);
    g_test_add_func ("/peregrine/extensions/missing-dirs", test_missing_dirs);

    return g_test_run ();
}

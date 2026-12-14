/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-computer-directory"

#include <test-utilities.h>

#include <nautilus-directory.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-scheme.h>

#include "peregrine/peregrine-computer-directory.h"
#include "peregrine/peregrine-sidebar-model.h"

static NautilusFile *
find_file (GList      *files,
           const char *uri)
{
    for (GList *l = files; l != NULL; l = l->next)
    {
        g_autofree char *file_uri = nautilus_file_get_uri (l->data);

        if (g_strcmp0 (file_uri, uri) == 0)
        {
            return l->data;
        }
    }

    return NULL;
}

/* The view is a folder of Peregrine's own, named after the computer, where
 * nothing can be made. */
static void
test_folder (void)
{
    g_autoptr (NautilusDirectory) directory = nautilus_directory_get_by_uri (PEREGRINE_COMPUTER_VIEW_URI);
    g_autoptr (NautilusFile) root = nautilus_file_get_by_uri (PEREGRINE_COMPUTER_VIEW_URI);

    g_assert_true (PEREGRINE_IS_COMPUTER_DIRECTORY (directory));
    g_assert_false (nautilus_directory_is_editable (directory));

    /* The title, the tab and the path bar read this name. */
    g_assert_cmpstr (nautilus_file_get_display_name (root), ==, g_get_host_name ());
    g_assert_false (nautilus_file_can_write (root));
    g_assert_true (nautilus_scheme_is_internal (PEREGRINE_SCHEME_COMPUTER_VIEW));
}

static void
on_ready (NautilusDirectory *directory,
          GList             *files,
          gpointer           user_data)
{
    *(guint *) user_data = g_list_length (files);
}

/* The system disk, every mounted drive and Network. Mounts cannot be faked
 * here: the drives are whatever this machine has. */
static void
test_items (void)
{
    g_autoptr (NautilusDirectory) directory = nautilus_directory_get_by_uri (PEREGRINE_COMPUTER_VIEW_URI);
    g_autolist (NautilusFile) files = nautilus_directory_get_file_list (directory);
    g_autoptr (GPtrArray) drives = peregrine_sidebar_get_drives ();
    g_autofree char *os_name = g_get_os_info (G_OS_INFO_KEY_NAME);
    g_autofree char *system_name = peregrine_computer_get_system_name ();
    g_autofree char *system_target = NULL;
    g_autofree char *network_target = NULL;
    g_autoptr (NautilusFile) elsewhere = nautilus_file_get_by_uri ("file:///tmp");
    NautilusFile *system;
    NautilusFile *network;
    guint n_mounted = 0;
    guint n_ready = 0;

    system = find_file (files, PEREGRINE_COMPUTER_VIEW_URI "system");
    g_assert_nonnull (system);
    system_target = nautilus_file_get_activation_uri (system);
    g_assert_cmpstr (system_target, ==, "file:///");
    /* The name the path bar gives "/", unless the host's os-release is
     * there to name it instead (in a flatpak). */
    if (os_name != NULL && !g_file_test ("/run/host/os-release", G_FILE_TEST_EXISTS))
    {
        g_assert_cmpstr (nautilus_file_get_display_name (system), ==, os_name);
    }
    g_assert_cmpstr (nautilus_file_get_display_name (system), ==, system_name);

    network = find_file (files, PEREGRINE_COMPUTER_VIEW_URI "network");
    g_assert_nonnull (network);
    network_target = nautilus_file_get_activation_uri (network);
    g_assert_cmpstr (network_target, ==, SCHEME_NETWORK_VIEW ":///");

    /* Mounted drives by their location, unmounted ones left out. */
    for (guint i = 0; i < drives->len; i++)
    {
        GFile *location = peregrine_sidebar_item_get_location (drives->pdata[i]);
        g_autofree char *uri = NULL;

        if (location == NULL)
        {
            continue;
        }
        uri = g_file_get_uri (location);
        g_assert_nonnull (find_file (files, uri));
        n_mounted++;
    }
    g_assert_cmpuint (g_list_length (files), <=, n_mounted + 2);

    g_assert_true (nautilus_directory_contains_file (directory, system));
    g_assert_true (nautilus_directory_contains_file (directory, network));
    g_assert_false (nautilus_directory_contains_file (directory, elsewhere));

    nautilus_directory_call_when_ready (directory, NAUTILUS_ATTRIBUTE_INFO, on_ready, &n_ready);
    g_assert_cmpuint (n_ready, ==, g_list_length (files));
}

typedef struct
{
    gboolean called;
    gboolean all_ready;
    gboolean has_volume;
    char *volume_uri;
} ReadyData;

static void
on_ready_check (NautilusDirectory *directory,
                GList             *files,
                gpointer           user_data)
{
    ReadyData *data = user_data;

    data->called = TRUE;
    data->all_ready = TRUE;
    for (GList *l = files; l != NULL; l = l->next)
    {
        g_autofree char *uri = nautilus_file_get_uri (l->data);

        data->all_ready = data->all_ready && nautilus_file_check_if_ready (l->data, NAUTILUS_ATTRIBUTE_INFO);
        if (g_strcmp0 (uri, data->volume_uri) == 0)
        {
            data->has_volume = nautilus_file_is_directory (l->data);
        }
    }
}

/* A volume reaches views only with its info loaded: a view that gets it
 * before takes it for a file, and the tree gives it no expander. Mounts
 * cannot be made here, so a folder stands in for one. */
static void
test_volume_ready (void)
{
    g_autoptr (GFile) volume = g_file_new_build_filename (test_get_tmp_dir (), "volume", NULL);
    g_autoptr (NautilusDirectory) directory = nautilus_directory_get_by_uri (PEREGRINE_COMPUTER_VIEW_URI);
    g_autoptr (NautilusFile) volume_file = NULL;
    ReadyData data = { 0 };

    g_assert_true (g_file_make_directory_with_parents (volume, NULL, NULL));
    data.volume_uri = g_file_get_uri (volume);
    peregrine_computer_directory_add_for_test (volume);
    nautilus_directory_force_reload (directory);

    /* Its info is not there yet: the folder is still loading. */
    g_assert_false (nautilus_directory_are_all_files_seen (directory));
    volume_file = nautilus_file_get (volume);
    g_assert_false (nautilus_directory_contains_file (directory, volume_file));

    nautilus_directory_call_when_ready (directory, NAUTILUS_ATTRIBUTE_INFO, on_ready_check, &data);
    ITER_CONTEXT_WHILE (!data.called);
    g_assert_true (data.all_ready);
    g_assert_true (data.has_volume);
    g_assert_true (nautilus_directory_are_all_files_seen (directory));
    g_assert_true (nautilus_directory_contains_file (directory, volume_file));

    g_free (data.volume_uri);
    test_clear_tmp_dir ();
}

int
main (int   argc,
      char *argv[])
{
    test_isolate_user_dirs ();
    g_test_init (&argc, &argv, NULL);
    nautilus_ensure_extension_points ();
    /* peregrine_init () does this in the application; it needs a display
     * for the rest. */
    g_type_ensure (PEREGRINE_TYPE_COMPUTER_DIRECTORY);

    g_test_add_func ("/peregrine/computer-directory/folder", test_folder);
    g_test_add_func ("/peregrine/computer-directory/items", test_items);
    g_test_add_func ("/peregrine/computer-directory/volume-ready", test_volume_ready);

    return g_test_run ();
}

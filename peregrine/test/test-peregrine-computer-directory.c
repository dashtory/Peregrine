/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-computer-directory"

#include <test-utilities.h>

#include <nautilus-bookmark-list.h>
#include <nautilus-directory.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-scheme.h>

#include "peregrine/peregrine-add-to-sidebar.h"
#include "peregrine/peregrine-computer-directory.h"
#include "peregrine/peregrine-preferences.h"
#include "peregrine/peregrine-sidebar-model.h"
#include "peregrine/peregrine-volume-file.h"

/* A volume and its mount, with only what the computer view asks of them:
 * real volumes cannot be made in a test. */
#define FAKE_TYPE_MOUNT (fake_mount_get_type ())
G_DECLARE_FINAL_TYPE (FakeMount, fake_mount, FAKE, MOUNT, GObject)

struct _FakeMount
{
    GObject parent_instance;
    GFile *root;
};

static void fake_mount_iface_init (GMountIface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (FakeMount, fake_mount, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (G_TYPE_MOUNT, fake_mount_iface_init))

static GFile *
fake_mount_get_root (GMount *mount)
{
    return g_object_ref (FAKE_MOUNT (mount)->root);
}

static void
fake_mount_finalize (GObject *object)
{
    g_clear_object (&FAKE_MOUNT (object)->root);
    G_OBJECT_CLASS (fake_mount_parent_class)->finalize (object);
}

static void
fake_mount_iface_init (GMountIface *iface)
{
    iface->get_root = fake_mount_get_root;
}

static void
fake_mount_class_init (FakeMountClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = fake_mount_finalize;
}

static void
fake_mount_init (FakeMount *self)
{
}

#define FAKE_TYPE_VOLUME (fake_volume_get_type ())
G_DECLARE_FINAL_TYPE (FakeVolume, fake_volume, FAKE, VOLUME, GObject)

struct _FakeVolume
{
    GObject parent_instance;
    /* Where it mounts, and its mount once mounted. */
    GFile *root;
    GMount *mount;
};

static void fake_volume_iface_init (GVolumeIface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (FakeVolume, fake_volume, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (G_TYPE_VOLUME, fake_volume_iface_init))

static char *
fake_volume_get_name (GVolume *volume)
{
    return g_strdup ("Backup");
}

static GIcon *
fake_volume_get_icon (GVolume *volume)
{
    return g_themed_icon_new ("drive-harddisk");
}

static GIcon *
fake_volume_get_symbolic_icon (GVolume *volume)
{
    return g_themed_icon_new ("drive-harddisk-symbolic");
}

static char *
fake_volume_get_uuid (GVolume *volume)
{
    return g_strdup ("fake-uuid");
}

static GDrive *
fake_volume_get_drive (GVolume *volume)
{
    return NULL;
}

static GMount *
fake_volume_get_mount (GVolume *volume)
{
    FakeVolume *self = FAKE_VOLUME (volume);

    return (self->mount != NULL) ? g_object_ref (self->mount) : NULL;
}

static gboolean
fake_volume_can_mount (GVolume *volume)
{
    return TRUE;
}

static void
fake_volume_mount (GVolume             *volume,
                   GMountMountFlags     flags,
                   GMountOperation     *mount_operation,
                   GCancellable        *cancellable,
                   GAsyncReadyCallback  callback,
                   gpointer             user_data)
{
    FakeVolume *self = FAKE_VOLUME (volume);
    g_autoptr (GTask) task = g_task_new (volume, cancellable, callback, user_data);
    FakeMount *mount = g_object_new (FAKE_TYPE_MOUNT, NULL);

    mount->root = g_object_ref (self->root);
    self->mount = G_MOUNT (mount);
    g_task_return_boolean (task, TRUE);
}

static gboolean
fake_volume_mount_finish (GVolume       *volume,
                          GAsyncResult  *result,
                          GError       **error)
{
    return g_task_propagate_boolean (G_TASK (result), error);
}

static void
fake_volume_finalize (GObject *object)
{
    FakeVolume *self = FAKE_VOLUME (object);

    g_clear_object (&self->root);
    g_clear_object (&self->mount);
    G_OBJECT_CLASS (fake_volume_parent_class)->finalize (object);
}

static void
fake_volume_iface_init (GVolumeIface *iface)
{
    iface->get_name = fake_volume_get_name;
    iface->get_icon = fake_volume_get_icon;
    iface->get_symbolic_icon = fake_volume_get_symbolic_icon;
    iface->get_uuid = fake_volume_get_uuid;
    iface->get_drive = fake_volume_get_drive;
    iface->get_mount = fake_volume_get_mount;
    iface->can_mount = fake_volume_can_mount;
    iface->mount_fn = fake_volume_mount;
    iface->mount_finish = fake_volume_mount_finish;
}

static void
fake_volume_class_init (FakeVolumeClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = fake_volume_finalize;
}

static void
fake_volume_init (FakeVolume *self)
{
}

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

typedef struct
{
    gboolean done;
    GFile *location;
    GError *error;
} MountData;

static void
on_mounted (NautilusFile *file,
            GFile        *result_location,
            GError       *error,
            gpointer      user_data)
{
    MountData *data = user_data;

    data->done = TRUE;
    data->location = (result_location != NULL) ? g_object_ref (result_location) : NULL;
    data->error = (error != NULL) ? g_error_copy (error) : NULL;
}

static void
on_called (NautilusDirectory *directory,
           GList             *files,
           gpointer           user_data)
{
    *(gboolean *) user_data = TRUE;
}

/* An unmounted volume is listed under its name, dimmed, and opening it
 * mounts it first: the views mount a file that can mount, then open where
 * it went. Unpinned from the sidebar, "Pin to Sidebar" brings it back. */
static void
test_unmounted_volume (void)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (GFile) root = g_file_new_build_filename (test_get_tmp_dir (), "backup", NULL);
    g_autoptr (FakeVolume) volume = g_object_new (FAKE_TYPE_VOLUME, NULL);
    g_autoptr (NautilusDirectory) directory = nautilus_directory_get_by_uri (PEREGRINE_COMPUTER_VIEW_URI);
    g_autoptr (NautilusBookmarkList) bookmarks = nautilus_bookmark_list_new ();
    g_autolist (NautilusFile) files = NULL;
    g_autoptr (GList) selection = NULL;
    NautilusFile *file = NULL;
    g_auto (GStrv) hidden = NULL;
    MountData data = { 0 };
    gboolean called = FALSE;

    g_assert_true (g_file_make_directory_with_parents (root, NULL, NULL));
    volume->root = g_object_ref (root);
    peregrine_computer_directory_add_volume_for_test (G_VOLUME (volume));
    nautilus_directory_force_reload (directory);
    nautilus_directory_call_when_ready (directory, NAUTILUS_ATTRIBUTE_INFO, on_called, &called);
    ITER_CONTEXT_WHILE (!called);

    files = nautilus_directory_get_file_list (directory);
    for (GList *l = files; l != NULL; l = l->next)
    {
        if (peregrine_is_unmounted_volume (l->data))
        {
            g_assert_null (file);
            file = l->data;
        }
    }
    g_assert_nonnull (file);
    g_assert_cmpstr (nautilus_file_get_display_name (file), ==, "Backup");
    g_assert_cmpint (nautilus_file_get_file_type (file), ==, G_FILE_TYPE_MOUNTABLE);
    g_assert_true (nautilus_file_can_mount (file));
    g_assert_false (nautilus_file_is_directory (file));
    g_assert_true (nautilus_directory_contains_file (directory, file));

    /* External by upstream's rule: on in Settings, so in the sidebar once
     * mounted, unless unpinned. */
    selection = g_list_prepend (NULL, file);
    g_assert_false (peregrine_add_to_sidebar_possible (bookmarks, selection));
    peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, "volume:fake-uuid", TRUE);
    g_assert_true (peregrine_add_to_sidebar_possible (bookmarks, selection));
    peregrine_add_to_sidebar (bookmarks, selection);
    hidden = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_assert_false (g_strv_contains ((const char * const *) hidden, "volume:fake-uuid"));
    g_assert_null (nautilus_bookmark_list_get_all (bookmarks));

    nautilus_file_mount (file, NULL, NULL, on_mounted, &data);
    ITER_CONTEXT_WHILE (!data.done);
    g_assert_no_error (data.error);
    g_assert_true (g_file_equal (data.location, root));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_clear_object (&data.location);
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
    g_test_add_func ("/peregrine/computer-directory/unmounted-volume", test_unmounted_volume);

    return g_test_run ();
}

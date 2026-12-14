/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The sidebar's Other Drives section: drives that Locations leaves out,
 * mounted or not. Its own test program, as the fake volume it registers
 * stays for the rest of the process.
 */

#define G_LOG_DOMAIN "test-peregrine-sidebar-other-drives"

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-global-preferences.h>
#include <nautilus-file-utilities.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-preferences.h"
#include "peregrine/peregrine-sidebar.h"
#include "peregrine/peregrine-sidebar-model.h"

#define VOLUME_ID "volume:fake-uuid"

/* A volume and its mount, with only what the sidebar asks of them: real
 * volumes cannot be made in a test. With no class identifier, upstream's
 * is_external_volume () counts it external. */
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

static char *
fake_mount_get_name (GMount *mount)
{
    return g_strdup ("Backup");
}

static gboolean
fake_mount_can_unmount (GMount *mount)
{
    return FALSE;
}

static gboolean
fake_mount_can_eject (GMount *mount)
{
    return FALSE;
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
    iface->get_name = fake_mount_get_name;
    iface->can_unmount = fake_mount_can_unmount;
    iface->can_eject = fake_mount_can_eject;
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

static gboolean
fake_volume_can_eject (GVolume *volume)
{
    return FALSE;
}

/* Mounts at once and says so, as the volume monitor's "volume-changed"
 * would. */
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
    g_signal_emit_by_name (volume, "changed");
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
    iface->can_eject = fake_volume_can_eject;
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

/* The one fake volume of the process, unmounted at the start of each test. */
static FakeVolume *volume;

typedef struct
{
    GtkWindow *window;
    NautilusBookmarkList *bookmarks;
    PeregrineSidebar *sidebar;
    GtkListBox *list_box;
} Fixture;

static GtkListBoxRow *
find_row (Fixture    *fixture,
          const char *id)
{
    GtkListBoxRow *row;

    for (int i = 0; (row = gtk_list_box_get_row_at_index (fixture->list_box, i)) != NULL; i++)
    {
        PeregrineSidebarItem *item = g_object_get_data (G_OBJECT (row), "peregrine-sidebar-item");

        if (g_str_equal (peregrine_sidebar_item_get_id (item), id))
        {
            return row;
        }
    }

    return NULL;
}

static gboolean
has_row (Fixture    *fixture,
         const char *id)
{
    return find_row (fixture, id) != NULL;
}

/* The section of the row @id, or -1 without one. */
static int
get_row_section (Fixture    *fixture,
                 const char *id)
{
    GtkListBoxRow *row = find_row (fixture, id);

    if (row == NULL)
    {
        return -1;
    }

    return peregrine_sidebar_item_get_section (g_object_get_data (G_OBJECT (row),
                                                                  "peregrine-sidebar-item"));
}

static int
get_row_index (Fixture    *fixture,
               const char *id)
{
    GtkListBoxRow *row = find_row (fixture, id);

    g_assert_nonnull (row);

    return gtk_list_box_row_get_index (row);
}

static gboolean
menu_has_action (GMenuModel *menu,
                 const char *action)
{
    g_autofree char *detailed = g_strconcat ("peregrine-sidebar.", action, NULL);

    for (int i = 0; i < g_menu_model_get_n_items (menu); i++)
    {
        g_autofree char *name = NULL;
        g_autoptr (GMenuModel) section = g_menu_model_get_item_link (menu, i, G_MENU_LINK_SECTION);

        if (section != NULL && menu_has_action (section, action))
        {
            return TRUE;
        }
        if (g_menu_model_get_item_attribute (menu, i, G_MENU_ATTRIBUTE_ACTION, "s", &name) &&
            g_str_equal (name, detailed))
        {
            return TRUE;
        }
    }

    return FALSE;
}

static gboolean
item_menu_has (Fixture    *fixture,
               const char *action)
{
    g_autoptr (GMenuModel) menu = peregrine_sidebar_get_item_menu (fixture->sidebar, VOLUME_ID);

    g_assert_nonnull (menu);

    return menu_has_action (menu, action);
}

static void
activate_item_action (Fixture    *fixture,
                      const char *action)
{
    g_autofree char *name = g_strconcat ("peregrine-sidebar.", action, NULL);

    g_assert_true (gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), name, "s", VOLUME_ID));
}

static void
expand_other_drives (void)
{
    peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS,
                                       "other-drives", FALSE);
}

static void
fixture_set_up (Fixture       *fixture,
                gconstpointer  user_data)
{
    g_autoptr (PeregrineSidebarModel) model = NULL;

    g_clear_object (&volume->mount);

    fixture->bookmarks = nautilus_bookmark_list_new ();
    model = peregrine_sidebar_model_new (fixture->bookmarks);
    fixture->sidebar = PEREGRINE_SIDEBAR (peregrine_sidebar_new (model));
    fixture->list_box = peregrine_sidebar_get_list_box (fixture->sidebar);

    fixture->window = GTK_WINDOW (gtk_window_new ());
    gtk_window_set_default_size (fixture->window, 240, 600);
    gtk_window_set_child (fixture->window, GTK_WIDGET (fixture->sidebar));
    gtk_window_present (fixture->window);

    ITER_CONTEXT_WHILE (!has_row (fixture, "network"));
}

static void
fixture_tear_down (Fixture       *fixture,
                   gconstpointer  user_data)
{
    GSettings *settings = peregrine_preferences_get ();

    gtk_window_destroy (fixture->window);
    g_object_unref (fixture->bookmarks);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
}

/* An unmounted volume: under the Other Drives header, after Locations,
 * dimmed, collapsed at first; none of it in Locations. */
static void
test_unmounted (Fixture       *fixture,
                gconstpointer  user_data)
{
    GtkListBoxRow *row;

    g_assert_true (has_row (fixture, "header:other-drives"));
    g_assert_cmpint (get_row_index (fixture, "header:other-drives"), >, get_row_index (fixture, "network"));
    /* Collapsed by default. */
    g_assert_false (has_row (fixture, VOLUME_ID));

    expand_other_drives ();
    ITER_CONTEXT_WHILE (!has_row (fixture, VOLUME_ID));
    g_assert_cmpint (get_row_section (fixture, VOLUME_ID), ==, PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES);
    g_assert_cmpint (get_row_index (fixture, VOLUME_ID), >, get_row_index (fixture, "header:other-drives"));
    row = find_row (fixture, VOLUME_ID);
    g_assert_true (gtk_widget_has_css_class (GTK_WIDGET (row), "peregrine-sidebar-unmounted"));
}

/* Opening mounts the volume, which moves to Locations; removed, it comes
 * back to Other Drives, and Pin to Sidebar takes it to Locations again. */
static void
test_moves (Fixture       *fixture,
            gconstpointer  user_data)
{
    expand_other_drives ();
    ITER_CONTEXT_WHILE (!has_row (fixture, VOLUME_ID));
    g_assert_true (item_menu_has (fixture, "mount"));
    g_assert_false (item_menu_has (fixture, "remove"));
    /* Not removed: it shows in Locations once mounted, nothing to add. */
    g_assert_false (item_menu_has (fixture, "add"));

    g_signal_emit_by_name (fixture->list_box, "row-activated", find_row (fixture, VOLUME_ID));
    ITER_CONTEXT_WHILE (get_row_section (fixture, VOLUME_ID) != PEREGRINE_SIDEBAR_SECTION_LOCATIONS);
    g_assert_nonnull (volume->mount);
    g_assert_cmpint (get_row_index (fixture, VOLUME_ID), <, get_row_index (fixture, "network"));
    g_assert_false (gtk_widget_has_css_class (GTK_WIDGET (find_row (fixture, VOLUME_ID)), "peregrine-sidebar-unmounted"));
    /* Its only drive: no section left. */
    g_assert_false (has_row (fixture, "header:other-drives"));
    g_assert_true (item_menu_has (fixture, "remove"));

    activate_item_action (fixture, "remove");
    ITER_CONTEXT_WHILE (get_row_section (fixture, VOLUME_ID) != PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES);
    g_assert_true (has_row (fixture, "header:other-drives"));
    g_assert_false (gtk_widget_has_css_class (GTK_WIDGET (find_row (fixture, VOLUME_ID)), "peregrine-sidebar-unmounted"));
    g_assert_false (item_menu_has (fixture, "remove"));
    g_assert_true (item_menu_has (fixture, "add"));

    activate_item_action (fixture, "add");
    ITER_CONTEXT_WHILE (get_row_section (fixture, VOLUME_ID) != PEREGRINE_SIDEBAR_SECTION_LOCATIONS);
    g_assert_false (has_row (fixture, "header:other-drives"));
}

/* A kind turned off sends its mounted drives to Other Drives; only the
 * kind's checkbox brings them back, so there is no Pin to Sidebar. */
static void
test_kind_off (Fixture       *fixture,
               gconstpointer  user_data)
{
    const char *kinds[] = { "external", NULL };

    expand_other_drives ();
    ITER_CONTEXT_WHILE (!has_row (fixture, VOLUME_ID));
    g_signal_emit_by_name (fixture->list_box, "row-activated", find_row (fixture, VOLUME_ID));
    ITER_CONTEXT_WHILE (get_row_section (fixture, VOLUME_ID) != PEREGRINE_SIDEBAR_SECTION_LOCATIONS);

    g_settings_set_strv (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS, kinds);
    ITER_CONTEXT_WHILE (get_row_section (fixture, VOLUME_ID) != PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES);
    g_assert_false (item_menu_has (fixture, "add"));
    g_assert_false (item_menu_has (fixture, "remove"));
}

/* Turned off in Settings: neither the header nor its rows. */
static void
test_turned_off (Fixture       *fixture,
                 gconstpointer  user_data)
{
    GSettings *settings = peregrine_preferences_get ();

    expand_other_drives ();
    ITER_CONTEXT_WHILE (!has_row (fixture, VOLUME_ID));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES, FALSE);
    ITER_CONTEXT_WHILE (has_row (fixture, VOLUME_ID));
    g_assert_false (has_row (fixture, "header:other-drives"));
    g_assert_true (has_row (fixture, "network"));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES, TRUE);
    ITER_CONTEXT_WHILE (!has_row (fixture, VOLUME_ID));
    g_assert_true (has_row (fixture, "header:other-drives"));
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
        g_message ("sidebar tests don't work inside a sandbox.");

        return 77;
    }

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    adw_init ();
    peregrine_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    volume = g_object_new (FAKE_TYPE_VOLUME, NULL);
    volume->root = g_file_new_for_path (g_get_tmp_dir ());
    peregrine_sidebar_model_add_volume_for_test (G_VOLUME (volume));

    g_test_add ("/peregrine/sidebar-other-drives/unmounted", Fixture, NULL,
                fixture_set_up, test_unmounted, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-other-drives/moves", Fixture, NULL,
                fixture_set_up, test_moves, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-other-drives/kind-off", Fixture, NULL,
                fixture_set_up, test_kind_off, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-other-drives/turned-off", Fixture, NULL,
                fixture_set_up, test_turned_off, fixture_tear_down);

    return g_test_run ();
}

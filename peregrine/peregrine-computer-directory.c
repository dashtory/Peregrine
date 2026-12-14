/*
 * SPDX-FileCopyrightText: 2024 António Fernandes <antoniof@gnome.org>
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-computer-directory.h"

#include <gio/gio.h>
#include <glib/gi18n.h>
#include <string.h>

#include "nautilus-directory-private.h"
#include "nautilus-file-private.h"
#include "nautilus-file-utilities.h"
#include "nautilus-internal-place-file.h"
#include "nautilus-scheme.h"

#include "peregrine-sidebar-model.h"
#include "peregrine-volume-file.h"

/* Files that live elsewhere (the system disk, mount roots, cloud folders,
 * Network), as upstream's starred directory lists starred files, and
 * unmounted volumes, which are its own. */
struct _PeregrineComputerDirectory
{
    NautilusDirectory parent_instance;

    GList *files;
    /* Mount roots whose info is still loading: a view that got one before
     * would take it for a file, and the tree gives it no expander. */
    GList *pending;
    GList *callbacks;
    GList *monitor_list;

    gboolean loaded;
    /* The sidebar's items, which follow the drives and the cloud accounts:
     * the view lists the same ones, pinned or not. */
    PeregrineSidebarModel *places;
    guint refresh_id;
};

typedef struct
{
    NautilusAttributes attributes;
    gconstpointer client;
} ComputerMonitor;

typedef struct
{
    NautilusDirectoryCallback callback;
    gpointer callback_data;
} ComputerCallback;

static GList *test_locations;
static GList *test_volumes;

G_DEFINE_FINAL_TYPE_WITH_CODE (PeregrineComputerDirectory, peregrine_computer_directory,
                               NAUTILUS_TYPE_DIRECTORY,
                               nautilus_ensure_extension_points ();
                               g_io_extension_point_implement (NAUTILUS_DIRECTORY_PROVIDER_EXTENSION_POINT_NAME,
                                                               g_define_type_id,
                                                               PEREGRINE_COMPUTER_DIRECTORY_PROVIDER_NAME,
                                                               0));

/**
 * peregrine_computer_get_name:
 *
 * Returns: the name the computer goes by in the sidebar and as its view's
 *   title: the host name. The pretty name needs hostname1 on the system bus,
 *   which the flatpak cannot reach.
 */
const char *
peregrine_computer_get_name (void)
{
    return g_get_host_name ();
}

/* A file of this folder's own that leads elsewhere, as upstream's network
 * view makes its recent servers: the system disk and Network, whose own
 * files are named "/" and cannot be opened from a plain view. */
static NautilusFile *
place_file_new (const char *name,
                const char *display_name,
                const char *icon_name,
                const char *symbolic_icon_name,
                const char *target_uri)
{
    g_autofree char *uri = g_strconcat (PEREGRINE_COMPUTER_VIEW_URI, name, NULL);
    g_autoptr (GFileInfo) info = g_file_info_new ();
    g_autoptr (GIcon) icon = g_themed_icon_new (icon_name);
    g_autoptr (GIcon) symbolic_icon = g_themed_icon_new (symbolic_icon_name);
    NautilusFile *file = nautilus_file_get_by_uri (uri);

    g_file_info_set_name (info, name);
    g_file_info_set_display_name (info, display_name);
    g_file_info_set_icon (info, icon);
    g_file_info_set_symbolic_icon (info, symbolic_icon);
    g_file_info_set_content_type (info, "inode/directory");
    g_file_info_set_file_type (info, G_FILE_TYPE_SHORTCUT);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_STANDARD_IS_VIRTUAL, TRUE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE, FALSE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME, FALSE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE, FALSE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH, FALSE);
    g_file_info_set_attribute_string (info, G_FILE_ATTRIBUTE_STANDARD_TARGET_URI, target_uri);
    nautilus_file_update_info (file, info);

    return file;
}

/* NAME from the host's os-release, which a flatpak finds under /run/host;
 * its own /etc/os-release names the runtime ("GNOME"). */
static char *
get_host_os_name (void)
{
    g_autofree char *contents = NULL;
    g_auto (GStrv) lines = NULL;

    if (!g_file_get_contents ("/run/host/os-release", &contents, NULL, NULL))
    {
        return NULL;
    }

    lines = g_strsplit (contents, "\n", -1);
    for (guint i = 0; lines[i] != NULL; i++)
    {
        if (g_str_has_prefix (lines[i], "NAME="))
        {
            const char *value = lines[i] + strlen ("NAME=");
            char *unquoted = g_shell_unquote (value, NULL);

            return (unquoted != NULL) ? unquoted : g_strdup (value);
        }
    }

    return NULL;
}

/**
 * peregrine_computer_get_system_name:
 *
 * Returns: (transfer full): the name of the disk the system runs from: the
 *   operating system's, as the path bar names "/", or upstream's
 *   "Operating System".
 */
char *
peregrine_computer_get_system_name (void)
{
    char *name = get_host_os_name ();

    if (name == NULL)
    {
        name = g_get_os_info (G_OS_INFO_KEY_NAME);
    }

    return (name != NULL) ? name : g_strdup (_("Operating System"));
}

static NautilusFile *
system_file_new (void)
{
    g_autofree char *name = peregrine_computer_get_system_name ();

    return place_file_new ("system", name,
                           "drive-harddisk", "drive-harddisk-system-symbolic",
                           "file:///");
}

static NautilusFile *
network_file_new (void)
{
    return place_file_new ("network", _("Network"),
                           "network-workgroup", "network-computer-symbolic",
                           SCHEME_NETWORK_VIEW ":///");
}

/* A mounted drive or an account by its folder, an unmounted volume by a
 * file that mounts it. Two mounts can share a location (a bind mount): it
 * is listed once. */
static GList *
prepend_place (PeregrineComputerDirectory *self,
               GList                      *files,
               PeregrineSidebarItem       *item)
{
    GFile *location = peregrine_sidebar_item_get_location (item);
    NautilusFile *file;

    if (location != NULL)
    {
        file = nautilus_file_get (location);
    }
    else if (peregrine_sidebar_item_get_volume (item) != NULL)
    {
        file = peregrine_volume_file_get (NAUTILUS_DIRECTORY (self), item);
    }
    else
    {
        return files;
    }

    if (g_list_find (files, file) != NULL)
    {
        nautilus_file_unref (file);
        return files;
    }

    return g_list_prepend (files, file);
}

/* The system disk, every drive in the sidebar's order (mounted or not,
 * removed from the sidebar or not), the cloud accounts, then Network. */
static GList *
list_files (PeregrineComputerDirectory *self)
{
    GListModel *items = peregrine_sidebar_model_get_items (self->places);
    GList *files = NULL;

    files = g_list_prepend (files, system_file_new ());
    for (guint i = 0; i < g_list_model_get_n_items (items); i++)
    {
        g_autoptr (PeregrineSidebarItem) item = g_list_model_get_item (items, i);
        PeregrineSidebarItemKind kind = peregrine_sidebar_item_get_kind (item);

        if (kind == PEREGRINE_SIDEBAR_ITEM_DRIVE || kind == PEREGRINE_SIDEBAR_ITEM_CLOUD)
        {
            files = prepend_place (self, files, item);
        }
    }
    for (GList *l = test_volumes; l != NULL; l = l->next)
    {
        g_autoptr (PeregrineSidebarItem) item = peregrine_sidebar_item_new_for_volume (l->data);

        files = prepend_place (self, files, item);
    }
    for (GList *l = test_locations; l != NULL; l = l->next)
    {
        files = g_list_prepend (files, nautilus_file_get (l->data));
    }
    files = g_list_prepend (files, network_file_new ());

    return g_list_reverse (files);
}

static void
file_changed (NautilusFile               *file,
              PeregrineComputerDirectory *self)
{
    nautilus_directory_emit_files_changed (NAUTILUS_DIRECTORY (self),
                                           &(NautilusFileList) { .data = file });
}

static void
watch_file (PeregrineComputerDirectory *self,
            NautilusFile               *file)
{
    g_signal_connect (file, "changed", G_CALLBACK (file_changed), self);
    for (GList *m = self->monitor_list; m != NULL; m = m->next)
    {
        ComputerMonitor *monitor = m->data;

        nautilus_file_monitor_add (file, monitor, monitor->attributes);
    }
}

static void
unwatch_file (PeregrineComputerDirectory *self,
              NautilusFile               *file)
{
    g_signal_handlers_disconnect_by_func (file, file_changed, self);
    for (GList *m = self->monitor_list; m != NULL; m = m->next)
    {
        nautilus_file_monitor_remove (file, m->data);
    }
}

/* Every file is listed and every callback answered: the folder is loaded. */
static void
finish_loading (PeregrineComputerDirectory *self)
{
    GList *callbacks = g_steal_pointer (&self->callbacks);

    callbacks = g_list_reverse (callbacks);
    for (GList *l = callbacks; l != NULL; l = l->next)
    {
        ComputerCallback *callback = l->data;
        g_autolist (NautilusFile) files = nautilus_file_list_copy (self->files);

        callback->callback (NAUTILUS_DIRECTORY (self), files, callback->callback_data);
    }
    g_list_free_full (callbacks, g_free);

    nautilus_directory_emit_done_loading (NAUTILUS_DIRECTORY (self));
}

static void
add_file (PeregrineComputerDirectory *self,
          NautilusFile               *file)
{
    watch_file (self, file);
    self->files = g_list_prepend (self->files, nautilus_file_ref (file));
}

static void
on_file_ready (NautilusFile *file,
               gpointer      user_data)
{
    PeregrineComputerDirectory *self = user_data;
    GList *link = g_list_find (self->pending, file);

    g_return_if_fail (link != NULL);

    self->pending = g_list_delete_link (self->pending, link);
    add_file (self, file);
    nautilus_directory_emit_files_added (NAUTILUS_DIRECTORY (self),
                                         &(NautilusFileList) { .data = file });
    nautilus_file_unref (file);

    if (self->pending == NULL)
    {
        finish_loading (self);
    }
}

/* Brings the list in line with the mounts and tells the views: new files as
 * added once their info is there, files that left as changed (contains_file
 * no longer holds for them, so views drop them), as the starred directory
 * does. */
static void
refresh (PeregrineComputerDirectory *self)
{
    g_autolist (NautilusFile) files = list_files (self);
    g_autolist (NautilusFile) added = NULL;
    g_autolist (NautilusFile) removed = NULL;
    g_autoptr (GList) newly_pending = NULL;
    gboolean was_loading = self->pending != NULL;

    self->loaded = TRUE;

    for (GList *l = self->files, *next; l != NULL; l = next)
    {
        next = l->next;
        if (g_list_find (files, l->data) == NULL)
        {
            unwatch_file (self, l->data);
            removed = g_list_prepend (removed, l->data);
            self->files = g_list_delete_link (self->files, l);
        }
    }
    for (GList *l = self->pending, *next; l != NULL; l = next)
    {
        next = l->next;
        if (g_list_find (files, l->data) == NULL)
        {
            nautilus_file_cancel_call_when_ready (l->data, on_file_ready, self);
            nautilus_file_unref (l->data);
            self->pending = g_list_delete_link (self->pending, l);
        }
    }

    for (GList *l = files; l != NULL; l = l->next)
    {
        NautilusFile *file = l->data;

        if (g_list_find (self->files, file) != NULL || g_list_find (self->pending, file) != NULL)
        {
            continue;
        }

        if (nautilus_file_check_if_ready (file, NAUTILUS_ATTRIBUTE_INFO))
        {
            add_file (self, file);
            added = g_list_prepend (added, nautilus_file_ref (file));
        }
        else
        {
            self->pending = g_list_prepend (self->pending, nautilus_file_ref (file));
            newly_pending = g_list_prepend (newly_pending, file);
        }
    }

    if (added != NULL)
    {
        nautilus_directory_emit_files_added (NAUTILUS_DIRECTORY (self), added);
    }
    if (removed != NULL)
    {
        nautilus_directory_emit_files_changed (NAUTILUS_DIRECTORY (self), removed);
    }

    if (self->pending == NULL)
    {
        if (was_loading || self->callbacks != NULL)
        {
            finish_loading (self);
        }
        return;
    }

    /* Last, as the callback may come at once. @files keeps them alive. */
    for (GList *l = newly_pending; l != NULL; l = l->next)
    {
        nautilus_file_call_when_ready (l->data, NAUTILUS_ATTRIBUTE_INFO, on_file_ready, self);
    }
}

/* The list is made on first use, not at construction: its own files look
 * this folder up, and it is not registered until constructed. */
static void
ensure_loaded (PeregrineComputerDirectory *self)
{
    if (!self->loaded)
    {
        refresh (self);
    }
}

static gboolean
refresh_idle (gpointer user_data)
{
    PeregrineComputerDirectory *self = user_data;

    self->refresh_id = 0;
    refresh (self);

    return G_SOURCE_REMOVE;
}

/* A drive brings volumes and mounts in a burst: refresh once afterwards. */
static void
queue_refresh (PeregrineComputerDirectory *self)
{
    if (self->refresh_id == 0)
    {
        self->refresh_id = g_idle_add (refresh_idle, self);
    }
}

static NautilusFile *
real_new_as_file (NautilusDirectory *directory)
{
    NautilusFile *file = g_object_new (NAUTILUS_TYPE_INTERNAL_PLACE_FILE, "directory", directory, NULL);

    /* The title, the tab and the path bar take the folder's name from here. */
    nautilus_file_set_display_name (file, peregrine_computer_get_name (), NULL, TRUE);
    /* Nothing can be made here. A folder that is read-only as a whole puts
     * no read-only emblem on its items (nautilus_file_get_emblem_icons). */
    file->details->can_write = FALSE;

    return file;
}

static gboolean
real_handles_location (GFile *location)
{
    return g_file_has_uri_scheme (location, PEREGRINE_SCHEME_COMPUTER_VIEW);
}

static gboolean
real_contains_file (NautilusDirectory *directory,
                    NautilusFile      *file)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (directory);

    ensure_loaded (self);

    return g_list_find (self->files, file) != NULL;
}

static gboolean
real_is_editable (NautilusDirectory *directory)
{
    return FALSE;
}

static gboolean
real_are_all_files_seen (NautilusDirectory *directory)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (directory);

    ensure_loaded (self);

    return self->pending == NULL;
}

static gboolean
real_is_not_empty (NautilusDirectory *directory)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (directory);

    ensure_loaded (self);

    return self->files != NULL;
}

static GList *
real_get_file_list (NautilusDirectory *directory)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (directory);

    ensure_loaded (self);

    return nautilus_file_list_copy (self->files);
}

static void
real_call_when_ready (NautilusDirectory         *directory,
                      NautilusAttributes         attributes,
                      NautilusDirectoryCallback  callback,
                      gpointer                   callback_data)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (directory);
    ComputerCallback *pending;

    ensure_loaded (self);
    if (self->pending == NULL)
    {
        g_autolist (NautilusFile) files = nautilus_file_list_copy (self->files);

        callback (directory, files, callback_data);
        return;
    }

    pending = g_new0 (ComputerCallback, 1);
    pending->callback = callback;
    pending->callback_data = callback_data;
    self->callbacks = g_list_prepend (self->callbacks, pending);
}

static void
real_cancel_callback (NautilusDirectory         *directory,
                      NautilusDirectoryCallback  callback,
                      gpointer                   callback_data)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (directory);

    for (GList *l = self->callbacks; l != NULL; l = l->next)
    {
        ComputerCallback *pending = l->data;

        if (pending->callback == callback && pending->callback_data == callback_data)
        {
            g_free (pending);
            self->callbacks = g_list_delete_link (self->callbacks, l);
            return;
        }
    }
}

static void
real_file_monitor_add (NautilusDirectory         *directory,
                       gconstpointer              client,
                       gboolean                   monitor_hidden_files,
                       NautilusAttributes         attributes,
                       NautilusDirectoryCallback  callback,
                       gpointer                   callback_data)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (directory);
    ComputerMonitor *monitor = g_new0 (ComputerMonitor, 1);

    ensure_loaded (self);
    monitor->attributes = attributes;
    monitor->client = client;
    self->monitor_list = g_list_prepend (self->monitor_list, monitor);

    for (GList *l = self->files; l != NULL; l = l->next)
    {
        nautilus_file_monitor_add (l->data, monitor, attributes);
    }

    if (callback != NULL)
    {
        callback (directory, self->files, callback_data);
    }
}

static void
monitor_destroy (PeregrineComputerDirectory *self,
                 ComputerMonitor            *monitor)
{
    for (GList *l = self->files; l != NULL; l = l->next)
    {
        nautilus_file_monitor_remove (l->data, monitor);
    }
    g_free (monitor);
}

static void
real_file_monitor_remove (NautilusDirectory *directory,
                          gconstpointer      client)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (directory);

    for (GList *l = self->monitor_list; l != NULL; l = l->next)
    {
        ComputerMonitor *monitor = l->data;

        if (monitor->client == client)
        {
            self->monitor_list = g_list_delete_link (self->monitor_list, l);
            monitor_destroy (self, monitor);
            return;
        }
    }
}

static void
real_force_reload (NautilusDirectory *directory)
{
    refresh (PEREGRINE_COMPUTER_DIRECTORY (directory));
}

static void
peregrine_computer_directory_dispose (GObject *object)
{
    PeregrineComputerDirectory *self = PEREGRINE_COMPUTER_DIRECTORY (object);

    g_clear_handle_id (&self->refresh_id, g_source_remove);
    if (self->places != NULL)
    {
        g_signal_handlers_disconnect_by_data (peregrine_sidebar_model_get_items (self->places), self);
        g_clear_object (&self->places);
    }

    for (GList *l = self->monitor_list; l != NULL; l = l->next)
    {
        monitor_destroy (self, l->data);
    }
    g_clear_pointer (&self->monitor_list, g_list_free);

    for (GList *l = self->files; l != NULL; l = l->next)
    {
        g_signal_handlers_disconnect_by_func (l->data, file_changed, self);
    }
    g_clear_list (&self->files, g_object_unref);
    for (GList *l = self->pending; l != NULL; l = l->next)
    {
        nautilus_file_cancel_call_when_ready (l->data, on_file_ready, self);
    }
    g_clear_list (&self->pending, g_object_unref);
    g_clear_list (&self->callbacks, g_free);

    G_OBJECT_CLASS (peregrine_computer_directory_parent_class)->dispose (object);
}

static void
peregrine_computer_directory_class_init (PeregrineComputerDirectoryClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    NautilusDirectoryClass *directory_class = NAUTILUS_DIRECTORY_CLASS (klass);

    object_class->dispose = peregrine_computer_directory_dispose;

    directory_class->new_as_file = real_new_as_file;
    directory_class->handles_location = real_handles_location;
    directory_class->contains_file = real_contains_file;
    directory_class->is_editable = real_is_editable;
    directory_class->are_all_files_seen = real_are_all_files_seen;
    directory_class->is_not_empty = real_is_not_empty;
    directory_class->get_file_list = real_get_file_list;
    directory_class->call_when_ready = real_call_when_ready;
    directory_class->cancel_callback = real_cancel_callback;
    directory_class->file_monitor_add = real_file_monitor_add;
    directory_class->file_monitor_remove = real_file_monitor_remove;
    directory_class->force_reload = real_force_reload;
}

static void
peregrine_computer_directory_init (PeregrineComputerDirectory *self)
{
    self->places = peregrine_sidebar_model_new (NULL);
    g_signal_connect_swapped (peregrine_sidebar_model_get_items (self->places), "items-changed",
                              G_CALLBACK (queue_refresh), self);
}

/**
 * peregrine_computer_directory_add_for_test:
 * @location: a folder to list as if it were a mounted volume
 *
 * Mounts cannot be made in tests. Takes effect at the next refresh, or when
 * the folder is first looked at.
 */
void
peregrine_computer_directory_add_for_test (GFile *location)
{
    test_locations = g_list_append (test_locations, g_object_ref (location));
}

/**
 * peregrine_computer_directory_add_volume_for_test:
 * @volume: a volume to list as if the volume monitor had it
 *
 * Takes effect at the next refresh, or when the folder is first looked at.
 */
void
peregrine_computer_directory_add_volume_for_test (GVolume *volume)
{
    test_volumes = g_list_append (test_volumes, g_object_ref (volume));
}

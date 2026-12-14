/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-sidebar-model.h"

#include <glib/gi18n.h>
#include <gtk/gtk.h>
#ifdef HAVE_CLOUDPROVIDERS
#include <cloudproviders.h>
#endif

#include "nautilus-bookmark.h"
#include "nautilus-file-utilities.h"
#include "nautilus-scheme.h"
#include "nautilus-trash-monitor.h"

#include "peregrine.h"
#include "peregrine-computer-directory.h"
#include "peregrine-preferences.h"

#define BOOKMARK_ID_PREFIX "bookmark:"

/* Volumes that tests list as if the volume monitor had them. */
static GList *test_volumes;

/* Item */

struct _PeregrineSidebarItem
{
    GObject parent_instance;

    PeregrineSidebarSection section;
    PeregrineSidebarItemKind kind;
    PeregrineSidebarDriveKind drive_kind;
    char *id;
    char *label;
    GIcon *icon;
    GFile *location;
    GVolume *volume;
    GMount *mount;
    GIcon *end_icon;
    GObject *cloud_account;
};

G_DEFINE_FINAL_TYPE (PeregrineSidebarItem, peregrine_sidebar_item, G_TYPE_OBJECT)

static void
peregrine_sidebar_item_finalize (GObject *object)
{
    PeregrineSidebarItem *self = PEREGRINE_SIDEBAR_ITEM (object);

    g_free (self->id);
    g_free (self->label);
    g_clear_object (&self->icon);
    g_clear_object (&self->location);
    g_clear_object (&self->volume);
    g_clear_object (&self->mount);
    g_clear_object (&self->end_icon);
    g_clear_object (&self->cloud_account);

    G_OBJECT_CLASS (peregrine_sidebar_item_parent_class)->finalize (object);
}

static void
peregrine_sidebar_item_class_init (PeregrineSidebarItemClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = peregrine_sidebar_item_finalize;
}

static void
peregrine_sidebar_item_init (PeregrineSidebarItem *self)
{
}

static PeregrineSidebarItem *
item_new (PeregrineSidebarSection   section,
          PeregrineSidebarItemKind  kind,
          const char               *id,
          const char               *label,
          GIcon                    *icon,
          GFile                    *location)
{
    PeregrineSidebarItem *self = g_object_new (PEREGRINE_TYPE_SIDEBAR_ITEM, NULL);

    self->section = section;
    self->kind = kind;
    self->id = g_strdup (id);
    self->label = g_strdup (label);
    self->icon = (icon != NULL) ? g_object_ref (icon) : NULL;
    self->location = (location != NULL) ? g_object_ref (location) : NULL;

    return self;
}

static PeregrineSidebarItem *
place_new (PeregrineSidebarSection  section,
           const char              *id,
           const char              *label,
           const char              *icon_name,
           const char              *uri)
{
    g_autoptr (GIcon) icon = g_themed_icon_new_with_default_fallbacks (icon_name);
    g_autoptr (GFile) location = g_file_new_for_uri (uri);

    return item_new (section, PEREGRINE_SIDEBAR_ITEM_PLACE, id, label, icon, location);
}

PeregrineSidebarSection
peregrine_sidebar_item_get_section (PeregrineSidebarItem *self)
{
    return self->section;
}

PeregrineSidebarItemKind
peregrine_sidebar_item_get_kind (PeregrineSidebarItem *self)
{
    return self->kind;
}

PeregrineSidebarDriveKind
peregrine_sidebar_item_get_drive_kind (PeregrineSidebarItem *self)
{
    return self->drive_kind;
}

/**
 * peregrine_sidebar_item_get_id:
 *
 * Returns: a name for the item that stays the same across rebuilds and
 * sessions, as stored in `sidebar-hidden-items`.
 */
const char *
peregrine_sidebar_item_get_id (PeregrineSidebarItem *self)
{
    return self->id;
}

const char *
peregrine_sidebar_item_get_label (PeregrineSidebarItem *self)
{
    return self->label;
}

GIcon *
peregrine_sidebar_item_get_icon (PeregrineSidebarItem *self)
{
    return self->icon;
}

/**
 * peregrine_sidebar_item_get_location:
 *
 * Returns: (nullable): where the item leads; NULL for a header and for a
 * volume that is not mounted yet.
 */
GFile *
peregrine_sidebar_item_get_location (PeregrineSidebarItem *self)
{
    return self->location;
}

GVolume *
peregrine_sidebar_item_get_volume (PeregrineSidebarItem *self)
{
    return self->volume;
}

/**
 * peregrine_sidebar_item_get_mount:
 *
 * Returns: (nullable): the drive's mount when the item was built; the model
 * rebuilds when mounts change.
 */
GMount *
peregrine_sidebar_item_get_mount (PeregrineSidebarItem *self)
{
    return self->mount;
}

/**
 * peregrine_sidebar_item_get_end_icon:
 *
 * Returns: (nullable): the icon at the end of the row: a cloud account's
 * sync status, as upstream shows it.
 */
GIcon *
peregrine_sidebar_item_get_end_icon (PeregrineSidebarItem *self)
{
    return self->end_icon;
}

/**
 * peregrine_sidebar_item_get_cloud_account:
 *
 * Returns: (nullable): the item's CloudProvidersAccount, for a cloud item.
 */
GObject *
peregrine_sidebar_item_get_cloud_account (PeregrineSidebarItem *self)
{
    return self->cloud_account;
}

/* Drives */

/**
 * peregrine_sidebar_classify_drive:
 * @is_network: the volume is a network share
 * @media_removable: the drive takes removable media (cards, discs)
 * @external: the volume is external by upstream's is_external_volume()
 *
 * Returns: the group the drive is listed or left out with.
 */
PeregrineSidebarDriveKind
peregrine_sidebar_classify_drive (gboolean is_network,
                                  gboolean media_removable,
                                  gboolean external)
{
    if (is_network)
    {
        return PEREGRINE_SIDEBAR_DRIVE_SERVER;
    }
    if (media_removable)
    {
        return PEREGRINE_SIDEBAR_DRIVE_REMOVABLE;
    }

    return external ? PEREGRINE_SIDEBAR_DRIVE_EXTERNAL : PEREGRINE_SIDEBAR_DRIVE_INTERNAL;
}

const char *
peregrine_sidebar_drive_kind_to_string (PeregrineSidebarDriveKind kind)
{
    switch (kind)
    {
        case PEREGRINE_SIDEBAR_DRIVE_INTERNAL:
        {
            return "internal";
        }

        case PEREGRINE_SIDEBAR_DRIVE_EXTERNAL:
        {
            return "external";
        }

        case PEREGRINE_SIDEBAR_DRIVE_REMOVABLE:
        {
            return "removable";
        }

        case PEREGRINE_SIDEBAR_DRIVE_SERVER:
        {
            return "server";
        }

        case PEREGRINE_SIDEBAR_DRIVE_CLOUD:
        {
            return "cloud";
        }

        case PEREGRINE_SIDEBAR_DRIVE_NONE:
        default:
        {
            return NULL;
        }
    }
}

/**
 * peregrine_sidebar_lists:
 * @drive_kind: the item's kind of drive, or %PEREGRINE_SIDEBAR_DRIVE_NONE
 * @mounted: whether a drive is mounted; %TRUE for anything else
 * @removed: whether the user removed the item from the sidebar
 * @hidden_kinds: (nullable): the kinds of drives turned off in Settings
 *
 * A drive is in Locations while it is mounted, its kind is on and the user
 * has not removed it. The computer view lists every drive whatever this
 * says.
 *
 * Returns: whether the sidebar lists the item.
 */
gboolean
peregrine_sidebar_lists (PeregrineSidebarDriveKind drive_kind,
                         gboolean                  mounted,
                         gboolean                  removed,
                         const char * const       *hidden_kinds)
{
    const char *kind = peregrine_sidebar_drive_kind_to_string (drive_kind);

    if (removed || !mounted)
    {
        return FALSE;
    }

    return kind == NULL || hidden_kinds == NULL || !g_strv_contains (hidden_kinds, kind);
}

/**
 * peregrine_sidebar_section_for_drive:
 *
 * A drive that Locations does not list (peregrine_sidebar_lists ())
 * goes to Other Drives: unmounted, removed by the user or of a kind turned
 * off.
 *
 * Returns: the section of a drive item.
 */
PeregrineSidebarSection
peregrine_sidebar_section_for_drive (PeregrineSidebarDriveKind drive_kind,
                                     gboolean                  mounted,
                                     gboolean                  removed,
                                     const char * const       *hidden_kinds)
{
    return peregrine_sidebar_lists (drive_kind, mounted, removed, hidden_kinds) ?
           PEREGRINE_SIDEBAR_SECTION_LOCATIONS :
           PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES;
}

/**
 * peregrine_sidebar_kind_is_shown:
 *
 * Returns: whether the kind of @item is on in Settings: always for items
 *   that are not drives or accounts.
 */
gboolean
peregrine_sidebar_kind_is_shown (PeregrineSidebarItem *item,
                                 const char * const   *hidden_kinds)
{
    return peregrine_sidebar_lists (item->drive_kind, TRUE, FALSE, hidden_kinds);
}

/**
 * peregrine_sidebar_item_is_listed:
 * @hidden_items: the ids the user removed
 * @hidden_kinds: the kinds of drives turned off
 *
 * Returns: whether the sidebar lists @item, by peregrine_sidebar_lists().
 */
gboolean
peregrine_sidebar_item_is_listed (PeregrineSidebarItem *item,
                                  const char * const   *hidden_items,
                                  const char * const   *hidden_kinds)
{
    gboolean mounted = item->kind != PEREGRINE_SIDEBAR_ITEM_DRIVE || item->mount != NULL;

    return peregrine_sidebar_lists (item->drive_kind, mounted,
                                    hidden_items != NULL && g_strv_contains (hidden_items, item->id),
                                    hidden_kinds);
}

static PeregrineSidebarDriveKind
classify_volume (GVolume *volume)
{
    g_autofree char *class = g_volume_get_identifier (volume, G_VOLUME_IDENTIFIER_KIND_CLASS);
    g_autoptr (GDrive) drive = g_volume_get_drive (volume);

    return peregrine_sidebar_classify_drive (g_strcmp0 (class, "network") == 0,
                                             drive != NULL && g_drive_is_media_removable (drive),
                                             is_external_volume (volume));
}

static char *
get_volume_id (GVolume *volume)
{
    g_autofree char *uuid = g_volume_get_uuid (volume);
    g_autofree char *device = NULL;

    if (uuid != NULL)
    {
        return g_strconcat ("volume:", uuid, NULL);
    }

    device = g_volume_get_identifier (volume, G_VOLUME_IDENTIFIER_KIND_UNIX_DEVICE);
    if (device != NULL)
    {
        return g_strconcat ("volume:", device, NULL);
    }

    return g_strconcat ("volume-name:", g_volume_get_name (volume), NULL);
}

static gint
compare_by_label (gconstpointer a,
                  gconstpointer b)
{
    PeregrineSidebarItem *item_a = *(PeregrineSidebarItem **) a;
    PeregrineSidebarItem *item_b = *(PeregrineSidebarItem **) b;

    /* Servers after drives, then by name. */
    if ((item_a->drive_kind == PEREGRINE_SIDEBAR_DRIVE_SERVER) !=
        (item_b->drive_kind == PEREGRINE_SIDEBAR_DRIVE_SERVER))
    {
        return (item_a->drive_kind == PEREGRINE_SIDEBAR_DRIVE_SERVER) ? 1 : -1;
    }

    return g_utf8_collate (item_a->label, item_b->label);
}

/**
 * peregrine_sidebar_item_new_for_volume:
 *
 * Returns: (transfer full) (nullable): the drive item of @volume, mounted or
 *   not; %NULL while its mount is shadowed, as upstream leaves it out.
 */
PeregrineSidebarItem *
peregrine_sidebar_item_new_for_volume (GVolume *volume)
{
    g_autoptr (GMount) mount = g_volume_get_mount (volume);
    g_autoptr (GIcon) icon = g_volume_get_symbolic_icon (volume);
    g_autoptr (GFile) location = NULL;
    g_autofree char *id = get_volume_id (volume);
    g_autofree char *name = g_volume_get_name (volume);
    PeregrineSidebarItem *item;

    if (mount != NULL && g_mount_is_shadowed (mount))
    {
        return NULL;
    }

    location = (mount != NULL) ? g_mount_get_default_location (mount) : NULL;
    item = item_new (PEREGRINE_SIDEBAR_SECTION_LOCATIONS, PEREGRINE_SIDEBAR_ITEM_DRIVE,
                     id, name, icon, location);
    item->drive_kind = classify_volume (volume);
    item->volume = g_object_ref (volume);
    item->mount = (mount != NULL) ? g_object_ref (mount) : NULL;

    return item;
}

/**
 * peregrine_sidebar_get_drives:
 *
 * Lists volumes, with or without a mount, then mounts that have no volume
 * (servers, bind mounts), servers last and each group by name. Shadowed
 * mounts are left out, as upstream does. The sidebar lists the mounted ones
 * the user keeps (peregrine_sidebar_lists()); the computer view lists
 * them all, so both agree on what a drive is.
 *
 * Returns: (transfer full) (element-type PeregrineSidebarItem): drive
 *   items of the Locations section, whatever the user removes.
 */
GPtrArray *
peregrine_sidebar_get_drives (void)
{
    g_autoptr (GVolumeMonitor) monitor = g_volume_monitor_get ();
    g_autolist (GVolume) volumes = g_volume_monitor_get_volumes (monitor);
    g_autolist (GMount) mounts = g_volume_monitor_get_mounts (monitor);
    g_autoptr (GPtrArray) drives = g_ptr_array_new_with_free_func (g_object_unref);

    for (GList *l = volumes; l != NULL; l = l->next)
    {
        PeregrineSidebarItem *item = peregrine_sidebar_item_new_for_volume (l->data);

        if (item != NULL)
        {
            g_ptr_array_add (drives, item);
        }
    }
    for (GList *l = test_volumes; l != NULL; l = l->next)
    {
        PeregrineSidebarItem *item = peregrine_sidebar_item_new_for_volume (l->data);

        if (item != NULL)
        {
            g_ptr_array_add (drives, item);
        }
    }

    for (GList *l = mounts; l != NULL; l = l->next)
    {
        GMount *mount = l->data;
        g_autoptr (GVolume) volume = g_mount_get_volume (mount);
        g_autoptr (GFile) root = NULL;
        g_autoptr (GFile) location = NULL;
        g_autoptr (GIcon) icon = NULL;
        g_autofree char *root_uri = NULL;
        g_autofree char *id = NULL;
        g_autofree char *name = NULL;
        PeregrineSidebarItem *item;

        if (volume != NULL || g_mount_is_shadowed (mount))
        {
            continue;
        }

        root = g_mount_get_root (mount);
        root_uri = g_file_get_uri (root);
        id = g_strconcat ("mount:", root_uri, NULL);
        name = g_mount_get_name (mount);
        icon = g_mount_get_symbolic_icon (mount);
        location = g_mount_get_default_location (mount);
        item = item_new (PEREGRINE_SIDEBAR_SECTION_LOCATIONS, PEREGRINE_SIDEBAR_ITEM_DRIVE,
                         id, name, icon, location);
        item->drive_kind = g_file_is_native (root) ?
                           PEREGRINE_SIDEBAR_DRIVE_EXTERNAL :
                           PEREGRINE_SIDEBAR_DRIVE_SERVER;
        item->mount = g_object_ref (mount);
        g_ptr_array_add (drives, item);
    }

    g_ptr_array_sort (drives, compare_by_label);

    return g_steal_pointer (&drives);
}

/* Drives that Locations lists go to @items, the others to @others, for
 * Other Drives. */
static void
add_drives (GPtrArray *items,
            GPtrArray *others)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (GPtrArray) drives = peregrine_sidebar_get_drives ();
    g_auto (GStrv) hidden_items = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_auto (GStrv) hidden_kinds = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS);

    for (guint i = 0; i < drives->len; i++)
    {
        PeregrineSidebarItem *item = drives->pdata[i];

        item->section = peregrine_sidebar_section_for_drive (item->drive_kind, item->mount != NULL,
                                                             g_strv_contains ((const char * const *) hidden_items, item->id),
                                                             (const char * const *) hidden_kinds);
        g_ptr_array_add ((item->section == PEREGRINE_SIDEBAR_SECTION_LOCATIONS) ? items : others,
                         g_object_ref (item));
    }
}

/* Model */

struct _PeregrineSidebarModel
{
    GObject parent_instance;

    GListStore *items;
    NautilusBookmarkList *bookmarks;
    GVolumeMonitor *volume_monitor;
    guint rebuild_id;
#ifdef HAVE_CLOUDPROVIDERS
    CloudProvidersCollector *cloud_collector;
    /* Providers and accounts whose signals reach queue_rebuild (). */
    GPtrArray *cloud_watched;
#endif
};

G_DEFINE_FINAL_TYPE (PeregrineSidebarModel, peregrine_sidebar_model, G_TYPE_OBJECT)

/**
 * peregrine_sidebar_model_shows_recent:
 *
 * Returns: whether the sidebar lists Recent: only while the system keeps
 *   recent files and offers their location.
 */
gboolean
peregrine_sidebar_model_shows_recent (void)
{
    GtkSettings *settings = gtk_settings_get_default ();
    const char * const *schemes = g_vfs_get_supported_uri_schemes (g_vfs_get_default ());
    gboolean enabled = TRUE;

    if (settings != NULL)
    {
        g_object_get (settings, "gtk-recent-files-enabled", &enabled, NULL);
    }

    return enabled && schemes != NULL && g_strv_contains (schemes, SCHEME_RECENT);
}

static void queue_rebuild (PeregrineSidebarModel *self);

/* Cloud accounts */

#ifdef HAVE_CLOUDPROVIDERS

static void
unwatch_cloud (PeregrineSidebarModel *self)
{
    for (guint i = 0; i < self->cloud_watched->len; i++)
    {
        g_signal_handlers_disconnect_by_data (self->cloud_watched->pdata[i], self);
    }
    g_ptr_array_set_size (self->cloud_watched, 0);
}

/* Upstream's rule (create_cloud_provider_account_row () in
 * nautilus-sidebar.c): a row only for an account with an icon, a name, a
 * path and a known status; the status gives the end icon. */
static PeregrineSidebarItem *
cloud_item_new (CloudProvidersAccount *account)
{
    GIcon *icon = cloud_providers_account_get_icon (account);
    const char *name = cloud_providers_account_get_name (account);
    const char *path = cloud_providers_account_get_path (account);
    const char *end_icon_name;
    g_autoptr (GFile) location = NULL;
    g_autofree char *uri = NULL;
    g_autofree char *id = NULL;
    PeregrineSidebarItem *item;

    if (icon == NULL || name == NULL || path == NULL)
    {
        return NULL;
    }

    switch (cloud_providers_account_get_status (account))
    {
        case CLOUD_PROVIDERS_ACCOUNT_STATUS_IDLE:
        {
            end_icon_name = NULL;
            break;
        }

        case CLOUD_PROVIDERS_ACCOUNT_STATUS_SYNCING:
        {
            end_icon_name = "emblem-synchronizing-symbolic";
            break;
        }

        case CLOUD_PROVIDERS_ACCOUNT_STATUS_ERROR:
        {
            end_icon_name = "dialog-warning-symbolic";
            break;
        }

        case CLOUD_PROVIDERS_ACCOUNT_STATUS_INVALID:
        default:
        {
            return NULL;
        }
    }

    location = g_file_new_for_path (path);
    uri = g_file_get_uri (location);
    id = g_strconcat ("cloud:", uri, NULL);
    item = item_new (PEREGRINE_SIDEBAR_SECTION_LOCATIONS, PEREGRINE_SIDEBAR_ITEM_CLOUD,
                     id, name, icon, location);
    item->drive_kind = PEREGRINE_SIDEBAR_DRIVE_CLOUD;
    item->end_icon = (end_icon_name != NULL) ? g_themed_icon_new (end_icon_name) : NULL;
    item->cloud_account = G_OBJECT (g_object_ref (account));

    return item;
}

/* Every account is watched, not only those that are not ready yet as
 * upstream does, so that the status icon follows the status. */
static void
add_cloud_accounts (PeregrineSidebarModel *self,
                    GPtrArray             *items)
{
    const char *account_signals[] =
    {
        "notify::name", "notify::status", "notify::status-details", "notify::icon", "notify::path",
    };

    unwatch_cloud (self);

    for (GList *l = cloud_providers_collector_get_providers (self->cloud_collector); l != NULL; l = l->next)
    {
        CloudProvidersProvider *provider = l->data;

        g_signal_connect_swapped (provider, "accounts-changed", G_CALLBACK (queue_rebuild), self);
        g_ptr_array_add (self->cloud_watched, g_object_ref (provider));

        for (GList *ll = cloud_providers_provider_get_accounts (provider); ll != NULL; ll = ll->next)
        {
            CloudProvidersAccount *account = ll->data;
            PeregrineSidebarItem *item = cloud_item_new (account);

            for (guint i = 0; i < G_N_ELEMENTS (account_signals); i++)
            {
                g_signal_connect_swapped (account, account_signals[i], G_CALLBACK (queue_rebuild), self);
            }
            g_ptr_array_add (self->cloud_watched, g_object_ref (account));

            if (item != NULL)
            {
                g_ptr_array_add (items, item);
            }
        }
    }
}

#endif

/**
 * peregrine_sidebar_get_places:
 *
 * The drives of peregrine_sidebar_get_drives(), then the cloud accounts
 * as the sidebar shows them, from the shared collector without following
 * it: what it knows now.
 *
 * Returns: (transfer full) (element-type PeregrineSidebarItem): the
 *   Locations items that can be removed one by one.
 */
GPtrArray *
peregrine_sidebar_get_places (void)
{
    GPtrArray *places = peregrine_sidebar_get_drives ();
#ifdef HAVE_CLOUDPROVIDERS
    g_autoptr (CloudProvidersCollector) collector = cloud_providers_collector_dup_singleton ();

    for (GList *l = cloud_providers_collector_get_providers (collector); l != NULL; l = l->next)
    {
        for (GList *ll = cloud_providers_provider_get_accounts (l->data); ll != NULL; ll = ll->next)
        {
            PeregrineSidebarItem *item = cloud_item_new (ll->data);

            if (item != NULL)
            {
                g_ptr_array_add (places, item);
            }
        }
    }
#endif

    return places;
}

/**
 * peregrine_sidebar_find_place:
 * @places: (element-type PeregrineSidebarItem): from
 *   peregrine_sidebar_get_places()
 *
 * Returns: (transfer none) (nullable): the mounted drive or the account in
 *   @places whose folder is @location.
 */
PeregrineSidebarItem *
peregrine_sidebar_find_place (GPtrArray *places,
                              GFile     *location)
{
    for (guint i = 0; i < places->len; i++)
    {
        PeregrineSidebarItem *item = places->pdata[i];

        if (item->location != NULL && g_file_equal (item->location, location))
        {
            return item;
        }
    }

    return NULL;
}

static void
add_header (GPtrArray               *items,
            PeregrineSidebarSection  section,
            const char              *id,
            const char              *label)
{
    g_ptr_array_add (items, item_new (section, PEREGRINE_SIDEBAR_ITEM_HEADER, id, label, NULL, NULL));
}

static PeregrineSidebarItem *
find_item (GPtrArray  *items,
           const char *id)
{
    for (guint i = 0; i < items->len; i++)
    {
        if (g_str_equal (((PeregrineSidebarItem *) items->pdata[i])->id, id))
        {
            return items->pdata[i];
        }
    }

    return NULL;
}

static gboolean
is_bookmark_id (const char *id)
{
    return g_str_has_prefix (id, BOOKMARK_ID_PREFIX);
}

static int
find_id (GPtrArray  *ids,
         const char *id)
{
    for (guint i = 0; i < ids->len; i++)
    {
        if (g_str_equal (ids->pdata[i], id))
        {
            return (int) i;
        }
    }

    return -1;
}

/**
 * peregrine_sidebar_order_favorites:
 * @ids: the Favorites ids in their usual order: Recent, Starred, Home and
 *   Trash, then the bookmarks in the GTK bookmarks file's order
 * @saved: (nullable): the order the user dragged them to
 *   (`sidebar-favorites-order`)
 *
 * Ids in @saved come first, in its order. A system item missing from it
 * (Recent, once the system keeps recent files again) goes back to its usual
 * place: before the item that follows it there. A bookmark missing from it
 * (added by another app, or by Pin to Sidebar) goes last.
 *
 * Returns: (transfer full): @ids in the order the sidebar lists them.
 */
GStrv
peregrine_sidebar_order_favorites (const char * const *ids,
                                   const char * const *saved)
{
    g_autoptr (GPtrArray) order = g_ptr_array_new ();
    guint n_ids = g_strv_length ((GStrv) ids);

    for (guint i = 0; saved != NULL && saved[i] != NULL; i++)
    {
        if (g_strv_contains (ids, saved[i]) && find_id (order, saved[i]) < 0)
        {
            g_ptr_array_add (order, (gpointer) saved[i]);
        }
    }

    /* Last first, so that one missing item can follow another. */
    for (guint i = n_ids; i-- > 0;)
    {
        int before = -1;

        if (is_bookmark_id (ids[i]) || find_id (order, ids[i]) >= 0)
        {
            continue;
        }

        for (guint j = i + 1; j < n_ids && before < 0; j++)
        {
            before = find_id (order, ids[j]);
        }
        g_ptr_array_insert (order, before, (gpointer) ids[i]);
    }

    for (guint i = 0; i < n_ids; i++)
    {
        if (find_id (order, ids[i]) < 0)
        {
            g_ptr_array_add (order, (gpointer) ids[i]);
        }
    }

    g_ptr_array_add (order, NULL);

    return g_strdupv ((GStrv) order->pdata);
}

static int
strv_index (const char * const *strv,
            const char         *value)
{
    for (int i = 0; strv[i] != NULL; i++)
    {
        if (g_str_equal (strv[i], value))
        {
            return i;
        }
    }

    return -1;
}

static gint
compare_by_order (gconstpointer a,
                  gconstpointer b,
                  gpointer      user_data)
{
    PeregrineSidebarItem *item_a = *(PeregrineSidebarItem **) a;
    PeregrineSidebarItem *item_b = *(PeregrineSidebarItem **) b;
    const char * const *order = user_data;

    return strv_index (order, item_a->id) - strv_index (order, item_b->id);
}

static void
rebuild (PeregrineSidebarModel *self)
{
    g_autoptr (GPtrArray) items = g_ptr_array_new_with_free_func (g_object_unref);
    g_autoptr (GPtrArray) favorites = g_ptr_array_new_with_free_func (g_object_unref);
    g_autoptr (GStrvBuilder) ids_builder = g_strv_builder_new ();
    g_auto (GStrv) ids = NULL;
    g_auto (GStrv) saved = g_settings_get_strv (peregrine_preferences_get (),
                                                PEREGRINE_PREFERENCES_SIDEBAR_FAVORITES_ORDER);
    g_auto (GStrv) order = NULL;
    g_autofree char *home_uri = g_filename_to_uri (g_get_home_dir (), NULL, NULL);
    g_autoptr (GIcon) trash_icon = nautilus_trash_monitor_get_symbolic_icon ();
    g_autoptr (GFile) trash = g_file_new_for_uri (SCHEME_TRASH ":///");
    g_autolist (NautilusBookmark) bookmarks = NULL;
    g_autoptr (GPtrArray) others = g_ptr_array_new_with_free_func (g_object_unref);

    /* Favorites, one list: the places, whose labels are upstream's sidebar
     * strings so that their translations come from upstream's domain, and
     * the GTK bookmarks, which hold the XDG folders too. */
    if (peregrine_sidebar_model_shows_recent ())
    {
        g_ptr_array_add (favorites, place_new (PEREGRINE_SIDEBAR_SECTION_FAVORITES, "recent",
                                               _("Recent"), "document-open-recent-symbolic",
                                               SCHEME_RECENT ":///"));
    }
    g_ptr_array_add (favorites, place_new (PEREGRINE_SIDEBAR_SECTION_FAVORITES, "starred",
                                           _("Starred"), "starred-symbolic", SCHEME_STARRED ":///"));
    g_ptr_array_add (favorites, place_new (PEREGRINE_SIDEBAR_SECTION_FAVORITES, "home",
                                           _("Home"), "user-home-symbolic", home_uri));
    g_ptr_array_add (favorites, item_new (PEREGRINE_SIDEBAR_SECTION_FAVORITES,
                                          PEREGRINE_SIDEBAR_ITEM_PLACE,
                                          "trash", _("Trash"), trash_icon, trash));

    bookmarks = (self->bookmarks != NULL) ?
                g_list_copy_deep (nautilus_bookmark_list_get_all (self->bookmarks),
                                  (GCopyFunc) g_object_ref, NULL) :
                NULL;
    for (GList *l = bookmarks; l != NULL; l = l->next)
    {
        NautilusBookmark *bookmark = l->data;
        g_autofree char *uri = nautilus_bookmark_get_uri (bookmark);
        g_autofree char *id = g_strconcat (BOOKMARK_ID_PREFIX, uri, NULL);
        g_autoptr (GIcon) icon = nautilus_bookmark_get_symbolic_icon (bookmark);

        /* The same folder twice in the file: once, as the ids must be. */
        if (find_item (favorites, id) != NULL)
        {
            continue;
        }
        g_ptr_array_add (favorites, item_new (PEREGRINE_SIDEBAR_SECTION_FAVORITES,
                                              PEREGRINE_SIDEBAR_ITEM_BOOKMARK,
                                              id, nautilus_bookmark_get_name (bookmark),
                                              icon, nautilus_bookmark_get_location (bookmark)));
    }

    for (guint i = 0; i < favorites->len; i++)
    {
        g_strv_builder_add (ids_builder, ((PeregrineSidebarItem *) favorites->pdata[i])->id);
    }
    ids = g_strv_builder_end (ids_builder);
    order = peregrine_sidebar_order_favorites ((const char * const *) ids, (const char * const *) saved);
    g_ptr_array_sort_with_data (favorites, compare_by_order, order);

    add_header (items, PEREGRINE_SIDEBAR_SECTION_FAVORITES, "header:favorites", P_ ("Favorites"));
    g_ptr_array_extend_and_steal (items, g_steal_pointer (&favorites));

    /* Locations: the computer first, drives and servers, cloud accounts,
     * then the network. */
    add_header (items, PEREGRINE_SIDEBAR_SECTION_LOCATIONS, "header:locations", P_ ("Locations"));
    g_ptr_array_add (items, place_new (PEREGRINE_SIDEBAR_SECTION_LOCATIONS, "computer",
                                       peregrine_computer_get_name (), "computer-symbolic",
                                       PEREGRINE_COMPUTER_VIEW_URI));
    add_drives (items, others);
#ifdef HAVE_CLOUDPROVIDERS
    add_cloud_accounts (self, items);
#endif
    g_ptr_array_add (items, place_new (PEREGRINE_SIDEBAR_SECTION_LOCATIONS, "network",
                                       _("Network"), "network-computer-symbolic",
                                       SCHEME_NETWORK_VIEW ":///"));

    /* Other Drives: the drives that Locations leaves out, mounted or not.
     * No header without any. */
    if (others->len > 0)
    {
        add_header (items, PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES, "header:other-drives", P_ ("Other Drives"));
        g_ptr_array_extend_and_steal (items, g_steal_pointer (&others));
    }

    g_list_store_splice (self->items, 0, g_list_model_get_n_items (G_LIST_MODEL (self->items)),
                         items->pdata, items->len);
}

static gboolean
rebuild_idle (gpointer user_data)
{
    PeregrineSidebarModel *self = user_data;

    self->rebuild_id = 0;
    rebuild (self);

    return G_SOURCE_REMOVE;
}

/* Sources often change in bursts (a drive brings volumes and mounts), so
 * rebuild once afterwards. */
static void
queue_rebuild (PeregrineSidebarModel *self)
{
    if (self->rebuild_id == 0)
    {
        self->rebuild_id = g_idle_add (rebuild_idle, self);
    }
}

static void
peregrine_sidebar_model_dispose (GObject *object)
{
    PeregrineSidebarModel *self = PEREGRINE_SIDEBAR_MODEL (object);

    g_clear_handle_id (&self->rebuild_id, g_source_remove);
    if (self->volume_monitor != NULL)
    {
        g_signal_handlers_disconnect_by_data (self->volume_monitor, self);
    }
    g_signal_handlers_disconnect_by_data (nautilus_trash_monitor_get (), self);
#ifdef HAVE_CLOUDPROVIDERS
    if (self->cloud_collector != NULL)
    {
        unwatch_cloud (self);
        g_signal_handlers_disconnect_by_data (self->cloud_collector, self);
        g_clear_object (&self->cloud_collector);
    }
    g_clear_pointer (&self->cloud_watched, g_ptr_array_unref);
#endif
    g_clear_object (&self->volume_monitor);
    g_clear_object (&self->bookmarks);
    g_clear_object (&self->items);

    G_OBJECT_CLASS (peregrine_sidebar_model_parent_class)->dispose (object);
}

static void
peregrine_sidebar_model_class_init (PeregrineSidebarModelClass *klass)
{
    G_OBJECT_CLASS (klass)->dispose = peregrine_sidebar_model_dispose;
}

static void
peregrine_sidebar_model_init (PeregrineSidebarModel *self)
{
    self->items = g_list_store_new (PEREGRINE_TYPE_SIDEBAR_ITEM);
#ifdef HAVE_CLOUDPROVIDERS
    self->cloud_watched = g_ptr_array_new_with_free_func (g_object_unref);
#endif
}

/**
 * peregrine_sidebar_model_new:
 * @bookmarks: (nullable): the bookmarks to list in Favorites, usually the
 *   application's; the computer view needs none
 *
 * The items are there right away and follow their sources from then on.
 */
PeregrineSidebarModel *
peregrine_sidebar_model_new (NautilusBookmarkList *bookmarks)
{
    PeregrineSidebarModel *self = g_object_new (PEREGRINE_TYPE_SIDEBAR_MODEL, NULL);
    const char *volume_signals[] =
    {
        "volume-added", "volume-removed", "volume-changed",
        "mount-added", "mount-removed", "mount-changed",
        "drive-connected", "drive-disconnected", "drive-changed",
    };

    if (bookmarks != NULL)
    {
        self->bookmarks = g_object_ref (bookmarks);
        g_signal_connect_object (bookmarks, "changed", G_CALLBACK (queue_rebuild), self, G_CONNECT_SWAPPED);
    }

    self->volume_monitor = g_volume_monitor_get ();
    for (guint i = 0; i < G_N_ELEMENTS (volume_signals); i++)
    {
        g_signal_connect_swapped (self->volume_monitor, volume_signals[i], G_CALLBACK (queue_rebuild), self);
    }
    g_signal_connect_swapped (nautilus_trash_monitor_get (), "trash-state-changed",
                              G_CALLBACK (queue_rebuild), self);
    g_signal_connect_object (peregrine_preferences_get (),
                             "changed::" PEREGRINE_PREFERENCES_SIDEBAR_FAVORITES_ORDER,
                             G_CALLBACK (queue_rebuild), self, G_CONNECT_SWAPPED);
    /* A drive moves between Locations and Other Drives. */
    g_signal_connect_object (peregrine_preferences_get (),
                             "changed::" PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                             G_CALLBACK (queue_rebuild), self, G_CONNECT_SWAPPED);
    g_signal_connect_object (peregrine_preferences_get (),
                             "changed::" PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS,
                             G_CALLBACK (queue_rebuild), self, G_CONNECT_SWAPPED);
    for (GList *l = test_volumes; l != NULL; l = l->next)
    {
        g_signal_connect_object (l->data, "changed", G_CALLBACK (queue_rebuild), self, G_CONNECT_SWAPPED);
    }
#ifdef HAVE_CLOUDPROVIDERS
    self->cloud_collector = cloud_providers_collector_dup_singleton ();
    g_signal_connect_swapped (self->cloud_collector, "providers-changed", G_CALLBACK (queue_rebuild), self);
#endif

    rebuild (self);

    return self;
}

/**
 * peregrine_sidebar_model_get_items:
 *
 * Returns: (transfer none): the items in display order, headers included:
 * the Favorites header, Recent, Starred, Home, Trash and the bookmarks in
 * the user's order,
 * the Locations header, the computer, drives, cloud accounts and the
 * network,
 * the Other Drives header and the drives that Locations leaves out, if
 * there are any.
 */
GListModel *
peregrine_sidebar_model_get_items (PeregrineSidebarModel *self)
{
    return G_LIST_MODEL (self->items);
}

/**
 * peregrine_sidebar_model_get_bookmarks:
 *
 * Returns: (transfer none): the bookmarks listed in Favorites.
 */
NautilusBookmarkList *
peregrine_sidebar_model_get_bookmarks (PeregrineSidebarModel *self)
{
    return self->bookmarks;
}

/**
 * peregrine_sidebar_model_find:
 * @id: an item id, as peregrine_sidebar_item_get_id() gives it
 *
 * Returns: (transfer full) (nullable): the item with @id, if there is one.
 */
PeregrineSidebarItem *
peregrine_sidebar_model_find (PeregrineSidebarModel *self,
                              const char            *id)
{
    GListModel *items = G_LIST_MODEL (self->items);

    for (guint i = 0; i < g_list_model_get_n_items (items); i++)
    {
        g_autoptr (PeregrineSidebarItem) item = g_list_model_get_item (items, i);

        if (g_strcmp0 (item->id, id) == 0)
        {
            return g_steal_pointer (&item);
        }
    }

    return NULL;
}

/**
 * peregrine_sidebar_get_system_folders:
 *
 * The XDG folders that the sidebar treats as built-in items: removing one
 * only unchecks it, and its checkbox in Settings brings it back.
 *
 * Returns: (transfer full) (element-type GFile): the folders in Settings'
 *   order, without any set to the home folder.
 */
GPtrArray *
peregrine_sidebar_get_system_folders (void)
{
    static const GUserDirectory directories[] =
    {
        G_USER_DIRECTORY_DESKTOP,
        G_USER_DIRECTORY_DOCUMENTS,
        G_USER_DIRECTORY_DOWNLOAD,
        G_USER_DIRECTORY_MUSIC,
        G_USER_DIRECTORY_PICTURES,
        G_USER_DIRECTORY_VIDEOS,
    };
    g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());
    GPtrArray *folders = g_ptr_array_new_with_free_func (g_object_unref);

    for (gsize i = 0; i < G_N_ELEMENTS (directories); i++)
    {
        const char *path = g_get_user_special_dir (directories[i]);
        g_autoptr (GFile) folder = NULL;

        if (path == NULL)
        {
            continue;
        }

        /* "To disable a directory, point it to the homedir." */
        folder = g_file_new_for_path (path);
        if (!g_file_equal (folder, home))
        {
            g_ptr_array_add (folders, g_steal_pointer (&folder));
        }
    }

    return folders;
}

gboolean
peregrine_sidebar_is_system_folder (GFile *location)
{
    g_autoptr (GPtrArray) folders = peregrine_sidebar_get_system_folders ();

    for (guint i = 0; i < folders->len; i++)
    {
        if (g_file_equal (folders->pdata[i], location))
        {
            return TRUE;
        }
    }

    return FALSE;
}

/**
 * peregrine_sidebar_forget_hidden_bookmarks:
 *
 * An ordinary bookmark could once be hidden, and nothing brought it back.
 * Now removing one deletes it, so ids of ordinary bookmarks are dropped from
 * `sidebar-hidden-items`: those bookmarks show again, and the user can
 * remove them for real. Hidden system folders stay hidden.
 */
void
peregrine_sidebar_forget_hidden_bookmarks (void)
{
    GSettings *settings = peregrine_preferences_get ();
    g_auto (GStrv) hidden = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_autoptr (GStrvBuilder) kept = g_strv_builder_new ();
    g_auto (GStrv) new_hidden = NULL;
    gboolean changed = FALSE;

    for (char **id = hidden; *id != NULL; id++)
    {
        if (g_str_has_prefix (*id, BOOKMARK_ID_PREFIX))
        {
            g_autoptr (GFile) location = g_file_new_for_uri (*id + strlen (BOOKMARK_ID_PREFIX));

            if (!peregrine_sidebar_is_system_folder (location))
            {
                changed = TRUE;
                continue;
            }
        }
        g_strv_builder_add (kept, *id);
    }

    if (changed)
    {
        new_hidden = g_strv_builder_end (kept);
        g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                             (const char * const *) new_hidden);
    }
}

/**
 * peregrine_sidebar_get_folder_id:
 *
 * Returns: (transfer full): the id the sidebar gives @location as a Favorites
 *   item: "home" for the home folder, else its bookmark id, whether or not
 *   it is a bookmark yet.
 */
char *
peregrine_sidebar_get_folder_id (GFile *location)
{
    g_autofree char *uri = NULL;

    if (nautilus_is_home_directory (location))
    {
        return g_strdup ("home");
    }

    uri = g_file_get_uri (location);
    return g_strconcat (BOOKMARK_ID_PREFIX, uri, NULL);
}

/**
 * peregrine_sidebar_model_add_volume_for_test:
 * @volume: a volume to list as if the volume monitor had it
 *
 * Models made afterwards list it, and rebuild when it emits "changed", as
 * the volume monitor's "volume-changed" makes them.
 */
void
peregrine_sidebar_model_add_volume_for_test (GVolume *volume)
{
    test_volumes = g_list_append (test_volumes, g_object_ref (volume));
}

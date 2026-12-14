/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * An unmounted volume in the computer view.
 *
 * Unmounted volumes wait in the computer view, dimmed, until opened. Each
 * is a file of the view's own, named after the volume's sidebar id, with
 * the volume's name and icon. Its type is mountable and it can mount, so
 * upstream's activation mounts it first and then opens what was mounted,
 * as for gvfs' own mountables. Upstream mounts those through
 * g_file_mount_mountable (); this file has no such backend, so it mounts
 * its GVolume instead.
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-volume-file.h"

#include <glib/gi18n.h>

#include "nautilus-directory-private.h"
#include "nautilus-file-private.h"
#include "nautilus-vfs-file.h"

#include "peregrine.h"

typedef struct
{
    NautilusVFSFile parent_instance;

    PeregrineSidebarItem *item;
} PeregrineVolumeFile;

typedef struct
{
    NautilusVFSFileClass parent_class;
} PeregrineVolumeFileClass;

G_DEFINE_FINAL_TYPE (PeregrineVolumeFile, peregrine_volume_file, NAUTILUS_TYPE_VFS_FILE)

#define VOLUME_FILE(obj) (G_TYPE_CHECK_INSTANCE_CAST ((obj), PEREGRINE_TYPE_VOLUME_FILE, PeregrineVolumeFile))
#define IS_VOLUME_FILE(obj) (G_TYPE_CHECK_INSTANCE_TYPE ((obj), PEREGRINE_TYPE_VOLUME_FILE))

static void
on_mounted (GObject      *source,
            GAsyncResult *result,
            gpointer      user_data)
{
    NautilusFileOperation *op = user_data;
    g_autoptr (GError) error = NULL;
    g_autoptr (GMount) mount = NULL;
    g_autoptr (GFile) location = NULL;

    if (g_volume_mount_finish (G_VOLUME (source), result, &error))
    {
        mount = g_volume_get_mount (G_VOLUME (source));
        if (mount != NULL)
        {
            location = g_mount_get_default_location (mount);
        }
        else
        {
            g_set_error_literal (&error, G_IO_ERROR, G_IO_ERROR_NOT_MOUNTED,
                                 P_ ("The volume was mounted, but its folder cannot be found."));
        }
    }

    nautilus_file_operation_complete (op, location, error);
}

static void
real_mount (NautilusFile                  *file,
            GMountOperation               *mount_op,
            GCancellable                  *cancellable,
            NautilusFileOperationCallback  callback,
            gpointer                       callback_data)
{
    PeregrineVolumeFile *self = VOLUME_FILE (file);
    NautilusFileOperation *op = nautilus_file_operation_new (file, callback, callback_data);

    if (cancellable != NULL)
    {
        g_set_object (&op->cancellable, cancellable);
    }

    g_volume_mount (peregrine_sidebar_item_get_volume (self->item), G_MOUNT_MOUNT_NONE,
                    mount_op, op->cancellable, on_mounted, op);
}

static void
peregrine_volume_file_finalize (GObject *object)
{
    PeregrineVolumeFile *self = VOLUME_FILE (object);

    g_clear_object (&self->item);

    G_OBJECT_CLASS (peregrine_volume_file_parent_class)->finalize (object);
}

static void
peregrine_volume_file_class_init (PeregrineVolumeFileClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    NautilusFileClass *file_class = NAUTILUS_FILE_CLASS (klass);

    object_class->finalize = peregrine_volume_file_finalize;
    file_class->mount = real_mount;
}

static void
peregrine_volume_file_init (PeregrineVolumeFile *self)
{
}

/* What the views show: the volume's name and full-colour icon, a mountable
 * that cannot be changed. */
static void
update_info (NautilusFile         *file,
             PeregrineSidebarItem *item)
{
    GVolume *volume = peregrine_sidebar_item_get_volume (item);
    g_autoptr (GFileInfo) info = g_file_info_new ();
    g_autoptr (GIcon) icon = g_volume_get_icon (volume);

    g_file_info_set_name (info, nautilus_file_get_name (file));
    g_file_info_set_display_name (info, peregrine_sidebar_item_get_label (item));
    if (icon != NULL)
    {
        g_file_info_set_icon (info, icon);
    }
    g_file_info_set_symbolic_icon (info, peregrine_sidebar_item_get_icon (item));
    g_file_info_set_file_type (info, G_FILE_TYPE_MOUNTABLE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_STANDARD_IS_VIRTUAL, TRUE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_MOUNTABLE_CAN_MOUNT, TRUE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE, FALSE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME, FALSE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE, FALSE);
    g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH, FALSE);
    nautilus_file_update_info (file, info);
}

/**
 * peregrine_volume_file_get:
 * @directory: the computer view's folder
 * @item: an unmounted volume's drive item
 *
 * Returns: (transfer full): the file of @item's volume in @directory, the
 *   same one each time for the same volume.
 */
NautilusFile *
peregrine_volume_file_get (NautilusDirectory    *directory,
                           PeregrineSidebarItem *item)
{
    g_autofree char *name = g_uri_escape_string (peregrine_sidebar_item_get_id (item), NULL, FALSE);
    NautilusFile *file = nautilus_directory_find_file_by_name (directory, name);

    if (file != NULL)
    {
        nautilus_file_ref (file);
    }
    else
    {
        /* As nautilus_file_get () makes a file of a folder, with the class
         * that mounts. */
        file = g_object_new (PEREGRINE_TYPE_VOLUME_FILE, "directory", directory, NULL);
        file->details->name = g_ref_string_new (name);
        nautilus_directory_add_file (directory, file);
    }

    if (IS_VOLUME_FILE (file))
    {
        g_set_object (&VOLUME_FILE (file)->item, item);
        update_info (file, item);
    }

    return file;
}

/**
 * peregrine_volume_file_get_item:
 *
 * Returns: (transfer none) (nullable): the drive item of @file if it is an
 *   unmounted volume of the computer view.
 */
PeregrineSidebarItem *
peregrine_volume_file_get_item (NautilusFile *file)
{
    return IS_VOLUME_FILE (file) ? VOLUME_FILE (file)->item : NULL;
}

/**
 * peregrine_is_unmounted_volume:
 *
 * Returns: whether @file is an unmounted volume, which the views dim as
 *   they dim hidden files.
 */
gboolean
peregrine_is_unmounted_volume (NautilusFile *file)
{
    return IS_VOLUME_FILE (file);
}

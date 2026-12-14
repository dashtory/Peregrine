/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Compress and extract without asking for a name.
 *
 * Upstream's "Compress…" asks for a name, a format and a password in
 * NautilusCompressDialog; that item stays. Peregrine's item beside it picks
 * the name itself and makes a .zip through the same compress job.
 * Extraction keeps upstream's rule for where things land and only names a
 * clash "name 2" instead of "name (2)".
 */

#define G_LOG_DOMAIN "peregrine-compress"

#include <config.h>

#include "peregrine-compress.h"

#include "peregrine.h"
#include "peregrine-conflict.h"
#include "peregrine-new-folder.h"
#include "nautilus-directory.h"
#include "nautilus-file.h"

#define ZIP_EXTENSION ".zip"

/**
 * peregrine_compress_archive_name:
 * @items: (element-type NautilusFile): the items to compress
 *
 * The archive's name: one item keeps its whole name with ".zip" added
 * ("photo.psd.zip", "Report.zip"); several make "Archive.zip".
 *
 * Returns: (transfer full): the name, not checked against the disk.
 */
char *
peregrine_compress_archive_name (GList *items)
{
    g_return_val_if_fail (items != NULL, NULL);

    if (items->next == NULL)
    {
        return g_strconcat (nautilus_file_get_display_name (items->data), ZIP_EXTENSION, NULL);
    }

    /* Translators: the name of a new archive of several items; ".zip" is
     * added. A second one gets " 2", and so on. */
    return g_strconcat (P_ ("Archive"), ZIP_EXTENSION, NULL);
}

static gboolean
name_is_taken (GFile      *parent,
               const char *name)
{
    g_autoptr (GFile) child = g_file_get_child_for_display_name (parent, name, NULL);
    g_autoptr (NautilusDirectory) directory = NULL;
    g_autoptr (NautilusFile) known = NULL;

    if (child == NULL)
    {
        return FALSE;
    }

    directory = nautilus_directory_get (parent);
    if (directory != NULL)
    {
        known = nautilus_directory_get_file_by_name (directory, name);
        if (known != NULL)
        {
            return TRUE;
        }
    }

    /* Only local folders are asked directly: a remote one would block the
     * window. */
    return g_file_is_native (parent) && g_file_query_exists (child, NULL);
}

/**
 * peregrine_compress_target:
 * @parent: the folder the archive goes into
 * @name: the archive's name, ending in ".zip"
 *
 * Returns: (transfer full): the first free one of "X.zip", "X 2.zip",
 * "X 3.zip"…, where X is @name without ".zip" ("photo.psd 2.zip"). Should
 * another program take it first, the compress job writes over it, as it
 * does after upstream's dialog.
 */
GFile *
peregrine_compress_target (GFile      *parent,
                           const char *name)
{
    g_autofree char *base = NULL;

    g_return_val_if_fail (G_IS_FILE (parent), NULL);
    g_return_val_if_fail (name != NULL && name[0] != '\0', NULL);

    if (!name_is_taken (parent, name))
    {
        return g_file_get_child_for_display_name (parent, name, NULL);
    }

    base = g_str_has_suffix (name, ZIP_EXTENSION) ?
           g_strndup (name, strlen (name) - strlen (ZIP_EXTENSION)) :
           g_strdup (name);

    for (guint count = 2; ; count++)
    {
        g_autofree char *numbered = g_strdup_printf ("%s %u%s", base, count, ZIP_EXTENSION);

        if (!name_is_taken (parent, numbered))
        {
            return g_file_get_child_for_display_name (parent, numbered, NULL);
        }
    }
}

/**
 * peregrine_compress_target_for:
 * @items: (element-type NautilusFile): the items to compress
 * @backing_uri: the window's folder
 *
 * The archive goes beside its items, as New Folder with Selection's
 * folder does: in the list's tree, inside the open folder that holds them;
 * items from several folders put it in the window's folder.
 *
 * Returns: (transfer full) (nullable): where to write the archive.
 */
GFile *
peregrine_compress_target_for (GList      *items,
                               const char *backing_uri)
{
    g_autofree char *parent_uri = g_strdup (backing_uri);
    g_autofree char *name = NULL;
    g_autoptr (GFile) parent = NULL;

    if (items == NULL)
    {
        return NULL;
    }

    peregrine_new_folder_set_parent (&parent_uri, items);
    if (parent_uri == NULL)
    {
        return NULL;
    }

    parent = g_file_new_for_uri (parent_uri);
    name = peregrine_compress_archive_name (items);

    return peregrine_compress_target (parent, name);
}

/**
 * peregrine_compress_label:
 * @items: (element-type NautilusFile): the selected items
 *
 * Returns: (transfer full): the menu item's label, "Compress “name”" or
 * "Compress 3 Items", with underscores in the name kept as they are.
 */
char *
peregrine_compress_label (GList *items)
{
    guint count = g_list_length (items);

    if (count == 1)
    {
        g_auto (GStrv) parts = g_strsplit (nautilus_file_get_display_name (items->data), "_", -1);
        g_autofree char *escaped = g_strjoinv ("__", parts);

        /* Translators: a menu item that makes a .zip of one file or
         * folder, named in the quotes. */
        return g_strdup_printf (P_ ("Compress “%s”"), escaped);
    }

    /* Translators: a menu item that makes a .zip of the selected items. */
    return g_strdup_printf (g_dngettext (PEREGRINE_GETTEXT_PACKAGE,
                                         "Compress %u Item", "Compress %u Items", count),
                            count);
}

/**
 * peregrine_extract_destination:
 * @directory: where the archive is extracted
 * @basename: the name of what comes out of it
 * @is_folder: whether that is a folder: its whole name counts
 *
 * Runs in the extract job's thread.
 *
 * Returns: (transfer full): @basename in @directory, or "name 2.ext",
 * "name 3.ext"… when that is taken.
 */
GFile *
peregrine_extract_destination (GFile      *directory,
                               const char *basename,
                               gboolean    is_folder)
{
    g_autoptr (GFile) child = NULL;

    g_return_val_if_fail (G_IS_FILE (directory), NULL);
    g_return_val_if_fail (basename != NULL, NULL);

    child = g_file_get_child (directory, basename);
    if (!g_file_query_exists (child, NULL))
    {
        return g_steal_pointer (&child);
    }

    return peregrine_keep_both_target (child, is_folder, NULL);
}

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-tree-drop.h"

#include "nautilus-dnd.h"
#include "nautilus-file.h"

/* Upstream takes a drop on a row only if the row is a folder (or archive)
 * that accepts it; otherwise the view takes it, into the folder on view.
 * In the tree, that moved a file dropped beside itself, or a folder
 * dropped on itself, out of its folder to the top of the tree. Here, a
 * drop on a row inside an open folder that cannot take it goes into that
 * folder, which lights up. */

/**
 * peregrine_tree_drop_is_into_dragged:
 * @file: the file of the row under the pointer
 * @value: (nullable): what is dragged, once known
 *
 * Nothing drops into what is dragged: a dragged folder does not light up,
 * nor does anything inside one, and letting go there moves nothing.
 * Upstream checks only the first dragged file, so a selection dropped on
 * one of its own folders, or a folder dropped inside itself, started a
 * move that failed with "Folder Cannot Be Moved Into Itself". A dragged
 * file is no target of its own: a drop on it goes to its folder, as
 * before.
 *
 * Returns: whether @file lies inside a file in @value, or is a dragged
 * folder (or archive).
 */
gboolean
peregrine_tree_drop_is_into_dragged (NautilusFile *file,
                                     const GValue *value)
{
    g_autoptr (GFile) location = NULL;
    gboolean takes_drops;

    if (file == NULL || value == NULL || !G_VALUE_HOLDS (value, GDK_TYPE_FILE_LIST))
    {
        return FALSE;
    }

    location = nautilus_file_get_location (file);
    takes_drops = nautilus_file_is_directory (file) || nautilus_file_is_archive (file);
    for (GSList *l = g_value_get_boxed (value); l != NULL; l = l->next)
    {
        if (g_file_has_prefix (location, l->data) || (takes_drops && g_file_equal (location, l->data)))
        {
            return TRUE;
        }
    }

    return FALSE;
}

static gboolean
accepts_drop (NautilusFile *file,
              const GValue *value)
{
    if (!nautilus_file_is_archive (file) && !nautilus_file_is_directory (file))
    {
        return FALSE;
    }

    /* As upstream's get_preferred_action () in nautilus-list-base.c. */
    if (value != NULL && G_VALUE_HOLDS (value, GDK_TYPE_FILE_LIST))
    {
        GSList *files = g_value_get_boxed (value);

        return nautilus_dnd_get_preferred_action (file, files != NULL ? files->data : NULL) != 0;
    }
    else if (value != NULL && (G_VALUE_HOLDS (value, G_TYPE_STRING) || G_VALUE_HOLDS (value, GDK_TYPE_TEXTURE)))
    {
        return TRUE;
    }

    return nautilus_dnd_get_preferred_action (file, NULL) != 0;
}

/* The folder @cell's row sits in, if it is one opened in the tree. */
static NautilusViewItem *
get_parent_item (NautilusViewCell *cell)
{
    GtkWidget *column_view = gtk_widget_get_ancestor (GTK_WIDGET (cell), GTK_TYPE_COLUMN_VIEW);
    guint position = nautilus_view_cell_get_position (cell);
    GListModel *model;
    g_autoptr (GObject) row = NULL;
    g_autoptr (GtkTreeListRow) parent = NULL;

    if (column_view == NULL || position == GTK_INVALID_LIST_POSITION)
    {
        return NULL;
    }

    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    if (model == NULL || position >= g_list_model_get_n_items (model))
    {
        return NULL;
    }
    row = g_list_model_get_item (model, position);
    if (!GTK_IS_TREE_LIST_ROW (row))
    {
        return NULL;
    }
    parent = gtk_tree_list_row_get_parent (GTK_TREE_LIST_ROW (row));

    return parent != NULL ? gtk_tree_list_row_get_item (parent) : NULL;
}

/**
 * peregrine_tree_drop_get_item:
 * @cell: a cell of the row under the pointer
 * @value: (nullable): what is dragged, once known
 *
 * Returns: (transfer full) (nullable): the item a drop on @cell goes
 * into: the cell's own, or the open folder its row is in, if the row
 * cannot take @value. If the drop then goes into that folder's item,
 * its row shows the drop, in place of the one under the pointer.
 */
NautilusViewItem *
peregrine_tree_drop_get_item (NautilusViewCell *cell,
                              const GValue     *value)
{
    g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (cell);
    g_autoptr (NautilusViewItem) parent = NULL;
    gboolean shows_drop;

    if (item == NULL)
    {
        return NULL;
    }

    parent = get_parent_item (cell);

    /* Nothing goes into what is dragged; the row and its folder may have
     * lit up before what is dragged became known. The caller refuses the
     * drop for the row's own item. */
    if (peregrine_tree_drop_is_into_dragged (nautilus_view_item_get_file (item), value))
    {
        nautilus_view_item_set_drag_accept (item, FALSE);
        if (parent != NULL)
        {
            nautilus_view_item_set_drag_accept (parent, FALSE);
        }

        return g_steal_pointer (&item);
    }

    if (accepts_drop (nautilus_view_item_get_file (item), value) || parent == NULL)
    {
        return g_steal_pointer (&item);
    }

    /* What is dragged became known after the row took the drop. */
    g_object_get (item, "drag-accept", &shows_drop, NULL);
    if (shows_drop)
    {
        nautilus_view_item_set_drag_accept (item, FALSE);
        nautilus_view_item_set_drag_accept (parent, TRUE);
    }

    return g_steal_pointer (&parent);
}

/* The pointer left @cell's row: the folder it showed the drop on, if not
 * its own, no longer does. */
void
peregrine_tree_drop_leave (NautilusViewCell *cell)
{
    g_autoptr (NautilusViewItem) parent = get_parent_item (cell);

    if (parent != NULL)
    {
        nautilus_view_item_set_drag_accept (parent, FALSE);
    }
}

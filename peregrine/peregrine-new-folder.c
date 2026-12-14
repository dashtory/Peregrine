/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * New Folder, with no dialog.
 *
 * Upstream asks for the name in NautilusNewFolderDialog, then makes the
 * folder through create_new_folder_callback and selects it in
 * new_folder_done. Peregrine keeps that path and leaves out only the
 * dialog: it picks a free name itself and calls the same callback, and once
 * the new folder is the only selected item it opens its name for editing in
 * place.
 */

#define G_LOG_DOMAIN "peregrine-new-folder"

#include <config.h>

#include "peregrine-new-folder.h"

#include "peregrine.h"
#include "peregrine-inline-rename.h"
#include "nautilus-directory.h"
#include "nautilus-file.h"
#include "nautilus-files-view.h"
#include "nautilus-list-base.h"
#include "nautilus-list-base-private.h"
#include "nautilus-view-model.h"

#define REQUESTED_KEY "peregrine-new-folder-requested"
#define WAITING_KEY "peregrine-new-folder-waiting"

/* How long the new folder may take to show up selected in the view. */
#define WAIT_TIMEOUT_MS 5000

static const char *
base_name (gboolean with_items)
{
    /* Translators: the name of a new folder. A second one gets " 2", and
     * so on. */
    return with_items ? P_ ("Selected Items") : P_ ("Untitled Folder");
}

static gboolean
name_is_taken (GFile             *parent,
               NautilusDirectory *directory,
               const char        *name)
{
    g_autoptr (NautilusFile) known = NULL;

    if (directory != NULL)
    {
        known = nautilus_directory_get_file_by_name (directory, name);
        if (known != NULL)
        {
            return TRUE;
        }
    }

    /* The view may not have loaded the folder yet. Only local folders are
     * asked directly: a remote one would block the window. */
    if (g_file_is_native (parent))
    {
        g_autoptr (GFile) child = g_file_get_child_for_display_name (parent, name, NULL);

        return child != NULL && g_file_query_exists (child, NULL);
    }

    return FALSE;
}

/**
 * peregrine_new_folder_free_name:
 * @parent_uri: where the folder is to be made
 * @with_items: whether it is New Folder with Selection
 *
 * Returns: the first free one of "Untitled Folder", "Untitled Folder 2",
 * "Untitled Folder 3"… Should another program take it before the folder is
 * made, upstream's create job still finds a free name (with " (2)").
 */
char *
peregrine_new_folder_free_name (const char *parent_uri,
                                gboolean    with_items)
{
    g_autoptr (GFile) parent = g_file_new_for_uri (parent_uri);
    g_autoptr (NautilusDirectory) directory = nautilus_directory_get (parent);
    const char *base = base_name (with_items);

    if (!name_is_taken (parent, directory, base))
    {
        return g_strdup (base);
    }

    for (guint count = 2; ; count++)
    {
        g_autofree char *name = g_strdup_printf ("%s %u", base, count);

        if (!name_is_taken (parent, directory, name))
        {
            return g_steal_pointer (&name);
        }
    }
}

/**
 * peregrine_new_folder_set_parent:
 * @parent_uri: (inout): the window's folder; replaced by the items' folder
 * @items: (element-type NautilusFile) (nullable): the selected items
 *
 * New Folder with Selection makes the folder beside its items: in the
 * list's tree, inside the open folder that holds them. Items from several
 * folders keep the window's folder, as upstream did.
 */
void
peregrine_new_folder_set_parent (char  **parent_uri,
                                 GList  *items)
{
    g_autoptr (GFile) common = NULL;

    if (items == NULL)
    {
        return;
    }

    for (GList *l = items; l != NULL; l = l->next)
    {
        g_autoptr (GFile) location = nautilus_file_get_location (l->data);
        g_autoptr (GFile) parent = g_file_get_parent (location);

        if (parent == NULL)
        {
            return;
        }
        if (common == NULL)
        {
            common = g_steal_pointer (&parent);
        }
        else if (!g_file_equal (common, parent))
        {
            return;
        }
    }

    g_free (*parent_uri);
    *parent_uri = g_file_get_uri (common);
}

/**
 * peregrine_new_folder_start:
 * @list_base: the view
 * @backing_uri: the window's folder
 * @with_items: whether it is New Folder with Selection
 * @create: upstream's create_new_folder_callback
 * @create_data: its data, the files view
 *
 * Makes the folder with a free name and no dialog.
 *
 * Returns: %FALSE when there is no view to rename in; the caller then shows
 * upstream's dialog.
 */
gboolean
peregrine_new_folder_start (NautilusListBase  *list_base,
                            const char        *backing_uri,
                            gboolean           with_items,
                            NewFolderCallback  create,
                            gpointer           create_data)
{
    g_autofree char *parent_uri = g_strdup (backing_uri);
    g_autofree char *name = NULL;
    GPtrArray *requested;

    if (list_base == NULL || backing_uri == NULL)
    {
        return FALSE;
    }

    if (with_items)
    {
        NautilusViewModel *model = nautilus_list_base_get_model (list_base);
        g_autolist (NautilusFile) items = model != NULL ?
                                          nautilus_view_model_get_selected_files (model, TRUE) :
                                          NULL;

        peregrine_new_folder_set_parent (&parent_uri, items);
    }

    name = peregrine_new_folder_free_name (parent_uri, with_items);

    requested = g_object_get_data (G_OBJECT (list_base), REQUESTED_KEY);
    if (requested == NULL)
    {
        requested = g_ptr_array_new_with_free_func (g_free);
        g_object_set_data_full (G_OBJECT (list_base), REQUESTED_KEY, requested,
                                (GDestroyNotify) g_ptr_array_unref);
    }
    g_ptr_array_add (requested, g_strdup (name));

    g_debug ("new folder \"%s\" in %s", name, parent_uri);
    create (name, with_items, create_data);

    return TRUE;
}

/* Takes @basename's entry from the names asked for on @list_base. A name the
 * create job had to change gets " (2)" after it, so the start is enough. */
static gboolean
take_requested (NautilusListBase *list_base,
                const char       *basename)
{
    GPtrArray *requested = g_object_get_data (G_OBJECT (list_base), REQUESTED_KEY);

    if (requested == NULL || basename == NULL)
    {
        return FALSE;
    }

    for (guint i = 0; i < requested->len; i++)
    {
        const char *name = g_ptr_array_index (requested, i);

        if (g_str_has_prefix (basename, name))
        {
            g_ptr_array_remove_index (requested, i);
            return TRUE;
        }
    }

    return FALSE;
}

typedef struct
{
    NautilusListBase *list_base;
    NautilusViewModel *model;
    NautilusFile *file;
    /* New Folder with Selection: the items being moved into it. */
    GList *items;
    NautilusRenameCallback callback;
    gpointer callback_data;
    gulong selection_handler;
    gulong items_handler;
    guint timeout_id;
    guint idle_id;
} Waiting;

static void
waiting_free (Waiting *self)
{
    g_clear_handle_id (&self->timeout_id, g_source_remove);
    g_clear_handle_id (&self->idle_id, g_source_remove);
    if (self->model != NULL)
    {
        g_clear_signal_handler (&self->selection_handler, self->model);
        g_clear_signal_handler (&self->items_handler, self->model);
    }
    g_clear_weak_pointer (&self->model);
    g_clear_object (&self->file);
    nautilus_file_list_free (self->items);
    g_free (self);
}

static void
stop_waiting (Waiting *self)
{
    /* Frees @self. */
    g_object_set_data (G_OBJECT (self->list_base), WAITING_KEY, NULL);
}

static gboolean
in_view (Waiting      *self,
         NautilusFile *file)
{
    return self->model != NULL && nautilus_view_model_get_item_for_file (self->model, file) != NULL;
}

static gboolean
is_only_selected (Waiting *self)
{
    g_autolist (NautilusFile) selected = nautilus_view_model_get_selected_files (self->model, FALSE);

    return selected != NULL && selected->next == NULL && selected->data == self->file;
}

/* Whether the name can be opened now. A plain new folder waits until the
 * view selects it. With items, the view selects the folder before they are
 * moved in, and when they leave the list GTK may move the selection to a
 * neighbour (the last row's, when it was the last row that left); so the
 * folder is selected here once they are gone. */
static gboolean
is_ready (Waiting *self)
{
    if (!in_view (self, self->file))
    {
        return FALSE;
    }

    if (self->items == NULL)
    {
        return is_only_selected (self);
    }

    for (GList *l = self->items; l != NULL; l = l->next)
    {
        if (in_view (self, l->data))
        {
            return FALSE;
        }
    }

    if (!is_only_selected (self))
    {
        NautilusFilesView *view = NAUTILUS_FILES_VIEW (gtk_widget_get_ancestor (GTK_WIDGET (self->list_base),
                                                                                NAUTILUS_TYPE_FILES_VIEW));

        if (view == NULL)
        {
            return FALSE;
        }
        /* As the user's own choice: the neighbour GTK picked counts as one
         * and would win over an operation's result. */
        nautilus_files_view_set_selection (view,
                                           &(NautilusFileList){ .data = self->file },
                                           NAUTILUS_SELECTION_SOURCE_MANUAL);
    }

    return is_only_selected (self);
}

static gboolean
on_check_idle (gpointer user_data)
{
    Waiting *self = user_data;

    self->idle_id = 0;
    if (is_ready (self))
    {
        NautilusListBase *list_base = self->list_base;
        g_autoptr (NautilusFile) file = g_object_ref (self->file);
        NautilusRenameCallback callback = self->callback;
        gpointer callback_data = self->callback_data;

        stop_waiting (self);
        g_debug ("renaming the new folder in place");
        peregrine_inline_rename_start (list_base, file, callback, callback_data);
    }

    return G_SOURCE_REMOVE;
}

static void
check_soon (Waiting *self)
{
    if (self->idle_id == 0)
    {
        self->idle_id = g_idle_add (on_check_idle, self);
    }
}

static void
on_selection_changed (GtkSelectionModel *model,
                      guint              position,
                      guint              n_items,
                      gpointer           user_data)
{
    check_soon (user_data);
}

static void
on_items_changed (GListModel *model,
                  guint       position,
                  guint       removed,
                  guint       added,
                  gpointer    user_data)
{
    check_soon (user_data);
}

static gboolean
on_timeout (gpointer user_data)
{
    Waiting *self = user_data;

    self->timeout_id = 0;
    g_debug ("the new folder never showed up selected");
    stop_waiting (self);

    return G_SOURCE_REMOVE;
}

/**
 * peregrine_new_folder_created:
 * @list_base: the view
 * @file: what upstream's create job made
 * @items: (element-type NautilusFile) (nullable): the items being moved
 *   into it, for New Folder with Selection
 * @callback: what renames the file
 * @callback_data: data for @callback
 *
 * Called from new_folder_done, which also ends New Document. A folder made
 * by peregrine_new_folder_start opens its name for editing once the view
 * has selected it, at once or after it shows up (upstream's pending_reveal),
 * and, with items, once they have been moved in.
 */
void
peregrine_new_folder_created (NautilusListBase       *list_base,
                              NautilusFile           *file,
                              GList                  *items,
                              NautilusRenameCallback  callback,
                              gpointer                callback_data)
{
    g_autoptr (GFile) location = NULL;
    g_autofree char *basename = NULL;
    Waiting *self;

    if (list_base == NULL || file == NULL)
    {
        return;
    }

    location = nautilus_file_get_location (file);
    basename = g_file_get_basename (location);
    if (!take_requested (list_base, basename))
    {
        return;
    }

    self = g_new0 (Waiting, 1);
    self->list_base = list_base;
    g_set_weak_pointer (&self->model, nautilus_list_base_get_model (list_base));
    self->file = nautilus_file_ref (file);
    self->items = nautilus_file_list_copy (items);
    self->callback = callback;
    self->callback_data = callback_data;
    g_object_set_data_full (G_OBJECT (list_base), WAITING_KEY, self, (GDestroyNotify) waiting_free);

    if (self->model == NULL)
    {
        stop_waiting (self);
        return;
    }

    self->selection_handler = g_signal_connect (self->model, "selection-changed",
                                                G_CALLBACK (on_selection_changed), self);
    self->items_handler = g_signal_connect (self->model, "items-changed",
                                            G_CALLBACK (on_items_changed), self);
    self->timeout_id = g_timeout_add (WAIT_TIMEOUT_MS, on_timeout, self);
    /* Upstream may have selected it already. */
    check_soon (self);
}

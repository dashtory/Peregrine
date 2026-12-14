/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * New Folder: no dialog asks for a name; the folder is made at once as
 * "Untitled Folder" ("Selected Items" for New Folder with Selection, beside
 * the selected items) and its name opens for editing in place. Used from
 * hooks in src/nautilus-files-view.c.
 */

#pragma once

#include "nautilus-new-folder-dialog.h"
#include "nautilus-rename-file-popover.h"
#include "nautilus-types.h"

G_BEGIN_DECLS

gboolean peregrine_new_folder_start      (NautilusListBase        *list_base,
                                          const char              *backing_uri,
                                          gboolean                 with_items,
                                          NewFolderCallback        create,
                                          gpointer                 create_data);
void     peregrine_new_folder_set_parent (char                   **parent_uri,
                                          GList                   *items);
void     peregrine_new_folder_created    (NautilusListBase        *list_base,
                                          NautilusFile            *file,
                                          GList                   *items,
                                          NautilusRenameCallback   callback,
                                          gpointer                 callback_data);

/* For tests. */
char    *peregrine_new_folder_free_name  (const char             *parent_uri,
                                          gboolean                with_items);

G_END_DECLS

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Renaming many items at once, and undoing it.
 */

#pragma once

#include <gio/gio.h>

#include "nautilus-file-undo-operations.h"

G_BEGIN_DECLS

typedef struct
{
    /* The item's name before, and why it was not renamed. */
    char *name;
    char *message;
} PeregrineRenameFailure;

typedef struct
{
    /* Of the items renamed: where they were and where they are now (a
     * folder renamed in the same batch counted), and their names. */
    GPtrArray *old_locations;
    GPtrArray *new_locations;
    GPtrArray *old_names;
    GPtrArray *new_names;
    /* (element-type PeregrineRenameFailure) */
    GPtrArray *failures;
} PeregrineRenameOutcome;

void peregrine_rename_outcome_free (PeregrineRenameOutcome *outcome);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (PeregrineRenameOutcome, peregrine_rename_outcome_free)

PeregrineRenameOutcome *peregrine_batch_rename_run (GFile              **locations,
                                                    const char * const  *new_names,
                                                    guint                n_items,
                                                    GCancellable        *cancellable);

void peregrine_batch_rename_run_async (GFile               **locations,
                                       const char * const   *new_names,
                                       guint                 n_items,
                                       gboolean              record_undo,
                                       GCancellable         *cancellable,
                                       GAsyncReadyCallback   callback,
                                       gpointer              user_data);

PeregrineRenameOutcome *peregrine_batch_rename_run_finish (GAsyncResult *result);

#define PEREGRINE_TYPE_BATCH_RENAME_UNDO (peregrine_batch_rename_undo_get_type ())
G_DECLARE_FINAL_TYPE (PeregrineBatchRenameUndo, peregrine_batch_rename_undo,
                      PEREGRINE, BATCH_RENAME_UNDO, NautilusFileUndoInfo)

NautilusFileUndoInfo *peregrine_batch_rename_undo_new (PeregrineRenameOutcome *outcome);

G_END_DECLS

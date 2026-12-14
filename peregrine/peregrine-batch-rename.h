/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The batch rename dialog, with a list of every item's new name and a
 * template with fields.
 */

#pragma once

#include <adwaita.h>

#include "peregrine-batch-rename-names.h"

G_BEGIN_DECLS

#define PEREGRINE_TYPE_BATCH_RENAME_DIALOG (peregrine_batch_rename_dialog_get_type ())
G_DECLARE_FINAL_TYPE (PeregrineBatchRenameDialog, peregrine_batch_rename_dialog,
                      PEREGRINE, BATCH_RENAME_DIALOG, AdwDialog)

gboolean peregrine_batch_rename_present (GList     *selection,
                                         GtkWidget *parent);

/* For tests. */
PeregrineBatchRenameDialog *peregrine_batch_rename_get_dialog (void);
GtkWidget *peregrine_batch_rename_dialog_get_widget (PeregrineBatchRenameDialog *self,
                                                     const char                 *name);
gboolean peregrine_batch_rename_dialog_is_ready (PeregrineBatchRenameDialog *self);
gboolean peregrine_batch_rename_dialog_can_rename (PeregrineBatchRenameDialog *self);
const char * const *peregrine_batch_rename_dialog_get_new_names (PeregrineBatchRenameDialog *self);
PeregrineRenameProblem peregrine_batch_rename_dialog_get_problem (PeregrineBatchRenameDialog *self,
                                                                  guint                       index);
AdwDialog *peregrine_batch_rename_get_alert (void);
void peregrine_batch_rename_set_now (GDateTime *now);

G_END_DECLS

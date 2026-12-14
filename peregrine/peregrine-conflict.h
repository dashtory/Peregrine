/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The conflict dialog: when a copy or a move meets an item of the same
 * name, a short alert offers Keep Both, Cancel and Replace (Merge too when
 * a folder meets a folder; Skip in place of Keep Both while Alt is held),
 * with Apply to All. Keep Both names the item "name 2.ext". Used from hooks
 * in src/nautilus-file-operations.c, which runs it from the job's thread.
 */

#pragma once

#include <adwaita.h>
#include <gio/gio.h>

#include "nautilus-operations-ui-manager.h"

G_BEGIN_DECLS

/* FileConflictResponse ids beyond upstream's ConflictResponse: Replace when
 * the existing item is a folder, which is removed whole first (upstream
 * merged into it). */
#define PEREGRINE_CONFLICT_RESPONSE_REPLACE_WHOLE 100

typedef struct
{
    char *heading;
    char *body;
    /* A folder meets a folder: Merge is offered. */
    gboolean can_merge;
    /* The existing item is a folder: Replace removes it whole. */
    gboolean replaces_folder;
    /* More conflicts may follow: Apply to All is offered. */
    gboolean several;
    /* The name Keep Both gives, in the destination's folder. */
    char *keep_both_name;
} PeregrineConflict;

void peregrine_conflict_free (PeregrineConflict *conflict);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (PeregrineConflict, peregrine_conflict_free)

char  *peregrine_filename_for_keep_both (const char   *name,
                                         int           count,
                                         int           max_length,
                                         gboolean      ignore_extension);
GFile *peregrine_keep_both_target       (GFile        *dest,
                                         gboolean      is_folder,
                                         GCancellable *cancellable);

PeregrineConflict *peregrine_conflict_new (GFile        *src,
                                           GFile        *dest,
                                           gboolean      is_move,
                                           gboolean      several,
                                           GCancellable *cancellable);

const char           *peregrine_conflict_get_default (const PeregrineConflict *conflict);
FileConflictResponse *peregrine_conflict_answer      (const PeregrineConflict *conflict,
                                                      const char              *response,
                                                      gboolean                 alt_held,
                                                      gboolean                 apply_to_all);

FileConflictResponse *peregrine_conflict_ask (GtkWindow    *parent_window,
                                              gboolean      start_inactive,
                                              GFile        *src,
                                              GFile        *dest,
                                              gboolean      is_move,
                                              gboolean      several,
                                              GCancellable *cancellable);

gboolean peregrine_conflict_remove_destination (GFile         *dest,
                                                GCancellable  *cancellable,
                                                GError       **error);

/* For tests: answer conflicts without a dialog (called in the job's
 * thread), and the dialog on screen, if any. */
typedef FileConflictResponse *(*PeregrineConflictAnswerFunc) (const PeregrineConflict *conflict,
                                                                 gpointer                    user_data);
void       peregrine_conflict_set_answer_func_for_test (PeregrineConflictAnswerFunc func,
                                                        gpointer                    user_data);
AdwDialog *peregrine_conflict_get_dialog               (void);
gboolean   peregrine_conflict_get_alt_held             (void);

G_END_DECLS

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Peregrine's undo manager keeps every step; it implements
 * src/nautilus-file-undo-manager.h in place of upstream's single-step one.
 * These are what it adds to that interface.
 */

#pragma once

#include <gio/gio.h>

#include "nautilus-types.h"

G_BEGIN_DECLS

/* The most steps kept for undo; older ones are forgotten. */
#define PEREGRINE_UNDO_MAX_STEPS 50

NautilusFileUndoInfo *peregrine_undo_manager_get_undo_info (void);
NautilusFileUndoInfo *peregrine_undo_manager_get_redo_info (void);
guint peregrine_undo_manager_get_undo_count (void);
guint peregrine_undo_manager_get_redo_count (void);

void peregrine_undo_manager_update_menu (GActionMap *window,
                                         GMenu      *section);

G_END_DECLS

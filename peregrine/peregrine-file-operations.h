/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Peregrine's behaviour of file operations, called from hooks in
 * src/nautilus-file-operations.c and src/nautilus-window.c.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

gboolean peregrine_empty_trash_needs_confirmation (gboolean requested);
gboolean peregrine_shows_operation_toasts (void);

G_END_DECLS

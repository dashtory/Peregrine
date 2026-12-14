/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Renaming in place: the name of the file turns into a text field on its
 * row or under its icon. Used from hooks in src/nautilus-files-view.c (F2
 * and the Rename item) and src/nautilus-list-base.c (a second, slow click
 * on the name of the only selected file).
 */

#pragma once

#include <adwaita.h>

#include "nautilus-rename-file-popover.h"
#include "nautilus-types.h"

G_BEGIN_DECLS

#define PEREGRINE_INLINE_RENAME_CLASS "peregrine-inline-rename"

gboolean peregrine_inline_rename_start      (NautilusListBase       *list_base,
                                             NautilusFile           *file,
                                             NautilusRenameCallback  callback,
                                             gpointer                callback_data);
void     peregrine_inline_rename_track_cell (NautilusViewCell       *cell);

/* For tests. */
GtkWidget *peregrine_inline_rename_get_field     (NautilusListBase *list_base);
GtkWidget *peregrine_inline_rename_get_feedback  (NautilusListBase *list_base);
AdwDialog *peregrine_inline_rename_get_alert     (NautilusListBase *list_base);
void       peregrine_inline_rename_cancel        (NautilusListBase *list_base);
guint      peregrine_inline_rename_slow_click_ms (void);

G_END_DECLS

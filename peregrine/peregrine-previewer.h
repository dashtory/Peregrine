/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The preview window. It implements upstream's src/nautilus-previewer.h,
 * built instead of src/nautilus-previewer.c, which handed the file to Sushi
 * over D-Bus. These functions are for tests.
 */

#pragma once

#include <gtk/gtk.h>

#include "peregrine-preview-content.h"

G_BEGIN_DECLS

GtkWindow               *peregrine_previewer_get_window  (void);
PeregrinePreviewContent *peregrine_previewer_get_content (void);

GtkButton                  *peregrine_previewer_get_open_button (void);

guint peregrine_previewer_get_n_items (void);
guint peregrine_previewer_get_current (void);

void                        peregrine_previewer_move        (GtkDirectionType direction);

void        peregrine_previewer_show_sheet (gboolean show);
GListModel *peregrine_previewer_get_sheet  (void);

G_END_DECLS

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Right and Left in the list view's tree. Used from a hook in
 * src/nautilus-list-view.c.
 */

#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

gboolean peregrine_tree_keys_press (GtkColumnView *column_view,
                                    guint          keyval);

G_END_DECLS

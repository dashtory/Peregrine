/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Where a drop on a row of the list view's tree goes: used from hooks in
 * src/nautilus-list-base.c.
 */

#pragma once

#include "nautilus-file.h"
#include "nautilus-view-cell.h"
#include "nautilus-view-item.h"

G_BEGIN_DECLS

NautilusViewItem *peregrine_tree_drop_get_item        (NautilusViewCell *cell,
                                                       const GValue     *value);
void              peregrine_tree_drop_leave           (NautilusViewCell *cell);
gboolean          peregrine_tree_drop_is_into_dragged (NautilusFile     *file,
                                                       const GValue     *value);

G_END_DECLS

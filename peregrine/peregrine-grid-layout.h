/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The grid's layout: columns of one fixed width per icon size, packed at
 * the start of the view, set up from peregrine_list_stripes_track_cell().
 */

#pragma once

#include "nautilus-view-cell.h"

G_BEGIN_DECLS

void peregrine_grid_layout_track_cell (NautilusViewCell *cell);

G_END_DECLS

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The hit area in the grid: an item takes the pointer only on its icon and
 * on its name, set up from peregrine_list_stripes_track_cell().
 */

#pragma once

#include "nautilus-view-cell.h"

G_BEGIN_DECLS

void peregrine_grid_hit_track_cell          (NautilusViewCell *cell);

/* Tests: as if a button had been pressed on @cell and not yet released;
 * NULL to clear. */
void peregrine_grid_hit_set_pressed_for_test (GtkWidget        *cell);

G_END_DECLS

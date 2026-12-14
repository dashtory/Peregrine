/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Alternating row backgrounds and joined selection in list view, set up
 * from a hook in src/nautilus-list-base.c.
 */

#pragma once

#include "nautilus-view-cell.h"

G_BEGIN_DECLS

/* Style classes of list view rows, styled in peregrine.css: at odd positions;
 * selected with the row above, or below, selected too. */
#define PEREGRINE_ROW_ODD_CLASS "peregrine-row-odd"
#define PEREGRINE_ROW_JOINS_ABOVE_CLASS "peregrine-row-joins-above"
#define PEREGRINE_ROW_JOINS_BELOW_CLASS "peregrine-row-joins-below"

void peregrine_list_stripes_track_cell   (NautilusViewCell *cell);
void peregrine_list_stripes_update_joins (GtkWidget        *list_view);

G_END_DECLS

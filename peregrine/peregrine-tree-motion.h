/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Folders sliding open and closed in the list view's tree.
 */

#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

/* CSS name of the layer that draws the motion over the list, and the data
 * key of its AdwAnimation on it; for tests. */
#define PEREGRINE_TREE_MOTION_CSS_NAME "peregrine-tree-motion"
#define PEREGRINE_TREE_MOTION_ANIMATION_KEY "peregrine-tree-motion-animation"

void peregrine_tree_motion_track (GtkColumnView *column_view);

G_END_DECLS

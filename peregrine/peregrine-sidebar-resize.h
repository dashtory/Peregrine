/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The sidebar's edge can be dragged to set its width; dragged far enough
 * towards the sidebar, it hides the sidebar. Used from
 * peregrine_sidebar_install.
 */

#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

#define PEREGRINE_SIDEBAR_MIN_WIDTH 140
#define PEREGRINE_SIDEBAR_MAX_WIDTH 400
/* A drag that leaves less than this hides the sidebar. */
#define PEREGRINE_SIDEBAR_HIDE_WIDTH 70

void     peregrine_sidebar_resize_attach (AdwOverlaySplitView *split_view);

/* What the drag gesture does, for tests: a press at (@x, @y) in the split
 * view's coordinates, a move by @offset_x from it, and the release. */
gboolean peregrine_sidebar_resize_begin_for_test  (AdwOverlaySplitView *split_view,
                                                   double               x,
                                                   double               y);
void     peregrine_sidebar_resize_update_for_test (AdwOverlaySplitView *split_view,
                                                   double               offset_x);
void     peregrine_sidebar_resize_end_for_test    (AdwOverlaySplitView *split_view);

G_END_DECLS

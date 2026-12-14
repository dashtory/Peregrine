/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Live selection while dragging a selection rectangle in the list and grid
 * views, set up from peregrine/peregrine-list-stripes.c.
 */

#pragma once

#include "nautilus-view-cell.h"

G_BEGIN_DECLS

/* Style classes of list rows and grid items while a selection rectangle is
 * dragged, styled in peregrine.css: the item will be selected, or unselected,
 * when the rectangle is let go, unlike now. */
#define PEREGRINE_RUBBERBAND_SELECTED_CLASS "peregrine-rubberband-selected"
#define PEREGRINE_RUBBERBAND_UNSELECTED_CLASS "peregrine-rubberband-unselected"

void     peregrine_rubberband_track_cell   (NautilusViewCell  *cell);

gboolean peregrine_rubberband_is_selected  (GtkWidget         *view,
                                            GtkSelectionModel *selection,
                                            guint              position);

gboolean peregrine_rubberband_press_starts_band (NautilusViewCell *cell,
                                                 GtkGesture       *gesture,
                                                 double            x,
                                                 double            y);

/* For tests: a rectangle dragged in @view from (@start_x, @start_y) to
 * (@x, @y), in @view's coordinates at its current scroll, with @modifiers
 * held, as if GTK's own rectangle were there; @active FALSE lets it go. */
void     peregrine_rubberband_set_for_test (GtkWidget       *view,
                                            gboolean         active,
                                            double           start_x,
                                            double           start_y,
                                            double           x,
                                            double           y,
                                            GdkModifierType  modifiers);

G_END_DECLS

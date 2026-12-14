/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

void peregrine_smooth_scroll_attach (GtkScrolledWindow *scrolled_window);
void peregrine_smooth_scroll_track (GtkWidget *widget);

gboolean peregrine_smooth_scroll_wheel (GtkScrolledWindow *scrolled_window,
                                        double             delta_x,
                                        double             delta_y);

G_END_DECLS

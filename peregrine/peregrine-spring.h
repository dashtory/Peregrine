/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Spring-loaded folders: a folder that a drag rests on blinks before it
 * opens. Used from a hook in src/nautilus-list-base.c and from Peregrine's
 * sidebar.
 */

#pragma once

#include <gtk/gtk.h>

#include "nautilus-view-cell.h"

G_BEGIN_DECLS

#define PEREGRINE_SPRING_BLINK_CLASS "peregrine-spring-blink"
/* How long the drag rests on a folder before the folder blinks, how long
 * each half of a blink lasts, and how many times it blinks. */
#define PEREGRINE_SPRING_DELAY_MS 700
#define PEREGRINE_SPRING_BLINK_MS 80
#define PEREGRINE_SPRING_BLINKS 3

guint peregrine_spring_add          (GtkWidget          *widget,
                                     GSourceOnceFunc     open,
                                     gpointer            user_data);
guint peregrine_spring_add_for_cell (NautilusViewCell   *cell,
                                     GSourceOnceFunc     open);
void  peregrine_spring_attach_hover (NautilusViewCell   *cell,
                                     GtkWidget          *hover_target,
                                     GtkEventController *controller);

G_END_DECLS

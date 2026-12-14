/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Badges on file icons: a small emblem on the icon's lower corner instead of
 * upstream's emblems after the name.
 */

#pragma once

#include <gtk/gtk.h>

#include "nautilus-file.h"

G_BEGIN_DECLS

typedef enum
{
    PEREGRINE_BADGE_NONE = 0,
    PEREGRINE_BADGE_LINK = 1 << 0,
    PEREGRINE_BADGE_NO_ACCESS = 1 << 1,
    PEREGRINE_BADGE_READ_ONLY = 1 << 2,
} PeregrineBadges;

/* The icon flags the views ask for: a mount root shows its mount's icon. */
#define PEREGRINE_VIEW_ICON_FLAGS NAUTILUS_FILE_ICON_FLAGS_USE_MOUNT_ICON

PeregrineBadges peregrine_icon_badges_for_file  (NautilusFile       *file);

gboolean        peregrine_icon_badges_update   (GtkWidget       *image,
                                                NautilusFile    *file);
PeregrineBadges peregrine_icon_badges_get      (GtkWidget       *image);
gboolean        peregrine_icon_badges_get_rect (GtkWidget       *image,
                                                PeregrineBadges  badge,
                                                graphene_rect_t *rect);
void            peregrine_icon_badges_snapshot (GtkWidget       *image,
                                                GtkSnapshot     *snapshot);

G_END_DECLS

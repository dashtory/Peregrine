/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The system's appearance settings in the flatpak: icon theme, font, text
 * scaling, title bar buttons and the like come from the desktop through the
 * Settings portal, as in any sandboxed GTK application.
 */

#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

void peregrine_system_settings_init (void);

/* Exposed for tests. */
void peregrine_system_settings_follow_display (GtkSettings *settings);

G_END_DECLS

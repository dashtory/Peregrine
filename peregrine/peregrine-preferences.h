/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>
#include <gio/gio.h>

G_BEGIN_DECLS

#define PEREGRINE_PREFERENCES_ANIMATIONS "animations"
#define PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH "confirm-empty-trash"
#define PEREGRINE_PREFERENCES_OWN_SIDEBAR "own-sidebar"
#define PEREGRINE_PREFERENCES_OPERATION_TOASTS "operation-toasts"
#define PEREGRINE_PREFERENCES_SMOOTH_SCROLLING "smooth-scrolling"
#define PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS "sidebar-hidden-items"
#define PEREGRINE_PREFERENCES_SIDEBAR_FAVORITES_ORDER "sidebar-favorites-order"
#define PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS "sidebar-collapsed-sections"
#define PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS "sidebar-hidden-drive-kinds"
#define PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES "sidebar-other-drives"
#define PEREGRINE_PREFERENCES_SIDEBAR_WIDTH "sidebar-width"
#define PEREGRINE_PREFERENCES_TYPE_TO_SEARCH "type-to-search"
#define PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE "warn-extension-change"

GSettings *peregrine_preferences_get (void);

void peregrine_preferences_set_in_strv (const char *key,
                                        const char *value,
                                        gboolean    present);

void peregrine_preferences_dialog_setup (AdwPreferencesDialog *dialog);

void peregrine_preferences_apply_animations (void);

G_END_DECLS

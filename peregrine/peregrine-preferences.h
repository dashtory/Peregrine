/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>
#include <gio/gio.h>

G_BEGIN_DECLS

#define PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH "confirm-empty-trash"
#define PEREGRINE_PREFERENCES_OPERATION_TOASTS "operation-toasts"

GSettings *peregrine_preferences_get (void);

void peregrine_preferences_dialog_setup (AdwPreferencesDialog *dialog);

G_END_DECLS

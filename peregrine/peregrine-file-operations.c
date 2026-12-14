/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-file-operations.h"

#include "peregrine-preferences.h"

/**
 * peregrine_empty_trash_needs_confirmation:
 * @requested: whether the caller asked for a confirmation
 *
 * Callers that do not ask (such as D-Bus clients that confirmed themselves)
 * are left alone; otherwise the user's setting decides.
 *
 * Returns: whether to ask before emptying the Trash.
 */
gboolean
peregrine_empty_trash_needs_confirmation (gboolean requested)
{
    return requested &&
           g_settings_get_boolean (peregrine_preferences_get (),
                                   PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH);
}

/**
 * peregrine_shows_operation_toasts:
 *
 * By default the window says nothing when files have been moved, copied,
 * trashed or deleted; upstream shows a notification at the bottom of the
 * window, some with an Undo button. Undo stays in the menu and on its key
 * either way.
 *
 * Returns: whether the window shows those notifications.
 */
gboolean
peregrine_shows_operation_toasts (void)
{
    return g_settings_get_boolean (peregrine_preferences_get (),
                                   PEREGRINE_PREFERENCES_OPERATION_TOASTS);
}

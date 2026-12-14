/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-preferences.h"

/**
 * peregrine_preferences_get:
 *
 * Peregrine's settings. Upstream keys keep their meaning: behaviour that
 * differs from upstream gets a key here instead.
 *
 * Returns: (transfer none): the settings for the `.extra` schema.
 */
GSettings *
peregrine_preferences_get (void)
{
    static GSettings *settings = NULL;

    if (settings == NULL)
    {
        settings = g_settings_new (SETTINGS_SCHEMA_ID ".extra");
    }

    return settings;
}

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The desktop's own keys that Nautilus reads itself, in the flatpak: the
 * clock format and the Trash's privacy keys come from the Settings portal,
 * since the sandbox's GSettings holds only the schemas' defaults.
 */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

void peregrine_desktop_keys_init (GSettings **interface,
                                  GSettings **privacy);

gboolean peregrine_desktop_keys_uses_24_hour_clock (void);

/* Exposed for tests. */
GSettings *peregrine_desktop_keys_new_from_portal (GDBusConnection *bus,
                                                   const char      *schema_id);
void peregrine_desktop_keys_follow_portal (GDBusConnection  *bus,
                                           GSettings       **interface,
                                           GSettings       **privacy);

G_END_DECLS

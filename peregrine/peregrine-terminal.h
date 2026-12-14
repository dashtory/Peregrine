/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Open in Terminal: opens the user's default terminal in a folder. It
 * stands behind upstream's actions view.console and
 * view.current-directory-console, which spoke only to GNOME Console.
 */

#pragma once

#include <gtk/gtk.h>

#include "nautilus-types.h"

G_BEGIN_DECLS

void peregrine_terminal_init (void);

gboolean peregrine_terminal_can_open (NautilusFile *folder);
void peregrine_terminal_open (NautilusFile *folder,
                              GtkWindow    *parent);

/* Exposed for tests. */
GStrv peregrine_terminal_read_preferred (const char * const *config_dirs,
                                         const char * const *data_dirs,
                                         const char * const *desktops);
const char *peregrine_terminal_pick_bus_name (const char * const *preferred,
                                              GHashTable         *reachable);
gboolean peregrine_terminal_has_dbus_terminal (void);
void peregrine_terminal_set_sandboxed_for_testing (gboolean sandboxed);

G_END_DECLS

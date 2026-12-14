/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The computer view: a virtual folder named after the host that lists the
 * system disk, every mounted volume and Network.
 */

#pragma once

#include "nautilus-directory.h"

G_BEGIN_DECLS

/* Like upstream's x-network-view: GIO knows nothing of it, so only
 * NautilusDirectory and NautilusFile can open it. */
#define PEREGRINE_SCHEME_COMPUTER_VIEW "x-computer-view"
#define PEREGRINE_COMPUTER_VIEW_URI PEREGRINE_SCHEME_COMPUTER_VIEW ":///"

#define PEREGRINE_COMPUTER_DIRECTORY_PROVIDER_NAME "computer-directory-provider"

#define PEREGRINE_TYPE_COMPUTER_DIRECTORY (peregrine_computer_directory_get_type ())
G_DECLARE_FINAL_TYPE (PeregrineComputerDirectory, peregrine_computer_directory,
                      PEREGRINE, COMPUTER_DIRECTORY, NautilusDirectory)

const char *peregrine_computer_get_name        (void);
char       *peregrine_computer_get_system_name (void);

void peregrine_computer_directory_add_for_test        (GFile   *location);
void peregrine_computer_directory_add_volume_for_test (GVolume *volume);

G_END_DECLS

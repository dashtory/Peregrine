/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * An unmounted volume in the computer view: a file of the view's own that
 * mounts its volume when opened.
 */

#pragma once

#include "nautilus-directory.h"
#include "nautilus-file.h"

#include "peregrine-sidebar-model.h"

G_BEGIN_DECLS

#define PEREGRINE_TYPE_VOLUME_FILE (peregrine_volume_file_get_type ())

GType                     peregrine_volume_file_get_type (void);

NautilusFile         *peregrine_volume_file_get      (NautilusDirectory    *directory,
                                                      PeregrineSidebarItem *item);
PeregrineSidebarItem *peregrine_volume_file_get_item (NautilusFile         *file);
gboolean              peregrine_is_unmounted_volume  (NautilusFile         *file);

G_END_DECLS

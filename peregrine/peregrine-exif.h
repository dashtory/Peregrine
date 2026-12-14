/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The date a photo was taken, from its EXIF data, for the batch rename's
 * template.
 */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

GDateTime *peregrine_exif_read_date_taken (GInputStream *stream,
                                           GCancellable *cancellable);

GDateTime *peregrine_exif_get_date_taken (GFile        *file,
                                          GCancellable *cancellable);

G_END_DECLS

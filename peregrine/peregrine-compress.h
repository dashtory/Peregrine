/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Compress and extract without asking for a name:
 * "Compress “name”" makes "name.zip" at once ("Archive.zip" for several
 * items, "Archive 2.zip" when that is taken), and an extracted item that
 * meets a taken name is called "name 2". Used from hooks in
 * src/nautilus-files-view.c and src/nautilus-file-operations.c.
 */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

char  *peregrine_compress_archive_name (GList      *items);
GFile *peregrine_compress_target       (GFile      *parent,
                                        const char *name);
GFile *peregrine_compress_target_for   (GList      *items,
                                        const char *backing_uri);
char  *peregrine_compress_label        (GList      *items);

GFile *peregrine_extract_destination   (GFile      *directory,
                                        const char *basename,
                                        gboolean    is_folder);

G_END_DECLS

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Duplicate and Copy Path: copies made in their own folder are named
 * "name copy.ext", "name copy 2.ext", …, and the paths of files can be
 * copied as text. Used from hooks in src/nautilus-file-operations.c and
 * src/nautilus-files-view.c.
 */

#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

char *peregrine_filename_for_copy (const char *name,
                                   int         count_increment,
                                   int         max_length,
                                   gboolean    ignore_extension);

char *peregrine_pathnames      (GList     *files);
void  peregrine_copy_pathnames (GtkWidget *widget,
                                GList     *files);

G_END_DECLS

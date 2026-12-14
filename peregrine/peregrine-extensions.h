/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Where extensions are loaded from: Peregrine's own directory, then the
 * directory the system's extensions for Nautilus are installed into.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* The modules in @dirs, in that order and by name within each directory.
 * A file name already found in an earlier directory is left out, and so
 * are the names in @replaced after the first directory: a module that
 * Peregrine ships is not loaded a second time from the system's copy,
 * which may have another name. Missing directories are passed over. */
GStrv peregrine_extensions_list_modules (const char * const *dirs,
                                         const char * const *replaced);

typedef void (*PeregrineExtensionsLoadFunc) (const char *path);

/* Calls @load with the path of every module in Peregrine's directory and
 * in the system's. */
void  peregrine_extensions_load         (PeregrineExtensionsLoadFunc load);

G_END_DECLS

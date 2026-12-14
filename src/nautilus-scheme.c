/*
 * SPDX-FileCopyrightText: 2024 Peter Eisenmann <p3732@getgoogleoff.me>
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "nautilus-scheme.h"

#include <glib.h>

#include "peregrine/peregrine-computer-directory.h"

gboolean
nautilus_scheme_is_internal (const char *scheme)
{
    return g_str_equal (scheme, SCHEME_BURN) ||
           g_str_equal (scheme, SCHEME_NETWORK) ||
           g_str_equal (scheme, SCHEME_NETWORK_VIEW) ||
           g_str_equal (scheme, SCHEME_RECENT) ||
           g_str_equal (scheme, SCHEME_SEARCH) ||
           g_str_equal (scheme, SCHEME_STARRED) ||
           g_str_equal (scheme, SCHEME_TRASH) ||
           g_str_equal (scheme, PEREGRINE_SCHEME_COMPUTER_VIEW) /* peregrine: computer view */;
}

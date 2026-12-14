/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <gtk/gtk.h>

#include "nautilus-query-editor.h"

G_BEGIN_DECLS

void     peregrine_type_select_attach          (GtkWidget           *files_view);

void     peregrine_type_select_set_interceptor (NautilusQueryEditor *editor,
                                                GtkWidget           *window);

gboolean peregrine_type_select_matches         (const char          *name,
                                                const char          *typed);

void     peregrine_type_select_set_timeout_for_test (guint timeout);

G_END_DECLS

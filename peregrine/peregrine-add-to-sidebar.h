/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pin to Sidebar: selected folders go to the end of Favorites. Used from a
 * hook in src/nautilus-files-view.c.
 */

#pragma once

#include <gio/gio.h>

#include "nautilus-bookmark-list.h"
#include "nautilus-files-view.h"

G_BEGIN_DECLS

gboolean peregrine_add_to_sidebar_possible (NautilusBookmarkList *bookmarks,
                                            GList                *files);
void     peregrine_add_to_sidebar          (NautilusBookmarkList *bookmarks,
                                            GList                *files);
void     peregrine_add_to_sidebar_action   (GSimpleAction        *action,
                                            GVariant             *parameter,
                                            gpointer              view);
gboolean peregrine_add_to_sidebar_enabled  (NautilusFilesView    *view,
                                            gboolean              browse,
                                            GList                *selection);

G_END_DECLS

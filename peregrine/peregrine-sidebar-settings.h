/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The Sidebar page of Preferences: a checkbox per item of Peregrine's
 * sidebar that can be shown or hidden.
 */

#pragma once

#include <adwaita.h>

#include "nautilus-bookmark-list.h"

G_BEGIN_DECLS

AdwPreferencesPage *peregrine_sidebar_settings_page_new (NautilusBookmarkList *bookmarks);

G_END_DECLS

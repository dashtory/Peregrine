/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Peregrine's sidebar. It replaces upstream's NautilusSidebar in windows
 * and file choosers through hooks in src/nautilus-window.c and
 * src/nautilus-file-chooser.c; upstream's widget stays untouched.
 */

#pragma once

#include <adwaita.h>

#include "peregrine-sidebar-model.h"
#include "nautilus-types.h"

G_BEGIN_DECLS

#define PEREGRINE_TYPE_SIDEBAR (peregrine_sidebar_get_type ())
G_DECLARE_FINAL_TYPE (PeregrineSidebar, peregrine_sidebar,
                      PEREGRINE, SIDEBAR, AdwBin)

GtkWidget          *peregrine_sidebar_new             (PeregrineSidebarModel  *model);
GtkListBox         *peregrine_sidebar_get_list_box    (PeregrineSidebar       *self);
NautilusWindowSlot *peregrine_sidebar_get_window_slot (PeregrineSidebar       *self);
GMenuModel         *peregrine_sidebar_get_item_menu   (PeregrineSidebar       *self,
                                                       const char             *id);
GdkDragAction       peregrine_sidebar_get_drop_action (PeregrineSidebar       *self,
                                                       const GValue           *value,
                                                       double                  y,
                                                       char                  **target_id,
                                                       int                    *favorites_index);
gboolean            peregrine_sidebar_drop            (PeregrineSidebar       *self,
                                                       const GValue           *value,
                                                       double                  y,
                                                       GdkDragAction           action);
GdkDragAction       peregrine_sidebar_drag_motion     (PeregrineSidebar       *self,
                                                       const GValue           *value,
                                                       double                  y);
void                peregrine_sidebar_drag_leave      (PeregrineSidebar       *self);
void                peregrine_sidebar_begin_row_drag  (PeregrineSidebar       *self,
                                                       const char             *id);
void                peregrine_sidebar_end_row_drag    (PeregrineSidebar       *self);

void peregrine_sidebar_install (GtkWidget *window,
                                GtkWidget *upstream_sidebar);
void peregrine_sidebar_install_in_chooser (GtkWidget *upstream_sidebar,
                                           GtkWidget *slot_container);
gboolean peregrine_sidebar_toggles_when_wide (void);

G_END_DECLS

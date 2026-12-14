/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Items of Peregrine's sidebar, built from upstream's data sources:
 * built-in places, NautilusBookmarkList, GVolumeMonitor and
 * libcloudproviders.
 */

#pragma once

#include <gio/gio.h>

#include "nautilus-bookmark-list.h"

G_BEGIN_DECLS

typedef enum
{
    PEREGRINE_SIDEBAR_SECTION_FAVORITES,
    PEREGRINE_SIDEBAR_SECTION_LOCATIONS,
    PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES,
} PeregrineSidebarSection;

typedef enum
{
    PEREGRINE_SIDEBAR_ITEM_HEADER,
    PEREGRINE_SIDEBAR_ITEM_PLACE,
    PEREGRINE_SIDEBAR_ITEM_BOOKMARK,
    PEREGRINE_SIDEBAR_ITEM_DRIVE,
    PEREGRINE_SIDEBAR_ITEM_CLOUD,
} PeregrineSidebarItemKind;

/* Kinds of drives the user can list or leave out as a group in Settings;
 * cloud accounts count as one kind. The nicks are the values of the
 * `sidebar-hidden-drive-kinds` key. */
typedef enum
{
    PEREGRINE_SIDEBAR_DRIVE_NONE,
    PEREGRINE_SIDEBAR_DRIVE_INTERNAL,
    PEREGRINE_SIDEBAR_DRIVE_EXTERNAL,
    PEREGRINE_SIDEBAR_DRIVE_REMOVABLE,
    PEREGRINE_SIDEBAR_DRIVE_SERVER,
    PEREGRINE_SIDEBAR_DRIVE_CLOUD,
} PeregrineSidebarDriveKind;

#define PEREGRINE_TYPE_SIDEBAR_ITEM (peregrine_sidebar_item_get_type ())
G_DECLARE_FINAL_TYPE (PeregrineSidebarItem, peregrine_sidebar_item,
                      PEREGRINE, SIDEBAR_ITEM, GObject)

PeregrineSidebarSection    peregrine_sidebar_item_get_section       (PeregrineSidebarItem *self);
PeregrineSidebarItemKind   peregrine_sidebar_item_get_kind          (PeregrineSidebarItem *self);
PeregrineSidebarDriveKind  peregrine_sidebar_item_get_drive_kind    (PeregrineSidebarItem *self);
const char                *peregrine_sidebar_item_get_id            (PeregrineSidebarItem *self);
const char                *peregrine_sidebar_item_get_label         (PeregrineSidebarItem *self);
GIcon                     *peregrine_sidebar_item_get_icon          (PeregrineSidebarItem *self);
GFile                     *peregrine_sidebar_item_get_location      (PeregrineSidebarItem *self);
GVolume                   *peregrine_sidebar_item_get_volume        (PeregrineSidebarItem *self);
GMount                    *peregrine_sidebar_item_get_mount         (PeregrineSidebarItem *self);
GIcon                     *peregrine_sidebar_item_get_end_icon      (PeregrineSidebarItem *self);
GObject                   *peregrine_sidebar_item_get_cloud_account (PeregrineSidebarItem *self);

#define PEREGRINE_TYPE_SIDEBAR_MODEL (peregrine_sidebar_model_get_type ())
G_DECLARE_FINAL_TYPE (PeregrineSidebarModel, peregrine_sidebar_model,
                      PEREGRINE, SIDEBAR_MODEL, GObject)

PeregrineSidebarModel *peregrine_sidebar_model_new           (NautilusBookmarkList  *bookmarks);
GListModel            *peregrine_sidebar_model_get_items     (PeregrineSidebarModel *self);
NautilusBookmarkList  *peregrine_sidebar_model_get_bookmarks (PeregrineSidebarModel *self);
PeregrineSidebarItem  *peregrine_sidebar_model_find          (PeregrineSidebarModel *self,
                                                              const char            *id);

gboolean peregrine_sidebar_model_shows_recent (void);

GStrv peregrine_sidebar_order_favorites (const char * const *ids,
                                         const char * const *saved);

PeregrineSidebarDriveKind  peregrine_sidebar_classify_drive       (gboolean                   is_network,
                                                                   gboolean                   media_removable,
                                                                   gboolean                   external);
const char                *peregrine_sidebar_drive_kind_to_string (PeregrineSidebarDriveKind  kind);
GPtrArray                 *peregrine_sidebar_get_drives           (void);
GPtrArray                 *peregrine_sidebar_get_places           (void);
PeregrineSidebarItem      *peregrine_sidebar_find_place           (GPtrArray                 *places,
                                                                   GFile                     *location);
PeregrineSidebarItem      *peregrine_sidebar_item_new_for_volume  (GVolume                   *volume);

gboolean                peregrine_sidebar_lists             (PeregrineSidebarDriveKind  drive_kind,
                                                             gboolean                   mounted,
                                                             gboolean                   removed,
                                                             const char * const        *hidden_kinds);
PeregrineSidebarSection peregrine_sidebar_section_for_drive (PeregrineSidebarDriveKind  drive_kind,
                                                             gboolean                   mounted,
                                                             gboolean                   removed,
                                                             const char * const        *hidden_kinds);
gboolean                peregrine_sidebar_kind_is_shown     (PeregrineSidebarItem      *item,
                                                             const char * const        *hidden_kinds);
gboolean                peregrine_sidebar_item_is_listed    (PeregrineSidebarItem      *item,
                                                             const char * const        *hidden_items,
                                                             const char * const        *hidden_kinds);

GPtrArray *peregrine_sidebar_get_system_folders      (void);
gboolean   peregrine_sidebar_is_system_folder        (GFile *location);
char      *peregrine_sidebar_get_folder_id           (GFile *location);
void       peregrine_sidebar_forget_hidden_bookmarks (void);

void peregrine_sidebar_model_add_volume_for_test (GVolume *volume);

G_END_DECLS

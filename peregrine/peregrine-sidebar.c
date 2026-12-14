/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine-sidebar"

#include <config.h>

#include "peregrine-sidebar.h"

#include <glib/gi18n.h>
#include <string.h>
#ifdef HAVE_CLOUDPROVIDERS
#include <cloudproviders.h>
#endif

#include "nautilus-application.h"
#include "nautilus-bookmark.h"
#include "nautilus-dbus-launcher.h"
#include "nautilus-dnd.h"
#include "nautilus-file.h"
#include "nautilus-file-operations.h"
#include "nautilus-global-preferences.h"
#include "nautilus-properties.h"
#include "nautilus-scheme.h"
#include "nautilus-ui-utilities.h"
#include "nautilus-window-slot.h"

#include "peregrine.h"
#include "peregrine-preferences.h"
#include "peregrine-sidebar-resize.h"
#include "peregrine-smooth-scroll.h"
#include "peregrine-spring.h"

#ifdef GDK_WINDOWING_X11
#include <gdk/x11/gdkx.h>
#endif

#define ITEM_KEY "peregrine-sidebar-item"
#define FILE_KEY "peregrine-sidebar-file"
#define CHEVRON_KEY "peregrine-sidebar-chevron"
#define REVEALER_KEY "peregrine-sidebar-revealer"
#define SHIFT_DOWN_CLASS "peregrine-sidebar-shift-down"
#define SHIFT_UP_CLASS "peregrine-sidebar-shift-up"
#define DRAGGED_CLASS "peregrine-sidebar-dragged"
/* The gap a drop opens in Favorites is a row high: keep in step with the
 * rows' height and the shifts in peregrine.css. */
#define GAP_HEIGHT 28
/* Keep in step with the chevron's transition in peregrine.css. */
#define SECTION_ANIMATION_DURATION 200
#define UPSTREAM_SIDEBAR_KEY "peregrine-upstream-sidebar"

struct _PeregrineSidebar
{
    AdwBin parent_instance;

    PeregrineSidebarModel *model;
    GtkCustomFilter *filter;
    GtkFilterListModel *visible_items;
    GtkListBox *list_box;
    GtkWidget *popover;

    NautilusWindowSlot *window_slot;
    GSignalGroup *slot_signals;

    /* In a file chooser: no Trash, nothing opens in a new tab or window,
     * and files dropped on a row are not moved, as upstream sets its
     * sidebar there. */
    gboolean in_chooser;

    GStrv hidden_items;
    GStrv collapsed_sections;
    GStrv hidden_drive_kinds;
    gboolean other_drives;

    /* A section sliding closed: its rows go when the animation ends. */
    guint collapse_timeout_id;
    PeregrineSidebarSection collapsing_section;
    /* A section just expanded: its new rows slide open. */
    guint reveal_idle_id;
    PeregrineSidebarSection revealing_section;

    /* The focused row while the model rebuilds, which recreates rows. */
    char *focus_id;
    int focus_index;

    /* A drag over the sidebar. Rows can be recreated meanwhile, so the
     * hovered one is known by its item's id. */
    gboolean dragging_over;
    gboolean drop_folders_known;
    gboolean drop_folders;
    guint hover_timer_id;
    char *hover_id;
    graphene_point_t hover_start;

    /* Favorites make room where a drop would insert: the gap is before the
     * row at @gap_index of the list box, or -1. A row of Favorites being
     * dragged is not drawn, and its own place is the gap when no other
     * is. */
    int gap_index;
    int gap_favorites_index;
    char *dragged_id;
    /* After a drop, the rows stay where they were drawn until the model's
     * rebuild puts the new ones there. */
    guint settle_timeout_id;
};

G_DEFINE_FINAL_TYPE (PeregrineSidebar, peregrine_sidebar, ADW_TYPE_BIN)

enum
{
    PROP_0,
    PROP_WINDOW_SLOT,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void check_unmount_and_eject (PeregrineSidebarItem *item,
                                     gboolean             *show_unmount,
                                     gboolean             *show_eject);
static void on_drag_begin (GtkDragSource    *source,
                           GdkDrag          *drag,
                           PeregrineSidebar *self);

static const char *
section_name (PeregrineSidebarSection section)
{
    switch (section)
    {
        case PEREGRINE_SIDEBAR_SECTION_FAVORITES:
        {
            return "favorites";
        }

        case PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES:
        {
            return "other-drives";
        }

        case PEREGRINE_SIDEBAR_SECTION_LOCATIONS:
        default:
        {
            return "locations";
        }
    }
}

static gboolean
is_collapsed (PeregrineSidebar        *self,
              PeregrineSidebarSection  section)
{
    return g_strv_contains ((const char * const *) self->collapsed_sections, section_name (section));
}

/* As the chevron shows it: collapsed already while its rows slide closed. */
static gboolean
is_shown_collapsed (PeregrineSidebar        *self,
                    PeregrineSidebarSection  section)
{
    return is_collapsed (self, section) ||
           (self->collapse_timeout_id != 0 && self->collapsing_section == section);
}

static gboolean
filter_item (gpointer object,
             gpointer user_data)
{
    PeregrineSidebar *self = user_data;
    PeregrineSidebarItem *item = object;
    PeregrineSidebarSection section = peregrine_sidebar_item_get_section (item);

    /* Other Drives can be turned off in Settings. */
    if (section == PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES && !self->other_drives)
    {
        return FALSE;
    }

    if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        return TRUE;
    }

    if (self->in_chooser && g_str_equal (peregrine_sidebar_item_get_id (item), "trash"))
    {
        return FALSE;
    }

    if (is_collapsed (self, section))
    {
        return FALSE;
    }

    /* The model put there the drives that Locations leaves out. */
    if (section == PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES)
    {
        return TRUE;
    }

    /* Unmounted volumes, removed items and kinds turned off are left to the
     * computer view and Other Drives. */
    return peregrine_sidebar_item_is_listed (item,
                                             (const char * const *) self->hidden_items,
                                             (const char * const *) self->hidden_drive_kinds);
}

static PeregrineSidebarItem *
get_row_item (GtkListBoxRow *row)
{
    return (row != NULL) ? g_object_get_data (G_OBJECT (row), ITEM_KEY) : NULL;
}

/* The chevron turns in CSS, from the row's class. */
static void
update_header (PeregrineSidebar *self,
               GtkListBoxRow    *row)
{
    PeregrineSidebarItem *item = get_row_item (row);
    GtkWidget *chevron = g_object_get_data (G_OBJECT (row), CHEVRON_KEY);
    gboolean collapsed = is_shown_collapsed (self, peregrine_sidebar_item_get_section (item));

    if (collapsed)
    {
        gtk_widget_add_css_class (GTK_WIDGET (row), "peregrine-sidebar-collapsed");
    }
    else
    {
        gtk_widget_remove_css_class (GTK_WIDGET (row), "peregrine-sidebar-collapsed");
    }
    gtk_accessible_update_state (GTK_ACCESSIBLE (chevron), GTK_ACCESSIBLE_STATE_EXPANDED, !collapsed, -1);
}

static void
update_headers (PeregrineSidebar *self)
{
    for (GtkWidget *row = gtk_widget_get_first_child (GTK_WIDGET (self->list_box));
         row != NULL;
         row = gtk_widget_get_next_sibling (row))
    {
        if (GTK_IS_LIST_BOX_ROW (row) && g_object_get_data (G_OBJECT (row), CHEVRON_KEY) != NULL)
        {
            update_header (self, GTK_LIST_BOX_ROW (row));
        }
    }
}

static void
update_selection (PeregrineSidebar *self)
{
    GListModel *items = G_LIST_MODEL (self->visible_items);
    GFile *location = NULL;

    if (self->window_slot != NULL && !nautilus_window_slot_get_search_global (self->window_slot))
    {
        location = nautilus_window_slot_get_location (self->window_slot);
    }

    for (guint i = 0; location != NULL && i < g_list_model_get_n_items (items); i++)
    {
        g_autoptr (PeregrineSidebarItem) item = g_list_model_get_item (items, i);
        GFile *item_location = peregrine_sidebar_item_get_location (item);

        if (item_location != NULL && g_file_equal (item_location, location))
        {
            gtk_list_box_select_row (self->list_box, gtk_list_box_get_row_at_index (self->list_box, i));
            return;
        }
    }

    gtk_list_box_unselect_all (self->list_box);
}

static void
on_settings_changed (PeregrineSidebar *self)
{
    GSettings *settings = peregrine_preferences_get ();

    g_strfreev (self->hidden_items);
    g_strfreev (self->collapsed_sections);
    g_strfreev (self->hidden_drive_kinds);
    self->hidden_items = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    self->collapsed_sections = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS);
    self->hidden_drive_kinds = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS);
    self->other_drives = g_settings_get_boolean (settings, PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES);

    if (self->filter == NULL)
    {
        return;
    }

    gtk_filter_changed (GTK_FILTER (self->filter), GTK_FILTER_CHANGE_DIFFERENT);

    /* Header rows stay through a filter change; their chevrons follow here. */
    update_headers (self);
}

/* Collapsing and expanding a section */

/* Slides the rows of @section open or closed. Returns whether it has any. */
static gboolean
reveal_section (PeregrineSidebar        *self,
                PeregrineSidebarSection  section,
                gboolean                 reveal)
{
    gboolean found = FALSE;

    for (GtkWidget *row = gtk_widget_get_first_child (GTK_WIDGET (self->list_box));
         row != NULL;
         row = gtk_widget_get_next_sibling (row))
    {
        PeregrineSidebarItem *item = GTK_IS_LIST_BOX_ROW (row) ? get_row_item (GTK_LIST_BOX_ROW (row)) : NULL;
        GtkRevealer *revealer = (item != NULL) ? g_object_get_data (G_OBJECT (row), REVEALER_KEY) : NULL;

        if (revealer != NULL && peregrine_sidebar_item_get_section (item) == section)
        {
            gtk_revealer_set_reveal_child (revealer, reveal);
            found = TRUE;
        }
    }

    return found;
}

static void
finish_collapse (PeregrineSidebar *self)
{
    if (self->collapse_timeout_id == 0)
    {
        return;
    }

    g_clear_handle_id (&self->collapse_timeout_id, g_source_remove);
    peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS,
                                       section_name (self->collapsing_section), TRUE);
}

static gboolean
on_collapse_timeout (gpointer user_data)
{
    PeregrineSidebar *self = user_data;

    self->collapse_timeout_id = 0;
    peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS,
                                       section_name (self->collapsing_section), TRUE);

    return G_SOURCE_REMOVE;
}

static void
on_reveal_idle (gpointer user_data)
{
    PeregrineSidebar *self = user_data;

    self->reveal_idle_id = 0;
}

static gboolean
get_animations_enabled (GtkWidget *widget)
{
    gboolean enabled;

    g_object_get (gtk_widget_get_settings (widget), "gtk-enable-animations", &enabled, NULL);

    return enabled && gtk_widget_get_mapped (widget);
}

/* The rows slide closed and open under the header. A collapsed section has
 * no rows at all, so the collapse is saved once the rows have slid closed;
 * an expand saves first, and the new rows slide open. */
static void
toggle_section (PeregrineSidebar        *self,
                PeregrineSidebarSection  section)
{
    if (self->collapse_timeout_id != 0 && self->collapsing_section == section)
    {
        /* Opened again before it finished closing. */
        g_clear_handle_id (&self->collapse_timeout_id, g_source_remove);
        reveal_section (self, section, TRUE);
        update_headers (self);
        return;
    }
    finish_collapse (self);

    if (is_collapsed (self, section))
    {
        self->revealing_section = section;
        g_clear_handle_id (&self->reveal_idle_id, g_source_remove);
        self->reveal_idle_id = g_idle_add_once (on_reveal_idle, self);
        peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS, section_name (section), FALSE);
        return;
    }

    if (!get_animations_enabled (GTK_WIDGET (self->list_box)) || !reveal_section (self, section, FALSE))
    {
        peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS, section_name (section), TRUE);
        return;
    }

    self->collapsing_section = section;
    self->collapse_timeout_id = g_timeout_add (SECTION_ANIMATION_DURATION, on_collapse_timeout, self);
    update_headers (self);
}

static void
on_chevron_clicked (GtkButton        *chevron,
                    PeregrineSidebar *self)
{
    GtkWidget *row = gtk_widget_get_ancestor (GTK_WIDGET (chevron), GTK_TYPE_LIST_BOX_ROW);
    PeregrineSidebarItem *item = get_row_item (GTK_LIST_BOX_ROW (row));

    if (item != NULL)
    {
        toggle_section (self, peregrine_sidebar_item_get_section (item));
    }
}

static void
reveal_on_map (GtkRevealer *revealer)
{
    g_signal_handlers_disconnect_by_func (revealer, reveal_on_map, NULL);
    gtk_revealer_set_reveal_child (revealer, TRUE);
}

static void
open_location (PeregrineSidebar  *self,
               GFile             *location,
               NautilusOpenFlags  flags)
{
    GtkWidget *split_view;

    if (self->in_chooser)
    {
        flags = NAUTILUS_OPEN_FLAG_NORMAL;
    }

    if (flags & (NAUTILUS_OPEN_FLAG_NEW_WINDOW | NAUTILUS_OPEN_FLAG_NEW_TAB))
    {
        if (flags == NAUTILUS_OPEN_FLAG_NEW_TAB)
        {
            flags |= NAUTILUS_OPEN_FLAG_DONT_MAKE_ACTIVE;
        }
        nautilus_application_open_location_full (NAUTILUS_APPLICATION (g_application_get_default ()),
                                                 location, flags, NULL, NULL);
        return;
    }

    if (self->window_slot == NULL)
    {
        return;
    }

    nautilus_window_slot_open_location_full (self->window_slot, location, NULL);

    /* In a narrow window the sidebar covers the view: get it out of the way,
     * as upstream's sidebar does. */
    split_view = gtk_widget_get_ancestor (GTK_WIDGET (self), ADW_TYPE_OVERLAY_SPLIT_VIEW);
    if (split_view != NULL && adw_overlay_split_view_get_collapsed (ADW_OVERLAY_SPLIT_VIEW (split_view)))
    {
        adw_overlay_split_view_set_show_sidebar (ADW_OVERLAY_SPLIT_VIEW (split_view), FALSE);
    }
}

typedef struct
{
    PeregrineSidebar *self;
    NautilusOpenFlags flags;
} MountData;

static void
volume_mount_cb (GObject      *source,
                 GAsyncResult *result,
                 gpointer      user_data)
{
    g_autofree MountData *data = user_data;
    g_autoptr (PeregrineSidebar) self = data->self;
    GVolume *volume = G_VOLUME (source);
    g_autoptr (GError) error = NULL;
    g_autoptr (GMount) mount = NULL;
    g_autoptr (GFile) location = NULL;

    if (!g_volume_mount_finish (volume, result, &error) &&
        !g_error_matches (error, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED) &&
        !g_error_matches (error, G_IO_ERROR, G_IO_ERROR_ALREADY_MOUNTED))
    {
        g_autofree char *name = g_volume_get_name (volume);
        g_autofree char *heading = g_strdup_printf (_("Unable to access “%s”"), name);

        nautilus_show_ok_dialog (heading, error->message, GTK_WIDGET (self));
        return;
    }

    mount = g_volume_get_mount (volume);
    if (mount != NULL)
    {
        location = g_mount_get_default_location (mount);
        open_location (self, location, data->flags);
    }
}

static void
open_item (PeregrineSidebar     *self,
           PeregrineSidebarItem *item,
           NautilusOpenFlags     flags)
{
    GFile *location = peregrine_sidebar_item_get_location (item);
    GVolume *volume = peregrine_sidebar_item_get_volume (item);
    GtkRoot *root;
    g_autoptr (GMountOperation) operation = NULL;
    MountData *data;

    if (location != NULL)
    {
        open_location (self, location, flags);
        return;
    }

    if (volume == NULL)
    {
        return;
    }

    /* Mount first, then open, as upstream's sidebar does. */
    root = gtk_widget_get_root (GTK_WIDGET (self));
    operation = gtk_mount_operation_new (GTK_IS_WINDOW (root) ? GTK_WINDOW (root) : NULL);
    g_mount_operation_set_password_save (operation, G_PASSWORD_SAVE_FOR_SESSION);
    data = g_new0 (MountData, 1);
    data->self = g_object_ref (self);
    data->flags = flags;
    g_volume_mount (volume, G_MOUNT_MOUNT_NONE, operation, NULL, volume_mount_cb, data);
}

static void
on_row_activated (PeregrineSidebar *self,
                  GtkListBoxRow    *row)
{
    PeregrineSidebarItem *item = get_row_item (row);

    /* Opening a location while the user drags changes the view under the
     * drag, as upstream's sidebar avoids too. */
    if (item == NULL || self->dragging_over)
    {
        return;
    }

    /* Headers do not activate: only their chevron collapses the section. */
    if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        return;
    }

    open_item (self, item, NAUTILUS_OPEN_FLAG_NORMAL);
}

/* The NautilusFile of a row's location, loaded ahead as upstream's rows do:
 * whether a drop is allowed depends on its info, and a drag has no time to
 * wait for it. */
typedef struct
{
    NautilusFile *file;
} RowFile;

static void
row_file_ready (NautilusFile *file,
                gpointer      user_data)
{
    /* Only a tag for nautilus_file_cancel_call_when_ready (). */
}

static void
row_file_free (RowFile *row_file)
{
    nautilus_file_cancel_call_when_ready (row_file->file, row_file_ready, row_file);
    nautilus_file_unref (row_file->file);
    g_free (row_file);
}

static void
attach_row_file (GtkWidget *row,
                 GFile     *location)
{
    RowFile *row_file = g_new0 (RowFile, 1);

    row_file->file = nautilus_file_get (location);
    g_object_set_data_full (G_OBJECT (row), FILE_KEY, row_file, (GDestroyNotify) row_file_free);
    nautilus_file_call_when_ready (row_file->file, NAUTILUS_ATTRIBUTE_INFO, row_file_ready, row_file);
}

static NautilusFile *
get_row_file (GtkListBoxRow *row)
{
    RowFile *row_file = (row != NULL) ? g_object_get_data (G_OBJECT (row), FILE_KEY) : NULL;

    return (row_file != NULL) ? row_file->file : NULL;
}

/* A Favorites item is dragged as its item, not as a file: dropped
 * elsewhere a bookmark must not move or copy the folder. The item outlives
 * a rebuild of the rows. */
static GdkContentProvider *
on_drag_prepare (GtkDragSource *source,
                 double         x,
                 double         y,
                 GtkListBoxRow *row)
{
    g_autoptr (GdkPaintable) live = gtk_widget_paintable_new (GTK_WIDGET (row));
    g_autoptr (GdkPaintable) icon = gdk_paintable_get_current_image (live);

    gtk_drag_source_set_icon (source, icon, (int) x, (int) y);

    return gdk_content_provider_new_typed (PEREGRINE_TYPE_SIDEBAR_ITEM, get_row_item (row));
}

static GtkWidget *
create_row (gpointer object,
            gpointer user_data)
{
    PeregrineSidebar *self = user_data;
    PeregrineSidebarItem *item = object;
    GtkWidget *row = gtk_list_box_row_new ();
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    GtkWidget *label = gtk_label_new (peregrine_sidebar_item_get_label (item));
    GFile *location = peregrine_sidebar_item_get_location (item);

    g_object_set_data_full (G_OBJECT (row), ITEM_KEY, g_object_ref (item), g_object_unref);
    gtk_label_set_xalign (GTK_LABEL (label), 0);
    gtk_widget_set_hexpand (label, TRUE);

    if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        GtkWidget *chevron = gtk_button_new_from_icon_name ("pan-down-symbolic");

        gtk_widget_add_css_class (row, "peregrine-sidebar-header");
        gtk_widget_add_css_class (label, "caption-heading");
        gtk_widget_add_css_class (label, "dim-label");
        /* Only the chevron toggles the section: a click anywhere on the
         * row would also count as the double and triple clicks that
         * GtkListBox ignores. Shown on hover, in CSS. */
        gtk_widget_add_css_class (chevron, "flat");
        gtk_widget_add_css_class (chevron, "peregrine-sidebar-disclosure");
        gtk_widget_set_valign (chevron, GTK_ALIGN_CENTER);
        gtk_accessible_update_relation (GTK_ACCESSIBLE (chevron),
                                        GTK_ACCESSIBLE_RELATION_LABELLED_BY, label, NULL, -1);
        g_signal_connect (chevron, "clicked", G_CALLBACK (on_chevron_clicked), self);
        gtk_list_box_row_set_selectable (GTK_LIST_BOX_ROW (row), FALSE);
        gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (row), FALSE);
        gtk_box_append (GTK_BOX (box), label);
        gtk_box_append (GTK_BOX (box), chevron);
        g_object_set_data (G_OBJECT (row), CHEVRON_KEY, chevron);
        update_header (self, GTK_LIST_BOX_ROW (row));
    }
    else
    {
        GtkWidget *icon = gtk_image_new_from_gicon (peregrine_sidebar_item_get_icon (item));

        /* Names start 40px from the sidebar's edge: icon at 18, 16 wide,
         * then 6. */
        gtk_box_set_spacing (GTK_BOX (box), 6);
        gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_box_append (GTK_BOX (box), icon);
        gtk_box_append (GTK_BOX (box), label);
        gtk_accessible_update_relation (GTK_ACCESSIBLE (icon),
                                        GTK_ACCESSIBLE_RELATION_LABELLED_BY, label, NULL, -1);

        if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_CLOUD)
        {
            /* translators: %s is the name of a cloud provider for files */
            g_autofree char *tooltip = g_strdup_printf (_("Open %s"), peregrine_sidebar_item_get_label (item));

            gtk_widget_set_tooltip_text (row, tooltip);
        }
        else if (location != NULL && g_file_is_native (location))
        {
            g_autofree char *path = g_file_get_path (location);

            gtk_widget_set_tooltip_text (row, path);
        }

        /* Recent takes no drops. */
        if (location != NULL && !g_str_equal (peregrine_sidebar_item_get_id (item), "recent"))
        {
            attach_row_file (row, location);
        }

        /* Any of Favorites can be dragged to another place in it. */
        if (peregrine_sidebar_item_get_section (item) == PEREGRINE_SIDEBAR_SECTION_FAVORITES)
        {
            GtkDragSource *source = gtk_drag_source_new ();

            gtk_drag_source_set_actions (source, GDK_ACTION_MOVE);
            g_signal_connect (source, "prepare", G_CALLBACK (on_drag_prepare), row);
            g_signal_connect (source, "drag-begin", G_CALLBACK (on_drag_begin), self);
            gtk_widget_add_controller (row, GTK_EVENT_CONTROLLER (source));

            /* Made again while it is dragged: it stays away. */
            if (g_strcmp0 (peregrine_sidebar_item_get_id (item), self->dragged_id) == 0)
            {
                gtk_widget_add_css_class (row, DRAGGED_CLASS);
            }
        }

        if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_DRIVE)
        {
            gboolean show_unmount, show_eject;

            /* Dimmed while not mounted, as in the computer view. */
            if (peregrine_sidebar_item_get_mount (item) == NULL)
            {
                gtk_widget_add_css_class (row, "peregrine-sidebar-unmounted");
            }

            check_unmount_and_eject (item, &show_unmount, &show_eject);
            if (show_unmount || show_eject)
            {
                GtkWidget *eject = gtk_button_new_from_icon_name ("media-eject-symbolic");
                const char *tooltip = (peregrine_sidebar_item_get_volume (item) == NULL &&
                                       peregrine_sidebar_item_get_drive_kind (item) == PEREGRINE_SIDEBAR_DRIVE_SERVER) ?
                                      _("Disconnect") : show_eject ? _("Eject") : _("Unmount");

                gtk_widget_add_css_class (eject, "flat");
                gtk_widget_add_css_class (eject, "peregrine-sidebar-eject");
                gtk_widget_set_valign (eject, GTK_ALIGN_CENTER);
                gtk_widget_set_tooltip_text (eject, tooltip);
                gtk_actionable_set_action_name (GTK_ACTIONABLE (eject), "peregrine-sidebar.eject-or-unmount");
                gtk_actionable_set_action_target_value (GTK_ACTIONABLE (eject),
                                                        g_variant_new_string (peregrine_sidebar_item_get_id (item)));
                gtk_box_append (GTK_BOX (box), eject);
            }
        }

        /* A cloud account's sync status, where a drive's eject button is. */
        if (peregrine_sidebar_item_get_end_icon (item) != NULL)
        {
            GtkWidget *status = gtk_image_new_from_gicon (peregrine_sidebar_item_get_end_icon (item));

            gtk_widget_add_css_class (status, "peregrine-sidebar-status");
            gtk_widget_set_valign (status, GTK_ALIGN_CENTER);
            gtk_box_append (GTK_BOX (box), status);
        }
    }

    if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), box);
    }
    else
    {
        /* For a section sliding open or closed. */
        GtkWidget *revealer = gtk_revealer_new ();
        gboolean revealing = self->reveal_idle_id != 0 &&
                             self->revealing_section == peregrine_sidebar_item_get_section (item);

        gtk_revealer_set_transition_type (GTK_REVEALER (revealer), GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
        gtk_revealer_set_transition_duration (GTK_REVEALER (revealer), SECTION_ANIMATION_DURATION);
        gtk_revealer_set_reveal_child (GTK_REVEALER (revealer), !revealing);
        if (revealing)
        {
            g_signal_connect (revealer, "map", G_CALLBACK (reveal_on_map), NULL);
        }
        gtk_revealer_set_child (GTK_REVEALER (revealer), box);
        gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), revealer);
        g_object_set_data (G_OBJECT (row), REVEALER_KEY, revealer);
    }

    return row;
}

/* Drives */

static GDrive *
get_item_drive (PeregrineSidebarItem *item)
{
    GVolume *volume = peregrine_sidebar_item_get_volume (item);
    GMount *mount = peregrine_sidebar_item_get_mount (item);

    if (volume != NULL)
    {
        return g_volume_get_drive (volume);
    }

    return (mount != NULL) ? g_mount_get_drive (mount) : NULL;
}

static GMount *
get_item_mount (PeregrineSidebarItem *item)
{
    GVolume *volume = peregrine_sidebar_item_get_volume (item);
    GMount *mount = peregrine_sidebar_item_get_mount (item);

    if (volume != NULL)
    {
        return g_volume_get_mount (volume);
    }

    return (mount != NULL) ? g_object_ref (mount) : NULL;
}

/* Upstream's rule: eject wins over unmount. */
static void
check_unmount_and_eject (PeregrineSidebarItem *item,
                         gboolean             *show_unmount,
                         gboolean             *show_eject)
{
    GVolume *volume = peregrine_sidebar_item_get_volume (item);
    g_autoptr (GDrive) drive = get_item_drive (item);
    g_autoptr (GMount) mount = get_item_mount (item);

    *show_eject = (drive != NULL && g_drive_can_eject (drive)) ||
                  (volume != NULL && g_volume_can_eject (volume)) ||
                  (mount != NULL && g_mount_can_eject (mount));
    *show_unmount = mount != NULL && g_mount_can_unmount (mount) && !*show_eject;
}

static GMountOperation *
new_mount_operation (PeregrineSidebar *self)
{
    GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));

    return gtk_mount_operation_new (GTK_IS_WINDOW (root) ? GTK_WINDOW (root) : NULL);
}

static void
report_error (PeregrineSidebar *self,
              GError           *error,
              const char       *heading)
{
    if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED))
    {
        nautilus_show_ok_dialog (heading, error->message, GTK_WIDGET (self));
    }
}

static void
drive_stop_cb (GObject      *source,
               GAsyncResult *result,
               gpointer      user_data)
{
    g_autoptr (PeregrineSidebar) self = user_data;
    g_autoptr (GError) error = NULL;

    if (!g_drive_stop_finish (G_DRIVE (source), result, &error))
    {
        g_autofree char *name = g_drive_get_name (G_DRIVE (source));

        g_autofree char *heading = g_strdup_printf (_("Unable to stop “%s”"), name);

        report_error (self, error, heading);
    }
}

static void
drive_start_cb (GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    g_autoptr (PeregrineSidebar) self = user_data;
    g_autoptr (GError) error = NULL;

    if (!g_drive_start_finish (G_DRIVE (source), result, &error))
    {
        g_autofree char *name = g_drive_get_name (G_DRIVE (source));

        g_autofree char *heading = g_strdup_printf (_("Unable to start “%s”"), name);

        report_error (self, error, heading);
    }
}

static void
drive_eject_cb (GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    g_autoptr (PeregrineSidebar) self = user_data;
    g_autoptr (GError) error = NULL;

    if (!g_drive_eject_with_operation_finish (G_DRIVE (source), result, &error))
    {
        g_autofree char *name = g_drive_get_name (G_DRIVE (source));

        g_autofree char *heading = g_strdup_printf (_("Unable to eject “%s”"), name);

        report_error (self, error, heading);
    }
}

static void
drive_poll_cb (GObject      *source,
               GAsyncResult *result,
               gpointer      user_data)
{
    g_autoptr (PeregrineSidebar) self = user_data;
    g_autoptr (GError) error = NULL;

    if (!g_drive_poll_for_media_finish (G_DRIVE (source), result, &error))
    {
        g_autofree char *name = g_drive_get_name (G_DRIVE (source));

        g_autofree char *heading = g_strdup_printf (_("Unable to poll “%s” for media changes"), name);

        report_error (self, error, heading);
    }
}

static void
volume_eject_cb (GObject      *source,
                 GAsyncResult *result,
                 gpointer      user_data)
{
    g_autoptr (PeregrineSidebar) self = user_data;
    g_autoptr (GError) error = NULL;

    if (!g_volume_eject_with_operation_finish (G_VOLUME (source), result, &error))
    {
        g_autofree char *name = g_volume_get_name (G_VOLUME (source));

        g_autofree char *heading = g_strdup_printf (_("Unable to eject “%s”"), name);

        report_error (self, error, heading);
    }
}

static void
do_unmount (PeregrineSidebar     *self,
            PeregrineSidebarItem *item)
{
    g_autoptr (GMount) mount = get_item_mount (item);
    g_autoptr (GMountOperation) operation = NULL;

    if (mount != NULL)
    {
        operation = new_mount_operation (self);
        nautilus_file_operations_unmount_mount_full (gtk_mount_operation_get_parent (GTK_MOUNT_OPERATION (operation)),
                                                     mount, operation, FALSE, NULL, NULL);
    }
}

static void
do_eject (PeregrineSidebar     *self,
          PeregrineSidebarItem *item)
{
    GVolume *volume = peregrine_sidebar_item_get_volume (item);
    g_autoptr (GMount) mount = get_item_mount (item);
    g_autoptr (GDrive) drive = get_item_drive (item);
    g_autoptr (GMountOperation) operation = new_mount_operation (self);

    if (mount != NULL)
    {
        nautilus_file_operations_unmount_mount_full (gtk_mount_operation_get_parent (GTK_MOUNT_OPERATION (operation)),
                                                     mount, operation, TRUE, NULL, NULL);
    }
    else if (volume != NULL)
    {
        g_volume_eject_with_operation (volume, G_MOUNT_UNMOUNT_NONE, operation, NULL,
                                       volume_eject_cb, g_object_ref (self));
    }
    else if (drive != NULL && g_drive_can_stop (drive))
    {
        g_drive_stop (drive, G_MOUNT_UNMOUNT_NONE, operation, NULL, drive_stop_cb, g_object_ref (self));
    }
    else if (drive != NULL)
    {
        g_drive_eject_with_operation (drive, G_MOUNT_UNMOUNT_NONE, operation, NULL,
                                      drive_eject_cb, g_object_ref (self));
    }
}

static gboolean
eject_or_unmount (PeregrineSidebar     *self,
                  PeregrineSidebarItem *item)
{
    gboolean show_unmount, show_eject;

    check_unmount_and_eject (item, &show_unmount, &show_eject);
    if (show_eject)
    {
        do_eject (self, item);
    }
    else if (show_unmount)
    {
        do_unmount (self, item);
    }

    return show_eject || show_unmount;
}

static gboolean
should_show_format (GVolume *volume)
{
    g_autoptr (GFile) activation_root = NULL;
    g_autofree char *device = NULL;

    if (volume == NULL)
    {
        return FALSE;
    }

    /* Not for MTP and GPhoto2 devices. */
    activation_root = g_volume_get_activation_root (volume);
    if (activation_root != NULL && !g_file_is_native (activation_root))
    {
        return FALSE;
    }

    device = g_volume_get_identifier (volume, G_VOLUME_IDENTIFIER_KIND_UNIX_DEVICE);

    return device != NULL &&
           nautilus_dbus_launcher_is_available (nautilus_dbus_launcher_get (), NAUTILUS_DBUS_LAUNCHER_DISKS);
}

/* Bookmarks */

static void
update_rename_dialog (GtkEditable    *entry,
                      AdwAlertDialog *dialog)
{
    NautilusBookmarkList *bookmarks = g_object_get_data (G_OBJECT (dialog), "bookmarks");
    GFile *location = g_object_get_data (G_OBJECT (dialog), "location");
    const char *name = gtk_editable_get_text (entry);
    gboolean taken = FALSE;

    for (GList *l = nautilus_bookmark_list_get_all (bookmarks); l != NULL && !taken; l = l->next)
    {
        taken = !g_file_equal (nautilus_bookmark_get_location (l->data), location) &&
                g_strcmp0 (nautilus_bookmark_get_name (l->data), name) == 0;
    }

    adw_alert_dialog_set_response_enabled (dialog, "rename", *name != '\0' && !taken);
    adw_alert_dialog_set_body (dialog, taken ? _("This name is already taken") : "");
}

static void
on_rename_response (AdwAlertDialog *dialog,
                    const char     *response)
{
    NautilusBookmarkList *bookmarks = g_object_get_data (G_OBJECT (dialog), "bookmarks");
    GFile *location = g_object_get_data (G_OBJECT (dialog), "location");
    GtkEditable *entry = GTK_EDITABLE (adw_alert_dialog_get_extra_child (dialog));
    NautilusBookmark *bookmark;

    if (g_strcmp0 (response, "rename") != 0)
    {
        return;
    }

    bookmark = nautilus_bookmark_list_get_bookmark (bookmarks, location);
    if (bookmark != NULL)
    {
        nautilus_bookmark_set_name (bookmark, gtk_editable_get_text (entry));
    }
}

static void
rename_bookmark (PeregrineSidebar     *self,
                 PeregrineSidebarItem *item)
{
    AdwDialog *dialog;
    GtkWidget *entry;

    if (peregrine_sidebar_item_get_kind (item) != PEREGRINE_SIDEBAR_ITEM_BOOKMARK)
    {
        return;
    }

    dialog = adw_alert_dialog_new (P_ ("Rename Bookmark"), NULL);
    adw_alert_dialog_add_responses (ADW_ALERT_DIALOG (dialog),
                                    "cancel", _("_Cancel"),
                                    "rename", _("_Rename"),
                                    NULL);
    adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dialog), "rename", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response (ADW_ALERT_DIALOG (dialog), "rename");
    adw_alert_dialog_set_close_response (ADW_ALERT_DIALOG (dialog), "cancel");
    g_object_set_data_full (G_OBJECT (dialog), "bookmarks",
                            g_object_ref (peregrine_sidebar_model_get_bookmarks (self->model)),
                            g_object_unref);
    g_object_set_data_full (G_OBJECT (dialog), "location",
                            g_object_ref (peregrine_sidebar_item_get_location (item)),
                            g_object_unref);

    entry = gtk_entry_new ();
    gtk_entry_set_activates_default (GTK_ENTRY (entry), TRUE);
    gtk_editable_set_text (GTK_EDITABLE (entry), peregrine_sidebar_item_get_label (item));
    gtk_accessible_update_property (GTK_ACCESSIBLE (entry), GTK_ACCESSIBLE_PROPERTY_LABEL, _("Name"), -1);
    g_signal_connect (entry, "changed", G_CALLBACK (update_rename_dialog), dialog);
    adw_alert_dialog_set_extra_child (ADW_ALERT_DIALOG (dialog), entry);
    g_signal_connect (dialog, "response", G_CALLBACK (on_rename_response), NULL);

    adw_dialog_present (dialog, GTK_WIDGET (self));
    gtk_widget_grab_focus (entry);
}

/* "Unpin from Sidebar". An ordinary bookmark is deleted: it is made again
 * by dragging its folder in or with "Pin to Sidebar". Every other item is
 * unchecked: a system item comes back from Settings › Sidebar, a drive or
 * an account from the computer view. */
static void
remove_from_sidebar (PeregrineSidebar     *self,
                     PeregrineSidebarItem *item)
{
    GFile *location = peregrine_sidebar_item_get_location (item);

    if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_BOOKMARK &&
        !peregrine_sidebar_is_system_folder (location))
    {
        /* Gone for good: made again, it comes last, as a new one. */
        peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_FAVORITES_ORDER,
                                           peregrine_sidebar_item_get_id (item), FALSE);
        nautilus_bookmark_list_remove (peregrine_sidebar_model_get_bookmarks (self->model), location);
        return;
    }

    peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                                       peregrine_sidebar_item_get_id (item), TRUE);
}

/* "Pin to Sidebar" in Other Drives: a drive the user removed goes back to
 * Locations, at once if it is mounted. */
static gboolean
can_add_to_sidebar (PeregrineSidebar     *self,
                    PeregrineSidebarItem *item)
{
    return peregrine_sidebar_item_get_section (item) == PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES &&
           g_strv_contains ((const char * const *) self->hidden_items, peregrine_sidebar_item_get_id (item)) &&
           peregrine_sidebar_kind_is_shown (item, (const char * const *) self->hidden_drive_kinds);
}

static void
add_to_sidebar (PeregrineSidebar     *self,
                PeregrineSidebarItem *item)
{
    peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                                       peregrine_sidebar_item_get_id (item), FALSE);
}

/* Actions. They name their item by id, so a menu stays right through a
 * rebuild of the model while it is open. */

static PeregrineSidebarItem *
lookup_item (PeregrineSidebar *self,
             GVariant         *parameter)
{
    return peregrine_sidebar_model_find (self->model, g_variant_get_string (parameter, NULL));
}

#define ITEM_ACTION(action_name, body) \
        static void \
        action_name (GSimpleAction * action, \
                     GVariant * parameter, \
                     gpointer user_data) \
        { \
            PeregrineSidebar *self = user_data; \
            g_autoptr (PeregrineSidebarItem) item = lookup_item (self, parameter); \
            if (item != NULL) \
            { \
                body; \
            } \
        }

ITEM_ACTION (action_open, open_item (self, item, NAUTILUS_OPEN_FLAG_NORMAL))
ITEM_ACTION (action_open_tab, open_item (self, item, NAUTILUS_OPEN_FLAG_NEW_TAB))
ITEM_ACTION (action_open_window, open_item (self, item, NAUTILUS_OPEN_FLAG_NEW_WINDOW))
ITEM_ACTION (action_remove, remove_from_sidebar (self, item))
ITEM_ACTION (action_add, add_to_sidebar (self, item))
ITEM_ACTION (action_rename, rename_bookmark (self, item))
ITEM_ACTION (action_mount, open_item (self, item, NAUTILUS_OPEN_FLAG_NORMAL))
ITEM_ACTION (action_unmount, do_unmount (self, item))
ITEM_ACTION (action_eject, do_eject (self, item))
ITEM_ACTION (action_eject_or_unmount, eject_or_unmount (self, item))

static void
action_drive (GSimpleAction *action,
              GVariant      *parameter,
              gpointer       user_data)
{
    PeregrineSidebar *self = user_data;
    g_autoptr (PeregrineSidebarItem) item = lookup_item (self, parameter);
    g_autoptr (GDrive) drive = (item != NULL) ? get_item_drive (item) : NULL;
    const char *name = g_action_get_name (G_ACTION (action));
    g_autoptr (GMountOperation) operation = NULL;

    if (drive == NULL)
    {
        return;
    }

    operation = new_mount_operation (self);
    if (g_str_equal (name, "start"))
    {
        g_drive_start (drive, G_DRIVE_START_NONE, operation, NULL, drive_start_cb, g_object_ref (self));
    }
    else if (g_str_equal (name, "stop"))
    {
        g_drive_stop (drive, G_MOUNT_UNMOUNT_NONE, operation, NULL, drive_stop_cb, g_object_ref (self));
    }
    else if (g_str_equal (name, "rescan"))
    {
        g_drive_poll_for_media (drive, NULL, drive_poll_cb, g_object_ref (self));
    }
}

static void
action_format (GSimpleAction *action,
               GVariant      *parameter,
               gpointer       user_data)
{
    PeregrineSidebar *self = user_data;
    g_autoptr (PeregrineSidebarItem) item = lookup_item (self, parameter);
    GVolume *volume = (item != NULL) ? peregrine_sidebar_item_get_volume (item) : NULL;
    g_autofree char *device = NULL;
    GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));

    if (volume == NULL)
    {
        return;
    }

    device = g_volume_get_identifier (volume, G_VOLUME_IDENTIFIER_KIND_UNIX_DEVICE);
    nautilus_dbus_launcher_call (nautilus_dbus_launcher_get (),
                                 NAUTILUS_DBUS_LAUNCHER_DISKS,
                                 "CommandLine",
                                 g_variant_new_parsed ("(objectpath '/org/gnome/DiskUtility', @aay [], "
                                                       "{'options': <{'block-device': <%s>, "
                                                       "'format-device': <true> }> })", device),
                                 GTK_IS_WINDOW (root) ? GTK_WINDOW (root) : NULL);
}

static void
action_properties (GSimpleAction *action,
                   GVariant      *parameter,
                   gpointer       user_data)
{
    PeregrineSidebar *self = user_data;
    g_autoptr (PeregrineSidebarItem) item = lookup_item (self, parameter);
    GFile *location = (item != NULL) ? peregrine_sidebar_item_get_location (item) : NULL;
    g_autolist (NautilusFile) files = NULL;

    if (location != NULL)
    {
        files = g_list_append (NULL, nautilus_file_get (location));
        nautilus_properties_present_dialog (files, GTK_WIDGET (self), location);
    }
}

static void
action_empty_trash (GSimpleAction *action,
                    GVariant      *parameter,
                    gpointer       user_data)
{
    nautilus_file_operations_empty_trash (GTK_WIDGET (user_data), TRUE, NULL);
}

static void
action_privacy_settings (GSimpleAction *action,
                         GVariant      *parameter,
                         gpointer       user_data)
{
    GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (user_data));

    nautilus_dbus_launcher_call (nautilus_dbus_launcher_get (),
                                 NAUTILUS_DBUS_LAUNCHER_SETTINGS,
                                 "Activate",
                                 g_variant_new_parsed ("('launch-panel', [<('privacy', [<'usage'>])>], @a{sv} {})"),
                                 GTK_IS_WINDOW (root) ? GTK_WINDOW (root) : NULL);
}

static const GActionEntry action_entries[] =
{
    { .name = "open", .activate = action_open, .parameter_type = "s" },
    { .name = "open-tab", .activate = action_open_tab, .parameter_type = "s" },
    { .name = "open-window", .activate = action_open_window, .parameter_type = "s" },
    { .name = "remove", .activate = action_remove, .parameter_type = "s" },
    { .name = "add", .activate = action_add, .parameter_type = "s" },
    { .name = "rename", .activate = action_rename, .parameter_type = "s" },
    { .name = "mount", .activate = action_mount, .parameter_type = "s" },
    { .name = "unmount", .activate = action_unmount, .parameter_type = "s" },
    { .name = "eject", .activate = action_eject, .parameter_type = "s" },
    { .name = "eject-or-unmount", .activate = action_eject_or_unmount, .parameter_type = "s" },
    { .name = "start", .activate = action_drive, .parameter_type = "s" },
    { .name = "stop", .activate = action_drive, .parameter_type = "s" },
    { .name = "rescan", .activate = action_drive, .parameter_type = "s" },
    { .name = "format", .activate = action_format, .parameter_type = "s" },
    { .name = "properties", .activate = action_properties, .parameter_type = "s" },
    { .name = "empty-trash", .activate = action_empty_trash },
    { .name = "privacy-settings", .activate = action_privacy_settings },
};

/* Context menu */

static void
append_item_action (GMenu      *section,
                    const char *label,
                    const char *action,
                    const char *id)
{
    g_autoptr (GMenuItem) menu_item = g_menu_item_new (label, NULL);
    g_autofree char *detailed = g_strconcat ("peregrine-sidebar.", action, NULL);

    g_menu_item_set_action_and_target_value (menu_item, detailed, g_variant_new_string (id));
    g_menu_append_item (section, menu_item);
}

static void
append_section (GMenu *menu,
                GMenu *section)
{
    if (g_menu_model_get_n_items (G_MENU_MODEL (section)) > 0)
    {
        g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    }
}

static const char *
start_label (GDriveStartStopType type)
{
    switch (type)
    {
        case G_DRIVE_START_STOP_TYPE_SHUTDOWN:
        {
            return _("_Power On");
        }

        case G_DRIVE_START_STOP_TYPE_NETWORK:
        {
            return _("_Connect Drive");
        }

        case G_DRIVE_START_STOP_TYPE_MULTIDISK:
        {
            return _("_Start Multi-disk Device");
        }

        case G_DRIVE_START_STOP_TYPE_PASSWORD:
        {
            return _("_Unlock Device");
        }

        default:
        {
            return _("_Start");
        }
    }
}

static const char *
stop_label (GDriveStartStopType type)
{
    switch (type)
    {
        case G_DRIVE_START_STOP_TYPE_SHUTDOWN:
        {
            return _("_Safely Remove Drive");
        }

        case G_DRIVE_START_STOP_TYPE_NETWORK:
        {
            return _("_Disconnect Drive");
        }

        case G_DRIVE_START_STOP_TYPE_MULTIDISK:
        {
            return _("_Stop Multi-disk Device");
        }

        case G_DRIVE_START_STOP_TYPE_PASSWORD:
        {
            return _("_Lock Device");
        }

        default:
        {
            return _("_Stop");
        }
    }
}

/**
 * peregrine_sidebar_get_item_menu:
 * @id: an item's id
 *
 * The context menu of an item, with upstream's entries; Unpin from Sidebar
 * takes the place of upstream's Remove from Bookmarks.
 *
 * Returns: (transfer full) (nullable): the menu; NULL for a header or an
 * unknown id.
 */
GMenuModel *
peregrine_sidebar_get_item_menu (PeregrineSidebar *self,
                                 const char       *id)
{
    g_autoptr (PeregrineSidebarItem) item = peregrine_sidebar_model_find (self->model, id);
    GMenu *menu;
    g_autoptr (GMenu) open_section = g_menu_new ();
    g_autoptr (GMenu) bookmark_section = g_menu_new ();
    g_autoptr (GMenu) place_section = g_menu_new ();
    g_autoptr (GMenu) drive_section = g_menu_new ();
    g_autoptr (GMenu) remove_section = g_menu_new ();
    g_autoptr (GMenu) properties_section = g_menu_new ();
    g_autoptr (GDrive) drive = NULL;
    g_autoptr (GMount) mount = NULL;
    GVolume *volume;
    GFile *location;
    gboolean show_unmount, show_eject, show_stop;

    if (item == NULL || peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        return NULL;
    }

    volume = peregrine_sidebar_item_get_volume (item);
    location = peregrine_sidebar_item_get_location (item);
    drive = get_item_drive (item);
    mount = get_item_mount (item);

    append_item_action (open_section, _("_Open"), "open", id);
    if (!self->in_chooser)
    {
        append_item_action (open_section, _("Open in New _Tab"), "open-tab", id);
        append_item_action (open_section, _("Open in New _Window"), "open-window", id);
    }

    if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_CLOUD)
    {
        /* Upstream's menu (build_popup_menu_using_gmenu ()): the provider's
         * own entries after the open ones; their actions are under
         * "cloudprovider". No Properties, as upstream. */
        menu = g_menu_new ();
        append_section (menu, open_section);
#ifdef HAVE_CLOUDPROVIDERS
        {
            CloudProvidersAccount *account = CLOUD_PROVIDERS_ACCOUNT (peregrine_sidebar_item_get_cloud_account (item));
            GMenuModel *provider_menu = cloud_providers_account_get_menu_model (account);
            GActionGroup *provider_actions = cloud_providers_account_get_action_group (account);

            if (provider_menu != NULL && provider_actions != NULL)
            {
                g_menu_append_section (menu, NULL, provider_menu);
                gtk_widget_insert_action_group (GTK_WIDGET (self), "cloudprovider", provider_actions);
            }
        }
#endif
        append_item_action (remove_section, P_ ("_Unpin from Sidebar"), "remove", id);
        append_section (menu, remove_section);

        return G_MENU_MODEL (menu);
    }

    if (peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_BOOKMARK)
    {
        append_item_action (bookmark_section, _("_Rename"), "rename", id);
    }

    if (g_str_equal (id, "recent"))
    {
        g_menu_append (place_section, _("File History _Settings…"), "peregrine-sidebar.privacy-settings");
    }
    else if (g_str_equal (id, "trash"))
    {
        g_menu_append (place_section, _("Trash _Settings…"), "peregrine-sidebar.privacy-settings");
        g_menu_append (place_section, _("_Empty Trash…"), "peregrine-sidebar.empty-trash");
    }

    check_unmount_and_eject (item, &show_unmount, &show_eject);
    show_stop = drive != NULL && g_drive_can_stop (drive);
    if (volume != NULL && mount == NULL && g_volume_can_mount (volume))
    {
        append_item_action (drive_section, _("_Mount"), "mount", id);
    }
    if (show_unmount && !show_stop)
    {
        append_item_action (drive_section, _("_Unmount"), "unmount", id);
    }
    if (show_eject)
    {
        append_item_action (drive_section, _("_Eject"), "eject", id);
    }
    if (drive != NULL && g_drive_is_media_removable (drive) &&
        !g_drive_is_media_check_automatic (drive) && g_drive_can_poll_for_media (drive))
    {
        append_item_action (drive_section, _("_Detect Media"), "rescan", id);
    }
    if (drive != NULL && (g_drive_can_start (drive) || g_drive_can_start_degraded (drive)))
    {
        append_item_action (drive_section, start_label (g_drive_get_start_stop_type (drive)), "start", id);
    }
    if (show_stop)
    {
        append_item_action (drive_section, stop_label (g_drive_get_start_stop_type (drive)), "stop", id);
    }
    if (should_show_format (volume))
    {
        append_item_action (drive_section, _("Format…"), "format", id);
    }

    /* Other Drives are not in the sidebar's own list: they can only be
     * added back. */
    if (peregrine_sidebar_item_get_section (item) != PEREGRINE_SIDEBAR_SECTION_OTHER_DRIVES)
    {
        append_item_action (remove_section, P_ ("_Unpin from Sidebar"), "remove", id);
    }
    else if (can_add_to_sidebar (self, item))
    {
        append_item_action (remove_section, P_ ("Pin to Side_bar"), "add", id);
    }

    if (location != NULL &&
        (g_file_is_native (location) || g_file_has_uri_scheme (location, SCHEME_TRASH) || mount != NULL))
    {
        append_item_action (properties_section, _("Properties"), "properties", id);
    }

    menu = g_menu_new ();
    append_section (menu, open_section);
    append_section (menu, bookmark_section);
    append_section (menu, place_section);
    append_section (menu, drive_section);
    append_section (menu, remove_section);
    append_section (menu, properties_section);

    return G_MENU_MODEL (menu);
}

static void
show_context_menu (PeregrineSidebar     *self,
                   PeregrineSidebarItem *item,
                   double                x,
                   double                y)
{
    g_autoptr (GMenuModel) menu = peregrine_sidebar_get_item_menu (self, peregrine_sidebar_item_get_id (item));
    graphene_point_t point;

    if (menu == NULL)
    {
        return;
    }

    if (self->popover == NULL)
    {
        self->popover = gtk_popover_menu_new_from_model (NULL);
        gtk_widget_set_parent (self->popover, GTK_WIDGET (self));
        gtk_popover_set_has_arrow (GTK_POPOVER (self->popover), FALSE);
        gtk_widget_set_halign (self->popover, GTK_ALIGN_START);
    }
    gtk_popover_menu_set_menu_model (GTK_POPOVER_MENU (self->popover), menu);

    if (!gtk_widget_compute_point (GTK_WIDGET (self->list_box), GTK_WIDGET (self),
                                   &GRAPHENE_POINT_INIT (x, y), &point))
    {
        point = GRAPHENE_POINT_INIT (x, y);
    }
    gtk_popover_set_pointing_to (GTK_POPOVER (self->popover),
                                 &(GdkRectangle) { point.x, point.y, 1, 1 });
    gtk_popover_popup (GTK_POPOVER (self->popover));
}

static void
show_row_menu (PeregrineSidebar *self,
               GtkListBoxRow    *row)
{
    graphene_rect_t bounds;

    if (gtk_widget_compute_bounds (GTK_WIDGET (row), GTK_WIDGET (self->list_box), &bounds))
    {
        show_context_menu (self, get_row_item (row),
                           bounds.origin.x + bounds.size.width / 2,
                           bounds.origin.y + bounds.size.height);
    }
}

static void
on_click_pressed (GtkGestureClick  *gesture,
                  int               n_press,
                  double            x,
                  double            y,
                  PeregrineSidebar *self)
{
    guint button = gtk_gesture_single_get_current_button (GTK_GESTURE_SINGLE (gesture));
    GdkModifierType state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (gesture));
    PeregrineSidebarItem *item = get_row_item (gtk_list_box_get_row_at_y (self->list_box, y));

    if (item == NULL || peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        return;
    }

    if (button == GDK_BUTTON_MIDDLE)
    {
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        open_item (self, item, (state & GDK_CONTROL_MASK) ?
                   NAUTILUS_OPEN_FLAG_NEW_WINDOW : NAUTILUS_OPEN_FLAG_NEW_TAB);
    }
    else if (button == GDK_BUTTON_SECONDARY)
    {
        gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        show_context_menu (self, item, x, y);
    }
}

static void
on_long_pressed (GtkGestureLongPress *gesture,
                 double               x,
                 double               y,
                 PeregrineSidebar    *self)
{
    PeregrineSidebarItem *item = get_row_item (gtk_list_box_get_row_at_y (self->list_box, y));

    if (item != NULL && peregrine_sidebar_item_get_kind (item) != PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        show_context_menu (self, item, x, y);
    }
}

/* Upstream's keys: Shift/Ctrl+Enter open in a new window/tab, Alt+Down
 * ejects, Delete removes a bookmark from the sidebar, F2 renames it, Menu or Shift+F10 open
 * the context menu. Plain Enter activates the row; on a header, Enter or
 * Space collapses or expands the section. */
static gboolean
on_key_pressed (GtkEventControllerKey *controller,
                guint                  keyval,
                guint                  keycode,
                GdkModifierType        state,
                PeregrineSidebar      *self)
{
    GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));
    GtkWidget *focus = (root != NULL) ? gtk_root_get_focus (root) : NULL;
    GtkWidget *row = (focus != NULL) ? gtk_widget_get_ancestor (focus, GTK_TYPE_LIST_BOX_ROW) : NULL;
    PeregrineSidebarItem *item = get_row_item (GTK_LIST_BOX_ROW (row));
    GdkModifierType modifiers = state & gtk_accelerator_get_default_mod_mask ();
    gboolean enter = keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter || keyval == GDK_KEY_ISO_Enter;

    if (item != NULL && peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER &&
        focus == row && modifiers == 0 && (enter || keyval == GDK_KEY_space || keyval == GDK_KEY_KP_Space))
    {
        /* The header row itself does not activate. */
        toggle_section (self, peregrine_sidebar_item_get_section (item));
        return TRUE;
    }

    if (item == NULL || peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        return FALSE;
    }

    if (enter && modifiers == GDK_SHIFT_MASK)
    {
        open_item (self, item, NAUTILUS_OPEN_FLAG_NEW_WINDOW);
        return TRUE;
    }
    if (enter && modifiers == GDK_CONTROL_MASK)
    {
        open_item (self, item, NAUTILUS_OPEN_FLAG_NEW_TAB);
        return TRUE;
    }
    if (keyval == GDK_KEY_Down && modifiers == GDK_ALT_MASK)
    {
        return eject_or_unmount (self, item);
    }
    if ((keyval == GDK_KEY_Delete || keyval == GDK_KEY_KP_Delete) && modifiers == 0 &&
        peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_BOOKMARK)
    {
        remove_from_sidebar (self, item);
        return TRUE;
    }
    if (keyval == GDK_KEY_F2 && modifiers == 0 &&
        peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_BOOKMARK)
    {
        rename_bookmark (self, item);
        return TRUE;
    }
    if (keyval == GDK_KEY_Menu || (keyval == GDK_KEY_F10 && modifiers == GDK_SHIFT_MASK))
    {
        show_row_menu (self, GTK_LIST_BOX_ROW (row));
        return TRUE;
    }

    return FALSE;
}

/* Focus. The model rebuilds every item when anything changes, so the
 * focused row is destroyed; put focus back on the row of the same item, or
 * on the one now in its place. */

static GtkListBoxRow *
get_focused_row (PeregrineSidebar *self)
{
    GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));
    GtkWidget *focus = (root != NULL) ? gtk_root_get_focus (root) : NULL;
    GtkWidget *row = (focus != NULL) ? gtk_widget_get_ancestor (focus, GTK_TYPE_LIST_BOX_ROW) : NULL;

    if (row == NULL || gtk_widget_get_parent (row) != GTK_WIDGET (self->list_box))
    {
        return NULL;
    }

    return GTK_LIST_BOX_ROW (row);
}

static void
remember_focus (PeregrineSidebar *self)
{
    GtkListBoxRow *row = get_focused_row (self);
    PeregrineSidebarItem *item = get_row_item (row);

    if (item != NULL && self->focus_id == NULL)
    {
        self->focus_id = g_strdup (peregrine_sidebar_item_get_id (item));
        self->focus_index = gtk_list_box_row_get_index (row);
    }
}

static void
restore_focus (PeregrineSidebar *self)
{
    g_autofree char *id = g_steal_pointer (&self->focus_id);
    GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));
    GtkWidget *focus = (root != NULL) ? gtk_root_get_focus (root) : NULL;
    GtkListBoxRow *row = NULL;
    GtkListBoxRow *candidate;

    /* Leave focus alone if it went somewhere else meanwhile. GTK may still
     * point at the destroyed row, which is no longer in the window. */
    if (id == NULL ||
        (focus != NULL && gtk_widget_get_root (focus) == root &&
         focus != GTK_WIDGET (self->list_box) &&
         !gtk_widget_is_ancestor (focus, GTK_WIDGET (self->list_box)) &&
         !gtk_widget_is_ancestor (GTK_WIDGET (self->list_box), focus)))
    {
        return;
    }

    for (int i = 0; (candidate = gtk_list_box_get_row_at_index (self->list_box, i)) != NULL; i++)
    {
        if (g_strcmp0 (peregrine_sidebar_item_get_id (get_row_item (candidate)), id) == 0)
        {
            row = candidate;
            break;
        }
    }

    if (row == NULL)
    {
        guint n_rows = g_list_model_get_n_items (G_LIST_MODEL (self->visible_items));

        if (n_rows == 0)
        {
            return;
        }
        row = gtk_list_box_get_row_at_index (self->list_box, MIN ((guint) self->focus_index, n_rows - 1));
    }

    gtk_widget_grab_focus (GTK_WIDGET (row));
}

/* Drag and drop. Files dropped on a row go into its location, as upstream's
 * sidebar does. Folders dropped between Favorites, and bookmarks dragged
 * there, go where the rows make room for them; upstream has a "New
 * bookmark" row instead.
 *
 * The rows make room by CSS transforms, which slide them; the list box's
 * own layout does not move. A pointer is matched with the rows where they
 * are going, not where they are on the way, so a slide never changes the
 * target under a still pointer. */

typedef enum
{
    DROP_NONE,
    DROP_INTO,
    DROP_INSERT,
} DropKind;

typedef struct
{
    DropKind kind;
    /* INTO: the target. */
    GtkListBoxRow *row;
    /* INSERT: index in Favorites, hidden items included. */
    int favorites_index;
    /* INSERT: the gap is before the row at this index of the list box. */
    int gap_index;
    GdkDragAction action;
} DropTarget;

static GtkListBoxRow *
get_row_by_id (PeregrineSidebar *self,
               const char       *id,
               int              *index)
{
    GtkListBoxRow *row;

    for (int i = 0; id != NULL && (row = gtk_list_box_get_row_at_index (self->list_box, i)) != NULL; i++)
    {
        if (g_strcmp0 (peregrine_sidebar_item_get_id (get_row_item (row)), id) == 0)
        {
            if (index != NULL)
            {
                *index = i;
            }
            return row;
        }
    }

    if (index != NULL)
    {
        *index = -1;
    }
    return NULL;
}

/* Where the gap is drawn, as an index in the list box, or -1; @dragged:
 * the index of the dragged row, or -1. */
static int
get_shown_gap (PeregrineSidebar *self,
               int              *dragged)
{
    get_row_by_id (self, self->dragged_id, dragged);

    return (self->gap_index >= 0) ? self->gap_index : *dragged;
}

/* By how many rows the row at @index slides: rows make room for the gap,
 * and those past a dragged row close up behind it. */
static int
get_row_shift (int index,
               int gap,
               int dragged)
{
    if (gap < 0 || index == dragged)
    {
        return 0;
    }
    if (dragged < 0)
    {
        return (index >= gap) ? 1 : 0;
    }
    if (gap <= dragged)
    {
        return (index >= gap && index < dragged) ? 1 : 0;
    }

    return (index > dragged && index < gap) ? -1 : 0;
}

/* The row at @y as the rows will stand, and how far down it @y is, in its
 * content box; or @in_gap. The rows are laid out again from their heights,
 * as the list box lays them out: their own extra space (a header's
 * margin) is above them. */
static GtkListBoxRow *
find_row_at_y (PeregrineSidebar *self,
               double            y,
               double           *fraction,
               gboolean         *in_gap)
{
    int width = gtk_widget_get_width (GTK_WIDGET (self->list_box));
    int dragged;
    int gap = get_shown_gap (self, &dragged);
    double top = 0;
    GtkListBoxRow *row;

    *fraction = 0;
    *in_gap = FALSE;

    for (int i = 0; ; i++)
    {
        int slot;
        int height;

        if (i == gap)
        {
            if (y >= top && y < top + GAP_HEIGHT)
            {
                *in_gap = TRUE;
                return NULL;
            }
            top += GAP_HEIGHT;
        }

        row = gtk_list_box_get_row_at_index (self->list_box, i);
        if (row == NULL || y < top)
        {
            return NULL;
        }
        if (i == dragged)
        {
            continue;
        }

        gtk_widget_measure (GTK_WIDGET (row), GTK_ORIENTATION_VERTICAL, width, &slot, NULL, NULL, NULL);
        if (y < top + slot)
        {
            height = gtk_widget_get_height (GTK_WIDGET (row));
            *fraction = (y - (top + slot - height)) / MAX (height, 1);
            return row;
        }
        top += slot;
    }
}

static gboolean
is_folder_type (GFileType type)
{
    return type == G_FILE_TYPE_DIRECTORY || type == G_FILE_TYPE_MOUNTABLE ||
           type == G_FILE_TYPE_SHORTCUT || type == G_FILE_TYPE_SYMBOLIC_LINK;
}

static gboolean
can_be_bookmark (GFile *file)
{
    g_autoptr (GFileInfo) info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_TYPE,
                                                    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);

    return info != NULL && is_folder_type (g_file_info_get_file_type (info));
}

/* Whether every dragged file can become a bookmark (upstream's rule). Only
 * local files are asked here: for remote ones what NautilusFile already
 * knows has to do, so a drag never waits on the network. */
static gboolean
value_is_folders (const GValue *value)
{
    GSList *files;

    if (value == NULL || !G_VALUE_HOLDS (value, GDK_TYPE_FILE_LIST))
    {
        return FALSE;
    }

    files = g_value_get_boxed (value);
    for (GSList *l = files; l != NULL; l = l->next)
    {
        g_autoptr (NautilusFile) file = NULL;

        if (g_file_is_native (l->data))
        {
            if (!can_be_bookmark (l->data))
            {
                return FALSE;
            }
            continue;
        }

        file = nautilus_file_get_existing (l->data);
        if (file == NULL || !is_folder_type (nautilus_file_get_file_type (file)))
        {
            return FALSE;
        }
    }

    return files != NULL;
}

/* The ids of Favorites in the sidebar's order, hidden ones included: they
 * keep their place for when they come back. */
static GPtrArray *
get_favorites_ids (PeregrineSidebar *self)
{
    GListModel *items = peregrine_sidebar_model_get_items (self->model);
    GPtrArray *ids = g_ptr_array_new_with_free_func (g_free);

    for (guint i = 0; i < g_list_model_get_n_items (items); i++)
    {
        g_autoptr (PeregrineSidebarItem) item = g_list_model_get_item (items, i);

        if (peregrine_sidebar_item_get_section (item) == PEREGRINE_SIDEBAR_SECTION_FAVORITES &&
            peregrine_sidebar_item_get_kind (item) != PEREGRINE_SIDEBAR_ITEM_HEADER)
        {
            g_ptr_array_add (ids, g_strdup (peregrine_sidebar_item_get_id (item)));
        }
    }

    return ids;
}

static int
find_id (GPtrArray  *ids,
         const char *id)
{
    guint index;

    return g_ptr_array_find_with_equal_func (ids, id, g_str_equal, &index) ? (int) index : -1;
}

/* Moves @id to @position of @ids, or puts it there if it is new. */
static void
move_id (GPtrArray  *ids,
         const char *id,
         int        *position)
{
    int old = find_id (ids, id);

    if (old >= 0)
    {
        g_free (g_ptr_array_steal_index (ids, old));
        if (old < *position)
        {
            (*position)--;
        }
    }
    g_ptr_array_insert (ids, *position, g_strdup (id));
    (*position)++;
}

/* Saves @ids as the Favorites order and puts the GTK bookmarks file in the
 * same relative order, adding the folders of @new_folders (bookmark id to
 * GFile) where they stand: other apps' file dialogs keep the user's order
 * of bookmarks. */
static void
save_favorites_order (PeregrineSidebar *self,
                      GPtrArray        *ids,
                      GHashTable       *new_folders)
{
    NautilusBookmarkList *bookmarks = peregrine_sidebar_model_get_bookmarks (self->model);
    guint index = 0;

    g_ptr_array_add (ids, NULL);
    g_settings_set_strv (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_FAVORITES_ORDER,
                         (const char * const *) ids->pdata);
    g_ptr_array_remove_index (ids, ids->len - 1);

    for (guint i = 0; i < ids->len; i++)
    {
        const char *id = ids->pdata[i];
        GFile *folder = (new_folders != NULL) ? g_hash_table_lookup (new_folders, id) : NULL;
        g_autoptr (GFile) location = NULL;

        if (folder != NULL)
        {
            nautilus_bookmark_list_add (bookmarks, folder, index++);
            continue;
        }
        if (!g_str_has_prefix (id, "bookmark:"))
        {
            continue;
        }

        /* Those before are in place already: it is at @index or later, and
         * goes before the one at @index. */
        location = g_file_new_for_uri (id + strlen ("bookmark:"));
        if (nautilus_bookmark_list_contains (bookmarks, location))
        {
            nautilus_bookmark_list_move_item (bookmarks, location, index++);
        }
    }
}

static GdkDragAction
get_into_action (GtkListBoxRow *row,
                 const GValue  *value)
{
    NautilusFile *file = get_row_file (row);
    GSList *files;

    if (file == NULL || !G_VALUE_HOLDS (value, GDK_TYPE_FILE_LIST))
    {
        return 0;
    }

    files = g_value_get_boxed (value);

    return (files != NULL) ? nautilus_dnd_get_preferred_action (file, files->data) : 0;
}

/* What a drop of @value at @y (in the list box) does. @folders: whether
 * @value is files that can all become bookmarks. */
static void
get_drop_target (PeregrineSidebar *self,
                 const GValue     *value,
                 double            y,
                 gboolean          folders,
                 DropTarget       *target)
{
    double fraction;
    gboolean in_gap;
    GtkListBoxRow *row = find_row_at_y (self, y, &fraction, &in_gap);
    PeregrineSidebarItem *item = get_row_item (row);
    gboolean reorder = value != NULL && G_VALUE_HOLDS (value, PEREGRINE_TYPE_SIDEBAR_ITEM);
    gboolean can_insert;
    GdkDragAction into_action;

    *target = (DropTarget) {
        .kind = DROP_NONE, .favorites_index = -1, .gap_index = -1
    };

    if (value == NULL)
    {
        return;
    }

    /* The gap keeps the drop while the pointer is in it. */
    if (in_gap)
    {
        target->kind = DROP_INSERT;
        target->action = reorder ? GDK_ACTION_MOVE : GDK_ACTION_COPY;
        if (self->gap_index >= 0)
        {
            target->gap_index = self->gap_index;
            target->favorites_index = self->gap_favorites_index;
        }
        else
        {
            g_autoptr (GPtrArray) ids = get_favorites_ids (self);

            get_row_by_id (self, self->dragged_id, &target->gap_index);
            target->favorites_index = find_id (ids, self->dragged_id);
        }
        return;
    }

    if (item == NULL)
    {
        return;
    }

    if (reorder)
    {
        PeregrineSidebarItem *dragged = g_value_get_object (value);

        can_insert = dragged != NULL &&
                     peregrine_sidebar_item_get_section (dragged) == PEREGRINE_SIDEBAR_SECTION_FAVORITES;
    }
    else
    {
        can_insert = folders;
    }
    can_insert = can_insert && !is_collapsed (self, PEREGRINE_SIDEBAR_SECTION_FAVORITES);

    into_action = (reorder || self->in_chooser) ? 0 : get_into_action (row, value);

    target->row = row;
    if (can_insert && peregrine_sidebar_item_get_kind (item) == PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        /* Under the Favorites header: first. Above the Locations header:
         * last, which also serves an empty Favorites section. */
        if (peregrine_sidebar_item_get_section (item) == PEREGRINE_SIDEBAR_SECTION_FAVORITES)
        {
            target->kind = DROP_INSERT;
            target->gap_index = gtk_list_box_row_get_index (row) + 1;
            target->favorites_index = 0;
        }
        else if (peregrine_sidebar_item_get_section (item) == PEREGRINE_SIDEBAR_SECTION_LOCATIONS &&
                 fraction < 0.5)
        {
            g_autoptr (GPtrArray) ids = get_favorites_ids (self);

            target->kind = DROP_INSERT;
            target->gap_index = gtk_list_box_row_get_index (row);
            target->favorites_index = ids->len;
        }
    }
    else if (can_insert &&
             peregrine_sidebar_item_get_section (item) == PEREGRINE_SIDEBAR_SECTION_FAVORITES)
    {
        /* The middle of a row that takes the files is a drop into it. */
        g_autoptr (GPtrArray) ids = get_favorites_ids (self);
        int index = find_id (ids, peregrine_sidebar_item_get_id (item));
        double edge = (into_action != 0) ? 0.25 : 0.5;

        if (index >= 0 && (fraction < edge || fraction >= 1 - edge))
        {
            gboolean after = fraction >= 1 - edge;

            target->kind = DROP_INSERT;
            target->gap_index = gtk_list_box_row_get_index (row) + (after ? 1 : 0);
            target->favorites_index = after ? index + 1 : index;
        }
    }

    if (target->kind == DROP_INSERT)
    {
        target->action = reorder ? GDK_ACTION_MOVE : GDK_ACTION_COPY;
    }
    else if (into_action != 0)
    {
        target->kind = DROP_INTO;
        target->action = into_action;
    }
    else
    {
        target->row = NULL;
    }
}

static gboolean
ids_equal (GPtrArray *a,
           GPtrArray *b)
{
    if (a->len != b->len)
    {
        return FALSE;
    }
    for (guint i = 0; i < a->len; i++)
    {
        if (!g_str_equal (a->pdata[i], b->pdata[i]))
        {
            return FALSE;
        }
    }

    return TRUE;
}

/* Adds bookmarks for the folders among @files at @position of Favorites,
 * or moves existing ones there.
 *
 * Returns: whether Favorites changed */
static gboolean
drop_files_as_bookmarks (PeregrineSidebar *self,
                         GSList           *files,
                         int               position)
{
    g_autoptr (GPtrArray) old_ids = get_favorites_ids (self);
    g_autoptr (GPtrArray) ids = get_favorites_ids (self);
    g_autoptr (GHashTable) new_folders = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);

    for (GSList *l = files; l != NULL; l = l->next)
    {
        g_autofree char *uri = NULL;
        g_autofree char *id = NULL;

        if (!can_be_bookmark (l->data))
        {
            continue;
        }

        uri = g_file_get_uri (l->data);
        id = g_strconcat ("bookmark:", uri, NULL);
        if (find_id (ids, id) < 0)
        {
            g_hash_table_insert (new_folders, g_strdup (id), g_object_ref (l->data));
        }
        move_id (ids, id, &position);
    }

    if (ids_equal (ids, old_ids))
    {
        return FALSE;
    }
    save_favorites_order (self, ids, new_folders);

    return TRUE;
}

/* @reordered: (out): whether Favorites changed, so the model will lay
 * the rows out again. */
static gboolean
perform_drop (PeregrineSidebar *self,
              const GValue     *value,
              double            y,
              gboolean          folders,
              GdkDragAction     action,
              gboolean         *reordered)
{
    DropTarget target;

    *reordered = FALSE;
    get_drop_target (self, value, y, folders, &target);

    if (target.kind == DROP_INSERT && G_VALUE_HOLDS (value, PEREGRINE_TYPE_SIDEBAR_ITEM))
    {
        PeregrineSidebarItem *dragged = g_value_get_object (value);
        g_autoptr (GPtrArray) old_ids = get_favorites_ids (self);
        g_autoptr (GPtrArray) ids = get_favorites_ids (self);
        int position = target.favorites_index;

        move_id (ids, peregrine_sidebar_item_get_id (dragged), &position);
        if (!ids_equal (ids, old_ids))
        {
            save_favorites_order (self, ids, NULL);
            *reordered = TRUE;
        }
        return TRUE;
    }

    if (target.kind == DROP_INSERT)
    {
        *reordered = drop_files_as_bookmarks (self, g_value_get_boxed (value), target.favorites_index);
        return TRUE;
    }

    if (target.kind == DROP_INTO)
    {
        PeregrineSidebarItem *item = get_row_item (target.row);
        g_autofree char *dest_uri = g_file_get_uri (peregrine_sidebar_item_get_location (item));
        GList *uris = NULL;

        for (GSList *l = g_value_get_boxed (value); l != NULL; l = l->next)
        {
            uris = g_list_prepend (uris, g_file_get_uri (l->data));
        }
        uris = g_list_reverse (uris);

        /* The file operation takes one action; fall back on the preferred
         * one when the drop leaves the choice open. */
        if (!gdk_drag_action_is_unique (action))
        {
            action = target.action;
        }
        nautilus_file_operations_copy_move (uris, dest_uri, action, GTK_WIDGET (self), NULL, NULL, NULL);
        g_list_free_full (uris, g_free);

        return TRUE;
    }

    return FALSE;
}

static void
set_css_class (GtkWidget  *widget,
               const char *css_class,
               gboolean    set)
{
    if (set)
    {
        gtk_widget_add_css_class (widget, css_class);
    }
    else
    {
        gtk_widget_remove_css_class (widget, css_class);
    }
}

/* Slides the rows to make room for the gap, and hides a dragged row. */
static void
update_gap (PeregrineSidebar *self)
{
    int dragged;
    int gap;
    GtkListBoxRow *row;

    if (self->settle_timeout_id != 0)
    {
        return;
    }

    gap = get_shown_gap (self, &dragged);
    for (int i = 0; (row = gtk_list_box_get_row_at_index (self->list_box, i)) != NULL; i++)
    {
        int shift = get_row_shift (i, gap, dragged);

        set_css_class (GTK_WIDGET (row), SHIFT_DOWN_CLASS, shift > 0);
        set_css_class (GTK_WIDGET (row), SHIFT_UP_CLASS, shift < 0);
        set_css_class (GTK_WIDGET (row), DRAGGED_CLASS, i == dragged);
    }
}

static void
clear_drop_feedback (PeregrineSidebar *self)
{
    gtk_list_box_drag_unhighlight_row (self->list_box);
    self->gap_index = -1;
    self->gap_favorites_index = -1;
    update_gap (self);
}

static void
show_drop_feedback (PeregrineSidebar *self,
                    DropTarget       *target)
{
    gtk_list_box_drag_unhighlight_row (self->list_box);
    if (target->kind == DROP_INTO)
    {
        gtk_list_box_drag_highlight_row (self->list_box, target->row);
    }

    self->gap_index = (target->kind == DROP_INSERT) ? target->gap_index : -1;
    self->gap_favorites_index = (target->kind == DROP_INSERT) ? target->favorites_index : -1;
    update_gap (self);
}

/* The rows have been made again: they take their places for the drag
 * going on, or, after a drop, the new ones stand where the old ones
 * were drawn. */
static void
on_rows_changed (PeregrineSidebar *self)
{
    if (self->settle_timeout_id != 0)
    {
        g_clear_handle_id (&self->settle_timeout_id, g_source_remove);
        self->gap_index = -1;
    }
    update_gap (self);
}

static void
on_settle_timeout (gpointer user_data)
{
    PeregrineSidebar *self = user_data;

    self->settle_timeout_id = 0;
    clear_drop_feedback (self);
}

/* Opens the hovered row's location after a while, if the user wants that
 * (`open-folder-on-dnd-hover`), as upstream's sidebar does. */
static PeregrineSidebarItem *
get_hover_item (PeregrineSidebar *self)
{
    const char * const excluded[] = { "recent", "starred", "trash", NULL };
    g_autoptr (PeregrineSidebarItem) item = NULL;

    if (self->hover_id == NULL ||
        g_strv_contains (excluded, self->hover_id) ||
        !g_settings_get_boolean (nautilus_preferences, NAUTILUS_PREFERENCES_OPEN_FOLDER_ON_DND_HOVER))
    {
        return NULL;
    }

    item = peregrine_sidebar_model_find (self->model, self->hover_id);
    if (item != NULL && peregrine_sidebar_item_get_location (item) != NULL &&
        peregrine_sidebar_item_get_kind (item) != PEREGRINE_SIDEBAR_ITEM_HEADER)
    {
        return g_steal_pointer (&item);
    }

    return NULL;
}

static void
on_hover_timeout (gpointer user_data)
{
    PeregrineSidebar *self = user_data;
    g_autoptr (PeregrineSidebarItem) item = get_hover_item (self);

    self->hover_timer_id = 0;

    if (item != NULL)
    {
        open_location (self, peregrine_sidebar_item_get_location (item), NAUTILUS_OPEN_FLAG_NORMAL);
    }
}

static void
stop_hover (PeregrineSidebar *self)
{
    g_clear_handle_id (&self->hover_timer_id, g_source_remove);
    g_clear_pointer (&self->hover_id, g_free);
}

/* The timer starts over on another row, or when the pointer moves on: the
 * user has to rest on a row. */
static void
update_hover (PeregrineSidebar *self,
              double            x,
              double            y)
{
    double fraction;
    gboolean in_gap;
    GtkListBoxRow *row = find_row_at_y (self, y, &fraction, &in_gap);
    PeregrineSidebarItem *item = get_row_item (row);
    g_autoptr (PeregrineSidebarItem) opens = NULL;
    const char *id = (item != NULL) ? peregrine_sidebar_item_get_id (item) : NULL;

    if (id == NULL)
    {
        stop_hover (self);
        return;
    }

    if (g_strcmp0 (id, self->hover_id) != 0 ||
        gtk_drag_check_threshold (GTK_WIDGET (self), self->hover_start.x, self->hover_start.y, x, y))
    {
        stop_hover (self);
        self->hover_id = g_strdup (id);
        self->hover_start = GRAPHENE_POINT_INIT (x, y);
        /* A row that will open blinks first, as a folder in the list
         * does. */
        opens = get_hover_item (self);
        self->hover_timer_id = peregrine_spring_add ((opens != NULL) ? GTK_WIDGET (row) : NULL,
                                                     on_hover_timeout, self);
    }
}

static GdkDragAction
drag_motion (PeregrineSidebar *self,
             const GValue     *value,
             double            x,
             double            y)
{
    DropTarget target;

    self->dragging_over = TRUE;
    /* A new drag while the last drop settles. */
    if (self->settle_timeout_id != 0)
    {
        g_clear_handle_id (&self->settle_timeout_id, g_source_remove);
    }

    /* Not while bookmarks are being reordered; the value may come after
     * the timer started. */
    if (value == NULL || !G_VALUE_HOLDS (value, PEREGRINE_TYPE_SIDEBAR_ITEM))
    {
        update_hover (self, x, y);
    }
    else
    {
        stop_hover (self);
    }

    if (value == NULL)
    {
        clear_drop_feedback (self);
        return 0;
    }

    if (!self->drop_folders_known)
    {
        self->drop_folders = value_is_folders (value);
        self->drop_folders_known = TRUE;
    }

    get_drop_target (self, value, y, self->drop_folders, &target);
    show_drop_feedback (self, &target);

    return target.action;
}

static GdkDragAction
on_drag_motion (GtkDropTarget    *drop_target,
                double            x,
                double            y,
                PeregrineSidebar *self)
{
    return drag_motion (self, gtk_drop_target_get_value (drop_target), x, y);
}

/* The gap closes; a dragged row's own place stays empty until the drag
 * ends. */
static void
end_drag (PeregrineSidebar *self)
{
    if (self->settle_timeout_id == 0)
    {
        clear_drop_feedback (self);
    }
    stop_hover (self);
    self->dragging_over = FALSE;
    self->drop_folders_known = FALSE;
}

static void
on_drag_leave (GtkDropTarget    *drop_target,
               PeregrineSidebar *self)
{
    end_drag (self);
}

/* Drops and, if Favorites changed, keeps the rows where they are drawn
 * until the model makes them again in the new order; a second at most. */
static gboolean
drop_and_settle (PeregrineSidebar *self,
                 const GValue     *value,
                 double            y,
                 gboolean          folders,
                 GdkDragAction     action)
{
    gboolean reordered;
    gboolean result = perform_drop (self, value, y, folders, action, &reordered);

    g_clear_pointer (&self->dragged_id, g_free);
    gtk_list_box_drag_unhighlight_row (self->list_box);
    if (reordered)
    {
        g_clear_handle_id (&self->settle_timeout_id, g_source_remove);
        self->settle_timeout_id = g_timeout_add_once (1000, on_settle_timeout, self);
    }
    else
    {
        clear_drop_feedback (self);
    }

    return result;
}

/* A row of Favorites is dragged: it leaves its place, which is the gap
 * until the pointer finds another. */
static void
begin_row_drag (PeregrineSidebar *self,
                const char       *id)
{
    g_free (self->dragged_id);
    self->dragged_id = g_strdup (id);
    update_gap (self);
}

/* It comes back, unless it was dropped in Favorites and the rows settle. */
static void
end_row_drag (PeregrineSidebar *self)
{
    g_clear_pointer (&self->dragged_id, g_free);
    update_gap (self);
}

/* The drag outlives the row when the model rebuilds: its end is taken
 * from the drag itself. */
static void
on_drag_begin (GtkDragSource    *source,
               GdkDrag          *drag,
               PeregrineSidebar *self)
{
    GtkWidget *row = gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (source));
    PeregrineSidebarItem *item = get_row_item (GTK_LIST_BOX_ROW (row));

    begin_row_drag (self, peregrine_sidebar_item_get_id (item));
    g_signal_connect_object (drag, "dnd-finished", G_CALLBACK (end_row_drag), self, G_CONNECT_SWAPPED);
    g_signal_connect_object (drag, "cancel", G_CALLBACK (end_row_drag), self, G_CONNECT_SWAPPED);
}

static gboolean
on_drop (GtkDropTarget    *drop_target,
         const GValue     *value,
         double            x,
         double            y,
         PeregrineSidebar *self)
{
    GdkDrop *drop = gtk_drop_target_get_current_drop (drop_target);
    GdkDragAction action = gdk_drop_get_actions (drop);
    gboolean folders = self->drop_folders_known ? self->drop_folders : value_is_folders (value);
    gboolean result;

#ifdef GDK_WINDOWING_X11
    /* Upstream's workaround: on X11 the drop's actions are not narrowed to
     * the chosen one (GTK merge request 4982). */
    if (GDK_IS_X11_DISPLAY (gtk_widget_get_display (GTK_WIDGET (self))) && gdk_drop_get_drag (drop) != NULL)
    {
        action = gdk_drag_get_selected_action (gdk_drop_get_drag (drop));
    }
#endif

    result = drop_and_settle (self, value, y, folders, action);
    end_drag (self);

    return result;
}

/**
 * peregrine_sidebar_get_drop_action:
 * @value: what is dragged: a #GdkFileList or a #PeregrineSidebarItem
 * @y: where, in the list box's coordinates
 * @target_id: (out) (optional) (transfer full): the row the files would go
 *   into, or NULL when they would become bookmarks
 * @favorites_index: (out) (optional): where in Favorites, hidden items
 *   counted, an insert would go, or -1
 *
 * What a drop would do, for tests: GTK cannot fake a drag.
 *
 * Returns: the action a drop would take, 0 if it is refused.
 */
GdkDragAction
peregrine_sidebar_get_drop_action (PeregrineSidebar  *self,
                                   const GValue      *value,
                                   double             y,
                                   char             **target_id,
                                   int               *favorites_index)
{
    DropTarget target;

    get_drop_target (self, value, y, value_is_folders (value), &target);

    if (target_id != NULL)
    {
        *target_id = (target.kind == DROP_INTO) ?
                     g_strdup (peregrine_sidebar_item_get_id (get_row_item (target.row))) : NULL;
    }
    if (favorites_index != NULL)
    {
        *favorites_index = target.favorites_index;
    }

    return target.action;
}

/**
 * peregrine_sidebar_drop:
 * @value: what is dropped: a #GdkFileList or a #PeregrineSidebarItem
 * @y: where, in the list box's coordinates
 * @action: the action the drop chose; if it is not a single one, the
 *   preferred action is taken
 *
 * Does what a drop does, for tests.
 *
 * Returns: whether the drop was taken
 */
gboolean
peregrine_sidebar_drop (PeregrineSidebar *self,
                        const GValue     *value,
                        double            y,
                        GdkDragAction     action)
{
    gboolean result = drop_and_settle (self, value, y, value_is_folders (value), action);

    end_drag (self);

    return result;
}

/**
 * peregrine_sidebar_drag_motion:
 * @value: what is dragged: a #GdkFileList or a #PeregrineSidebarItem
 * @y: where, in the list box's coordinates
 *
 * Does what a drag moving over the sidebar does, for tests.
 *
 * Returns: the action a drop would take, 0 if it is refused.
 */
GdkDragAction
peregrine_sidebar_drag_motion (PeregrineSidebar *self,
                               const GValue     *value,
                               double            y)
{
    return drag_motion (self, value, 0, y);
}

/**
 * peregrine_sidebar_drag_leave:
 *
 * Does what a drag leaving the sidebar does, for tests.
 */
void
peregrine_sidebar_drag_leave (PeregrineSidebar *self)
{
    end_drag (self);
}

/**
 * peregrine_sidebar_begin_row_drag:
 * @id: the dragged row's item id
 *
 * Does what dragging a row of Favorites does on its start, for tests.
 */
void
peregrine_sidebar_begin_row_drag (PeregrineSidebar *self,
                                  const char       *id)
{
    begin_row_drag (self, id);
}

/**
 * peregrine_sidebar_end_row_drag:
 *
 * Does what a drag of a row does when it ends, dropped or not, for tests.
 */
void
peregrine_sidebar_end_row_drag (PeregrineSidebar *self)
{
    end_row_drag (self);
}

/* Object */

static void
set_window_slot (PeregrineSidebar   *self,
                 NautilusWindowSlot *slot)
{
    if (g_set_weak_pointer (&self->window_slot, slot))
    {
        g_signal_group_set_target (self->slot_signals, slot);
        update_selection (self);
        g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_WINDOW_SLOT]);
    }
}

static void
peregrine_sidebar_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PeregrineSidebar *self = PEREGRINE_SIDEBAR (object);

    switch (prop_id)
    {
        case PROP_WINDOW_SLOT:
        {
            g_value_set_object (value, self->window_slot);
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
peregrine_sidebar_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PeregrineSidebar *self = PEREGRINE_SIDEBAR (object);

    switch (prop_id)
    {
        case PROP_WINDOW_SLOT:
        {
            set_window_slot (self, g_value_get_object (value));
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
peregrine_sidebar_dispose (GObject *object)
{
    PeregrineSidebar *self = PEREGRINE_SIDEBAR (object);

    g_clear_pointer (&self->popover, gtk_widget_unparent);
    g_clear_weak_pointer (&self->window_slot);
    if (self->slot_signals != NULL)
    {
        g_signal_group_set_target (self->slot_signals, NULL);
    }
    g_clear_object (&self->slot_signals);
    g_clear_pointer (&self->focus_id, g_free);
    stop_hover (self);
    g_clear_pointer (&self->dragged_id, g_free);
    g_clear_handle_id (&self->settle_timeout_id, g_source_remove);
    /* Closed while a section slid closed: it stays collapsed. */
    finish_collapse (self);
    g_clear_handle_id (&self->reveal_idle_id, g_source_remove);
    /* The filter belongs to the filter model. */
    self->filter = NULL;
    g_clear_object (&self->visible_items);
    g_clear_object (&self->model);

    G_OBJECT_CLASS (peregrine_sidebar_parent_class)->dispose (object);
}

static void
peregrine_sidebar_finalize (GObject *object)
{
    PeregrineSidebar *self = PEREGRINE_SIDEBAR (object);

    g_strfreev (self->hidden_items);
    g_strfreev (self->collapsed_sections);
    g_strfreev (self->hidden_drive_kinds);

    G_OBJECT_CLASS (peregrine_sidebar_parent_class)->finalize (object);
}

static void
peregrine_sidebar_class_init (PeregrineSidebarClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->get_property = peregrine_sidebar_get_property;
    object_class->set_property = peregrine_sidebar_set_property;
    object_class->dispose = peregrine_sidebar_dispose;
    object_class->finalize = peregrine_sidebar_finalize;

    properties[PROP_WINDOW_SLOT] =
        g_param_spec_object ("window-slot", NULL, NULL,
                             NAUTILUS_TYPE_WINDOW_SLOT,
                             G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties (object_class, N_PROPS, properties);

    gtk_widget_class_set_css_name (GTK_WIDGET_CLASS (klass), "placessidebar");
    gtk_widget_class_set_accessible_role (GTK_WIDGET_CLASS (klass), GTK_ACCESSIBLE_ROLE_GENERIC);
}

static void
peregrine_sidebar_init (PeregrineSidebar *self)
{
    GtkWidget *scrolled_window = gtk_scrolled_window_new ();
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (GSimpleActionGroup) actions = g_simple_action_group_new ();
    GtkGesture *click = gtk_gesture_click_new ();
    GtkGesture *long_press;
    GtkEventController *key;
    GtkDropTarget *drop_target;

    self->gap_index = -1;
    self->gap_favorites_index = -1;
    peregrine_sidebar_forget_hidden_bookmarks ();
    on_settings_changed (self);
    g_signal_connect_object (settings, "changed", G_CALLBACK (on_settings_changed), self, G_CONNECT_SWAPPED);

    self->slot_signals = g_signal_group_new (NAUTILUS_TYPE_WINDOW_SLOT);
    g_signal_group_connect_swapped (self->slot_signals, "notify::location", G_CALLBACK (update_selection), self);
    g_signal_group_connect_swapped (self->slot_signals, "notify::search-global", G_CALLBACK (update_selection), self);

    gtk_widget_add_css_class (GTK_WIDGET (self), "peregrine-sidebar");

    self->list_box = GTK_LIST_BOX (gtk_list_box_new ());
    gtk_widget_add_css_class (GTK_WIDGET (self->list_box), "navigation-sidebar");
    gtk_list_box_set_selection_mode (self->list_box, GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click (self->list_box, TRUE);
    gtk_list_box_set_tab_behavior (self->list_box, GTK_LIST_TAB_ITEM);
    gtk_accessible_update_property (GTK_ACCESSIBLE (self->list_box),
                                    GTK_ACCESSIBLE_PROPERTY_LABEL, _("Sidebar"), -1);
    g_signal_connect_swapped (self->list_box, "row-activated", G_CALLBACK (on_row_activated), self);

    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (click), 0);
    g_signal_connect (click, "pressed", G_CALLBACK (on_click_pressed), self);
    gtk_widget_add_controller (GTK_WIDGET (self->list_box), GTK_EVENT_CONTROLLER (click));

    long_press = gtk_gesture_long_press_new ();
    gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (long_press), TRUE);
    g_signal_connect (long_press, "pressed", G_CALLBACK (on_long_pressed), self);
    gtk_widget_add_controller (GTK_WIDGET (self->list_box), GTK_EVENT_CONTROLLER (long_press));

    key = gtk_event_controller_key_new ();
    g_signal_connect (key, "key-pressed", G_CALLBACK (on_key_pressed), self);
    gtk_widget_add_controller (GTK_WIDGET (self->list_box), key);

    drop_target = gtk_drop_target_new (G_TYPE_INVALID, GDK_ACTION_ALL);
    gtk_drop_target_set_preload (drop_target, TRUE);
    gtk_drop_target_set_gtypes (drop_target,
                                (GType[2]) { PEREGRINE_TYPE_SIDEBAR_ITEM, GDK_TYPE_FILE_LIST }, 2);
    g_signal_connect (drop_target, "enter", G_CALLBACK (on_drag_motion), self);
    g_signal_connect (drop_target, "motion", G_CALLBACK (on_drag_motion), self);
    g_signal_connect (drop_target, "leave", G_CALLBACK (on_drag_leave), self);
    g_signal_connect (drop_target, "drop", G_CALLBACK (on_drop), self);
    gtk_widget_add_controller (GTK_WIDGET (self->list_box), GTK_EVENT_CONTROLLER (drop_target));

    g_action_map_add_action_entries (G_ACTION_MAP (actions), action_entries,
                                     G_N_ELEMENTS (action_entries), self);
    gtk_widget_insert_action_group (GTK_WIDGET (self), "peregrine-sidebar", G_ACTION_GROUP (actions));

    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled_window),
                                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled_window), GTK_WIDGET (self->list_box));
    adw_bin_set_child (ADW_BIN (self), scrolled_window);
    peregrine_smooth_scroll_attach (GTK_SCROLLED_WINDOW (scrolled_window));
}

/**
 * peregrine_sidebar_new:
 * @model: the items to show
 */
GtkWidget *
peregrine_sidebar_new (PeregrineSidebarModel *model)
{
    PeregrineSidebar *self = g_object_new (PEREGRINE_TYPE_SIDEBAR, NULL);

    self->model = g_object_ref (model);
    self->filter = gtk_custom_filter_new (filter_item, self, NULL);
    self->visible_items = gtk_filter_list_model_new (g_object_ref (peregrine_sidebar_model_get_items (model)),
                                                     GTK_FILTER (self->filter));
    g_signal_connect_object (self->visible_items, "items-changed",
                             G_CALLBACK (remember_focus), self, G_CONNECT_SWAPPED);
    gtk_list_box_bind_model (self->list_box, G_LIST_MODEL (self->visible_items),
                             create_row, self, NULL);
    g_signal_connect_object (self->visible_items, "items-changed",
                             G_CALLBACK (restore_focus), self,
                             G_CONNECT_SWAPPED | G_CONNECT_AFTER);

    /* After the list box has made its rows for the change. */
    g_signal_connect_object (self->visible_items, "items-changed",
                             G_CALLBACK (update_selection), self,
                             G_CONNECT_SWAPPED | G_CONNECT_AFTER);
    g_signal_connect_object (self->visible_items, "items-changed",
                             G_CALLBACK (on_rows_changed), self,
                             G_CONNECT_SWAPPED | G_CONNECT_AFTER);

    return GTK_WIDGET (self);
}

GtkListBox *
peregrine_sidebar_get_list_box (PeregrineSidebar *self)
{
    return self->list_box;
}

/**
 * peregrine_sidebar_get_window_slot:
 *
 * Returns: (nullable) (transfer none): the slot the sidebar opens locations in.
 */
NautilusWindowSlot *
peregrine_sidebar_get_window_slot (PeregrineSidebar *self)
{
    return self->window_slot;
}

/* Puts Peregrine's sidebar in place of @upstream_sidebar in @window, when
 * the `own-sidebar` key is on, and gives it the resize handle on the
 * window's split view. Upstream's widget is kept alive, unparented, since
 * the window keeps pointers to it.
 *
 * Returns: (transfer none) (nullable): Peregrine's sidebar, or NULL. */
static GtkWidget *
replace_upstream_sidebar (GtkWidget *window,
                          GtkWidget *upstream_sidebar)
{
    GtkWidget *toolbar_view = gtk_widget_get_ancestor (upstream_sidebar, ADW_TYPE_TOOLBAR_VIEW);
    NautilusApplication *application = NAUTILUS_APPLICATION (g_application_get_default ());
    g_autoptr (PeregrineSidebarModel) model = NULL;
    GtkWidget *sidebar;
    GtkWidget *split_view;

    if (!g_settings_get_boolean (peregrine_preferences_get (), PEREGRINE_PREFERENCES_OWN_SIDEBAR))
    {
        return NULL;
    }

    g_return_val_if_fail (toolbar_view != NULL, NULL);

    g_object_set_data_full (G_OBJECT (window), UPSTREAM_SIDEBAR_KEY,
                            g_object_ref (upstream_sidebar), g_object_unref);

    model = peregrine_sidebar_model_new (nautilus_application_get_bookmarks (application));
    sidebar = peregrine_sidebar_new (model);
    gtk_widget_set_vexpand (sidebar, TRUE);
    adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (toolbar_view), sidebar);

    /* The sidebar is 195px wide by default, whatever the window's width:
     * upstream's split view gives it a fifth of the window between 180 and
     * 280sp. */
    split_view = gtk_widget_get_ancestor (toolbar_view, ADW_TYPE_OVERLAY_SPLIT_VIEW);
    if (split_view != NULL)
    {
        peregrine_sidebar_resize_attach (ADW_OVERLAY_SPLIT_VIEW (split_view));
    }

    return sidebar;
}

/**
 * peregrine_sidebar_install:
 * @window: a NautilusWindow
 * @upstream_sidebar: the window's NautilusSidebar
 *
 * Puts Peregrine's sidebar where upstream's is, when the `own-sidebar`
 * key is on. Upstream's widget is kept alive, unparented, since the window
 * keeps pointers to it; its own setup in the window stays as it is.
 */
void
peregrine_sidebar_install (GtkWidget *window,
                           GtkWidget *upstream_sidebar)
{
    GtkWidget *sidebar = replace_upstream_sidebar (window, upstream_sidebar);

    if (sidebar != NULL)
    {
        g_object_bind_property (window, "active-slot", sidebar, "window-slot", G_BINDING_SYNC_CREATE);
    }
}

/**
 * peregrine_sidebar_install_in_chooser:
 * @upstream_sidebar: a NautilusFileChooser's NautilusSidebar, set up by
 *   the chooser
 * @slot_container: the chooser's bin whose child is its slot
 *
 * Puts Peregrine's sidebar where upstream's is in a file chooser, when the
 * `own-sidebar` key is on. As upstream's chooser sets up its sidebar, the
 * Trash is left out, nothing opens in a new tab or window, and files
 * dropped on a row are not moved or copied; bookmarks can still be added
 * and reordered. The width is the windows' own.
 */
void
peregrine_sidebar_install_in_chooser (GtkWidget *upstream_sidebar,
                                      GtkWidget *slot_container)
{
    GtkWidget *chooser = GTK_WIDGET (gtk_widget_get_root (upstream_sidebar));
    GtkWidget *sidebar = replace_upstream_sidebar (chooser, upstream_sidebar);

    if (sidebar != NULL)
    {
        PEREGRINE_SIDEBAR (sidebar)->in_chooser = TRUE;
        gtk_filter_changed (GTK_FILTER (PEREGRINE_SIDEBAR (sidebar)->filter), GTK_FILTER_CHANGE_MORE_STRICT);
        /* As the chooser binds upstream's sidebar, whose property cannot
         * be read. */
        g_object_bind_property (slot_container, "child", sidebar, "window-slot", G_BINDING_SYNC_CREATE);
    }
}

/**
 * peregrine_sidebar_toggles_when_wide:
 *
 * Whether the window's toggle-sidebar action (F9) works in a wide window
 * too. Upstream enables it only in a narrow one, where the sidebar slides
 * over the content; Peregrine's sidebar hides in any window when its edge
 * is dragged in, and F9 must bring it back.
 */
gboolean
peregrine_sidebar_toggles_when_wide (void)
{
    return g_settings_get_boolean (peregrine_preferences_get (), PEREGRINE_PREFERENCES_OWN_SIDEBAR);
}

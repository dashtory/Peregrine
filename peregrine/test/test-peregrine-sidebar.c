/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-sidebar"

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-bookmark.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-file-utilities.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-sidebar.h>
#include <nautilus-tag-manager.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine-preferences.h"
#include "peregrine/peregrine-sidebar.h"

typedef struct
{
    GtkWindow *window;
    NautilusBookmarkList *bookmarks;
    PeregrineSidebar *sidebar;
    GtkListBox *list_box;
    GFile *bookmark;
    char *bookmark_id;
} Fixture;

/* Visible rows' item ids, in order. */
static GPtrArray *
get_row_ids (GtkListBox *list_box)
{
    GPtrArray *ids = g_ptr_array_new ();
    GtkListBoxRow *row;

    for (int i = 0; (row = gtk_list_box_get_row_at_index (list_box, i)) != NULL; i++)
    {
        PeregrineSidebarItem *item = g_object_get_data (G_OBJECT (row), "peregrine-sidebar-item");

        g_ptr_array_add (ids, (gpointer) peregrine_sidebar_item_get_id (item));
    }

    return ids;
}

static gboolean
has_row (Fixture    *fixture,
         const char *id)
{
    g_autoptr (GPtrArray) ids = get_row_ids (fixture->list_box);

    return g_ptr_array_find_with_equal_func (ids, id, g_str_equal, NULL);
}

static GtkListBoxRow *
get_row (Fixture    *fixture,
         const char *id)
{
    g_autoptr (GPtrArray) ids = get_row_ids (fixture->list_box);
    guint index;

    g_assert_true (g_ptr_array_find_with_equal_func (ids, id, g_str_equal, &index));

    return gtk_list_box_get_row_at_index (fixture->list_box, index);
}

static void
fixture_set_up (Fixture       *fixture,
                gconstpointer  user_data)
{
    g_autoptr (PeregrineSidebarModel) model = NULL;
    g_autofree char *uri = NULL;

    fixture->bookmark = g_file_new_build_filename (test_get_tmp_dir (), "bookmarked", NULL);
    g_file_make_directory (fixture->bookmark, NULL, NULL);
    uri = g_file_get_uri (fixture->bookmark);
    fixture->bookmark_id = g_strconcat ("bookmark:", uri, NULL);

    fixture->bookmarks = nautilus_bookmark_list_new ();
    nautilus_bookmark_list_add (fixture->bookmarks, fixture->bookmark, -1);

    model = peregrine_sidebar_model_new (fixture->bookmarks);
    fixture->sidebar = PEREGRINE_SIDEBAR (peregrine_sidebar_new (model));
    fixture->list_box = peregrine_sidebar_get_list_box (fixture->sidebar);

    fixture->window = GTK_WINDOW (gtk_window_new ());
    gtk_window_set_default_size (fixture->window, 240, 600);
    gtk_window_set_child (fixture->window, GTK_WIDGET (fixture->sidebar));
    gtk_window_present (fixture->window);

    ITER_CONTEXT_WHILE (!has_row (fixture, fixture->bookmark_id));
}

static void
fixture_tear_down (Fixture       *fixture,
                   gconstpointer  user_data)
{
    GSettings *settings = peregrine_preferences_get ();

    gtk_window_destroy (fixture->window);
    g_object_unref (fixture->bookmarks);
    g_object_unref (fixture->bookmark);
    g_free (fixture->bookmark_id);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

/* The chevron button at the end of header row @id. */
static GtkWidget *
get_chevron (Fixture    *fixture,
             const char *id)
{
    GtkWidget *box = gtk_list_box_row_get_child (get_row (fixture, id));
    GtkWidget *chevron = gtk_widget_get_last_child (box);

    g_assert_true (GTK_IS_BUTTON (chevron));

    return chevron;
}

static void
click_chevron (Fixture    *fixture,
               const char *id)
{
    g_signal_emit_by_name (get_chevron (fixture, id), "clicked");
}

static gboolean
is_section_collapsed (const char *section)
{
    g_auto (GStrv) collapsed = g_settings_get_strv (peregrine_preferences_get (),
                                                    PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS);

    return g_strv_contains ((const char * const *) collapsed, section);
}

static void
set_animations (gboolean enabled)
{
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", enabled, NULL);
}

static void
test_collapse_section (Fixture       *fixture,
                       gconstpointer  user_data)
{
    GtkListBoxRow *header = get_row (fixture, "header:favorites");

    /* Headers are not selectable; there are two. */
    g_assert_false (gtk_list_box_row_get_selectable (header));
    g_assert_false (has_row (fixture, "header:default"));

    /* Only the chevron collapses: clicks on the rest of the header count
     * as double clicks in GtkListBox, which stopped responding. */
    g_assert_false (gtk_list_box_row_get_activatable (header));
    g_signal_emit_by_name (fixture->list_box, "row-activated", header);
    g_assert_false (is_section_collapsed ("favorites"));

    click_chevron (fixture, "header:favorites");
    ITER_CONTEXT_WHILE (has_row (fixture, fixture->bookmark_id));
    g_assert_true (is_section_collapsed ("favorites"));
    /* The header stays, to expand the section again. */
    g_assert_true (has_row (fixture, "header:favorites"));
    g_assert_true (has_row (fixture, "home"));
    g_assert_true (has_row (fixture, "network"));

    click_chevron (fixture, "header:favorites");
    g_assert_true (has_row (fixture, fixture->bookmark_id));
    g_assert_false (is_section_collapsed ("favorites"));

    click_chevron (fixture, "header:locations");
    ITER_CONTEXT_WHILE (has_row (fixture, "network"));
    g_assert_true (has_row (fixture, "header:locations"));
}


static void
test_hide_items (Fixture       *fixture,
                 gconstpointer  user_data)
{
    GSettings *settings = peregrine_preferences_get ();
    const char *hidden[] = { "trash", NULL, NULL };

    hidden[1] = fixture->bookmark_id;
    g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, hidden);
    g_assert_false (has_row (fixture, "trash"));
    g_assert_false (has_row (fixture, fixture->bookmark_id));
    g_assert_true (has_row (fixture, "home"));

    /* Hiding a bookmark keeps it. */
    g_assert_true (nautilus_bookmark_list_contains (fixture->bookmarks, fixture->bookmark));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_assert_true (has_row (fixture, "trash"));
    g_assert_true (has_row (fixture, fixture->bookmark_id));
}

static void
test_open_and_select (Fixture       *fixture,
                      gconstpointer  user_data)
{
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) elsewhere = g_file_new_for_path (test_get_tmp_dir ());
    GtkListBoxRow *row;

    g_object_set (fixture->sidebar, "window-slot", slot, NULL);

    /* Activating a row opens its location in the slot... */
    g_signal_emit_by_name (fixture->list_box, "row-activated", get_row (fixture, fixture->bookmark_id));
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_location (slot) == NULL ||
                        !g_file_equal (nautilus_window_slot_get_location (slot), fixture->bookmark));

    /* ...and the selection follows the slot's location, whoever changed it. */
    row = gtk_list_box_get_selected_row (fixture->list_box);
    g_assert_true (row == get_row (fixture, fixture->bookmark_id));

    nautilus_window_slot_open_location_full (slot, elsewhere, NULL);
    ITER_CONTEXT_WHILE (gtk_list_box_get_selected_row (fixture->list_box) != NULL);

    g_object_set (fixture->sidebar, "window-slot", NULL, NULL);
}

static GtkWidget *
find_widget (GtkWidget *widget,
             GType      type)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_widget (child, type);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

/* Whether @menu or one of its sections has an entry for @action. */
static gboolean
menu_has_action (GMenuModel *menu,
                 const char *action)
{
    g_autofree char *detailed = g_strconcat ("peregrine-sidebar.", action, NULL);

    for (int i = 0; i < g_menu_model_get_n_items (menu); i++)
    {
        g_autofree char *name = NULL;
        g_autoptr (GMenuModel) section = g_menu_model_get_item_link (menu, i, G_MENU_LINK_SECTION);

        if (section != NULL && menu_has_action (section, action))
        {
            return TRUE;
        }
        if (g_menu_model_get_item_attribute (menu, i, G_MENU_ATTRIBUTE_ACTION, "s", &name) &&
            g_str_equal (name, detailed))
        {
            return TRUE;
        }
    }

    return FALSE;
}

/* Each kind of item gets upstream's entries; Unpin from Sidebar takes the
 * place of Remove from Bookmarks. */
static void
test_item_menus (Fixture       *fixture,
                 gconstpointer  user_data)
{
    g_autoptr (GMenuModel) bookmark = peregrine_sidebar_get_item_menu (fixture->sidebar, fixture->bookmark_id);
    g_autoptr (GMenuModel) home = peregrine_sidebar_get_item_menu (fixture->sidebar, "home");
    g_autoptr (GMenuModel) trash = peregrine_sidebar_get_item_menu (fixture->sidebar, "trash");
    g_autoptr (GMenuModel) network = peregrine_sidebar_get_item_menu (fixture->sidebar, "network");
    g_autoptr (GMenuModel) header = peregrine_sidebar_get_item_menu (fixture->sidebar, "header:favorites");
    g_autoptr (GMenuModel) unknown = peregrine_sidebar_get_item_menu (fixture->sidebar, "bookmark:file:///nowhere");
    const char *open_actions[] = { "open", "open-tab", "open-window", "hide" };

    for (guint i = 0; i < G_N_ELEMENTS (open_actions); i++)
    {
        g_assert_true (menu_has_action (bookmark, open_actions[i]));
        g_assert_true (menu_has_action (home, open_actions[i]));
        g_assert_true (menu_has_action (trash, open_actions[i]));
        g_assert_true (menu_has_action (network, open_actions[i]));
    }

    g_assert_true (menu_has_action (bookmark, "remove-bookmark"));
    g_assert_true (menu_has_action (bookmark, "rename"));
    g_assert_true (menu_has_action (bookmark, "properties"));
    g_assert_false (menu_has_action (home, "remove-bookmark"));
    g_assert_false (menu_has_action (home, "rename"));
    g_assert_true (menu_has_action (home, "properties"));
    g_assert_true (menu_has_action (trash, "empty-trash"));
    g_assert_true (menu_has_action (trash, "privacy-settings"));
    g_assert_true (menu_has_action (trash, "properties"));
    g_assert_false (menu_has_action (home, "empty-trash"));
    g_assert_false (menu_has_action (network, "properties"));
    g_assert_false (menu_has_action (home, "eject"));

    g_assert_null (header);
    g_assert_null (unknown);
}

static void
test_remove_bookmark (Fixture       *fixture,
                      gconstpointer  user_data)
{
    g_auto (GStrv) hidden = NULL;

    gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "peregrine-sidebar.remove-bookmark", "s", "home");
    g_assert_true (has_row (fixture, "home"));

    gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "peregrine-sidebar.remove-bookmark", "s",
                                fixture->bookmark_id);
    g_assert_null (nautilus_bookmark_list_get_bookmark (fixture->bookmarks, fixture->bookmark));
    ITER_CONTEXT_WHILE (has_row (fixture, fixture->bookmark_id));
    hidden = g_settings_get_strv (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_assert_cmpuint (g_strv_length (hidden), ==, 0);
}

static AdwAlertDialog *
find_alert_dialog (void)
{
    GListModel *toplevels = gtk_window_get_toplevels ();

    for (guint i = 0; i < g_list_model_get_n_items (toplevels); i++)
    {
        g_autoptr (GtkWidget) toplevel = g_list_model_get_item (toplevels, i);
        GtkWidget *dialog = find_widget (toplevel, ADW_TYPE_ALERT_DIALOG);

        if (dialog != NULL)
        {
            return ADW_ALERT_DIALOG (dialog);
        }
    }

    return NULL;
}

/* Rename asks for a name, refuses one another bookmark has, and renames
 * the bookmark itself. */
static void
test_rename_bookmark (Fixture       *fixture,
                      gconstpointer  user_data)
{
    g_autoptr (GFile) other = g_file_new_build_filename (test_get_tmp_dir (), "other", NULL);
    NautilusBookmark *bookmark;
    AdwAlertDialog *dialog;
    GtkEditable *entry;

    g_file_make_directory (other, NULL, NULL);
    nautilus_bookmark_list_add (fixture->bookmarks, other, -1);
    bookmark = nautilus_bookmark_list_get_bookmark (fixture->bookmarks, fixture->bookmark);

    gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "peregrine-sidebar.rename", "s", fixture->bookmark_id);
    ITER_CONTEXT_WHILE ((dialog = find_alert_dialog ()) == NULL);
    entry = GTK_EDITABLE (adw_alert_dialog_get_extra_child (dialog));
    g_assert_cmpstr (gtk_editable_get_text (entry), ==, "bookmarked");

    gtk_editable_set_text (entry, "other");
    g_assert_false (adw_alert_dialog_get_response_enabled (dialog, "rename"));
    gtk_editable_set_text (entry, "");
    g_assert_false (adw_alert_dialog_get_response_enabled (dialog, "rename"));
    gtk_editable_set_text (entry, "Renamed");
    g_assert_true (adw_alert_dialog_get_response_enabled (dialog, "rename"));

    g_signal_emit_by_name (dialog, "response", "rename");
    g_assert_cmpstr (nautilus_bookmark_get_name (bookmark), ==, "Renamed");
    adw_dialog_force_close (ADW_DIALOG (dialog));
    ITER_CONTEXT_WHILE (find_alert_dialog () != NULL);
}

static gboolean
press_key (Fixture         *fixture,
           const char      *id,
           guint            keyval,
           GdkModifierType  state)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (GTK_WIDGET (fixture->list_box));
    gboolean handled = FALSE;

    gtk_widget_grab_focus (GTK_WIDGET (get_row (fixture, id)));
    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (GTK_IS_EVENT_CONTROLLER_KEY (controller))
        {
            g_signal_emit_by_name (controller, "key-pressed", keyval, 0, state, &handled);
        }
    }

    return handled;
}

static gboolean
is_focused (Fixture    *fixture,
            const char *id)
{
    GtkWidget *focus = gtk_root_get_focus (GTK_ROOT (fixture->window));

    return focus != NULL && focus == GTK_WIDGET (get_row (fixture, id));
}

/* Upstream's keys on the focused row. */
static void
test_keys (Fixture       *fixture,
           gconstpointer  user_data)
{
    AdwAlertDialog *dialog;
    GtkWidget *popover;

    /* Shift+F10 opens the context menu. */
    g_assert_true (press_key (fixture, "home", GDK_KEY_F10, GDK_SHIFT_MASK));
    popover = find_widget (GTK_WIDGET (fixture->sidebar), GTK_TYPE_POPOVER_MENU);
    g_assert_nonnull (popover);
    ITER_CONTEXT_WHILE (!gtk_widget_get_mapped (popover));
    gtk_popover_popdown (GTK_POPOVER (popover));

    /* F2 and Delete are for bookmarks only. */
    g_assert_false (press_key (fixture, "home", GDK_KEY_F2, 0));
    g_assert_false (press_key (fixture, "home", GDK_KEY_Delete, 0));
    g_assert_true (has_row (fixture, "home"));

    g_assert_true (press_key (fixture, fixture->bookmark_id, GDK_KEY_F2, 0));
    ITER_CONTEXT_WHILE ((dialog = find_alert_dialog ()) == NULL);
    adw_dialog_force_close (ADW_DIALOG (dialog));
    ITER_CONTEXT_WHILE (find_alert_dialog () != NULL);

    g_assert_true (press_key (fixture, fixture->bookmark_id, GDK_KEY_Delete, 0));
    g_assert_null (nautilus_bookmark_list_get_bookmark (fixture->bookmarks, fixture->bookmark));
    /* Focus moves to the row now in its place. */
    ITER_CONTEXT_WHILE (has_row (fixture, fixture->bookmark_id));
    g_assert_true (is_focused (fixture, "header:locations"));

    /* Alt+Down ejects drives only. */
    g_assert_false (press_key (fixture, "home", GDK_KEY_Down, GDK_ALT_MASK));
}

/* A rebuild of the model recreates rows; keyboard focus stays on the
 * same item. */
static void
test_focus_kept (Fixture       *fixture,
                 gconstpointer  user_data)
{
    g_autoptr (GFile) other = g_file_new_build_filename (test_get_tmp_dir (), "other", NULL);
    g_autofree char *other_uri = g_file_get_uri (other);
    g_autofree char *other_id = g_strconcat ("bookmark:", other_uri, NULL);
    GtkListBoxRow *home = get_row (fixture, "home");

    gtk_widget_grab_focus (GTK_WIDGET (home));
    g_assert_true (is_focused (fixture, "home"));

    g_file_make_directory (other, NULL, NULL);
    nautilus_bookmark_list_add (fixture->bookmarks, other, -1);
    ITER_CONTEXT_WHILE (!has_row (fixture, other_id));

    g_assert_true (get_row (fixture, "home") != home);
    g_assert_true (is_focused (fixture, "home"));
}

/* @fraction of the way down row @id, in the list box. */
static double
row_y (Fixture    *fixture,
       const char *id,
       double      fraction)
{
    graphene_rect_t bounds;

    /* The model rebuilds every row when anything changes; the new ones get
     * their place in the next layout. */
    ITER_CONTEXT_WHILE (gtk_widget_get_height (GTK_WIDGET (get_row (fixture, id))) == 0);
    g_assert_true (gtk_widget_compute_bounds (GTK_WIDGET (get_row (fixture, id)),
                                              GTK_WIDGET (fixture->list_box), &bounds));

    return bounds.origin.y + bounds.size.height * fraction;
}

static gboolean
count_frame (GtkWidget     *widget,
             GdkFrameClock *clock,
             gpointer       user_data)
{
    guint *frames = user_data;

    (*frames)++;

    return G_SOURCE_CONTINUE;
}

/* A tick callback keeps frames coming even if what was queued to draw is
 * gone meanwhile. */
static void
wait_for_frames (GtkWidget *widget)
{
    guint frames = 0;
    guint id = gtk_widget_add_tick_callback (widget, count_frame, &frames, NULL);

    ITER_CONTEXT_WHILE (frames < 3);
    gtk_widget_remove_tick_callback (widget, id);
}

static GtkWidget *
get_row_icon (Fixture    *fixture,
              const char *id)
{
    GtkWidget *box = gtk_list_box_row_get_child (get_row (fixture, id));

    if (GTK_IS_REVEALER (box))
    {
        box = gtk_revealer_get_child (GTK_REVEALER (box));
    }

    return gtk_widget_get_first_child (box);
}

/* Pixels of @row that differ from its background, inside @widget. */
static guint
count_ink (GtkWidget *row,
           GtkWidget *widget)
{
    graphene_rect_t box, area;
    int width, height;
    g_autoptr (GdkPaintable) paintable = gtk_widget_paintable_new (row);
    GtkSnapshot *snapshot = gtk_snapshot_new ();
    g_autoptr (GskRenderNode) node = NULL;
    g_autoptr (GskRenderer) renderer = gsk_cairo_renderer_new ();
    g_autoptr (GdkTexture) texture = NULL;
    g_autofree guint32 *pixels = NULL;
    guint32 background;
    guint ink = 0;

    g_assert_true (gtk_widget_compute_bounds (row, row, &box));
    g_assert_true (gtk_widget_compute_bounds (widget, row, &area));
    width = ceilf (box.size.width);
    height = ceilf (box.size.height);
    gdk_paintable_snapshot (paintable, snapshot, width, height);
    node = gtk_snapshot_free_to_node (snapshot);
    g_assert_nonnull (node);
    g_assert_true (gsk_renderer_realize_for_display (renderer, gtk_widget_get_display (row), NULL));
    texture = gsk_renderer_render_texture (renderer, node, &GRAPHENE_RECT_INIT (0, 0, width, height));
    gsk_renderer_unrealize (renderer);
    pixels = g_new (guint32, width * height);
    gdk_texture_download (texture, (guint8 *) pixels, width * 4);

    background = pixels[0];
    for (int y = MAX (0, area.origin.y - box.origin.y); y < MIN (height, area.origin.y - box.origin.y + area.size.height); y++)
    {
        for (int x = MAX (0, area.origin.x - box.origin.x); x < MIN (width, area.origin.x - box.origin.x + area.size.width); x++)
        {
            ink += pixels[y * width + x] != background;
        }
    }

    return ink;
}

static GtkRevealer *
get_row_revealer (Fixture    *fixture,
                  const char *id)
{
    GtkWidget *child = gtk_list_box_row_get_child (get_row (fixture, id));

    g_assert_true (GTK_IS_REVEALER (child));

    return GTK_REVEALER (child);
}

/* A section's rows slide closed and open under its header. */
static void
test_section_slides (Fixture       *fixture,
                     gconstpointer  user_data)
{
    GtkListBoxRow *header;
    GtkRevealer *revealer;

    set_animations (TRUE);
    row_y (fixture, fixture->bookmark_id, 0);

    click_chevron (fixture, "header:favorites");
    /* The rows stay while they slide closed; the chevron turns at once. */
    revealer = get_row_revealer (fixture, fixture->bookmark_id);
    g_assert_false (gtk_revealer_get_reveal_child (revealer));
    g_assert_true (gtk_revealer_get_child_revealed (revealer));
    header = get_row (fixture, "header:favorites");
    g_assert_true (gtk_widget_has_css_class (GTK_WIDGET (header), "peregrine-sidebar-collapsed"));
    g_assert_false (is_section_collapsed ("favorites"));
    ITER_CONTEXT_WHILE (has_row (fixture, fixture->bookmark_id));
    g_assert_true (is_section_collapsed ("favorites"));

    /* New rows start closed and slide open. */
    click_chevron (fixture, "header:favorites");
    revealer = get_row_revealer (fixture, fixture->bookmark_id);
    g_assert_false (gtk_revealer_get_child_revealed (revealer) && gtk_widget_get_height (GTK_WIDGET (revealer)) > 0);
    g_object_add_weak_pointer (G_OBJECT (revealer), (gpointer *) &revealer);
    ITER_CONTEXT_WHILE (revealer != NULL && !gtk_revealer_get_child_revealed (revealer));
    g_assert_nonnull (revealer);
    g_object_remove_weak_pointer (G_OBJECT (revealer), (gpointer *) &revealer);
    g_assert_false (gtk_widget_has_css_class (GTK_WIDGET (get_row (fixture, "header:favorites")),
                                              "peregrine-sidebar-collapsed"));

    /* Opened again before it finished closing: it stays open. */
    click_chevron (fixture, "header:favorites");
    click_chevron (fixture, "header:favorites");
    g_assert_true (gtk_revealer_get_reveal_child (get_row_revealer (fixture, fixture->bookmark_id)));
    wait_for_frames (GTK_WIDGET (fixture->list_box));
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    g_assert_true (has_row (fixture, fixture->bookmark_id));
    g_assert_false (is_section_collapsed ("favorites"));

    /* Without animations it collapses at once. */
    set_animations (FALSE);
    click_chevron (fixture, "header:favorites");
    g_assert_false (has_row (fixture, fixture->bookmark_id));
    gtk_settings_reset_property (gtk_settings_get_default (), "gtk-enable-animations");
}

/* Enter or Space on a focused header toggles its section. */
static void
test_header_keys (Fixture       *fixture,
                  gconstpointer  user_data)
{
    set_animations (FALSE);
    g_assert_true (press_key (fixture, "header:favorites", GDK_KEY_space, 0));
    g_assert_true (is_section_collapsed ("favorites"));
    g_assert_true (press_key (fixture, "header:favorites", GDK_KEY_Return, 0));
    g_assert_false (is_section_collapsed ("favorites"));
    gtk_settings_reset_property (gtk_settings_get_default (), "gtk-enable-animations");
}

/* Ink of the Favorites chevron, with the pointer on the header or not.
 * If the model rebuilt the row meanwhile, look again. */
static guint
get_chevron_ink (Fixture  *fixture,
                 gboolean  hover)
{
    for (guint attempt = 0; attempt < 10; attempt++)
    {
        GtkWidget *header;
        guint ink;

        row_y (fixture, "header:favorites", 0);
        header = GTK_WIDGET (get_row (fixture, "header:favorites"));
        g_object_add_weak_pointer (G_OBJECT (header), (gpointer *) &header);
        if (hover)
        {
            gtk_widget_set_state_flags (header, GTK_STATE_FLAG_PRELIGHT, FALSE);
        }
        wait_for_frames (GTK_WIDGET (fixture->list_box));

        if (header == NULL)
        {
            continue;
        }

        ink = count_ink (header, get_chevron (fixture, "header:favorites"));
        gtk_widget_unset_state_flags (header, GTK_STATE_FLAG_PRELIGHT);
        g_object_remove_weak_pointer (G_OBJECT (header), (gpointer *) &header);

        return ink;
    }

    g_assert_not_reached ();
}

/* The chevron shows only while the pointer is on the header. */
/* The height of @widget's drawing in @row, and how opaque its most opaque
 * pixel is (0–255): on a row with no background, a glyph's tone is its
 * alpha. */
static void
test_chevron_on_hover (Fixture       *fixture,
                       gconstpointer  user_data)
{
    g_assert_cmpuint (get_chevron_ink (fixture, FALSE), ==, 0);
    g_assert_cmpuint (get_chevron_ink (fixture, TRUE), >, 0);
}

/* Items have room inside their highlight, and section headers line up with
 * the icons under them. libadwaita's placessidebar rules take rows' padding
 * off. */
static void
test_row_layout (Fixture       *fixture,
                 gconstpointer  user_data)
{
    GtkWidget *icon;
    GtkWidget *header_label;
    GtkWidget *row;
    graphene_rect_t row_box, icon_in_row, icon_in_list, header_in_list;

    row_y (fixture, "home", 0);
    row = GTK_WIDGET (get_row (fixture, "home"));
    icon = get_row_icon (fixture, "home");
    g_assert_true (GTK_IS_IMAGE (icon));
    /* From the row's border box, which its highlight fills. */
    g_assert_true (gtk_widget_compute_bounds (row, row, &row_box));
    g_assert_true (gtk_widget_compute_bounds (icon, row, &icon_in_row));
    g_assert_cmpfloat (icon_in_row.origin.x - row_box.origin.x, >=, 10 - 0.5);

    g_assert_true (gtk_widget_compute_bounds (icon, GTK_WIDGET (fixture->list_box), &icon_in_list));
    header_label = get_row_icon (fixture, "header:favorites");
    g_assert_true (GTK_IS_LABEL (header_label));
    g_assert_true (gtk_widget_compute_bounds (header_label, GTK_WIDGET (fixture->list_box), &header_in_list));
    g_assert_cmpfloat_with_epsilon (header_in_list.origin.x, icon_in_list.origin.x, 0.5);
}

/* The middle of row @id, in the list's coordinates. */
static double
row_middle (Fixture    *fixture,
            const char *id)
{
    return row_y (fixture, id, 0.5);
}

/* The middle of the first section's title below the top of the list: half
 * the title's 18px, with no gap above it. */
#define FIRST_TITLE_MIDDLE 9

/* The sidebar's measures: rows 28px apart, 60px from the middle of a
 * section's last row to the middle of the next section's first, the
 * section's title 23px above the middle of its first row, the icons 18px
 * from the sidebar's edge and the names 40px, and titles in a lighter grey
 * than the names. */
static void
test_row_sizes (Fixture       *fixture,
                gconstpointer  user_data)
{
    g_autoptr (GPtrArray) ids = NULL;
    guint header_index;
    const char *last_favorite;
    const char *first_location;
    GtkWidget *header_label;
    GtkWidget *icon;
    GtkWidget *label;
    graphene_rect_t box;
    double header_middle;
    GdkRGBA header_color, label_color;

    row_y (fixture, "home", 0);
    ids = get_row_ids (fixture->list_box);
    g_assert_true (g_ptr_array_find_with_equal_func (ids, "header:locations", g_str_equal, &header_index));
    last_favorite = ids->pdata[header_index - 1];
    first_location = ids->pdata[header_index + 1];

    header_label = get_row_icon (fixture, "header:locations");
    g_assert_true (gtk_widget_compute_bounds (header_label, GTK_WIDGET (fixture->list_box), &box));
    header_middle = box.origin.y + box.size.height / 2;
    g_test_message ("row %d high; %s to %s: %.1f; title %.1f above the first row",
                    gtk_widget_get_height (GTK_WIDGET (get_row (fixture, "home"))),
                    last_favorite, first_location,
                    row_middle (fixture, first_location) - row_middle (fixture, last_favorite),
                    row_middle (fixture, first_location) - header_middle);
    g_assert_cmpint (gtk_widget_get_height (GTK_WIDGET (get_row (fixture, "home"))), ==, 28);
    g_assert_cmpfloat_with_epsilon (row_middle (fixture, first_location) - row_middle (fixture, last_favorite), 60, 0.5);
    g_assert_cmpfloat_with_epsilon (row_middle (fixture, first_location) - header_middle, 23, 1);

    /* The gap is between sections: none above the first title, which
     * stands level with the list's column titles. */
    header_label = get_row_icon (fixture, "header:favorites");
    g_assert_true (gtk_widget_compute_bounds (header_label, GTK_WIDGET (fixture->list_box), &box));
    g_test_message ("first title's middle %.1f below the list's top", box.origin.y + box.size.height / 2);
    g_assert_cmpfloat_with_epsilon (box.origin.y + box.size.height / 2, FIRST_TITLE_MIDDLE, 1);

    icon = get_row_icon (fixture, "home");
    label = gtk_widget_get_next_sibling (icon);
    g_assert_true (GTK_IS_LABEL (label));
    g_assert_true (gtk_widget_compute_bounds (icon, GTK_WIDGET (fixture->sidebar), &box));
    g_test_message ("icon at %.1f, %.1f wide", box.origin.x, box.size.width);
    g_assert_cmpfloat_with_epsilon (box.origin.x, 18, 0.5);
    g_assert_true (gtk_widget_compute_bounds (label, GTK_WIDGET (fixture->sidebar), &box));
    g_test_message ("name at %.1f", box.origin.x);
    g_assert_cmpfloat_with_epsilon (box.origin.x, 40, 0.5);

    gtk_widget_get_color (header_label, &header_color);
    gtk_widget_get_color (label, &label_color);
    /* On top of the dim-label's opacity, which GTK does not report. */
    g_test_message ("title alpha %.2f, name alpha %.2f", header_color.alpha, label_color.alpha);
    g_assert_cmpfloat (header_color.alpha, <, label_color.alpha * 0.8);
}

/* A stand-in for NautilusWindow, which needs a started application: the
 * same "active-slot" property and the same split view around the sidebar. */
#define TEST_TYPE_WINDOW (test_window_get_type ())
G_DECLARE_FINAL_TYPE (TestWindow, test_window, TEST, WINDOW, GtkWindow)

struct _TestWindow
{
    GtkWindow parent_instance;
    NautilusWindowSlot *active_slot;
};

G_DEFINE_FINAL_TYPE (TestWindow, test_window, GTK_TYPE_WINDOW)

static void
test_window_get_property (GObject    *object,
                          guint       prop_id,
                          GValue     *value,
                          GParamSpec *pspec)
{
    g_value_set_object (value, TEST_WINDOW (object)->active_slot);
}

static void
test_window_set_property (GObject      *object,
                          guint         prop_id,
                          const GValue *value,
                          GParamSpec   *pspec)
{
    g_set_object (&TEST_WINDOW (object)->active_slot, g_value_get_object (value));
    g_object_notify_by_pspec (object, pspec);
}

static void
test_window_dispose (GObject *object)
{
    g_clear_object (&TEST_WINDOW (object)->active_slot);

    G_OBJECT_CLASS (test_window_parent_class)->dispose (object);
}

static void
test_window_class_init (TestWindowClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->get_property = test_window_get_property;
    object_class->set_property = test_window_set_property;
    object_class->dispose = test_window_dispose;
    g_object_class_install_property (object_class, 1,
                                     g_param_spec_object ("active-slot", NULL, NULL,
                                                          NAUTILUS_TYPE_WINDOW_SLOT,
                                                          G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY));
}

static void
test_window_init (TestWindow *self)
{
}

static GtkWidget *
build_window (GtkWidget **upstream_sidebar_out)
{
    GtkWidget *window = g_object_new (TEST_TYPE_WINDOW, NULL);
    GtkWidget *split_view = adw_overlay_split_view_new ();
    GtkWidget *toolbar_view = adw_toolbar_view_new ();
    GtkWidget *upstream_sidebar = nautilus_sidebar_new ();

    adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (toolbar_view), upstream_sidebar);
    adw_overlay_split_view_set_sidebar (ADW_OVERLAY_SPLIT_VIEW (split_view), toolbar_view);
    gtk_window_set_child (GTK_WINDOW (window), split_view);

    *upstream_sidebar_out = upstream_sidebar;

    return window;
}

/* The hook in nautilus-window.c puts Peregrine's sidebar in place of
 * upstream's, unless the key is turned off. */
static void
test_install_in_window (void)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    GtkWidget *window;
    GtkWidget *upstream_sidebar;
    GtkWidget *sidebar;
    GtkWidget *split_view;

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR, FALSE);
    window = build_window (&upstream_sidebar);
    peregrine_sidebar_install (window, upstream_sidebar);
    g_assert_null (find_widget (window, PEREGRINE_TYPE_SIDEBAR));
    g_assert_true (find_widget (window, NAUTILUS_TYPE_PLACES_SIDEBAR) == upstream_sidebar);
    gtk_window_destroy (GTK_WINDOW (window));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR);
    window = build_window (&upstream_sidebar);
    peregrine_sidebar_install (window, upstream_sidebar);
    sidebar = find_widget (window, PEREGRINE_TYPE_SIDEBAR);
    g_assert_nonnull (sidebar);
    g_assert_null (find_widget (window, NAUTILUS_TYPE_PLACES_SIDEBAR));
    /* Upstream's widget lives on for the window's own pointers to it. */
    g_assert_true (NAUTILUS_IS_PLACES_SIDEBAR (upstream_sidebar));

    /* The default width, whatever the window's. */
    split_view = gtk_widget_get_ancestor (sidebar, ADW_TYPE_OVERLAY_SPLIT_VIEW);
    gtk_window_set_default_size (GTK_WINDOW (window), 1200, 600);
    gtk_window_present (GTK_WINDOW (window));
    ITER_CONTEXT_WHILE (gtk_widget_get_width (sidebar) == 0);
    wait_for_frames (sidebar);
    g_test_message ("sidebar %d wide", gtk_widget_get_width (gtk_widget_get_ancestor (sidebar, ADW_TYPE_TOOLBAR_VIEW)));
    g_assert_cmpint (gtk_widget_get_width (gtk_widget_get_ancestor (sidebar, ADW_TYPE_TOOLBAR_VIEW)), ==, 195);
    g_assert_true (adw_overlay_split_view_get_sidebar_width_unit (ADW_OVERLAY_SPLIT_VIEW (split_view)) == ADW_LENGTH_UNIT_PX);

    /* The sidebar follows the window's active slot. */
    g_object_set (window, "active-slot", slot, NULL);
    g_assert_true (peregrine_sidebar_get_window_slot (PEREGRINE_SIDEBAR (sidebar)) == slot);
    gtk_window_destroy (GTK_WINDOW (window));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;

    test_isolate_user_dirs ();
    gtk_test_init (&argc, &argv, NULL);

    if (nautilus_application_is_sandboxed ())
    {
        g_message ("sidebar tests don't work inside a sandbox.");

        return 77;
    }

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    g_test_add_func ("/peregrine/sidebar/install-in-window", test_install_in_window);
    g_test_add ("/peregrine/sidebar/collapse-section", Fixture, NULL,
                fixture_set_up, test_collapse_section, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/section-slides", Fixture, NULL,
                fixture_set_up, test_section_slides, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/header-keys", Fixture, NULL,
                fixture_set_up, test_header_keys, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/chevron-on-hover", Fixture, NULL,
                fixture_set_up, test_chevron_on_hover, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/hide-items", Fixture, NULL,
                fixture_set_up, test_hide_items, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/open-and-select", Fixture, NULL,
                fixture_set_up, test_open_and_select, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/item-menus", Fixture, NULL,
                fixture_set_up, test_item_menus, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/remove-bookmark", Fixture, NULL,
                fixture_set_up, test_remove_bookmark, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/rename-bookmark", Fixture, NULL,
                fixture_set_up, test_rename_bookmark, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/keys", Fixture, NULL,
                fixture_set_up, test_keys, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/focus-kept", Fixture, NULL,
                fixture_set_up, test_focus_kept, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/row-layout", Fixture, NULL,
                fixture_set_up, test_row_layout, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/row-sizes", Fixture, NULL,
                fixture_set_up, test_row_sizes, fixture_tear_down);

    return g_test_run ();
}

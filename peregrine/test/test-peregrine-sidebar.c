/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "test-peregrine-sidebar"

#include <glib/gstdio.h>
#include <math.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-bookmark.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-file.h>
#include <nautilus-file-chooser.h>
#include <nautilus-file-utilities.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-sidebar.h>
#include <nautilus-tag-manager.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-computer-directory.h"
#include "peregrine/peregrine-preferences.h"
#include "peregrine/peregrine-sidebar.h"
#include "peregrine/peregrine-sidebar-resize.h"

typedef struct
{
    GtkWindow *window;
    NautilusBookmarkList *bookmarks;
    PeregrineSidebar *sidebar;
    /* The sidebar's, not owned. */
    PeregrineSidebarModel *model;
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
    g_autofree char *bookmarks_file = g_build_filename (g_get_user_config_dir (), "gtk-3.0", "bookmarks", NULL);

    /* Start from no bookmarks: the list loads its file asynchronously, and
     * earlier tests' bookmarks would land between this test's. */
    g_unlink (bookmarks_file);

    fixture->bookmark = g_file_new_build_filename (test_get_tmp_dir (), "bookmarked", NULL);
    g_file_make_directory (fixture->bookmark, NULL, NULL);
    uri = g_file_get_uri (fixture->bookmark);
    fixture->bookmark_id = g_strconcat ("bookmark:", uri, NULL);

    fixture->bookmarks = nautilus_bookmark_list_new ();
    nautilus_bookmark_list_add (fixture->bookmarks, fixture->bookmark, -1);

    model = peregrine_sidebar_model_new (fixture->bookmarks);
    fixture->sidebar = PEREGRINE_SIDEBAR (peregrine_sidebar_new (model));
    fixture->model = model;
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
    /* A save of the bookmarks file holds the list until it is written; let
     * it finish, or the next test's list loads this test's bookmarks. */
    g_object_add_weak_pointer (G_OBJECT (fixture->bookmarks), (gpointer *) &fixture->bookmarks);
    g_object_unref (fixture->bookmarks);
    ITER_CONTEXT_WHILE (fixture->bookmarks != NULL);
    g_object_unref (fixture->bookmark);
    g_free (fixture->bookmark_id);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_FAVORITES_ORDER);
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
    /* Home is one of Favorites. */
    g_assert_false (has_row (fixture, "home"));
    g_assert_true (has_row (fixture, "network"));

    click_chevron (fixture, "header:favorites");
    g_assert_true (has_row (fixture, fixture->bookmark_id));
    g_assert_true (has_row (fixture, "home"));
    g_assert_false (is_section_collapsed ("favorites"));

    /* Locations collapses too. */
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
    const char *open_actions[] = { "open", "open-tab", "open-window", "remove" };

    for (guint i = 0; i < G_N_ELEMENTS (open_actions); i++)
    {
        g_assert_true (menu_has_action (bookmark, open_actions[i]));
        g_assert_true (menu_has_action (home, open_actions[i]));
        g_assert_true (menu_has_action (trash, open_actions[i]));
        g_assert_true (menu_has_action (network, open_actions[i]));
    }

    g_assert_false (menu_has_action (bookmark, "remove-bookmark"));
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

static gboolean
is_hidden (const char *id)
{
    g_auto (GStrv) hidden = g_settings_get_strv (peregrine_preferences_get (),
                                                 PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);

    return g_strv_contains ((const char * const *) hidden, id);
}

/* Unpin from Sidebar: an ordinary bookmark is deleted from the bookmarks
 * file; a built-in item and an XDG folder are unchecked, so Settings brings
 * them back, and the folder stays a bookmark. */
static void
test_remove_from_sidebar (Fixture       *fixture,
                          gconstpointer  user_data)
{
    g_autofree char *documents_path = g_build_filename (test_get_tmp_dir (), "Docs", NULL);
    g_autofree char *dirs_file = g_build_filename (g_get_user_config_dir (), "user-dirs.dirs", NULL);
    g_autofree char *dirs = g_strdup_printf ("XDG_DOCUMENTS_DIR=\"%s\"\n", documents_path);
    g_autoptr (GFile) documents = g_file_new_for_path (documents_path);
    g_autofree char *documents_id = peregrine_sidebar_get_folder_id (documents);
    g_auto (GStrv) hidden = NULL;

    g_mkdir_with_parents (documents_path, 0700);
    g_assert_true (g_file_set_contents (dirs_file, dirs, -1, NULL));
    g_reload_user_special_dirs_cache ();
    nautilus_bookmark_list_add (fixture->bookmarks, documents, -1);
    ITER_CONTEXT_WHILE (!has_row (fixture, documents_id));

    gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "peregrine-sidebar.remove", "s", "home");
    ITER_CONTEXT_WHILE (has_row (fixture, "home"));
    g_assert_true (is_hidden ("home"));

    gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "peregrine-sidebar.remove", "s", documents_id);
    ITER_CONTEXT_WHILE (has_row (fixture, documents_id));
    g_assert_true (is_hidden (documents_id));
    g_assert_nonnull (nautilus_bookmark_list_get_bookmark (fixture->bookmarks, documents));

    g_settings_reset (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "peregrine-sidebar.remove", "s",
                                fixture->bookmark_id);
    g_assert_null (nautilus_bookmark_list_get_bookmark (fixture->bookmarks, fixture->bookmark));
    ITER_CONTEXT_WHILE (has_row (fixture, fixture->bookmark_id));
    hidden = g_settings_get_strv (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_assert_cmpuint (g_strv_length (hidden), ==, 0);

    g_unlink (dirs_file);
    g_reload_user_special_dirs_cache ();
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

/* Drag and drop. GTK cannot fake a drag, so the tests ask the sidebar what
 * a drop at a point would do, and drop there, through the functions its
 * drop target uses. */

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

static int
bookmark_index (Fixture *fixture,
                GFile   *location)
{
    int index = 0;

    for (GList *l = nautilus_bookmark_list_get_all (fixture->bookmarks); l != NULL; l = l->next, index++)
    {
        if (g_file_equal (nautilus_bookmark_get_location (l->data), location))
        {
            return index;
        }
    }

    return -1;
}

/* The ids of Favorites in the model's order, hidden ones included. */
static GPtrArray *
get_favorites (Fixture *fixture)
{
    GListModel *items = peregrine_sidebar_model_get_items (fixture->model);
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

/* Where @id is in Favorites, as a drop counts: hidden items included. */
static int
favorites_index (Fixture    *fixture,
                 const char *id)
{
    g_autoptr (GPtrArray) ids = get_favorites (fixture);
    guint index;

    return g_ptr_array_find_with_equal_func (ids, id, g_str_equal, &index) ? (int) index : -1;
}

static int
n_favorites (Fixture *fixture)
{
    g_autoptr (GPtrArray) ids = get_favorites (fixture);

    return ids->len;
}

static char *
get_bookmark_id (GFile *location)
{
    g_autofree char *uri = g_file_get_uri (location);

    return g_strconcat ("bookmark:", uri, NULL);
}

/* A new folder in the temporary directory, bookmarked last if @bookmark. */
static GFile *
make_folder (Fixture    *fixture,
             const char *name,
             gboolean    bookmark)
{
    GFile *folder = g_file_new_build_filename (test_get_tmp_dir (), name, NULL);

    g_assert_true (g_file_make_directory (folder, NULL, NULL));
    if (bookmark)
    {
        g_autofree char *id = get_bookmark_id (folder);

        nautilus_bookmark_list_add (fixture->bookmarks, folder, -1);
        ITER_CONTEXT_WHILE (!has_row (fixture, id));
    }

    return folder;
}

/* Files dragged from a view have their info loaded, which tells whether
 * they move or copy. */
static void
file_ready (NautilusFile *file,
            gpointer      user_data)
{
}

static NautilusFile *
load_file (GFile *location)
{
    NautilusFile *file = nautilus_file_get (location);

    nautilus_file_call_when_ready (file, NAUTILUS_ATTRIBUTE_INFO, file_ready, NULL);
    ITER_CONTEXT_WHILE (!nautilus_file_check_if_ready (file, NAUTILUS_ATTRIBUTE_INFO));

    return file;
}

static void
set_files (GValue *value,
           GFile  *first,
           ...)
{
    g_autoslist (GFile) files = NULL;
    va_list args;

    va_start (args, first);
    for (GFile *file = first; file != NULL; file = va_arg (args, GFile *))
    {
        files = g_slist_append (files, g_object_ref (file));
    }
    va_end (args);

    g_value_init (value, GDK_TYPE_FILE_LIST);
    g_value_set_boxed (value, files);
}

static void
set_dragged_row (GValue     *value,
                 Fixture    *fixture,
                 const char *id)
{
    g_value_init (value, PEREGRINE_TYPE_SIDEBAR_ITEM);
    g_value_set_object (value, g_object_get_data (G_OBJECT (get_row (fixture, id)), "peregrine-sidebar-item"));
}

/* The drop's action, and where it goes: @id is the row for a drop into
 * one, NULL for new bookmarks at @index. */
static void
assert_drop (Fixture       *fixture,
             const GValue  *value,
             double         y,
             GdkDragAction  action,
             const char    *id,
             int            index)
{
    g_autofree char *target_id = NULL;
    int target_index;

    g_assert_cmpint (peregrine_sidebar_get_drop_action (fixture->sidebar, value, y,
                                                        &target_id, &target_index), ==, action);
    g_assert_cmpstr (target_id, ==, id);
    g_assert_cmpint (target_index, ==, index);
}

/* The info of a row's folder loads after the row is made; until then it
 * takes no files. */
static void
wait_for_drop_into (Fixture      *fixture,
                    const GValue *value,
                    const char   *id)
{
    ITER_CONTEXT_WHILE (peregrine_sidebar_get_drop_action (fixture->sidebar, value,
                                                           row_y (fixture, id, 0.5), NULL, NULL) == 0);
}

/* A folder dropped on the edge of a Favorites row, Home's too, under the
 * Favorites header or above the Locations header becomes a bookmark there;
 * in the middle of a row it goes into the row's folder. */
static void
test_drop_folder (Fixture       *fixture,
                  gconstpointer  user_data)
{
    g_autoptr (GFile) second = make_folder (fixture, "second", TRUE);
    g_autoptr (GFile) folder = make_folder (fixture, "folder", FALSE);
    g_autofree char *folder_id = get_bookmark_id (folder);
    g_autoptr (NautilusFile) folder_file = load_file (folder);
    g_auto (GValue) value = G_VALUE_INIT;
    g_autofree char *home_target = NULL;
    int home_index;
    int index = bookmark_index (fixture, fixture->bookmark);
    int position = favorites_index (fixture, fixture->bookmark_id);

    set_files (&value, folder, NULL);
    wait_for_drop_into (fixture, &value, fixture->bookmark_id);

    assert_drop (fixture, &value, row_y (fixture, fixture->bookmark_id, 0.1), GDK_ACTION_COPY, NULL, position);
    assert_drop (fixture, &value, row_y (fixture, fixture->bookmark_id, 0.9), GDK_ACTION_COPY, NULL, position + 1);
    assert_drop (fixture, &value, row_y (fixture, fixture->bookmark_id, 0.5),
                 GDK_ACTION_MOVE, fixture->bookmark_id, -1);
    assert_drop (fixture, &value, row_y (fixture, "header:favorites", 0.5), GDK_ACTION_COPY, NULL, 0);
    assert_drop (fixture, &value, row_y (fixture, "header:locations", 0.25),
                 GDK_ACTION_COPY, NULL, n_favorites (fixture));
    assert_drop (fixture, &value, row_y (fixture, "header:locations", 0.75), 0, NULL, -1);
    /* Home is one of Favorites: on its edge a new bookmark, in its middle
     * into it. */
    wait_for_drop_into (fixture, &value, "home");
    assert_drop (fixture, &value, row_y (fixture, "home", 0.1), GDK_ACTION_COPY, NULL, favorites_index (fixture, "home"));
    g_assert_cmpint (peregrine_sidebar_get_drop_action (fixture->sidebar, &value, row_y (fixture, "home", 0.5),
                                                        &home_target, &home_index), !=, 0);
    g_assert_cmpstr (home_target, ==, "home");
    g_assert_cmpint (home_index, ==, -1);

    g_assert_true (peregrine_sidebar_drop (fixture->sidebar, &value,
                                           row_y (fixture, fixture->bookmark_id, 0.9), GDK_ACTION_COPY));
    g_assert_cmpint (bookmark_index (fixture, folder), ==, index + 1);
    g_assert_cmpint (bookmark_index (fixture, second), ==, index + 2);
    ITER_CONTEXT_WHILE (!has_row (fixture, folder_id));
    /* Nothing was copied into the bookmark. */
    g_assert_true (g_file_query_exists (folder, NULL));

    /* No new bookmarks into a collapsed Favorites. */
    g_settings_set_strv (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS,
                         (const char * const[]) { "favorites", NULL });
    assert_drop (fixture, &value, row_y (fixture, "header:favorites", 0.5), 0, NULL, -1);
    assert_drop (fixture, &value, row_y (fixture, "header:locations", 0.25), 0, NULL, -1);
}

/* A folder that is a bookmark already moves to where it is dropped, and
 * the folders dropped with it follow it. */
static void
test_drop_existing_bookmark (Fixture       *fixture,
                             gconstpointer  user_data)
{
    g_autoptr (GFile) second = make_folder (fixture, "second", TRUE);
    g_autoptr (GFile) third = make_folder (fixture, "third", TRUE);
    g_autoptr (GFile) folder = make_folder (fixture, "folder", FALSE);
    g_autofree char *third_id = get_bookmark_id (third);
    g_auto (GValue) value = G_VALUE_INIT;
    int index = bookmark_index (fixture, fixture->bookmark);
    guint n_bookmarks = g_list_length (nautilus_bookmark_list_get_all (fixture->bookmarks));

    /* Before "third": the bookmark comes from above it. */
    set_files (&value, fixture->bookmark, folder, NULL);
    g_assert_true (peregrine_sidebar_drop (fixture->sidebar, &value,
                                           row_y (fixture, third_id, 0.1), GDK_ACTION_COPY));
    g_assert_cmpint (bookmark_index (fixture, second), ==, index);
    g_assert_cmpint (bookmark_index (fixture, fixture->bookmark), ==, index + 1);
    g_assert_cmpint (bookmark_index (fixture, folder), ==, index + 2);
    g_assert_cmpint (bookmark_index (fixture, third), ==, index + 3);
    g_assert_cmpuint (g_list_length (nautilus_bookmark_list_get_all (fixture->bookmarks)), ==, n_bookmarks + 1);
}

/* Any other file goes into the row it is dropped on, even on the edge of
 * a Favorites row; Recent and headers take nothing. */
static void
test_drop_file (Fixture       *fixture,
                gconstpointer  user_data)
{
    g_autoptr (GFile) file = g_file_new_build_filename (test_get_tmp_dir (), "file.txt", NULL);
    g_autoptr (GFile) moved = g_file_get_child (fixture->bookmark, "file.txt");
    g_autoptr (GFileOutputStream) stream = g_file_create (file, G_FILE_CREATE_NONE, NULL, NULL);
    g_autoptr (NautilusFile) nautilus_file = NULL;
    g_auto (GValue) value = G_VALUE_INIT;

    g_assert_nonnull (stream);
    g_output_stream_close (G_OUTPUT_STREAM (stream), NULL, NULL);
    nautilus_file = load_file (file);
    set_files (&value, file, NULL);
    wait_for_drop_into (fixture, &value, fixture->bookmark_id);

    assert_drop (fixture, &value, row_y (fixture, fixture->bookmark_id, 0.1),
                 GDK_ACTION_MOVE, fixture->bookmark_id, -1);
    assert_drop (fixture, &value, row_y (fixture, "header:favorites", 0.5), 0, NULL, -1);
    assert_drop (fixture, &value, row_y (fixture, "header:locations", 0.25), 0, NULL, -1);
    if (has_row (fixture, "recent"))
    {
        assert_drop (fixture, &value, row_y (fixture, "recent", 0.5), 0, NULL, -1);
    }

    /* The drop has not settled on one action: the preferred one, a move,
     * is taken. */
    g_assert_true (peregrine_sidebar_drop (fixture->sidebar, &value,
                                           row_y (fixture, fixture->bookmark_id, 0.5),
                                           GDK_ACTION_COPY | GDK_ACTION_MOVE));
    for (guint i = 0; i < 500 && g_file_query_exists (file, NULL); i++)
    {
        while (g_main_context_iteration (NULL, FALSE))
        {
        }
        g_usleep (10000);
    }
    g_assert_false (g_file_query_exists (file, NULL));
    g_assert_true (g_file_query_exists (moved, NULL));
}

/* The computer row opens the computer view and takes no files: nothing can
 * be made there. */
static void
test_open_computer (Fixture       *fixture,
                    gconstpointer  user_data)
{
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) computer = g_file_new_for_uri (PEREGRINE_COMPUTER_VIEW_URI);
    g_autoptr (GFile) file = g_file_new_build_filename (test_get_tmp_dir (), "file.txt", NULL);
    g_autoptr (GFileOutputStream) stream = g_file_create (file, G_FILE_CREATE_NONE, NULL, NULL);
    g_autoptr (NautilusFile) nautilus_file = NULL;
    g_auto (GValue) value = G_VALUE_INIT;

    g_object_set (fixture->sidebar, "window-slot", slot, NULL);

    g_signal_emit_by_name (fixture->list_box, "row-activated", get_row (fixture, "computer"));
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_location (slot) == NULL ||
                        !g_file_equal (nautilus_window_slot_get_location (slot), computer));
    g_assert_true (gtk_list_box_get_selected_row (fixture->list_box) == get_row (fixture, "computer"));
    g_assert_cmpstr (nautilus_window_slot_get_title (slot), ==, g_get_host_name ());

    g_assert_nonnull (stream);
    g_output_stream_close (G_OUTPUT_STREAM (stream), NULL, NULL);
    nautilus_file = load_file (file);
    set_files (&value, file, NULL);
    wait_for_drop_into (fixture, &value, fixture->bookmark_id);
    assert_drop (fixture, &value, row_y (fixture, "computer", 0.5), 0, NULL, -1);

    g_object_set (fixture->sidebar, "window-slot", NULL, NULL);
}

/* A dragged bookmark goes above or below the Favorites row it is over,
 * Home's too, counted in the whole Favorites list, hidden items included.
 * The GTK bookmarks file takes the bookmarks' new order. */
static void
test_reorder_bookmark (Fixture       *fixture,
                       gconstpointer  user_data)
{
    g_autoptr (GFile) second = make_folder (fixture, "second", TRUE);
    g_autoptr (GFile) third = make_folder (fixture, "third", TRUE);
    g_autofree char *second_id = get_bookmark_id (second);
    g_autofree char *third_id = get_bookmark_id (third);
    g_auto (GValue) value = G_VALUE_INIT;
    int index = bookmark_index (fixture, fixture->bookmark);
    int position = favorites_index (fixture, fixture->bookmark_id);

    set_dragged_row (&value, fixture, third_id);
    assert_drop (fixture, &value, row_y (fixture, fixture->bookmark_id, 0.4), GDK_ACTION_MOVE, NULL, position);
    assert_drop (fixture, &value, row_y (fixture, fixture->bookmark_id, 0.6), GDK_ACTION_MOVE, NULL, position + 1);
    assert_drop (fixture, &value, row_y (fixture, "header:locations", 0.25),
                 GDK_ACTION_MOVE, NULL, n_favorites (fixture));
    assert_drop (fixture, &value, row_y (fixture, "home", 0.6),
                 GDK_ACTION_MOVE, NULL, favorites_index (fixture, "home") + 1);

    g_assert_true (peregrine_sidebar_drop (fixture->sidebar, &value,
                                           row_y (fixture, fixture->bookmark_id, 0.4), GDK_ACTION_MOVE));
    g_assert_cmpint (bookmark_index (fixture, third), ==, index);
    g_assert_cmpint (bookmark_index (fixture, fixture->bookmark), ==, index + 1);
    g_assert_cmpint (bookmark_index (fixture, second), ==, index + 2);
    ITER_CONTEXT_WHILE (favorites_index (fixture, third_id) != position);

    /* With the bookmark above hidden, "second" is still at its own index. */
    g_settings_set_strv (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                         (const char * const[]) { fixture->bookmark_id, NULL });
    ITER_CONTEXT_WHILE (has_row (fixture, fixture->bookmark_id));
    g_value_unset (&value);
    set_dragged_row (&value, fixture, third_id);
    assert_drop (fixture, &value, row_y (fixture, second_id, 0.6),
                 GDK_ACTION_MOVE, NULL, favorites_index (fixture, second_id) + 1);
}

/* Recent, Starred, Home and Trash are Favorites like the bookmarks, in a
 * free order: Trash dragged between two bookmarks stays there, a new model
 * (a restart) keeps the order, and the bookmarks file is left as it was. */
static void
test_reorder_places (Fixture       *fixture,
                     gconstpointer  user_data)
{
    g_autoptr (GFile) second = make_folder (fixture, "second", TRUE);
    g_autofree char *second_id = get_bookmark_id (second);
    g_auto (GValue) value = G_VALUE_INIT;
    g_autoptr (PeregrineSidebarModel) model = NULL;
    GListModel *items;
    int trash_at = -1;
    int bookmark_at = -1;
    int second_at = -1;

    g_assert_cmpint (favorites_index (fixture, "trash"), <, favorites_index (fixture, fixture->bookmark_id));

    set_dragged_row (&value, fixture, "trash");
    assert_drop (fixture, &value, row_y (fixture, second_id, 0.4),
                 GDK_ACTION_MOVE, NULL, favorites_index (fixture, second_id));
    g_assert_true (peregrine_sidebar_drop (fixture->sidebar, &value,
                                           row_y (fixture, second_id, 0.4), GDK_ACTION_MOVE));
    ITER_CONTEXT_WHILE (favorites_index (fixture, "trash") != favorites_index (fixture, fixture->bookmark_id) + 1);
    g_assert_cmpint (favorites_index (fixture, "trash"), ==, favorites_index (fixture, second_id) - 1);
    g_assert_cmpint (bookmark_index (fixture, fixture->bookmark), ==, 0);
    g_assert_cmpint (bookmark_index (fixture, second), ==, 1);

    model = peregrine_sidebar_model_new (fixture->bookmarks);
    items = peregrine_sidebar_model_get_items (model);
    for (guint i = 0; i < g_list_model_get_n_items (items); i++)
    {
        g_autoptr (PeregrineSidebarItem) item = g_list_model_get_item (items, i);
        const char *id = peregrine_sidebar_item_get_id (item);

        trash_at = g_str_equal (id, "trash") ? (int) i : trash_at;
        bookmark_at = g_str_equal (id, fixture->bookmark_id) ? (int) i : bookmark_at;
        second_at = g_str_equal (id, second_id) ? (int) i : second_at;
    }
    g_assert_cmpint (bookmark_at, <, trash_at);
    g_assert_cmpint (trash_at, <, second_at);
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

/* Where each visible row is drawn, by id: the top of its border box in the
 * list box, CSS transforms included. */
static GHashTable *
get_row_tops (Fixture *fixture)
{
    GHashTable *tops = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    g_autoptr (GPtrArray) ids = NULL;

    wait_for_frames (GTK_WIDGET (fixture->list_box));
    ids = get_row_ids (fixture->list_box);
    for (guint i = 0; i < ids->len; i++)
    {
        graphene_rect_t bounds;
        double *top = g_new (double, 1);

        g_assert_true (gtk_widget_compute_bounds (GTK_WIDGET (get_row (fixture, ids->pdata[i])),
                                                  GTK_WIDGET (fixture->list_box), &bounds));
        *top = bounds.origin.y;
        g_hash_table_insert (tops, g_strdup (ids->pdata[i]), top);
    }

    return tops;
}

/* How far row @id is drawn below where it was in @before. */
static double
get_row_offset (Fixture    *fixture,
                GHashTable *before,
                const char *id)
{
    g_autoptr (GHashTable) now = get_row_tops (fixture);

    g_assert_true (g_hash_table_contains (before, id));
    g_assert_true (g_hash_table_contains (now, id));

    return *(double *) g_hash_table_lookup (now, id) - *(double *) g_hash_table_lookup (before, id);
}

/* Rows from @first_id on are drawn one row lower than in @before, those
 * above it where they were; with @first_id NULL, none moved. No row keeps
 * the drop line of old. */
static void
assert_room_from (Fixture    *fixture,
                  GHashTable *before,
                  const char *first_id)
{
    g_autoptr (GHashTable) now = get_row_tops (fixture);
    g_autoptr (GPtrArray) ids = get_row_ids (fixture->list_box);
    gboolean moved = FALSE;

    for (guint i = 0; i < ids->len; i++)
    {
        const char *id = ids->pdata[i];
        GtkWidget *row = GTK_WIDGET (get_row (fixture, id));
        double offset = *(double *) g_hash_table_lookup (now, id) - *(double *) g_hash_table_lookup (before, id);

        moved = moved || g_strcmp0 (id, first_id) == 0;
        g_assert_cmpfloat_with_epsilon (offset, moved ? 28 : 0, 0.5);
        g_assert_false (gtk_widget_has_css_class (row, "peregrine-sidebar-drop-before"));
        g_assert_false (gtk_widget_has_css_class (row, "peregrine-sidebar-drop-after"));
    }
}

static gboolean
any_row_has_class (Fixture    *fixture,
                   const char *css_class)
{
    GtkListBoxRow *row;

    for (int i = 0; (row = gtk_list_box_get_row_at_index (fixture->list_box, i)) != NULL; i++)
    {
        if (gtk_widget_has_css_class (GTK_WIDGET (row), css_class))
        {
            return TRUE;
        }
    }

    return FALSE;
}

static guint count_ink (GtkWidget *row,
                        GtkWidget *widget);

/* Pixels drawn over row @id's place in the list box. */
static guint
get_row_ink (Fixture    *fixture,
             const char *id)
{
    wait_for_frames (GTK_WIDGET (fixture->list_box));

    return count_ink (GTK_WIDGET (fixture->list_box), GTK_WIDGET (get_row (fixture, id)));
}

/* A folder dragged in from the files: on the edge of a Favorites row the
 * rows from there down slide one row lower, leaving a gap where it would
 * go; the gap keeps the drop while the pointer is in it. Over a row's
 * middle, and when the drag leaves, the rows slide back. */
static void
test_gap_for_folder (Fixture       *fixture,
                     gconstpointer  user_data)
{
    g_autoptr (GFile) second = make_folder (fixture, "second", TRUE);
    g_autoptr (GFile) folder = make_folder (fixture, "folder", FALSE);
    g_autoptr (NautilusFile) folder_file = load_file (folder);
    g_auto (GValue) value = G_VALUE_INIT;
    g_autoptr (GHashTable) before = NULL;
    int position = favorites_index (fixture, fixture->bookmark_id);
    int target_index;
    double y;

    set_animations (FALSE);
    set_files (&value, folder, NULL);
    wait_for_drop_into (fixture, &value, fixture->bookmark_id);
    before = get_row_tops (fixture);

    y = row_y (fixture, fixture->bookmark_id, 0.1);
    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value, y), ==, GDK_ACTION_COPY);
    assert_room_from (fixture, before, fixture->bookmark_id);

    /* The pointer is in the gap now: it keeps the drop. */
    g_assert_cmpint (peregrine_sidebar_get_drop_action (fixture->sidebar, &value, y, NULL, &target_index),
                     ==, GDK_ACTION_COPY);
    g_assert_cmpint (target_index, ==, position);
    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value, y), ==, GDK_ACTION_COPY);
    assert_room_from (fixture, before, fixture->bookmark_id);

    /* The middle of the row, where it is drawn now, takes the folder in:
     * no gap. */
    y = row_y (fixture, fixture->bookmark_id, 0.5);
    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value, y), ==, GDK_ACTION_MOVE);
    assert_room_from (fixture, before, NULL);

    /* Last in Favorites: Locations make room. */
    y = row_y (fixture, "header:locations", 0.25);
    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value, y), ==, GDK_ACTION_COPY);
    assert_room_from (fixture, before, "header:locations");

    peregrine_sidebar_drag_leave (fixture->sidebar);
    assert_room_from (fixture, before, NULL);
    set_animations (TRUE);
}

/* A dragged row of Favorites leaves its place, and the rows between it and
 * where it would go slide to make room there, so the list keeps its height.
 * Dropped, it is laid out where the gap was, and no row moves. */
static void
test_gap_for_dragged_row (Fixture       *fixture,
                          gconstpointer  user_data)
{
    g_autoptr (GFile) second = make_folder (fixture, "second", TRUE);
    g_autoptr (GFile) third = make_folder (fixture, "third", TRUE);
    g_autoptr (GFile) fourth = make_folder (fixture, "fourth", TRUE);
    g_autofree char *second_id = get_bookmark_id (second);
    g_autofree char *third_id = get_bookmark_id (third);
    g_autofree char *fourth_id = get_bookmark_id (fourth);
    g_auto (GValue) value = G_VALUE_INIT;
    g_autoptr (GHashTable) before = NULL;
    g_autoptr (GHashTable) drawn = NULL;
    g_autoptr (GHashTable) after = NULL;
    g_autoptr (GPtrArray) ids = NULL;
    int position = favorites_index (fixture, fixture->bookmark_id);
    double y;

    set_animations (FALSE);
    before = get_row_tops (fixture);
    g_assert_cmpuint (get_row_ink (fixture, third_id), >, 0);

    peregrine_sidebar_begin_row_drag (fixture->sidebar, third_id);
    assert_room_from (fixture, before, NULL);
    g_assert_true (gtk_widget_has_css_class (GTK_WIDGET (get_row (fixture, third_id)), "peregrine-sidebar-dragged"));
    g_assert_cmpuint (get_row_ink (fixture, third_id), ==, 0);

    set_dragged_row (&value, fixture, third_id);
    y = row_y (fixture, fixture->bookmark_id, 0.4);
    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value, y), ==, GDK_ACTION_MOVE);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, "home"), 0, 0.5);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, fixture->bookmark_id), 28, 0.5);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, second_id), 28, 0.5);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, fourth_id), 0, 0.5);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, "header:locations"), 0, 0.5);

    /* Back down past its own place: the rows between close up. */
    y = row_y (fixture, fourth_id, 0.6);
    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value, y), ==, GDK_ACTION_MOVE);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, second_id), 0, 0.5);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, fourth_id), -28, 0.5);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, "header:locations"), 0, 0.5);

    /* And up again, to drop it above the bookmark. */
    y = row_y (fixture, fixture->bookmark_id, 0.4);
    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value, y), ==, GDK_ACTION_MOVE);
    drawn = get_row_tops (fixture);
    g_assert_true (peregrine_sidebar_drop (fixture->sidebar, &value, y, GDK_ACTION_MOVE));
    peregrine_sidebar_end_row_drag (fixture->sidebar);
    ITER_CONTEXT_WHILE (favorites_index (fixture, third_id) != position);
    ITER_CONTEXT_WHILE (gtk_widget_get_height (GTK_WIDGET (get_row (fixture, third_id))) == 0);

    after = get_row_tops (fixture);
    ids = get_row_ids (fixture->list_box);
    for (guint i = 0; i < ids->len; i++)
    {
        const char *id = ids->pdata[i];
        double expected = g_str_equal (id, third_id) ?
                          *(double *) g_hash_table_lookup (before, fixture->bookmark_id) :
                          *(double *) g_hash_table_lookup (drawn, id);

        g_assert_cmpfloat_with_epsilon (*(double *) g_hash_table_lookup (after, id), expected, 0.5);
    }
    g_assert_false (any_row_has_class (fixture, "peregrine-sidebar-dragged"));
    g_assert_false (any_row_has_class (fixture, "peregrine-sidebar-shift-down"));
    g_assert_cmpuint (get_row_ink (fixture, third_id), >, 0);
    set_animations (TRUE);
}

/* Over Locations a dragged row has nowhere to go: the gap goes back to its
 * own place. When the drag ends without a drop, the row comes back. */
static void
test_gap_dragged_row_returns (Fixture       *fixture,
                              gconstpointer  user_data)
{
    g_autoptr (GFile) second = make_folder (fixture, "second", TRUE);
    g_autofree char *second_id = get_bookmark_id (second);
    g_auto (GValue) value = G_VALUE_INIT;
    g_autoptr (GHashTable) before = NULL;

    set_animations (FALSE);
    before = get_row_tops (fixture);

    peregrine_sidebar_begin_row_drag (fixture->sidebar, second_id);
    set_dragged_row (&value, fixture, second_id);
    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value,
                                                    row_y (fixture, fixture->bookmark_id, 0.4)),
                     ==, GDK_ACTION_MOVE);
    g_assert_cmpfloat_with_epsilon (get_row_offset (fixture, before, fixture->bookmark_id), 28, 0.5);

    g_assert_cmpint (peregrine_sidebar_drag_motion (fixture->sidebar, &value, row_y (fixture, "computer", 0.5)),
                     ==, 0);
    assert_room_from (fixture, before, NULL);
    g_assert_true (gtk_widget_has_css_class (GTK_WIDGET (get_row (fixture, second_id)), "peregrine-sidebar-dragged"));

    peregrine_sidebar_drag_leave (fixture->sidebar);
    peregrine_sidebar_end_row_drag (fixture->sidebar);
    assert_room_from (fixture, before, NULL);
    g_assert_false (any_row_has_class (fixture, "peregrine-sidebar-dragged"));
    g_assert_cmpuint (get_row_ink (fixture, second_id), >, 0);
    set_animations (TRUE);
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
measure_glyph (GtkWidget *row,
               GtkWidget *widget,
               int       *glyph_height,
               guint     *alpha)
{
    graphene_rect_t box, area;
    int width, height;
    g_autoptr (GdkPaintable) paintable = gtk_widget_paintable_new (row);
    GtkSnapshot *snapshot = gtk_snapshot_new ();
    g_autoptr (GskRenderNode) node = NULL;
    g_autoptr (GskRenderer) renderer = gsk_cairo_renderer_new ();
    g_autoptr (GdkTexture) texture = NULL;
    g_autofree guint32 *pixels = NULL;
    int top = -1, bottom = -1;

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

    *alpha = 0;
    for (int y = MAX (0, floorf (area.origin.y)); y < MIN (height, ceilf (area.origin.y + area.size.height)); y++)
    {
        for (int x = MAX (0, floorf (area.origin.x)); x < MIN (width, ceilf (area.origin.x + area.size.width)); x++)
        {
            guint a = pixels[y * width + x] >> 24;

            *alpha = MAX (*alpha, a);
            if (a > 0x20)
            {
                top = top < 0 ? y : top;
                bottom = y;
            }
        }
    }
    *glyph_height = top < 0 ? 0 : bottom - top + 1;
}

/* A drive's eject button is small and light. The test has no drive, so a
 * button is put in a row as the sidebar makes it. */
static void
test_eject_light (Fixture       *fixture,
                  gconstpointer  user_data)
{
    GtkWidget *row = NULL;
    GtkWidget *eject = NULL;
    int glyph_height;
    guint alpha;

    /* The model may still rebuild the rows, the button with them. */
    for (guint attempt = 0; attempt < 10 && row == NULL; attempt++)
    {
        GtkWidget *box = gtk_widget_get_parent (get_row_icon (fixture, "home"));

        row = GTK_WIDGET (get_row (fixture, "home"));
        eject = gtk_button_new_from_icon_name ("media-eject-symbolic");
        gtk_widget_add_css_class (eject, "flat");
        gtk_widget_add_css_class (eject, "peregrine-sidebar-eject");
        gtk_widget_set_valign (eject, GTK_ALIGN_CENTER);
        gtk_box_append (GTK_BOX (box), eject);
        g_object_add_weak_pointer (G_OBJECT (row), (gpointer *) &row);
        wait_for_frames (GTK_WIDGET (fixture->list_box));
        if (row != NULL)
        {
            g_object_remove_weak_pointer (G_OBJECT (row), (gpointer *) &row);
        }
    }
    g_assert_nonnull (row);

    measure_glyph (row, eject, &glyph_height, &alpha);
    g_assert_cmpint (gtk_widget_get_height (eject), <=, 20);
    g_assert_cmpint (glyph_height, >, 0);
    g_assert_cmpint (glyph_height, <=, 10);
    /* The labels' colour is about 200; the dates' 112. */
    g_assert_cmpuint (alpha, <=, 130);
}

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

    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_WIDTH);
    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR, FALSE);
    window = build_window (&upstream_sidebar);
    peregrine_sidebar_install (window, upstream_sidebar);
    g_assert_null (find_widget (window, PEREGRINE_TYPE_SIDEBAR));
    g_assert_false (peregrine_sidebar_toggles_when_wide ());
    g_assert_true (find_widget (window, NAUTILUS_TYPE_PLACES_SIDEBAR) == upstream_sidebar);
    gtk_window_destroy (GTK_WINDOW (window));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR);
    window = build_window (&upstream_sidebar);
    peregrine_sidebar_install (window, upstream_sidebar);
    sidebar = find_widget (window, PEREGRINE_TYPE_SIDEBAR);
    g_assert_nonnull (sidebar);
    g_assert_null (find_widget (window, NAUTILUS_TYPE_PLACES_SIDEBAR));
    /* F9 brings back a sidebar hidden by its edge (the hook in
     * nautilus-window.c leaves the action enabled). */
    g_assert_true (peregrine_sidebar_toggles_when_wide ());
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

/* A window @width wide with Peregrine's sidebar, on screen. */
static GtkWidget *
present_window (int                   width,
                GtkTextDirection      direction,
                AdwOverlaySplitView **split_view_out)
{
    GtkWidget *upstream_sidebar;
    GtkWidget *window = build_window (&upstream_sidebar);
    GtkWidget *sidebar;
    AdwOverlaySplitView *split_view;

    peregrine_sidebar_install (window, upstream_sidebar);
    sidebar = find_widget (window, PEREGRINE_TYPE_SIDEBAR);
    split_view = ADW_OVERLAY_SPLIT_VIEW (gtk_widget_get_ancestor (sidebar, ADW_TYPE_OVERLAY_SPLIT_VIEW));
    gtk_widget_set_direction (GTK_WIDGET (split_view), direction);
    gtk_window_set_default_size (GTK_WINDOW (window), width, 600);
    gtk_window_present (GTK_WINDOW (window));
    ITER_CONTEXT_WHILE (gtk_widget_get_width (sidebar) == 0);
    wait_for_frames (sidebar);

    *split_view_out = split_view;

    return window;
}

static int
get_sidebar_width (AdwOverlaySplitView *split_view)
{
    GtkWidget *pane = adw_overlay_split_view_get_sidebar (split_view);

    wait_for_frames (GTK_WIDGET (split_view));

    return gtk_widget_get_width (pane);
}

static int
get_width_key (void)
{
    return g_settings_get_int (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_WIDTH);
}

static void
reset_width_key (void)
{
    g_settings_reset (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_WIDTH);
}

/* The window count, to see that nothing opened in a new window. */
static guint
count_toplevels (void)
{
    GListModel *toplevels = gtk_window_get_toplevels ();
    guint count = 0;

    for (guint i = 0; i < g_list_model_get_n_items (toplevels); i++)
    {
        g_autoptr (GtkWidget) window = g_list_model_get_item (toplevels, i);

        count += gtk_widget_get_visible (window) ? 1 : 0;
    }

    return count;
}

/* The hook in nautilus-file-chooser.c puts Peregrine's sidebar in the file
 * chooser too, set up as upstream's chooser sets its own: no Trash, no new
 * tabs or windows, no files moved by a drop on a row; bookmarks can still
 * be dropped. */
static void
test_install_in_chooser (void)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());
    g_autoptr (NautilusFile) home_file = load_file (home);
    g_autoptr (GFile) folder = g_file_new_build_filename (test_get_tmp_dir (), "dropped", NULL);
    g_auto (GValue) value = G_VALUE_INIT;
    g_autofree char *chooser_target = NULL;
    Fixture window_fixture = { 0 };
    Fixture chooser_fixture = { 0 };
    GtkWidget *upstream_sidebar;
    GtkWidget *window;
    NautilusFileChooser *chooser;
    NautilusWindowSlot *slot;
    g_autoptr (GMenuModel) menu = NULL;
    guint n_windows;

    g_assert_true (g_file_make_directory (folder, NULL, NULL));
    set_files (&value, folder, NULL);

    /* With the key off, upstream's sidebar stays. */
    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR, FALSE);
    chooser = nautilus_file_chooser_new (NAUTILUS_MODE_OPEN_FILE);
    g_assert_null (find_widget (GTK_WIDGET (chooser), PEREGRINE_TYPE_SIDEBAR));
    g_assert_nonnull (find_widget (GTK_WIDGET (chooser), NAUTILUS_TYPE_PLACES_SIDEBAR));
    gtk_window_destroy (GTK_WINDOW (chooser));
    g_settings_reset (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR);

    /* A window's sidebar takes the folder into Home. */
    window = build_window (&upstream_sidebar);
    peregrine_sidebar_install (window, upstream_sidebar);
    window_fixture.sidebar = PEREGRINE_SIDEBAR (find_widget (window, PEREGRINE_TYPE_SIDEBAR));
    window_fixture.list_box = peregrine_sidebar_get_list_box (window_fixture.sidebar);
    gtk_window_set_default_size (GTK_WINDOW (window), 1000, 600);
    gtk_window_present (GTK_WINDOW (window));
    ITER_CONTEXT_WHILE (!has_row (&window_fixture, "home"));
    g_assert_true (has_row (&window_fixture, "trash"));
    g_assert_cmpint (peregrine_sidebar_get_drop_action (window_fixture.sidebar, &value,
                                                        row_y (&window_fixture, "home", 0.5), NULL, NULL), !=, 0);

    chooser = nautilus_file_chooser_new (NAUTILUS_MODE_OPEN_FILE);
    chooser_fixture.sidebar = PEREGRINE_SIDEBAR (find_widget (GTK_WIDGET (chooser), PEREGRINE_TYPE_SIDEBAR));
    g_assert_nonnull (chooser_fixture.sidebar);
    g_assert_null (find_widget (GTK_WIDGET (chooser), NAUTILUS_TYPE_PLACES_SIDEBAR));
    chooser_fixture.list_box = peregrine_sidebar_get_list_box (chooser_fixture.sidebar);
    gtk_window_set_default_size (GTK_WINDOW (chooser), 1000, 600);
    gtk_window_present (GTK_WINDOW (chooser));
    ITER_CONTEXT_WHILE (!has_row (&chooser_fixture, "home"));

    /* It follows the chooser's slot. */
    slot = NAUTILUS_WINDOW_SLOT (find_widget (GTK_WIDGET (chooser), NAUTILUS_TYPE_WINDOW_SLOT));
    g_assert_nonnull (slot);
    g_assert_true (peregrine_sidebar_get_window_slot (chooser_fixture.sidebar) == slot);

    /* No Trash, as upstream's chooser has none. */
    g_assert_false (has_row (&chooser_fixture, "trash"));
    g_assert_true (has_row (&chooser_fixture, "computer"));

    /* Nothing opens in a new tab or window. */
    menu = peregrine_sidebar_get_item_menu (chooser_fixture.sidebar, "home");
    g_assert_true (menu_has_action (menu, "open"));
    g_assert_true (menu_has_action (menu, "remove"));
    g_assert_false (menu_has_action (menu, "open-tab"));
    g_assert_false (menu_has_action (menu, "open-window"));
    n_windows = count_toplevels ();
    gtk_widget_activate_action (GTK_WIDGET (chooser_fixture.sidebar), "peregrine-sidebar.open-window", "s", "home");
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_location (slot) == NULL ||
                        !g_file_equal (nautilus_window_slot_get_location (slot), home));
    g_assert_cmpuint (count_toplevels (), ==, n_windows);

    /* Files dropped on a row are not moved; a folder still becomes a
     * bookmark, beside Home as anywhere in Favorites. */
    g_assert_cmpint (peregrine_sidebar_get_drop_action (chooser_fixture.sidebar, &value,
                                                        row_y (&chooser_fixture, "home", 0.5),
                                                        &chooser_target, NULL), ==, GDK_ACTION_COPY);
    g_assert_null (chooser_target);
    g_assert_cmpint (peregrine_sidebar_get_drop_action (chooser_fixture.sidebar, &value,
                                                        row_y (&chooser_fixture, "header:favorites", 0.5),
                                                        NULL, NULL), ==, GDK_ACTION_COPY);

    gtk_window_destroy (GTK_WINDOW (chooser));
    gtk_window_destroy (GTK_WINDOW (window));
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

/* A new window's sidebar is as wide as the key says, 195px unless a drag
 * set it. */
static void
test_resize_from_key (void)
{
    AdwOverlaySplitView *split_view;
    GtkWidget *window;

    reset_width_key ();
    window = present_window (1200, GTK_TEXT_DIR_LTR, &split_view);
    g_assert_cmpint (get_sidebar_width (split_view), ==, 195);
    gtk_window_destroy (GTK_WINDOW (window));

    g_settings_set_int (peregrine_preferences_get (), PEREGRINE_PREFERENCES_SIDEBAR_WIDTH, 260);
    window = present_window (1200, GTK_TEXT_DIR_LTR, &split_view);
    g_assert_cmpint (get_sidebar_width (split_view), ==, 260);
    gtk_window_destroy (GTK_WINDOW (window));

    reset_width_key ();
}

/* The sidebar's edge takes a press and the width follows the drag between
 * 140 and 400px; the key is written on release. */
static void
test_resize_drag (void)
{
    AdwOverlaySplitView *split_view;
    GtkWidget *window;

    reset_width_key ();
    window = present_window (1200, GTK_TEXT_DIR_LTR, &split_view);

    g_assert_false (peregrine_sidebar_resize_begin_for_test (split_view, 195 + 10, 300));
    g_assert_false (peregrine_sidebar_resize_begin_for_test (split_view, 195 - 10, 300));
    g_assert_true (peregrine_sidebar_resize_begin_for_test (split_view, 196, 300));

    peregrine_sidebar_resize_update_for_test (split_view, 60);
    g_assert_cmpint (get_sidebar_width (split_view), ==, 255);
    g_assert_cmpint (get_width_key (), ==, 195);

    peregrine_sidebar_resize_update_for_test (split_view, 500);
    g_assert_cmpint (get_sidebar_width (split_view), ==, 400);

    peregrine_sidebar_resize_update_for_test (split_view, -100);
    g_assert_cmpint (get_sidebar_width (split_view), ==, 140);
    g_assert_true (adw_overlay_split_view_get_show_sidebar (split_view));

    peregrine_sidebar_resize_update_for_test (split_view, 5);
    peregrine_sidebar_resize_end_for_test (split_view);
    g_assert_cmpint (get_sidebar_width (split_view), ==, 200);
    g_assert_cmpint (get_width_key (), ==, 200);

    /* The new edge takes the next press. */
    g_assert_true (peregrine_sidebar_resize_begin_for_test (split_view, 201, 300));
    peregrine_sidebar_resize_end_for_test (split_view);

    gtk_window_destroy (GTK_WINDOW (window));
    reset_width_key ();
}

/* Dragged to leave less than half the minimum, the sidebar hides; back
 * over that line in the same drag, it shows at the minimum. Hidden, it
 * keeps the key, and a drag from the window's edge brings it back. */
static void
test_resize_hide (void)
{
    AdwOverlaySplitView *split_view;
    GtkWidget *window;

    reset_width_key ();
    set_animations (FALSE);
    window = present_window (1200, GTK_TEXT_DIR_LTR, &split_view);

    g_assert_true (peregrine_sidebar_resize_begin_for_test (split_view, 195, 300));
    peregrine_sidebar_resize_update_for_test (split_view, -130);
    g_assert_false (adw_overlay_split_view_get_show_sidebar (split_view));
    peregrine_sidebar_resize_update_for_test (split_view, -120);
    g_assert_true (adw_overlay_split_view_get_show_sidebar (split_view));
    g_assert_cmpint (get_sidebar_width (split_view), ==, 140);
    peregrine_sidebar_resize_update_for_test (split_view, -140);
    peregrine_sidebar_resize_end_for_test (split_view);
    g_assert_false (adw_overlay_split_view_get_show_sidebar (split_view));
    g_assert_cmpint (get_width_key (), ==, 195);

    /* As F9 does: back at the width it had before the drag. */
    adw_overlay_split_view_set_show_sidebar (split_view, TRUE);
    g_assert_cmpint (get_sidebar_width (split_view), ==, 195);
    adw_overlay_split_view_set_show_sidebar (split_view, FALSE);

    g_assert_false (peregrine_sidebar_resize_begin_for_test (split_view, 140, 300));
    g_assert_true (peregrine_sidebar_resize_begin_for_test (split_view, 2, 300));
    peregrine_sidebar_resize_update_for_test (split_view, 40);
    g_assert_false (adw_overlay_split_view_get_show_sidebar (split_view));
    peregrine_sidebar_resize_update_for_test (split_view, 230);
    peregrine_sidebar_resize_end_for_test (split_view);
    g_assert_true (adw_overlay_split_view_get_show_sidebar (split_view));
    g_assert_cmpint (get_sidebar_width (split_view), ==, 230);
    g_assert_cmpint (get_width_key (), ==, 230);

    gtk_window_destroy (GTK_WINDOW (window));
    set_animations (TRUE);
    reset_width_key ();
}

/* Open windows keep their own width; new ones take the last one set. */
static void
test_resize_per_window (void)
{
    AdwOverlaySplitView *first, *second, *third;
    GtkWidget *first_window, *second_window, *third_window;

    reset_width_key ();
    first_window = present_window (1200, GTK_TEXT_DIR_LTR, &first);
    second_window = present_window (1200, GTK_TEXT_DIR_LTR, &second);

    g_assert_true (peregrine_sidebar_resize_begin_for_test (second, 195, 300));
    peregrine_sidebar_resize_update_for_test (second, 50);
    peregrine_sidebar_resize_end_for_test (second);
    g_assert_cmpint (get_sidebar_width (second), ==, 245);
    g_assert_cmpint (get_sidebar_width (first), ==, 195);

    third_window = present_window (1200, GTK_TEXT_DIR_LTR, &third);
    g_assert_cmpint (get_sidebar_width (third), ==, 245);

    gtk_window_destroy (GTK_WINDOW (first_window));
    gtk_window_destroy (GTK_WINDOW (second_window));
    gtk_window_destroy (GTK_WINDOW (third_window));
    reset_width_key ();
}

/* A narrow window's sidebar slides over the content: its edge is no
 * handle. */
static void
test_resize_collapsed (void)
{
    AdwOverlaySplitView *split_view;
    GtkWidget *window;

    reset_width_key ();
    window = present_window (1200, GTK_TEXT_DIR_LTR, &split_view);
    adw_overlay_split_view_set_collapsed (split_view, TRUE);
    adw_overlay_split_view_set_show_sidebar (split_view, TRUE);
    g_assert_false (peregrine_sidebar_resize_begin_for_test (split_view, 195, 300));
    g_assert_false (peregrine_sidebar_resize_begin_for_test (split_view, 2, 300));

    gtk_window_destroy (GTK_WINDOW (window));
}

/* Right to left, the sidebar is on the right, and a drag to the left
 * widens it. */
static void
test_resize_rtl (void)
{
    AdwOverlaySplitView *split_view;
    GtkWidget *window;
    graphene_rect_t box;
    int width;

    reset_width_key ();
    window = present_window (1200, GTK_TEXT_DIR_RTL, &split_view);
    width = gtk_widget_get_width (GTK_WIDGET (split_view));

    g_assert_false (peregrine_sidebar_resize_begin_for_test (split_view, 195, 300));
    g_assert_true (peregrine_sidebar_resize_begin_for_test (split_view, width - 196, 300));
    peregrine_sidebar_resize_update_for_test (split_view, -60);
    peregrine_sidebar_resize_end_for_test (split_view);
    g_assert_cmpint (get_sidebar_width (split_view), ==, 255);
    g_assert_true (gtk_widget_compute_bounds (adw_overlay_split_view_get_sidebar (split_view),
                                              GTK_WIDGET (split_view), &box));
    g_assert_cmpfloat_with_epsilon (box.origin.x, width - 255, 0.5);

    gtk_window_destroy (GTK_WINDOW (window));
    reset_width_key ();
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
    /* libadwaita's stylesheet, which defines the colours peregrine.css uses,
     * and Peregrine's resources and peregrine.css, as at the application's
     * startup. */
    adw_init ();
    peregrine_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    g_test_add_func ("/peregrine/sidebar/install-in-window", test_install_in_window);
    g_test_add_func ("/peregrine/sidebar/install-in-chooser", test_install_in_chooser);
    g_test_add_func ("/peregrine/sidebar/resize-from-key", test_resize_from_key);
    g_test_add_func ("/peregrine/sidebar/resize-drag", test_resize_drag);
    g_test_add_func ("/peregrine/sidebar/resize-hide", test_resize_hide);
    g_test_add_func ("/peregrine/sidebar/resize-per-window", test_resize_per_window);
    g_test_add_func ("/peregrine/sidebar/resize-collapsed", test_resize_collapsed);
    g_test_add_func ("/peregrine/sidebar/resize-rtl", test_resize_rtl);
    g_test_add ("/peregrine/sidebar/collapse-section", Fixture, NULL,
                fixture_set_up, test_collapse_section, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/section-slides", Fixture, NULL,
                fixture_set_up, test_section_slides, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/header-keys", Fixture, NULL,
                fixture_set_up, test_header_keys, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/chevron-on-hover", Fixture, NULL,
                fixture_set_up, test_chevron_on_hover, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/eject-light", Fixture, NULL,
                fixture_set_up, test_eject_light, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/hide-items", Fixture, NULL,
                fixture_set_up, test_hide_items, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/open-and-select", Fixture, NULL,
                fixture_set_up, test_open_and_select, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/open-computer", Fixture, NULL,
                fixture_set_up, test_open_computer, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/item-menus", Fixture, NULL,
                fixture_set_up, test_item_menus, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/remove-from-sidebar", Fixture, NULL,
                fixture_set_up, test_remove_from_sidebar, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/rename-bookmark", Fixture, NULL,
                fixture_set_up, test_rename_bookmark, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/keys", Fixture, NULL,
                fixture_set_up, test_keys, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/focus-kept", Fixture, NULL,
                fixture_set_up, test_focus_kept, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/drop-folder", Fixture, NULL,
                fixture_set_up, test_drop_folder, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/drop-existing-bookmark", Fixture, NULL,
                fixture_set_up, test_drop_existing_bookmark, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/drop-file", Fixture, NULL,
                fixture_set_up, test_drop_file, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/reorder-bookmark", Fixture, NULL,
                fixture_set_up, test_reorder_bookmark, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/reorder-places", Fixture, NULL,
                fixture_set_up, test_reorder_places, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/gap-for-folder", Fixture, NULL,
                fixture_set_up, test_gap_for_folder, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/gap-for-dragged-row", Fixture, NULL,
                fixture_set_up, test_gap_for_dragged_row, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/gap-dragged-row-returns", Fixture, NULL,
                fixture_set_up, test_gap_dragged_row_returns, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/row-layout", Fixture, NULL,
                fixture_set_up, test_row_layout, fixture_tear_down);
    g_test_add ("/peregrine/sidebar/row-sizes", Fixture, NULL,
                fixture_set_up, test_row_sizes, fixture_tear_down);

    return g_test_run ();
}

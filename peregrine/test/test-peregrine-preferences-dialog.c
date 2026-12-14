/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include <adwaita.h>
#include <glib/gstdio.h>

#include <test-utilities.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-global-preferences.h>
#include <nautilus-file-utilities.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-preferences.h"
#include "peregrine/peregrine-sidebar-settings.h"

/* The first switch row under @widget, or the one titled @title. */
static AdwSwitchRow *
find_switch_row (GtkWidget  *widget,
                 const char *title)
{
    if (ADW_IS_SWITCH_ROW (widget) &&
        (title == NULL || g_strcmp0 (adw_preferences_row_get_title (ADW_PREFERENCES_ROW (widget)), title) == 0))
    {
        return ADW_SWITCH_ROW (widget);
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        AdwSwitchRow *row = find_switch_row (child, title);

        if (row != NULL)
        {
            return row;
        }
    }

    return NULL;
}

static void
test_confirm_empty_trash_row (void)
{
    AdwPreferencesDialog *dialog = ADW_PREFERENCES_DIALOG (adw_preferences_dialog_new ());
    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
    GSettings *settings = peregrine_preferences_get ();
    AdwSwitchRow *row;

    g_object_ref_sink (dialog);
    adw_preferences_dialog_add (dialog, page);

    peregrine_preferences_dialog_setup (dialog);

    /* Added to the existing page; the Sidebar page is another one. */
    row = find_switch_row (GTK_WIDGET (page), NULL);
    g_assert_nonnull (row);
    g_assert_true (adw_switch_row_get_active (row));

    adw_switch_row_set_active (row, FALSE);
    g_assert_false (g_settings_get_boolean (settings, PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH, TRUE);
    g_assert_true (adw_switch_row_get_active (row));

    g_object_unref (dialog);
}

static gboolean
get_gtk_animations (void)
{
    gboolean enabled;

    g_object_get (gtk_settings_get_default (), "gtk-enable-animations", &enabled, NULL);

    return enabled;
}

/* The Animations row turns the application's animations off, and back to
 * the system's choice. */
static void
test_animations_row (void)
{
    AdwPreferencesDialog *dialog = ADW_PREFERENCES_DIALOG (adw_preferences_dialog_new ());
    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
    gboolean system_value = get_gtk_animations ();
    AdwSwitchRow *row;

    g_object_ref_sink (dialog);
    adw_preferences_dialog_add (dialog, page);
    peregrine_preferences_dialog_setup (dialog);

    row = find_switch_row (GTK_WIDGET (page), "_Animations");
    g_assert_nonnull (row);
    g_assert_true (adw_switch_row_get_active (row));

    adw_switch_row_set_active (row, FALSE);
    g_assert_false (g_settings_get_boolean (peregrine_preferences_get (), PEREGRINE_PREFERENCES_ANIMATIONS));
    g_assert_false (get_gtk_animations ());

    adw_switch_row_set_active (row, TRUE);
    g_assert_cmpint (get_gtk_animations (), ==, system_value);

    g_object_unref (dialog);
}

/* The extension warning's row is the "warn-extension-change" key, on by
 * default. */
static void
test_warn_extension_change_row (void)
{
    AdwPreferencesDialog *dialog = ADW_PREFERENCES_DIALOG (adw_preferences_dialog_new ());
    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
    GSettings *settings = peregrine_preferences_get ();
    AdwSwitchRow *row;

    g_object_ref_sink (dialog);
    adw_preferences_dialog_add (dialog, page);
    peregrine_preferences_dialog_setup (dialog);

    row = find_switch_row (GTK_WIDGET (page), "Ask Before Changing a File _Extension");
    g_assert_nonnull (row);
    g_assert_true (adw_switch_row_get_active (row));

    adw_switch_row_set_active (row, FALSE);
    g_assert_false (g_settings_get_boolean (settings, PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE, TRUE);
    g_assert_true (adw_switch_row_get_active (row));

    g_object_unref (dialog);
}

/* The Smooth Scrolling row is the "smooth-scrolling" key. */
static void
test_smooth_scrolling_row (void)
{
    AdwPreferencesDialog *dialog = ADW_PREFERENCES_DIALOG (adw_preferences_dialog_new ());
    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
    GSettings *settings = peregrine_preferences_get ();
    AdwSwitchRow *row;

    g_object_ref_sink (dialog);
    adw_preferences_dialog_add (dialog, page);
    peregrine_preferences_dialog_setup (dialog);

    row = find_switch_row (GTK_WIDGET (page), "_Smooth Scrolling");
    g_assert_nonnull (row);
    g_assert_true (adw_switch_row_get_active (row));

    adw_switch_row_set_active (row, FALSE);
    g_assert_false (g_settings_get_boolean (settings, PEREGRINE_PREFERENCES_SMOOTH_SCROLLING));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_SMOOTH_SCROLLING, TRUE);
    g_assert_true (adw_switch_row_get_active (row));

    g_object_unref (dialog);
}

/* The Typing Starts a Search row is the "type-to-search" key, off by
 * default: typing a name selects the file. */
static void
test_type_to_search_row (void)
{
    AdwPreferencesDialog *dialog = ADW_PREFERENCES_DIALOG (adw_preferences_dialog_new ());
    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
    GSettings *settings = peregrine_preferences_get ();
    AdwSwitchRow *row;

    g_object_ref_sink (dialog);
    adw_preferences_dialog_add (dialog, page);
    peregrine_preferences_dialog_setup (dialog);

    row = find_switch_row (GTK_WIDGET (page), "T_yping Starts a Search");
    g_assert_nonnull (row);
    g_assert_false (adw_switch_row_get_active (row));

    adw_switch_row_set_active (row, TRUE);
    g_assert_true (g_settings_get_boolean (settings, PEREGRINE_PREFERENCES_TYPE_TO_SEARCH));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_TYPE_TO_SEARCH, FALSE);
    g_assert_false (adw_switch_row_get_active (row));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_TYPE_TO_SEARCH);
    g_object_unref (dialog);
}

/* The checkbox of the row titled @title under @widget, or NULL. */
static GtkCheckButton *
find_check (GtkWidget  *widget,
            const char *title)
{
    if (ADW_IS_ACTION_ROW (widget) &&
        g_strcmp0 (adw_preferences_row_get_title (ADW_PREFERENCES_ROW (widget)), title) == 0)
    {
        GtkWidget *check = adw_action_row_get_activatable_widget (ADW_ACTION_ROW (widget));

        return GTK_IS_CHECK_BUTTON (check) ? GTK_CHECK_BUTTON (check) : NULL;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkCheckButton *check = find_check (child, title);

        if (check != NULL)
        {
            return check;
        }
    }

    return NULL;
}

static gboolean
key_has (const char *key,
         const char *value)
{
    g_auto (GStrv) values = g_settings_get_strv (peregrine_preferences_get (), key);

    return g_strv_contains ((const char * const *) values, value);
}

static void
reset_sidebar_keys (void)
{
    GSettings *settings = peregrine_preferences_get ();

    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES);
}

/* The dialog gets a Sidebar page whose checkboxes are the sidebar's keys,
 * both ways. */
static void
test_sidebar_page (void)
{
    AdwPreferencesDialog *dialog = ADW_PREFERENCES_DIALOG (adw_preferences_dialog_new ());
    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
    GSettings *settings = peregrine_preferences_get ();
    GtkWidget *sidebar_page;
    GtkCheckButton *check;

    g_object_ref_sink (dialog);
    adw_preferences_dialog_add (dialog, page);
    peregrine_preferences_dialog_setup (dialog);

    adw_preferences_dialog_set_visible_page_name (dialog, "peregrine-sidebar");
    sidebar_page = GTK_WIDGET (adw_preferences_dialog_get_visible_page (dialog));
    g_assert_true (ADW_IS_PREFERENCES_PAGE (sidebar_page));
    g_assert_true (sidebar_page != GTK_WIDGET (page));
    g_assert_cmpstr (adw_preferences_page_get_title (ADW_PREFERENCES_PAGE (sidebar_page)), ==, "Sidebar");
    g_assert_true (gtk_widget_get_visible (sidebar_page));
    /* The page switcher shows icons: upstream's page gets one too. */
    g_assert_nonnull (adw_preferences_page_get_icon_name (page));

    /* An item: unchecking hides it, a change of the key shows here. */
    check = find_check (sidebar_page, "Trash");
    g_assert_nonnull (check);
    g_assert_true (gtk_check_button_get_active (check));
    gtk_check_button_set_active (check, FALSE);
    g_assert_true (key_has (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, "trash"));
    g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, NULL);
    g_assert_true (gtk_check_button_get_active (check));

    check = find_check (sidebar_page, "Network");
    g_assert_nonnull (check);
    gtk_check_button_set_active (check, FALSE);
    g_assert_true (key_has (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, "network"));
    gtk_check_button_set_active (check, TRUE);
    g_assert_false (key_has (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, "network"));

    /* The computer, under its name, as in the sidebar. */
    check = find_check (sidebar_page, g_get_host_name ());
    g_assert_nonnull (check);
    g_assert_true (gtk_check_button_get_active (check));
    gtk_check_button_set_active (check, FALSE);
    g_assert_true (key_has (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, "computer"));
    g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, NULL);
    g_assert_true (gtk_check_button_get_active (check));

    /* Kinds of drives: every kind is listed by default. */
    check = find_check (sidebar_page, "Internal Disks");
    g_assert_nonnull (check);
    g_assert_true (gtk_check_button_get_active (check));
    gtk_check_button_set_active (check, FALSE);
    g_assert_true (key_has (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS, "internal"));

    check = find_check (sidebar_page, "External Disks");
    g_assert_nonnull (check);
    g_assert_true (gtk_check_button_get_active (check));
    g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS,
                         (const char * const[]) { "external", NULL });
    g_assert_false (gtk_check_button_get_active (check));

    g_assert_nonnull (find_check (sidebar_page, "Removable Media"));
    g_assert_nonnull (find_check (sidebar_page, "Connected Servers"));

#ifdef HAVE_CLOUDPROVIDERS
    /* Cloud accounts as one kind, shown by default. */
    check = find_check (sidebar_page, "Cloud Storage");
    g_assert_nonnull (check);
    g_assert_true (gtk_check_button_get_active (check));
    gtk_check_button_set_active (check, FALSE);
    g_assert_true (key_has (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS, "cloud"));
    gtk_check_button_set_active (check, TRUE);
    g_assert_false (key_has (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS, "cloud"));
#endif

    /* Other Drives, shown by default. */
    check = find_check (sidebar_page, "Show Other Drives");
    g_assert_nonnull (check);
    g_assert_true (gtk_check_button_get_active (check));
    gtk_check_button_set_active (check, FALSE);
    g_assert_false (g_settings_get_boolean (settings, PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES));
    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES, TRUE);
    g_assert_true (gtk_check_button_get_active (check));

    /* With upstream's sidebar in windows, the page has nothing to set. */
    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR, FALSE);
    g_assert_false (gtk_widget_get_visible (sidebar_page));

    g_object_unref (dialog);
    reset_sidebar_keys ();
}

/* An XDG folder's checkbox: checking it bookmarks a folder that is no
 * bookmark; unchecking hides it and keeps the bookmark. */
static void
test_sidebar_folders (void)
{
    g_autofree char *docs = g_build_filename (g_get_home_dir (), "Docs", NULL);
    g_autofree char *user_dirs = g_build_filename (g_get_user_config_dir (), "user-dirs.dirs", NULL);
    g_autofree char *bookmarks_file = g_build_filename (g_get_user_config_dir (), "gtk-3.0", "bookmarks", NULL);
    g_autofree char *home_name = g_path_get_basename (g_get_home_dir ());
    g_autoptr (GFile) folder = g_file_new_for_path (docs);
    g_autofree char *uri = g_file_get_uri (folder);
    g_autofree char *id = g_strconcat ("bookmark:", uri, NULL);
    NautilusBookmarkList *bookmarks;
    AdwPreferencesPage *page;
    GtkCheckButton *check;

    g_mkdir_with_parents (docs, 0700);
    g_mkdir_with_parents (g_get_user_config_dir (), 0700);
    g_assert_true (g_file_set_contents (user_dirs,
                                        "XDG_DOCUMENTS_DIR=\"$HOME/Docs\"\n"
                                        "XDG_MUSIC_DIR=\"$HOME/\"\n",
                                        -1, NULL));
    g_reload_user_special_dirs_cache ();
    g_unlink (bookmarks_file);

    bookmarks = nautilus_bookmark_list_new ();
    page = peregrine_sidebar_settings_page_new (bookmarks);
    g_object_ref_sink (page);

    check = find_check (GTK_WIDGET (page), "Docs");
    g_assert_nonnull (check);
    g_assert_false (gtk_check_button_get_active (check));
    /* A folder set to the home folder is disabled, so it gets no row. */
    g_assert_null (find_check (GTK_WIDGET (page), home_name));

    gtk_check_button_set_active (check, TRUE);
    g_assert_true (nautilus_bookmark_list_contains (bookmarks, folder));
    g_assert_true (gtk_check_button_get_active (check));

    gtk_check_button_set_active (check, FALSE);
    g_assert_true (key_has (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, id));
    g_assert_true (nautilus_bookmark_list_contains (bookmarks, folder));

    /* Shown again from elsewhere, such as another window's settings. */
    g_settings_set_strv (peregrine_preferences_get (),
                         PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, NULL);
    g_assert_true (gtk_check_button_get_active (check));

    g_object_unref (page);
    /* A save of the bookmarks file holds the list until it is written. */
    g_object_add_weak_pointer (G_OBJECT (bookmarks), (gpointer *) &bookmarks);
    g_object_unref (bookmarks);
    ITER_CONTEXT_WHILE (bookmarks != NULL);
    reset_sidebar_keys ();
}

int
main (int   argc,
      char *argv[])
{
    gtk_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    adw_init ();
    peregrine_register_resource ();
    peregrine_preferences_apply_animations ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();

    g_test_add_func ("/peregrine/preferences-dialog/confirm-empty-trash-row", test_confirm_empty_trash_row);
    g_test_add_func ("/peregrine/preferences-dialog/warn-extension-change-row", test_warn_extension_change_row);
    g_test_add_func ("/peregrine/preferences-dialog/animations-row", test_animations_row);
    g_test_add_func ("/peregrine/preferences-dialog/smooth-scrolling-row", test_smooth_scrolling_row);
    g_test_add_func ("/peregrine/preferences-dialog/type-to-search-row", test_type_to_search_row);
    g_test_add_func ("/peregrine/preferences-dialog/sidebar-page", test_sidebar_page);
    g_test_add_func ("/peregrine/preferences-dialog/sidebar-folders", test_sidebar_folders);

    return g_test_run ();
}

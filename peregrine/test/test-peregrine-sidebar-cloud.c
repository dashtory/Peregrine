/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Cloud accounts in Peregrine's sidebar, shown by a fake provider:
 * libcloudproviders' exporter on a second connection to a private bus,
 * registered by a file in a test data dir.
 */

#define G_LOG_DOMAIN "test-peregrine-sidebar-cloud"

#include <cloudproviders.h>
#include <glib/gstdio.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-directory.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-add-to-sidebar.h"
#include "peregrine/peregrine-computer-directory.h"
#include "peregrine/peregrine-preferences.h"
#include "peregrine/peregrine-sidebar.h"

#define FAKE_BUS_NAME "org.example.TestCloud"
#define FAKE_OBJECT_PATH "/org/example/TestCloud"
#define WAIT_SECONDS 10

/* The fake provider, for the whole run. */
static GDBusConnection *provider_connection;
static CloudProvidersProviderExporter *provider_exporter;
static guint website_activations;

typedef struct
{
    GtkWindow *window;
    NautilusBookmarkList *bookmarks;
    PeregrineSidebar *sidebar;
    GtkListBox *list_box;
    GPtrArray *accounts;
    char *path;
    char *id;
} Fixture;

static void
on_timeout (gpointer user_data)
{
    *(gboolean *) user_data = TRUE;
}

/* Runs the main loop until CONDITION holds, evaluating it once per
 * iteration; fails after WAIT_SECONDS. D-Bus replies come in more
 * iterations than ITER_CONTEXT_WHILE allows. */
#define WAIT_FOR(CONDITION) \
        G_STMT_START { \
            gboolean timed_out = FALSE; \
            gboolean met = FALSE; \
            guint timeout_id = g_timeout_add_seconds_once (WAIT_SECONDS, on_timeout, &timed_out); \
            while (!(met = (CONDITION)) && !timed_out) \
            { \
                g_main_context_iteration (NULL, TRUE); \
            } \
            if (!timed_out) \
            { \
                g_source_remove (timeout_id); \
            } \
            g_assert_true (met); \
        } G_STMT_END

/* Lets whatever is under way settle, for a check that something did not
 * happen. */
static void
settle (void)
{
    gboolean done = FALSE;

    g_timeout_add_once (300, on_timeout, &done);
    while (!done)
    {
        g_main_context_iteration (NULL, TRUE);
    }
}

static GtkListBoxRow *
find_row (Fixture    *fixture,
          const char *id)
{
    GtkListBoxRow *row;

    for (int i = 0; (row = gtk_list_box_get_row_at_index (fixture->list_box, i)) != NULL; i++)
    {
        PeregrineSidebarItem *item = g_object_get_data (G_OBJECT (row), "peregrine-sidebar-item");

        if (g_strcmp0 (peregrine_sidebar_item_get_id (item), id) == 0)
        {
            return row;
        }
    }

    return NULL;
}

static const char *
get_row_id_at (Fixture *fixture,
               int      index)
{
    GtkListBoxRow *row = gtk_list_box_get_row_at_index (fixture->list_box, index);

    g_assert_nonnull (row);

    return peregrine_sidebar_item_get_id (g_object_get_data (G_OBJECT (row), "peregrine-sidebar-item"));
}

/* The name of the status icon at the end of row @id, or NULL for none. */
static const char *
get_status_icon (Fixture    *fixture,
                 const char *id)
{
    GtkListBoxRow *row = find_row (fixture, id);
    GtkWidget *revealer;

    g_assert_nonnull (row);
    revealer = gtk_list_box_row_get_child (row);
    for (GtkWidget *child = gtk_widget_get_first_child (gtk_revealer_get_child (GTK_REVEALER (revealer)));
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (gtk_widget_has_css_class (child, "peregrine-sidebar-status"))
        {
            GIcon *icon = gtk_image_get_gicon (GTK_IMAGE (child));

            g_assert_true (G_IS_THEMED_ICON (icon));

            return g_themed_icon_get_names (G_THEMED_ICON (icon))[0];
        }
    }

    return NULL;
}

static gboolean
status_icon_is (Fixture    *fixture,
                const char *id,
                const char *icon_name)
{
    return find_row (fixture, id) != NULL && g_strcmp0 (get_status_icon (fixture, id), icon_name) == 0;
}

static void
activate_website (GSimpleAction *action,
                  GVariant      *parameter,
                  gpointer       user_data)
{
    website_activations++;
}

static CloudProvidersAccountExporter *
add_account (Fixture    *fixture,
             const char *object_name,
             const char *name,
             const char *path)
{
    CloudProvidersAccountExporter *account = cloud_providers_account_exporter_new (provider_exporter, object_name);
    g_autoptr (GIcon) icon = g_themed_icon_new ("folder-remote-symbolic");
    g_autoptr (GMenu) menu = g_menu_new ();
    g_autoptr (GSimpleActionGroup) actions = g_simple_action_group_new ();
    const GActionEntry entries[] = { { .name = "website", .activate = activate_website } };

    g_menu_append (menu, "Fake Cloud Website", "cloudprovider.website");
    g_action_map_add_action_entries (G_ACTION_MAP (actions), entries, G_N_ELEMENTS (entries), NULL);

    cloud_providers_account_exporter_set_name (account, name);
    cloud_providers_account_exporter_set_icon (account, icon);
    cloud_providers_account_exporter_set_status (account, CLOUD_PROVIDERS_ACCOUNT_STATUS_IDLE);
    cloud_providers_account_exporter_set_status_details (account, "Up to date");
    cloud_providers_account_exporter_set_menu_model (account, G_MENU_MODEL (menu));
    cloud_providers_account_exporter_set_action_group (account, G_ACTION_GROUP (actions));
    if (path != NULL)
    {
        cloud_providers_account_exporter_set_path (account, path);
    }
    g_ptr_array_add (fixture->accounts, account);

    return account;
}

static void
remove_account (Fixture                       *fixture,
                CloudProvidersAccountExporter *account)
{
    cloud_providers_provider_exporter_remove_account (provider_exporter, account);
    g_ptr_array_remove (fixture->accounts, account);
}

/* Whether the app's side of libcloudproviders knows an account named
 * @name, ready or not. */
static gboolean
client_has_account (const char *name)
{
    g_autoptr (CloudProvidersCollector) collector = cloud_providers_collector_dup_singleton ();

    for (GList *l = cloud_providers_collector_get_providers (collector); l != NULL; l = l->next)
    {
        for (GList *ll = cloud_providers_provider_get_accounts (l->data); ll != NULL; ll = ll->next)
        {
            if (g_strcmp0 (cloud_providers_account_get_name (ll->data), name) == 0)
            {
                return TRUE;
            }
        }
    }

    return FALSE;
}

static void
fixture_set_up (Fixture       *fixture,
                gconstpointer  user_data)
{
    g_autoptr (PeregrineSidebarModel) model = NULL;
    g_autoptr (GFile) location = NULL;
    g_autofree char *uri = NULL;

    fixture->accounts = g_ptr_array_new_with_free_func (g_object_unref);
    fixture->path = g_build_filename (test_get_tmp_dir (), "Fake Cloud", NULL);
    g_mkdir_with_parents (fixture->path, 0700);
    location = g_file_new_for_path (fixture->path);
    uri = g_file_get_uri (location);
    fixture->id = g_strconcat ("cloud:", uri, NULL);

    fixture->bookmarks = nautilus_bookmark_list_new ();
    model = peregrine_sidebar_model_new (fixture->bookmarks);
    fixture->sidebar = PEREGRINE_SIDEBAR (peregrine_sidebar_new (model));
    fixture->list_box = peregrine_sidebar_get_list_box (fixture->sidebar);

    fixture->window = GTK_WINDOW (gtk_window_new ());
    gtk_window_set_default_size (fixture->window, 240, 600);
    gtk_window_set_child (fixture->window, GTK_WIDGET (fixture->sidebar));
    gtk_window_present (fixture->window);

    WAIT_FOR (find_row (fixture, "network") != NULL);
}

static void
fixture_tear_down (Fixture       *fixture,
                   gconstpointer  user_data)
{
    GSettings *settings = peregrine_preferences_get ();

    while (fixture->accounts->len > 0)
    {
        remove_account (fixture, fixture->accounts->pdata[0]);
    }
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS);
    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS);
    WAIT_FOR (find_row (fixture, fixture->id) == NULL);

    gtk_window_destroy (fixture->window);
    g_object_add_weak_pointer (G_OBJECT (fixture->bookmarks), (gpointer *) &fixture->bookmarks);
    g_object_unref (fixture->bookmarks);
    ITER_CONTEXT_WHILE (fixture->bookmarks != NULL);
    g_ptr_array_unref (fixture->accounts);
    g_free (fixture->path);
    g_free (fixture->id);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

/* An account with an icon, a name, a path and a status gets a row in
 * Locations after the drives, with upstream's tooltip, that opens its
 * folder. */
static void
test_account_row (Fixture       *fixture,
                  gconstpointer  user_data)
{
    g_autoptr (NautilusWindowSlot) slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    g_autoptr (GFile) location = g_file_new_for_path (fixture->path);
    GtkListBoxRow *row;

    add_account (fixture, "Account1", "Fake Cloud", fixture->path);
    WAIT_FOR (find_row (fixture, fixture->id) != NULL);

    row = find_row (fixture, fixture->id);
    g_assert_cmpstr (get_row_id_at (fixture, gtk_list_box_row_get_index (row) + 1), ==, "network");
    g_assert_cmpint (gtk_list_box_row_get_index (row), >, gtk_list_box_row_get_index (find_row (fixture, "computer")));
    g_assert_cmpstr (gtk_widget_get_tooltip_text (GTK_WIDGET (row)), ==, "Open Fake Cloud");
    g_assert_null (get_status_icon (fixture, fixture->id));

    g_object_set (fixture->sidebar, "window-slot", slot, NULL);
    g_signal_emit_by_name (fixture->list_box, "row-activated", row);
    WAIT_FOR (nautilus_window_slot_get_location (slot) != NULL &&
              g_file_equal (nautilus_window_slot_get_location (slot), location));
    g_object_set (fixture->sidebar, "window-slot", NULL, NULL);
}

/* An account that is not ready waits for its path, as upstream's does. */
static void
test_account_path_later (Fixture       *fixture,
                         gconstpointer  user_data)
{
    CloudProvidersAccountExporter *account = add_account (fixture, "Account2", "Later Cloud", NULL);

    WAIT_FOR (client_has_account ("Later Cloud"));
    settle ();
    g_assert_null (find_row (fixture, fixture->id));

    cloud_providers_account_exporter_set_path (account, fixture->path);
    WAIT_FOR (find_row (fixture, fixture->id) != NULL);
}

/* The end icon follows the account's status. */
static void
test_status_icon (Fixture       *fixture,
                  gconstpointer  user_data)
{
    CloudProvidersAccountExporter *account = add_account (fixture, "Account3", "Fake Cloud", fixture->path);

    WAIT_FOR (status_icon_is (fixture, fixture->id, NULL));

    cloud_providers_account_exporter_set_status (account, CLOUD_PROVIDERS_ACCOUNT_STATUS_SYNCING);
    WAIT_FOR (status_icon_is (fixture, fixture->id, "emblem-synchronizing-symbolic"));

    cloud_providers_account_exporter_set_status (account, CLOUD_PROVIDERS_ACCOUNT_STATUS_ERROR);
    WAIT_FOR (status_icon_is (fixture, fixture->id, "dialog-warning-symbolic"));

    cloud_providers_account_exporter_set_status (account, CLOUD_PROVIDERS_ACCOUNT_STATUS_IDLE);
    WAIT_FOR (status_icon_is (fixture, fixture->id, NULL));

    /* An invalid status takes the row away, as upstream lists no such
     * account. */
    cloud_providers_account_exporter_set_status (account, CLOUD_PROVIDERS_ACCOUNT_STATUS_INVALID);
    WAIT_FOR (find_row (fixture, fixture->id) == NULL);
}

static void
test_account_removed (Fixture       *fixture,
                      gconstpointer  user_data)
{
    CloudProvidersAccountExporter *account = add_account (fixture, "Account4", "Fake Cloud", fixture->path);

    WAIT_FOR (find_row (fixture, fixture->id) != NULL);
    remove_account (fixture, account);
    WAIT_FOR (find_row (fixture, fixture->id) == NULL);
}

static char *
get_menu_label (GMenuModel *menu,
                int         index)
{
    char *label = NULL;

    g_menu_model_get_item_attribute (menu, index, G_MENU_ATTRIBUTE_LABEL, "s", &label);

    return label;
}

static void
on_items_changed (GMenuModel *model,
                  int         position,
                  int         removed,
                  int         added,
                  gpointer    user_data)
{
}

/* Upstream's menu: the open entries, the provider's own, and Unpin from
 * Sidebar, as on every row of the sidebar; the provider's actions reach
 * it. */
static void
test_menu (Fixture       *fixture,
           gconstpointer  user_data)
{
    g_autoptr (GMenuModel) menu = NULL;
    g_autoptr (GMenuModel) open_section = NULL;
    g_autoptr (GMenuModel) provider_section = NULL;
    g_autoptr (GMenuModel) hide_section = NULL;
    g_autofree char *open = NULL;
    g_autofree char *new_tab = NULL;
    g_autofree char *new_window = NULL;
    g_autofree char *provider_item = NULL;
    g_autofree char *hide = NULL;

    add_account (fixture, "Account5", "Fake Cloud", fixture->path);
    WAIT_FOR (find_row (fixture, fixture->id) != NULL);

    menu = peregrine_sidebar_get_item_menu (fixture->sidebar, fixture->id);
    g_assert_nonnull (menu);
    g_assert_cmpint (g_menu_model_get_n_items (menu), ==, 3);

    open_section = g_menu_model_get_item_link (menu, 0, G_MENU_LINK_SECTION);
    g_assert_cmpint (g_menu_model_get_n_items (open_section), ==, 3);
    open = get_menu_label (open_section, 0);
    new_tab = get_menu_label (open_section, 1);
    new_window = get_menu_label (open_section, 2);
    g_assert_cmpstr (open, ==, "_Open");
    g_assert_cmpstr (new_tab, ==, "Open in New _Tab");
    g_assert_cmpstr (new_window, ==, "Open in New _Window");

    /* The provider's menu comes over D-Bus and loads once watched. */
    provider_section = g_menu_model_get_item_link (menu, 1, G_MENU_LINK_SECTION);
    g_signal_connect (provider_section, "items-changed", G_CALLBACK (on_items_changed), NULL);
    WAIT_FOR (g_menu_model_get_n_items (provider_section) == 1);
    provider_item = get_menu_label (provider_section, 0);
    g_assert_cmpstr (provider_item, ==, "Fake Cloud Website");
    g_signal_handlers_disconnect_by_func (provider_section, on_items_changed, NULL);

    hide_section = g_menu_model_get_item_link (menu, 2, G_MENU_LINK_SECTION);
    hide = get_menu_label (hide_section, 0);
    g_assert_cmpstr (hide, ==, "_Unpin from Sidebar");

    /* The action group also comes over D-Bus: the action is there once
     * its list has loaded. */
    website_activations = 0;
    WAIT_FOR (gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "cloudprovider.website", NULL));
    WAIT_FOR (website_activations == 1);
}

/* Unpin from Sidebar takes one account out; the Cloud Storage kind all. */
static void
test_hide (Fixture       *fixture,
           gconstpointer  user_data)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autofree char *other_path = g_build_filename (test_get_tmp_dir (), "Other Cloud", NULL);
    g_autoptr (GFile) other_location = g_file_new_for_path (other_path);
    g_autofree char *other_uri = g_file_get_uri (other_location);
    g_autofree char *other_id = g_strconcat ("cloud:", other_uri, NULL);
    const char *hidden_kinds[] = { "cloud", NULL };

    g_mkdir_with_parents (other_path, 0700);
    add_account (fixture, "Account6", "Fake Cloud", fixture->path);
    add_account (fixture, "Account7", "Other Cloud", other_path);
    WAIT_FOR (find_row (fixture, fixture->id) != NULL && find_row (fixture, other_id) != NULL);

    gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "peregrine-sidebar.remove", "s", fixture->id);
    WAIT_FOR (find_row (fixture, fixture->id) == NULL);
    g_assert_nonnull (find_row (fixture, other_id));
    /* Other Drives holds drives only: open, it does not show the
     * account. */
    peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_COLLAPSED_SECTIONS,
                                       "other-drives", FALSE);
    g_assert_null (find_row (fixture, fixture->id));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    WAIT_FOR (find_row (fixture, fixture->id) != NULL);

    g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS, hidden_kinds);
    WAIT_FOR (find_row (fixture, fixture->id) == NULL && find_row (fixture, other_id) == NULL);
    g_assert_nonnull (find_row (fixture, "network"));
}

/* An account removed from the sidebar stays in the computer view, where
 * "Pin to Sidebar" brings it back without a bookmark. With Cloud Storage
 * off it is a plain folder there, which makes a bookmark. */
static void
test_computer_view (Fixture       *fixture,
                    gconstpointer  user_data)
{
    GSettings *settings = peregrine_preferences_get ();
    g_autoptr (NautilusDirectory) directory = nautilus_directory_get_by_uri (PEREGRINE_COMPUTER_VIEW_URI);
    g_autoptr (GFile) location = g_file_new_for_path (fixture->path);
    g_autoptr (NautilusFile) file = nautilus_file_get (location);
    g_autoptr (GList) selection = g_list_prepend (NULL, file);
    const char *hidden_kinds[] = { "cloud", NULL };

    add_account (fixture, "Account8", "Fake Cloud", fixture->path);
    WAIT_FOR (find_row (fixture, fixture->id) != NULL);
    WAIT_FOR (nautilus_directory_contains_file (directory, file));
    g_assert_false (peregrine_add_to_sidebar_possible (fixture->bookmarks, selection));

    gtk_widget_activate_action (GTK_WIDGET (fixture->sidebar), "peregrine-sidebar.remove", "s", fixture->id);
    WAIT_FOR (find_row (fixture, fixture->id) == NULL);
    settle ();
    g_assert_true (nautilus_directory_contains_file (directory, file));
    g_assert_true (peregrine_add_to_sidebar_possible (fixture->bookmarks, selection));

    peregrine_add_to_sidebar (fixture->bookmarks, selection);
    WAIT_FOR (find_row (fixture, fixture->id) != NULL);
    g_assert_false (nautilus_bookmark_list_contains (fixture->bookmarks, location));
    g_assert_false (peregrine_add_to_sidebar_possible (fixture->bookmarks, selection));

    g_settings_set_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS, hidden_kinds);
    WAIT_FOR (find_row (fixture, fixture->id) == NULL);
    g_assert_true (peregrine_add_to_sidebar_possible (fixture->bookmarks, selection));
}

/* The fake provider's registration file, in a data dir of its own. Must
 * run before anything reads the system data dirs: GLib caches them. */
static void
register_fake_provider (void)
{
    g_autofree char *share = g_dir_make_tmp ("nautilus-test-cloud-XXXXXX", NULL);
    g_autofree char *dir = g_build_filename (share, "cloud-providers", NULL);
    g_autofree char *file = g_build_filename (dir, FAKE_BUS_NAME ".ini", NULL);
    g_autofree char *data_dirs = NULL;
    const char *contents =
        "[Cloud Providers]\n"
        "BusName=" FAKE_BUS_NAME "\n"
        "ObjectPath=" FAKE_OBJECT_PATH "\n"
        "Version=1\n";

    g_assert_nonnull (share);
    g_mkdir_with_parents (dir, 0700);
    g_assert_true (g_file_set_contents (file, contents, -1, NULL));
    data_dirs = g_strjoin (":", share, g_getenv ("XDG_DATA_DIRS") != NULL ? g_getenv ("XDG_DATA_DIRS") : "/usr/local/share:/usr/share", NULL);
    g_setenv ("XDG_DATA_DIRS", data_dirs, TRUE);
}

/* A private session bus, with the fake provider on a connection of its
 * own. The bus is never taken down: the collector, a singleton, keeps its
 * connection, and g_test_dbus_down () would wait for it to go. GTestDBus's
 * watcher ends the daemon with the process. */
static void
start_fake_provider (void)
{
    /* g_test_dbus_up () unsets these too, and the test needs a display. */
    const char *kept[] = { "DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR" };
    g_autofree char *values[G_N_ELEMENTS (kept)] = { NULL };
    GTestDBus *test_bus = g_test_dbus_new (G_TEST_DBUS_NONE);
    g_autoptr (GVariant) reply = NULL;
    g_autoptr (GError) error = NULL;

    for (guint i = 0; i < G_N_ELEMENTS (kept); i++)
    {
        values[i] = g_strdup (g_getenv (kept[i]));
    }
    g_test_dbus_up (test_bus);
    for (guint i = 0; i < G_N_ELEMENTS (kept); i++)
    {
        if (values[i] != NULL)
        {
            g_setenv (kept[i], values[i], TRUE);
        }
    }
    provider_connection = g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (test_bus),
                                                                  G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                                                  G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
                                                                  NULL, NULL, &error);
    g_assert_no_error (error);
    /* The name is owned before the app looks for it. */
    reply = g_dbus_connection_call_sync (provider_connection, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                         "org.freedesktop.DBus", "RequestName",
                                         g_variant_new ("(su)", FAKE_BUS_NAME, 0), G_VARIANT_TYPE ("(u)"),
                                         G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    g_assert_no_error (error);
    provider_exporter = cloud_providers_provider_exporter_new (provider_connection, FAKE_BUS_NAME, FAKE_OBJECT_PATH);
    cloud_providers_provider_exporter_set_name (provider_exporter, "Fake Cloud Provider");
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;

    /* Before the bus: a sandbox, such as flatpak-builder's, may have no
     * dbus-daemon to start. */
    if (nautilus_application_is_sandboxed ())
    {
        g_message ("sidebar tests don't work inside a sandbox.");

        return 77;
    }

    register_fake_provider ();
    start_fake_provider ();
    test_isolate_user_dirs ();
    gtk_test_init (&argc, &argv, NULL);

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    adw_init ();
    peregrine_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    g_test_add ("/peregrine/sidebar-cloud/account-row", Fixture, NULL,
                fixture_set_up, test_account_row, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-cloud/account-path-later", Fixture, NULL,
                fixture_set_up, test_account_path_later, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-cloud/status-icon", Fixture, NULL,
                fixture_set_up, test_status_icon, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-cloud/account-removed", Fixture, NULL,
                fixture_set_up, test_account_removed, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-cloud/menu", Fixture, NULL,
                fixture_set_up, test_menu, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-cloud/hide", Fixture, NULL,
                fixture_set_up, test_hide, fixture_tear_down);
    g_test_add ("/peregrine/sidebar-cloud/computer-view", Fixture, NULL,
                fixture_set_up, test_computer_view, fixture_tear_down);

    return g_test_run ();
}

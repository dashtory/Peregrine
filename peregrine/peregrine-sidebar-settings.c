/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-sidebar-settings.h"

#include <glib/gi18n.h>

#include "peregrine.h"
#include "peregrine-computer-directory.h"
#include "peregrine-preferences.h"
#include "peregrine-sidebar-model.h"

#define STATE_KEY "peregrine-sidebar-settings"

typedef enum
{
    /* Shown unless the id is in `sidebar-hidden-items`. */
    ROW_ITEM,
    /* Shown unless the kind is in `sidebar-hidden-drive-kinds`. */
    ROW_DRIVE_KIND,
    /* An XDG folder: shown if it is a bookmark and its id is not hidden. */
    ROW_FOLDER,
} RowKind;

typedef struct _State State;

typedef struct
{
    State *state;
    RowKind kind;
    char *value;
    GFile *folder;
    GtkCheckButton *check;
} Row;

struct _State
{
    NautilusBookmarkList *bookmarks;
    GPtrArray *rows;
    gboolean updating;
};

static void
row_free (Row *row)
{
    g_free (row->value);
    g_clear_object (&row->folder);
    g_free (row);
}

static void
state_free (State *state)
{
    g_ptr_array_unref (state->rows);
    g_clear_object (&state->bookmarks);
    g_free (state);
}

static gboolean
row_is_shown (Row         *row,
              const char **hidden_items,
              const char **hidden_kinds)
{
    switch (row->kind)
    {
        case ROW_ITEM:
        {
            return !g_strv_contains (hidden_items, row->value);
        }

        case ROW_DRIVE_KIND:
        {
            return !g_strv_contains (hidden_kinds, row->value);
        }

        case ROW_FOLDER:
        default:
        {
            return row->state->bookmarks != NULL &&
                   nautilus_bookmark_list_contains (row->state->bookmarks, row->folder) &&
                   !g_strv_contains (hidden_items, row->value);
        }
    }
}

/* Sets every checkbox from the keys and the bookmarks, so a change made
 * elsewhere (the sidebar's context menu, another window) shows at once. */
static void
update_rows (AdwPreferencesPage *page)
{
    State *state = g_object_get_data (G_OBJECT (page), STATE_KEY);
    GSettings *settings = peregrine_preferences_get ();
    g_auto (GStrv) hidden_items = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    g_auto (GStrv) hidden_kinds = g_settings_get_strv (settings, PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS);

    state->updating = TRUE;
    for (guint i = 0; i < state->rows->len; i++)
    {
        Row *row = g_ptr_array_index (state->rows, i);

        gtk_check_button_set_active (row->check,
                                     row_is_shown (row,
                                                   (const char **) hidden_items,
                                                   (const char **) hidden_kinds));
    }
    state->updating = FALSE;
}

static void
on_check_toggled (GtkCheckButton *check,
                  Row            *row)
{
    gboolean shown = gtk_check_button_get_active (check);

    if (row->state->updating)
    {
        return;
    }

    switch (row->kind)
    {
        case ROW_ITEM:
        {
            peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                                               row->value, !shown);
        }
        break;

        case ROW_DRIVE_KIND:
        {
            peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS,
                                               row->value, !shown);
        }
        break;

        case ROW_FOLDER:
        {
            /* Unchecking hides the folder and keeps its bookmark: the GTK
             * bookmarks file is shared with other apps. Checking a folder
             * that is no bookmark adds one. */
            peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                                               row->value, !shown);
            if (shown && !nautilus_bookmark_list_contains (row->state->bookmarks, row->folder))
            {
                nautilus_bookmark_list_add (row->state->bookmarks, row->folder, -1);
            }
        }
        break;
    }
}

static AdwActionRow *
add_row (State               *state,
         AdwPreferencesGroup *group,
         RowKind              kind,
         const char          *value,
         GFile               *folder,
         const char          *title,
         const char          *subtitle)
{
    AdwActionRow *action_row = ADW_ACTION_ROW (adw_action_row_new ());
    GtkWidget *check = gtk_check_button_new ();
    Row *row = g_new0 (Row, 1);

    adw_preferences_row_set_title (ADW_PREFERENCES_ROW (action_row), title);
    if (subtitle != NULL)
    {
        adw_action_row_set_subtitle (action_row, subtitle);
    }
    gtk_widget_set_valign (check, GTK_ALIGN_CENTER);
    adw_action_row_add_prefix (action_row, check);
    adw_action_row_set_activatable_widget (action_row, check);
    gtk_accessible_update_relation (GTK_ACCESSIBLE (check),
                                    GTK_ACCESSIBLE_RELATION_LABELLED_BY, action_row, NULL,
                                    -1);
    adw_preferences_group_add (group, GTK_WIDGET (action_row));

    row->state = state;
    row->kind = kind;
    row->value = g_strdup (value);
    row->folder = (folder != NULL) ? g_object_ref (folder) : NULL;
    row->check = GTK_CHECK_BUTTON (check);
    g_ptr_array_add (state->rows, row);
    g_signal_connect (check, "toggled", G_CALLBACK (on_check_toggled), row);

    return action_row;
}

static AdwPreferencesGroup *
add_group (AdwPreferencesPage *page,
           const char         *title,
           const char         *description)
{
    AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());

    adw_preferences_group_set_title (group, title);
    adw_preferences_group_set_description (group, description);
    adw_preferences_page_add (page, group);

    return group;
}

/* A checkbox for a boolean key, outside the rows that update_rows () sets. */
static void
add_key_row (AdwPreferencesGroup *group,
             const char          *key,
             const char          *title,
             const char          *subtitle)
{
    AdwActionRow *action_row = ADW_ACTION_ROW (adw_action_row_new ());
    GtkWidget *check = gtk_check_button_new ();

    adw_preferences_row_set_title (ADW_PREFERENCES_ROW (action_row), title);
    adw_action_row_set_subtitle (action_row, subtitle);
    gtk_widget_set_valign (check, GTK_ALIGN_CENTER);
    adw_action_row_add_prefix (action_row, check);
    adw_action_row_set_activatable_widget (action_row, check);
    gtk_accessible_update_relation (GTK_ACCESSIBLE (check),
                                    GTK_ACCESSIBLE_RELATION_LABELLED_BY, action_row, NULL,
                                    -1);
    g_settings_bind (peregrine_preferences_get (), key, check, "active", G_SETTINGS_BIND_DEFAULT);
    adw_preferences_group_add (group, GTK_WIDGET (action_row));
}

/* The XDG folders that the sidebar treats as built-in items, a row each. */
static void
add_folder_rows (State               *state,
                 AdwPreferencesGroup *group)
{
    g_autoptr (GPtrArray) folders = peregrine_sidebar_get_system_folders ();

    for (guint i = 0; i < folders->len; i++)
    {
        GFile *folder = folders->pdata[i];
        g_autofree char *id = peregrine_sidebar_get_folder_id (folder);
        g_autofree char *path = g_file_get_path (folder);
        g_autofree char *label = g_filename_display_basename (path);

        add_row (state, group, ROW_FOLDER, id, folder, label, NULL);
    }
}

/**
 * peregrine_sidebar_settings_page_new:
 * @bookmarks: (nullable): the application's bookmarks, for the XDG
 *   folders' rows; without them those rows are left out
 *
 * Returns: (transfer floating): the Sidebar page of Preferences. It is
 *   shown only while windows use Peregrine's sidebar.
 */
AdwPreferencesPage *
peregrine_sidebar_settings_page_new (NautilusBookmarkList *bookmarks)
{
    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
    GSettings *settings = peregrine_preferences_get ();
    State *state = g_new0 (State, 1);
    AdwPreferencesGroup *group;
    AdwActionRow *recent_row;

    state->rows = g_ptr_array_new_with_free_func ((GDestroyNotify) row_free);
    state->bookmarks = (bookmarks != NULL) ? g_object_ref (bookmarks) : NULL;
    g_object_set_data_full (G_OBJECT (page), STATE_KEY, state, (GDestroyNotify) state_free);

    adw_preferences_page_set_name (page, "peregrine-sidebar");
    adw_preferences_page_set_title (page, P_ ("Sidebar"));
    adw_preferences_page_set_icon_name (page, "sidebar-show-symbolic");
    g_settings_bind (settings, PEREGRINE_PREFERENCES_OWN_SIDEBAR,
                     page, "visible", G_SETTINGS_BIND_GET);

    /* One Favorites group, as the sidebar has one list. The places' labels
     * are upstream's sidebar strings, as in the sidebar. */
    group = add_group (page, P_ ("Favorites"), P_ ("Show these items in the sidebar."));
    recent_row = add_row (state, group, ROW_ITEM, "recent", NULL, _("Recent"), NULL);
    add_row (state, group, ROW_ITEM, "starred", NULL, _("Starred"), NULL);
    add_row (state, group, ROW_ITEM, "home", NULL, _("Home"), NULL);
    add_row (state, group, ROW_ITEM, "trash", NULL, _("Trash"), NULL);
    /* Without recent files in the system, the sidebar has no Recent. */
    gtk_widget_set_sensitive (GTK_WIDGET (recent_row), peregrine_sidebar_model_shows_recent ());

    if (bookmarks != NULL)
    {
        add_folder_rows (state, group);
    }

    group = add_group (page, P_ ("Locations"),
                       P_ ("A drive unpinned from the sidebar moves to Other Drives."));
    add_row (state, group, ROW_ITEM, "computer", NULL,
             peregrine_computer_get_name (), P_ ("This Computer"));
    add_row (state, group, ROW_DRIVE_KIND, "internal", NULL,
             P_ ("Internal Disks"), P_ ("System and other partitions"));
    add_row (state, group, ROW_DRIVE_KIND, "external", NULL,
             P_ ("External Disks"), P_ ("USB and Thunderbolt drives"));
    add_row (state, group, ROW_DRIVE_KIND, "removable", NULL,
             P_ ("Removable Media"), P_ ("SD cards and discs"));
    add_row (state, group, ROW_DRIVE_KIND, "server", NULL,
             P_ ("Connected Servers"), P_ ("Shares on other computers"));
#ifdef HAVE_CLOUDPROVIDERS
    add_row (state, group, ROW_DRIVE_KIND, "cloud", NULL,
             P_ ("Cloud Storage"), P_ ("Folders kept in sync by cloud apps"));
#endif
    add_row (state, group, ROW_ITEM, "network", NULL, _("Network"), NULL);

    group = add_group (page, P_ ("Other Drives"), NULL);
    add_key_row (group, PEREGRINE_PREFERENCES_SIDEBAR_OTHER_DRIVES, P_ ("Show Other Drives"),
                 P_ ("Drives not in Locations: not mounted, removed or of a kind turned off"));

    g_signal_connect_object (settings, "changed::" PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                             G_CALLBACK (update_rows), page, G_CONNECT_SWAPPED);
    g_signal_connect_object (settings, "changed::" PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_DRIVE_KINDS,
                             G_CALLBACK (update_rows), page, G_CONNECT_SWAPPED);
    if (bookmarks != NULL)
    {
        g_signal_connect_object (bookmarks, "changed",
                                 G_CALLBACK (update_rows), page, G_CONNECT_SWAPPED);
    }
    update_rows (page);

    return page;
}

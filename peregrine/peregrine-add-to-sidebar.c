/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pin to Sidebar.
 *
 * Removing an ordinary bookmark from the sidebar deletes it, so making one
 * again has to be as easy: the files view's context menu offers "Pin to
 * Sidebar" when every selected item is a folder and one of them is not in
 * the sidebar yet. A folder that is not a bookmark becomes one at the end of
 * Favorites. A built-in one removed earlier (Home, an XDG folder) is shown
 * again, as its checkbox in Settings would do.
 *
 * A drive or a cloud account removed from the sidebar stays in the computer
 * view, and "Pin to Sidebar" there brings it back to Locations. One whose
 * kind is turned off in Settings is a plain folder here and becomes a
 * bookmark in Favorites; an unmounted one then is no folder and cannot be
 * added.
 */

#define G_LOG_DOMAIN "peregrine-add-to-sidebar"

#include <config.h>

#include "peregrine-add-to-sidebar.h"

#include "nautilus-application.h"
#include "nautilus-file.h"
#include "nautilus-file-utilities.h"
#include "nautilus-files-view.h"

#include "peregrine-preferences.h"
#include "peregrine-sidebar-model.h"

/* Whether the sidebar lists @location now: Home or a bookmark, not removed. */
static gboolean
is_in_sidebar (NautilusBookmarkList *bookmarks,
               GFile                *location,
               const char * const   *hidden)
{
    g_autofree char *id = peregrine_sidebar_get_folder_id (location);

    if (!nautilus_is_home_directory (location) &&
        !nautilus_bookmark_list_contains (bookmarks, location))
    {
        return FALSE;
    }

    return !g_strv_contains (hidden, id);
}

/**
 * peregrine_add_to_sidebar_possible:
 * @files: (element-type NautilusFile): the selection
 *
 * Returns: whether every item of @files is a folder, a drive or an account
 *   that can be in the sidebar, and at least one of them is not there yet.
 *   An unmounted volume counts as there unless the user removed it: it
 *   shows once mounted.
 */
gboolean
peregrine_add_to_sidebar_possible (NautilusBookmarkList *bookmarks,
                                   GList                *files)
{
    g_auto (GStrv) hidden = g_settings_get_strv (peregrine_preferences_get (),
                                                 PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS);
    gboolean missing = FALSE;

    if (files == NULL || bookmarks == NULL)
    {
        return FALSE;
    }

    for (GList *l = files; l != NULL; l = l->next)
    {
        NautilusFile *file = l->data;
        g_autoptr (GFile) location = NULL;

        if (!nautilus_file_is_directory (file) || nautilus_file_is_in_trash (file))
        {
            return FALSE;
        }

        location = nautilus_file_get_location (file);
        if (!is_in_sidebar (bookmarks, location, (const char * const *) hidden))
        {
            missing = TRUE;
        }
    }

    return missing;
}

/**
 * peregrine_add_to_sidebar:
 * @files: (element-type NautilusFile): folders, drives and accounts, as
 *   peregrine_add_to_sidebar_possible() accepts them
 *
 * Puts each one in the sidebar: new bookmarks go to the end of Favorites in
 * the order given, and a removed built-in folder, drive or account is shown
 * again.
 */
void
peregrine_add_to_sidebar (NautilusBookmarkList *bookmarks,
                          GList                *files)
{
    for (GList *l = files; l != NULL; l = l->next)
    {
        g_autoptr (GFile) location = nautilus_file_get_location (l->data);
        g_autofree char *id = peregrine_sidebar_get_folder_id (location);

        if (!nautilus_is_home_directory (location) &&
            !nautilus_bookmark_list_contains (bookmarks, location))
        {
            nautilus_bookmark_list_add (bookmarks, location, -1);
        }
        peregrine_preferences_set_in_strv (PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS, id, FALSE);
    }
}

static NautilusBookmarkList *
get_bookmarks (void)
{
    NautilusApplication *application = nautilus_application_get_default ();

    return (application != NULL) ? nautilus_application_get_bookmarks (application) : NULL;
}

/* The files view's "view.add-to-sidebar". */
void
peregrine_add_to_sidebar_action (GSimpleAction *action,
                                 GVariant      *parameter,
                                 gpointer       view)
{
    g_autolist (NautilusFile) selection = nautilus_files_view_get_selection (NAUTILUS_FILES_VIEW (view));
    NautilusBookmarkList *bookmarks = get_bookmarks ();

    if (peregrine_add_to_sidebar_possible (bookmarks, selection))
    {
        peregrine_add_to_sidebar (bookmarks, selection);
    }
}

/* The bookmarks or the removed items changed while the menu's state stood:
 * work it out again for the selection, as a selection change would. */
static void
refresh (NautilusFilesView *view)
{
    GAction *action = g_action_map_lookup_action (G_ACTION_MAP (nautilus_files_view_get_private_action_group (view)),
                                                  "add-to-sidebar");
    g_autolist (NautilusFile) selection = nautilus_files_view_get_selection (view);

    if (action != NULL)
    {
        g_simple_action_set_enabled (G_SIMPLE_ACTION (action),
                                     peregrine_add_to_sidebar_possible (get_bookmarks (), selection));
    }
}

/**
 * peregrine_add_to_sidebar_enabled:
 * @browse: whether @view browses; a file chooser's view never adds
 *
 * Returns: whether "view.add-to-sidebar" is enabled for @selection. On the
 *   first call for @view it starts following the bookmarks, the removed
 *   items and the kinds of drives, so the menu stays right when they change
 *   and the selection not.
 */
gboolean
peregrine_add_to_sidebar_enabled (NautilusFilesView *view,
                                  gboolean           browse,
                                  GList             *selection)
{
    NautilusBookmarkList *bookmarks = get_bookmarks ();

    if (!browse || bookmarks == NULL)
    {
        return FALSE;
    }

    if (g_object_get_data (G_OBJECT (view), "peregrine-add-to-sidebar") == NULL)
    {
        g_object_set_data (G_OBJECT (view), "peregrine-add-to-sidebar", GINT_TO_POINTER (TRUE));
        g_signal_connect_object (bookmarks, "changed", G_CALLBACK (refresh), view, G_CONNECT_SWAPPED);
        g_signal_connect_object (peregrine_preferences_get (),
                                 "changed::" PEREGRINE_PREFERENCES_SIDEBAR_HIDDEN_ITEMS,
                                 G_CALLBACK (refresh), view, G_CONNECT_SWAPPED);
    }

    return peregrine_add_to_sidebar_possible (bookmarks, selection);
}

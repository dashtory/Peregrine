/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include <adwaita.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-preferences.h"

static AdwSwitchRow *
find_switch_row (GtkWidget *widget)
{
    if (ADW_IS_SWITCH_ROW (widget))
    {
        return ADW_SWITCH_ROW (widget);
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        AdwSwitchRow *row = find_switch_row (child);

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
    row = find_switch_row (GTK_WIDGET (page));
    g_assert_nonnull (row);
    g_assert_true (adw_switch_row_get_active (row));

    adw_switch_row_set_active (row, FALSE);
    g_assert_false (g_settings_get_boolean (settings, PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH, TRUE);
    g_assert_true (adw_switch_row_get_active (row));

    g_object_unref (dialog);
}

int
main (int   argc,
      char *argv[])
{
    gtk_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    adw_init ();
    peregrine_register_resource ();

    g_test_add_func ("/peregrine/preferences-dialog/confirm-empty-trash-row", test_confirm_empty_trash_row);

    return g_test_run ();
}

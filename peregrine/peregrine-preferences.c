/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-preferences.h"

#include "nautilus-application.h"

#include "peregrine-sidebar-settings.h"

#define PREFERENCES_UI_RESOURCE "/io/github/dashtory/Peregrine/ui/peregrine-preferences.ui"

/**
 * peregrine_preferences_get:
 *
 * Peregrine's settings. Upstream keys keep their meaning: behaviour that
 * differs from upstream gets a key here instead.
 *
 * Returns: (transfer none): the settings for the `.extra` schema.
 */
GSettings *
peregrine_preferences_get (void)
{
    static GSettings *settings = NULL;

    if (settings == NULL)
    {
        settings = g_settings_new (SETTINGS_SCHEMA_ID ".extra");
    }

    return settings;
}

/**
 * peregrine_preferences_set_in_strv:
 * @key: a string-list key of the `.extra` schema
 * @value: the string to add or take out
 * @present: whether @value should be in the list
 *
 * Adds @value to the list once, or takes every copy of it out.
 */
void
peregrine_preferences_set_in_strv (const char *key,
                                   const char *value,
                                   gboolean    present)
{
    GSettings *settings = peregrine_preferences_get ();
    g_auto (GStrv) current = g_settings_get_strv (settings, key);
    g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
    g_auto (GStrv) updated = NULL;

    for (guint i = 0; current[i] != NULL; i++)
    {
        if (g_strcmp0 (current[i], value) != 0)
        {
            g_strv_builder_add (builder, current[i]);
        }
    }
    if (present)
    {
        g_strv_builder_add (builder, value);
    }

    updated = g_strv_builder_end (builder);
    g_settings_set_strv (settings, key, (const char * const *) updated);
}

static void
update_animations (GSettings *settings)
{
    GtkSettings *gtk_settings = gtk_settings_get_default ();

    if (gtk_settings == NULL)
    {
        return;
    }

    if (g_settings_get_boolean (settings, PEREGRINE_PREFERENCES_ANIMATIONS))
    {
        /* Back to the system's choice, which may be reduced motion. */
        gtk_settings_reset_property (gtk_settings, "gtk-enable-animations");
    }
    else
    {
        g_object_set (gtk_settings, "gtk-enable-animations", FALSE, NULL);
    }
}

/**
 * peregrine_preferences_apply_animations:
 *
 * Keeps the application's animations in step with the "animations" key:
 * off turns GTK's and libadwaita's animations off in this application only;
 * on leaves them to the system setting. Peregrine's own animations follow
 * the same GTK setting.
 */
void
peregrine_preferences_apply_animations (void)
{
    GSettings *settings = peregrine_preferences_get ();

    g_signal_connect (settings, "changed::" PEREGRINE_PREFERENCES_ANIMATIONS,
                      G_CALLBACK (update_animations), NULL);
    update_animations (settings);
}

/**
 * peregrine_preferences_dialog_setup:
 * @dialog: the application's preferences dialog
 *
 * Adds Peregrine's settings to the dialog's first page, and a Sidebar page
 * after it.
 */
void
peregrine_preferences_dialog_setup (AdwPreferencesDialog *dialog)
{
    g_autoptr (GtkBuilder) builder = gtk_builder_new ();
    g_autoptr (GError) error = NULL;
    AdwPreferencesPage *page = adw_preferences_dialog_get_visible_page (dialog);
    AdwPreferencesGroup *group;
    GObject *confirm_empty_trash_row;
    GObject *warn_extension_change_row;
    GObject *type_to_search_row;
    GObject *animations_row;
    GObject *smooth_scrolling_row;
    GApplication *application;

    g_return_if_fail (page != NULL);

    /* The domain follows the application's identity, so it is set here
     * rather than in the blueprint. */
    gtk_builder_set_translation_domain (builder, PEREGRINE_GETTEXT_PACKAGE);
    if (!gtk_builder_add_from_resource (builder, PREFERENCES_UI_RESOURCE, &error))
    {
        g_critical ("Could not load Peregrine's preferences: %s", error->message);
        return;
    }

    group = ADW_PREFERENCES_GROUP (gtk_builder_get_object (builder, "peregrine_preferences_group"));
    confirm_empty_trash_row = gtk_builder_get_object (builder, "confirm_empty_trash_row");
    warn_extension_change_row = gtk_builder_get_object (builder, "warn_extension_change_row");
    type_to_search_row = gtk_builder_get_object (builder, "type_to_search_row");
    animations_row = gtk_builder_get_object (builder, "animations_row");
    smooth_scrolling_row = gtk_builder_get_object (builder, "smooth_scrolling_row");

    g_settings_bind (peregrine_preferences_get (),
                     PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH,
                     confirm_empty_trash_row, "active",
                     G_SETTINGS_BIND_DEFAULT);
    g_settings_bind (peregrine_preferences_get (),
                     PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE,
                     warn_extension_change_row, "active",
                     G_SETTINGS_BIND_DEFAULT);
    g_settings_bind (peregrine_preferences_get (),
                     PEREGRINE_PREFERENCES_TYPE_TO_SEARCH,
                     type_to_search_row, "active",
                     G_SETTINGS_BIND_DEFAULT);
    g_settings_bind (peregrine_preferences_get (),
                     PEREGRINE_PREFERENCES_ANIMATIONS,
                     animations_row, "active",
                     G_SETTINGS_BIND_DEFAULT);
    g_settings_bind (peregrine_preferences_get (),
                     PEREGRINE_PREFERENCES_SMOOTH_SCROLLING,
                     smooth_scrolling_row, "active",
                     G_SETTINGS_BIND_DEFAULT);

    adw_preferences_page_add (page, group);

    /* With two pages the dialog shows a switcher, whose buttons want icons;
     * upstream's page has none. */
    if (adw_preferences_page_get_icon_name (page) == NULL)
    {
        adw_preferences_page_set_icon_name (page, "preferences-system-symbolic");
    }
    application = g_application_get_default ();
    adw_preferences_dialog_add (dialog,
                                peregrine_sidebar_settings_page_new (NAUTILUS_IS_APPLICATION (application) ?
                                                                     nautilus_application_get_bookmarks (NAUTILUS_APPLICATION (application)) :
                                                                     NULL));
}

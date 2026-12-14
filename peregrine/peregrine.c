/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine.h"
#include "peregrine-computer-directory.h"
#include "peregrine-preferences.h"
#include "peregrine-system-settings.h"
#include "peregrine-terminal.h"

#include <gio/gunixmounts.h>
#include <gtk/gtk.h>

#define PEREGRINE_CSS_RESOURCE "/io/github/dashtory/Peregrine/peregrine.css"

static void
load_css (void)
{
    g_autoptr (GtkCssProvider) provider = gtk_css_provider_new ();

    gtk_css_provider_load_from_resource (provider, PEREGRINE_CSS_RESOURCE);

    /* Above the application's style.css, which GtkApplication loads at
     * GTK_STYLE_PROVIDER_PRIORITY_APPLICATION. */
    gtk_style_context_add_provider_for_display (gdk_display_get_default (),
                                                GTK_STYLE_PROVIDER (provider),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
}

/**
 * peregrine_init:
 *
 * Sets up Peregrine's layer. Called once from the application's startup,
 * after GTK is initialized and before any window exists.
 */
void
peregrine_read_mounts_once (void)
{
    g_list_free_full (g_unix_mount_entries_get (NULL),
                      (GDestroyNotify) g_unix_mount_entry_free);
}

void
peregrine_init (void)
{
    bindtextdomain (PEREGRINE_GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset (PEREGRINE_GETTEXT_PACKAGE, "UTF-8");

    peregrine_register_resource ();
    load_css ();
    /* Before the Animations switch, which sets one of the same settings. */
    peregrine_system_settings_init ();
    peregrine_preferences_apply_animations ();

    /* Registers the computer view on the directory provider extension point,
     * before any window looks a location up. */
    g_type_ensure (PEREGRINE_TYPE_COMPUTER_DIRECTORY);

    peregrine_terminal_init ();
}

/**
 * peregrine_about_dialog_setup:
 * @dialog: the About dialog, filled in by upstream
 *
 * Puts Peregrine's credits and links in the About dialog. The credits and
 * the copyright line of Files stay, below Peregrine's.
 */
void
peregrine_about_dialog_setup (AdwAboutDialog *dialog)
{
    const char *developers[] =
    {
        "Dashtory",
        _("The GNOME Project"),
        NULL
    };

    adw_about_dialog_set_comments (dialog, P_ ("Based on GNOME Files (Nautilus)."));
    adw_about_dialog_set_copyright (dialog, "© 2026 Peregrine contributors\n© 1999 The Files Authors");
    adw_about_dialog_set_developers (dialog, developers);
    adw_about_dialog_set_support_url (dialog, "https://github.com/dashtory/Peregrine/issues");
}

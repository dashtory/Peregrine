/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine.h"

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
peregrine_init (void)
{
    bindtextdomain (PEREGRINE_GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset (PEREGRINE_GETTEXT_PACKAGE, "UTF-8");

    peregrine_register_resource ();
    load_css ();
}

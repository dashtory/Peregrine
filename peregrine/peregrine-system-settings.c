/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-system-settings.h"

#include "nautilus-application.h"

/* The GTK settings that libgxdp binds to the desktop's GSettings keys when
 * it connects to the compositor through Mutter's service channel
 * (subprojects/libgxdp, src/gxdp-wayland.c, init_settings ()). Keep in step
 * with that list when libgxdp changes. */
static const char * const bound_by_libgxdp[] =
{
    "gtk-icon-theme-name",
    "gtk-cursor-theme-name",
    "gtk-cursor-theme-size",
    "gtk-cursor-blink",
    "gtk-cursor-blink-timeout",
    "gtk-font-name",
    "gtk-enable-animations",
    "gtk-enable-primary-paste",
    "gtk-overlay-scrolling",
    "gtk-xft-dpi",
    "gtk-double-click-time",
    "gtk-dnd-drag-threshold",
    "gtk-enable-event-sounds",
    "gtk-enable-input-feedback-sounds",
    "gtk-recent-files-max-age",
    "gtk-recent-files-enabled",
    "gtk-decoration-layout",
    "gtk-titlebar-double-click",
    "gtk-titlebar-middle-click",
    "gtk-titlebar-right-click",
    "gtk-keynav-use-caret",
    "gtk-interface-contrast",
    "gtk-show-status-shapes",
    "gtk-interface-reduced-motion",
};

/**
 * peregrine_system_settings_follow_display:
 * @settings: the application's GTK settings
 *
 * Takes libgxdp's bindings off @settings, so that each of these settings
 * comes from the display again: in a sandbox, GDK reads them from the
 * Settings portal, which tells the desktop's own values. Anything the
 * application set itself on these settings is reset too, so this comes
 * before Peregrine's Animations switch is applied.
 */
void
peregrine_system_settings_follow_display (GtkSettings *settings)
{
    for (gsize i = 0; i < G_N_ELEMENTS (bound_by_libgxdp); i++)
    {
        if (g_object_class_find_property (G_OBJECT_GET_CLASS (settings), bound_by_libgxdp[i]) == NULL)
        {
            continue;
        }

        g_settings_unbind (settings, bound_by_libgxdp[i]);
        gtk_settings_reset_property (settings, bound_by_libgxdp[i]);
    }
}

/**
 * peregrine_system_settings_init:
 *
 * In a sandbox, the desktop's appearance settings come through the portal
 * rather than from GSettings. libgxdp copies GSettings keys into GTK's
 * settings, which is right outside a sandbox, where GSettings holds the
 * user's values. Inside the flatpak GSettings cannot see the desktop's
 * values and gives the schemas' defaults instead: the Adwaita icon theme
 * and font, a title bar with only the close button, whatever the user
 * chose. Called once GTK is initialized, after libgxdp's setup.
 */
void
peregrine_system_settings_init (void)
{
    GtkSettings *settings = gtk_settings_get_default ();

    if (settings == NULL || !nautilus_application_is_sandboxed ())
    {
        return;
    }

    peregrine_system_settings_follow_display (settings);
}

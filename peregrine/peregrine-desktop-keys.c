/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-desktop-keys.h"

#include <gdesktop-enums.h>
#define G_SETTINGS_ENABLE_BACKEND
#include <gio/gsettingsbackend.h>

#include "nautilus-application.h"
#include "nautilus-global-preferences.h"

#define PORTAL_BUS_NAME "org.freedesktop.portal.Desktop"
#define PORTAL_OBJECT_PATH "/org/freedesktop/portal/desktop"
#define PORTAL_SETTINGS_INTERFACE "org.freedesktop.portal.Settings"

/* The portal is asked once, at startup, before the first window: long
 * enough for a busy session, short enough not to hold the start if the
 * portal hangs. */
#define PORTAL_TIMEOUT_MS 2000

typedef struct
{
    GDBusConnection *bus;
    guint subscription;
} Subscription;

static void
subscription_free (gpointer data)
{
    Subscription *subscription = data;

    g_dbus_connection_signal_unsubscribe (subscription->bus, subscription->subscription);
    g_object_unref (subscription->bus);
    g_free (subscription);
}

/* Sets @key on @settings when the schema has it and @value fits; the
 * portal hands over whatever the desktop holds, enums as their nicks. */
static void
set_key (GSettings  *settings,
         const char *key,
         GVariant   *value)
{
    g_autoptr (GSettingsSchema) schema = NULL;
    g_autoptr (GSettingsSchemaKey) schema_key = NULL;
    g_autoptr (GVariant) plain = g_variant_ref (value);

    /* Some portals wrap a value once more. */
    while (g_variant_is_of_type (plain, G_VARIANT_TYPE_VARIANT))
    {
        GVariant *inner = g_variant_get_variant (plain);

        g_variant_unref (plain);
        plain = inner;
    }

    g_object_get (settings, "settings-schema", &schema, NULL);
    if (!g_settings_schema_has_key (schema, key))
    {
        return;
    }

    schema_key = g_settings_schema_get_key (schema, key);
    if (!g_variant_is_of_type (plain, g_settings_schema_key_get_value_type (schema_key)) ||
        !g_settings_schema_key_range_check (schema_key, plain))
    {
        g_debug ("Portal value of %s is not one the schema takes", key);
        return;
    }

    g_settings_set_value (settings, key, plain);
}

static void
on_setting_changed (GDBusConnection *connection,
                    const char      *sender_name,
                    const char      *object_path,
                    const char      *interface_name,
                    const char      *signal_name,
                    GVariant        *parameters,
                    gpointer         user_data)
{
    GSettings *settings = user_data;
    const char *key = NULL;
    g_autoptr (GVariant) value = NULL;

    if (!g_variant_is_of_type (parameters, G_VARIANT_TYPE ("(ssv)")))
    {
        return;
    }

    g_variant_get (parameters, "(&s&sv)", NULL, &key, &value);
    set_key (settings, key, value);
}

/**
 * peregrine_desktop_keys_new_from_portal:
 * @bus: the session bus
 * @schema_id: a desktop schema, such as "org.gnome.desktop.interface"
 *
 * Reads the namespace @schema_id from the Settings portal into a new
 * GSettings kept in memory, which follows the portal's changes for as
 * long as it lives. Writes to it stay in memory and never reach the
 * desktop.
 *
 * Returns: (transfer full) (nullable): the settings, or %NULL when the
 * portal cannot be reached or does not have @schema_id.
 */
GSettings *
peregrine_desktop_keys_new_from_portal (GDBusConnection *bus,
                                        const char      *schema_id)
{
    const char *namespaces[] = { schema_id, NULL };
    g_autoptr (GError) error = NULL;
    g_autoptr (GVariant) reply = NULL;
    g_autoptr (GVariant) all = NULL;
    g_autoptr (GVariant) keys = NULL;
    g_autoptr (GSettingsBackend) backend = NULL;
    GSettings *settings;
    Subscription *subscription;
    GVariantIter iter;
    const char *key;
    GVariant *value;

    reply = g_dbus_connection_call_sync (bus, PORTAL_BUS_NAME, PORTAL_OBJECT_PATH,
                                         PORTAL_SETTINGS_INTERFACE, "ReadAll",
                                         g_variant_new ("(^as)", namespaces),
                                         G_VARIANT_TYPE ("(a{sa{sv}})"),
                                         G_DBUS_CALL_FLAGS_NONE, PORTAL_TIMEOUT_MS,
                                         NULL, &error);
    if (reply == NULL)
    {
        g_debug ("Settings portal not read: %s", error->message);
        return NULL;
    }

    all = g_variant_get_child_value (reply, 0);
    keys = g_variant_lookup_value (all, schema_id, G_VARIANT_TYPE ("a{sv}"));
    if (keys == NULL)
    {
        g_debug ("Settings portal has no %s", schema_id);
        return NULL;
    }

    backend = g_memory_settings_backend_new ();
    settings = g_settings_new_with_backend (schema_id, backend);

    g_variant_iter_init (&iter, keys);
    while (g_variant_iter_next (&iter, "{&sv}", &key, &value))
    {
        set_key (settings, key, value);
        g_variant_unref (value);
    }

    subscription = g_new0 (Subscription, 1);
    subscription->bus = g_object_ref (bus);
    subscription->subscription =
        g_dbus_connection_signal_subscribe (bus, PORTAL_BUS_NAME,
                                            PORTAL_SETTINGS_INTERFACE, "SettingChanged",
                                            PORTAL_OBJECT_PATH, schema_id,
                                            G_DBUS_SIGNAL_FLAGS_NONE,
                                            on_setting_changed, settings, NULL);
    g_object_set_data_full (G_OBJECT (settings), "peregrine-desktop-keys",
                            subscription, subscription_free);

    return settings;
}

static void
replace_from_portal (GDBusConnection  *bus,
                     GSettings       **settings)
{
    g_autofree char *schema_id = NULL;
    GSettings *from_portal;

    g_object_get (*settings, "schema-id", &schema_id, NULL);
    from_portal = peregrine_desktop_keys_new_from_portal (bus, schema_id);
    if (from_portal != NULL)
    {
        g_object_unref (*settings);
        *settings = from_portal;
    }
}

/**
 * peregrine_desktop_keys_follow_portal:
 * @bus: the session bus
 * @interface: (inout): the "org.gnome.desktop.interface" settings
 * @privacy: (inout): the "org.gnome.desktop.privacy" settings
 *
 * Replaces each of the settings with one read from the Settings portal,
 * where the portal has its namespace; the others are left as they are.
 * Call it before anything connects to the settings it replaces.
 */
void
peregrine_desktop_keys_follow_portal (GDBusConnection  *bus,
                                      GSettings       **interface,
                                      GSettings       **privacy)
{
    replace_from_portal (bus, interface);
    replace_from_portal (bus, privacy);
}

/**
 * peregrine_desktop_keys_init:
 * @interface: (inout): the global "org.gnome.desktop.interface" settings
 * @privacy: (inout): the global "org.gnome.desktop.privacy" settings
 *
 * In a sandbox, the desktop's own keys that Nautilus reads itself (the
 * clock format, the Trash's privacy keys) come from the Settings portal:
 * the sandbox's GSettings holds only the schemas' defaults, so dates
 * would show a 12-hour clock whatever the desktop is set to. Outside a
 * sandbox GSettings holds the real values and nothing changes.
 */
void
peregrine_desktop_keys_init (GSettings **interface,
                             GSettings **privacy)
{
    g_autoptr (GDBusConnection) bus = NULL;
    g_autoptr (GError) error = NULL;

    if (!nautilus_application_is_sandboxed ())
    {
        return;
    }

    bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, &error);
    if (bus == NULL)
    {
        g_debug ("No session bus for the Settings portal: %s", error->message);
        return;
    }

    peregrine_desktop_keys_follow_portal (bus, interface, privacy);
}

/**
 * peregrine_desktop_keys_uses_24_hour_clock:
 *
 * Returns: whether the desktop shows a 24-hour clock, as the views' dates
 * do. Without the global settings (in some tests), the schema's own value.
 */
gboolean
peregrine_desktop_keys_uses_24_hour_clock (void)
{
    g_autoptr (GSettingsSchema) schema = NULL;
    g_autoptr (GSettings) settings = NULL;
    GSettingsSchemaSource *source;

    if (gnome_interface_preferences != NULL)
    {
        return g_settings_get_enum (gnome_interface_preferences, "clock-format") ==
               G_DESKTOP_CLOCK_FORMAT_24H;
    }

    source = g_settings_schema_source_get_default ();
    schema = source != NULL ? g_settings_schema_source_lookup (source, "org.gnome.desktop.interface", TRUE) : NULL;
    if (schema == NULL || !g_settings_schema_has_key (schema, "clock-format"))
    {
        return TRUE;
    }

    settings = g_settings_new_full (schema, NULL, NULL);

    return g_settings_get_enum (settings, "clock-format") == G_DESKTOP_CLOCK_FORMAT_24H;
}

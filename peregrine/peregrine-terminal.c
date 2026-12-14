/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Open in Terminal. Two ways to reach a terminal:
 *
 * - outside a sandbox, xdg-terminal-exec, which starts the user's default
 *   terminal, whichever it is, in the folder;
 * - inside the flatpak, where host programs cannot be started, a terminal
 *   that opens folders over D-Bus (org.freedesktop.Application.Open):
 *   Ptyxis or GNOME Console. The default one, as xdg-terminal-exec's lists
 *   name it, comes first.
 *
 * Upstream's version spoke only to GNOME Console, so the item was hidden
 * wherever Console is not installed (Ubuntu ships Ptyxis).
 */

#define G_LOG_DOMAIN "peregrine-terminal"

#include <config.h>

#include <string.h>

#include <gio/gdesktopappinfo.h>

#include "peregrine-terminal.h"

#include "peregrine.h"
#include "nautilus-application.h"
#include "nautilus-file.h"
#include "nautilus-ui-utilities.h"

typedef struct
{
    const char *desktop_id;
    const char *bus_name;
} DBusTerminal;

/* Terminals known to open a folder passed to org.freedesktop.Application.Open
 * in a new window (Console is what upstream used). */
static const DBusTerminal dbus_terminals[] =
{
    { "org.gnome.Ptyxis.desktop", "org.gnome.Ptyxis" },
    { "app.devsuite.Ptyxis.desktop", "app.devsuite.Ptyxis" },
    { "org.gnome.Console.desktop", "org.gnome.Console" },
};

static struct
{
    gboolean initialized;
    gboolean sandboxed;
    char *spawn_program;
    GDBusConnection *bus;
    /* Bus names from dbus_terminals; the strings are the table's own. */
    GHashTable *activatable;
    GHashTable *owned;
    GHashTable *reachable;
    GStrv preferred;
} state;

static int sandboxed_for_testing = -1;

static void
update_reachable (void)
{
    g_hash_table_remove_all (state.reachable);

    for (gsize i = 0; i < G_N_ELEMENTS (dbus_terminals); i++)
    {
        const char *name = dbus_terminals[i].bus_name;

        if (g_hash_table_contains (state.activatable, name) ||
            g_hash_table_contains (state.owned, name))
        {
            g_hash_table_add (state.reachable, (gpointer) name);
        }
    }
}

static void
on_names_listed (GObject      *source,
                 GAsyncResult *result,
                 gpointer      user_data)
{
    GHashTable *set = user_data;
    g_autoptr (GError) error = NULL;
    g_autoptr (GVariant) reply = NULL;
    g_autofree const char **names = NULL;

    reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, &error);
    if (reply == NULL)
    {
        g_debug ("Could not list bus names: %s", error->message);
        return;
    }

    g_variant_get (reply, "(^a&s)", &names);
    g_hash_table_remove_all (set);

    for (gsize i = 0; i < G_N_ELEMENTS (dbus_terminals); i++)
    {
        if (g_strv_contains ((const char * const *) names, dbus_terminals[i].bus_name))
        {
            g_hash_table_add (set, (gpointer) dbus_terminals[i].bus_name);
        }
    }

    update_reachable ();
}

static void
list_names (const char *method,
            GHashTable *set)
{
    g_dbus_connection_call (state.bus,
                            "org.freedesktop.DBus", "/org/freedesktop/DBus",
                            "org.freedesktop.DBus", method,
                            NULL, G_VARIANT_TYPE ("(as)"),
                            G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                            on_names_listed, set);
}

static void
on_activatable_changed (GDBusConnection *connection,
                        const char      *sender_name,
                        const char      *object_path,
                        const char      *interface_name,
                        const char      *signal_name,
                        GVariant        *parameters,
                        gpointer         user_data)
{
    list_names ("ListActivatableNames", state.activatable);
}

static void
on_name_owner_changed (GDBusConnection *connection,
                       const char      *sender_name,
                       const char      *object_path,
                       const char      *interface_name,
                       const char      *signal_name,
                       GVariant        *parameters,
                       gpointer         user_data)
{
    const char *bus_name = user_data;
    const char *new_owner;

    g_variant_get (parameters, "(&s&s&s)", NULL, NULL, &new_owner);

    if (*new_owner != '\0')
    {
        g_hash_table_add (state.owned, (gpointer) bus_name);
    }
    else
    {
        g_hash_table_remove (state.owned, bus_name);
    }

    update_reachable ();
}

static void
add_list_entries (const char *path,
                  GPtrArray  *entries,
                  GHashTable *excluded)
{
    g_autofree char *contents = NULL;
    g_auto (GStrv) lines = NULL;

    if (!g_file_get_contents (path, &contents, NULL, NULL))
    {
        return;
    }

    lines = g_strsplit (contents, "\n", -1);

    for (char **line = lines; *line != NULL; line++)
    {
        char *entry = g_strstrip (*line);
        gboolean exclude = FALSE;
        char *colon;

        /* Comments, and directives such as /execarg_default:…, which say
         * how to start a terminal, not which one. */
        if (*entry == '\0' || *entry == '#' || *entry == '/')
        {
            continue;
        }

        if (*entry == '-' || *entry == '+')
        {
            exclude = (*entry == '-');
            entry++;
        }

        /* org.gnome.Ptyxis.desktop:new-window names an action of the entry. */
        colon = strchr (entry, ':');
        if (colon != NULL)
        {
            *colon = '\0';
        }

        if (exclude)
        {
            g_hash_table_add (excluded, g_strdup (entry));
        }
        else if (!g_ptr_array_find_with_equal_func (entries, entry, g_str_equal, NULL))
        {
            g_ptr_array_add (entries, g_strdup (entry));
        }
    }
}

/**
 * peregrine_terminal_read_preferred:
 * @config_dirs: config folders, most important first
 * @data_dirs: xdg-terminal-exec folders under the data folders, most
 *   important first
 * @desktops: lower-case names from XDG_CURRENT_DESKTOP
 *
 * Reads xdg-terminal-exec's lists the way it does: in each folder,
 * `<desktop>-xdg-terminals.list` for every desktop, then
 * `xdg-terminals.list`; an entry starting with `-` is left out everywhere.
 *
 * Returns: (transfer full): desktop ids of terminals, the default first
 */
GStrv
peregrine_terminal_read_preferred (const char * const *config_dirs,
                                   const char * const *data_dirs,
                                   const char * const *desktops)
{
    g_autoptr (GPtrArray) entries = g_ptr_array_new_with_free_func (g_free);
    g_autoptr (GHashTable) excluded = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    g_autoptr (GStrvBuilder) result = g_strv_builder_new ();
    const char * const *dir_lists[] = { config_dirs, data_dirs };

    for (gsize i = 0; i < G_N_ELEMENTS (dir_lists); i++)
    {
        for (const char * const *dir = dir_lists[i]; dir != NULL && *dir != NULL; dir++)
        {
            g_autofree char *common = g_build_filename (*dir, "xdg-terminals.list", NULL);

            for (const char * const *desktop = desktops; desktop != NULL && *desktop != NULL; desktop++)
            {
                g_autofree char *name = g_strconcat (*desktop, "-xdg-terminals.list", NULL);
                g_autofree char *path = g_build_filename (*dir, name, NULL);

                add_list_entries (path, entries, excluded);
            }

            add_list_entries (common, entries, excluded);
        }
    }

    for (guint i = 0; i < entries->len; i++)
    {
        if (!g_hash_table_contains (excluded, entries->pdata[i]))
        {
            g_strv_builder_add (result, entries->pdata[i]);
        }
    }

    return g_strv_builder_end (result);
}

static GStrv
read_preferred_for_session (gboolean sandboxed)
{
    g_autoptr (GStrvBuilder) config_dirs = g_strv_builder_new ();
    g_autoptr (GStrvBuilder) data_dirs = g_strv_builder_new ();
    g_auto (GStrv) config = NULL;
    g_auto (GStrv) data = NULL;
    g_auto (GStrv) desktops = NULL;
    const char *current_desktop = g_getenv ("XDG_CURRENT_DESKTOP");

    if (sandboxed)
    {
        /* The host's lists: the flatpak's own XDG folders are elsewhere, and
         * --filesystem=host shows the host's /etc and /usr under /run/host. */
        g_strv_builder_take (config_dirs, g_build_filename (g_get_home_dir (), ".config", NULL));
        g_strv_builder_add (config_dirs, "/run/host/etc/xdg");
        g_strv_builder_take (data_dirs, g_build_filename (g_get_home_dir (), ".local", "share",
                                                          "xdg-terminal-exec", NULL));
        g_strv_builder_add (data_dirs, "/run/host/usr/local/share/xdg-terminal-exec");
        g_strv_builder_add (data_dirs, "/run/host/usr/share/xdg-terminal-exec");
    }
    else
    {
        g_strv_builder_add (config_dirs, g_get_user_config_dir ());
        g_strv_builder_addv (config_dirs, (const char **) g_get_system_config_dirs ());
        g_strv_builder_take (data_dirs, g_build_filename (g_get_user_data_dir (),
                                                          "xdg-terminal-exec", NULL));
        for (const char * const *dir = g_get_system_data_dirs (); *dir != NULL; dir++)
        {
            g_strv_builder_take (data_dirs, g_build_filename (*dir, "xdg-terminal-exec", NULL));
        }
    }

    config = g_strv_builder_end (config_dirs);
    data = g_strv_builder_end (data_dirs);

    if (current_desktop != NULL)
    {
        g_autofree char *lower = g_ascii_strdown (current_desktop, -1);

        desktops = g_strsplit (lower, ":", -1);
    }

    return peregrine_terminal_read_preferred ((const char * const *) config,
                                              (const char * const *) data,
                                              (const char * const *) desktops);
}

/**
 * peregrine_terminal_pick_bus_name:
 * @preferred: desktop ids, the default terminal first
 * @reachable: bus names that can be called now or started
 *
 * Returns: (nullable): the bus name of the first preferred D-Bus terminal
 *   that can be reached, else of any one that can, else %NULL
 */
const char *
peregrine_terminal_pick_bus_name (const char * const *preferred,
                                  GHashTable         *reachable)
{
    for (const char * const *id = preferred; id != NULL && *id != NULL; id++)
    {
        for (gsize i = 0; i < G_N_ELEMENTS (dbus_terminals); i++)
        {
            if (g_str_equal (*id, dbus_terminals[i].desktop_id) &&
                g_hash_table_contains (reachable, dbus_terminals[i].bus_name))
            {
                return dbus_terminals[i].bus_name;
            }
        }
    }

    for (gsize i = 0; i < G_N_ELEMENTS (dbus_terminals); i++)
    {
        if (g_hash_table_contains (reachable, dbus_terminals[i].bus_name))
        {
            return dbus_terminals[i].bus_name;
        }
    }

    return NULL;
}

void
peregrine_terminal_set_sandboxed_for_testing (gboolean sandboxed)
{
    sandboxed_for_testing = sandboxed;
}

/**
 * peregrine_terminal_init:
 *
 * Finds out how a terminal can be started, and keeps watching the bus for
 * D-Bus terminals that come and go. Called from peregrine_init().
 */
void
peregrine_terminal_init (void)
{
    g_autoptr (GError) error = NULL;

    if (state.initialized)
    {
        return;
    }

    state.initialized = TRUE;
    state.sandboxed = (sandboxed_for_testing >= 0 ?
                       sandboxed_for_testing :
                       nautilus_application_is_sandboxed ());
    state.activatable = g_hash_table_new (g_str_hash, g_str_equal);
    state.owned = g_hash_table_new (g_str_hash, g_str_equal);
    state.reachable = g_hash_table_new (g_str_hash, g_str_equal);

    if (!state.sandboxed)
    {
        state.spawn_program = g_find_program_in_path ("xdg-terminal-exec");
    }

    if (state.spawn_program != NULL)
    {
        /* It finds the default terminal itself. */
        return;
    }

    state.preferred = read_preferred_for_session (state.sandboxed);

    state.bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, &error);
    if (state.bus == NULL)
    {
        g_warning ("No session bus, so no terminal: %s", error->message);
        return;
    }

    g_dbus_connection_signal_subscribe (state.bus,
                                        "org.freedesktop.DBus", "org.freedesktop.DBus",
                                        "ActivatableServicesChanged", "/org/freedesktop/DBus",
                                        NULL, G_DBUS_SIGNAL_FLAGS_NONE,
                                        on_activatable_changed, NULL, NULL);

    for (gsize i = 0; i < G_N_ELEMENTS (dbus_terminals); i++)
    {
        g_dbus_connection_signal_subscribe (state.bus,
                                            "org.freedesktop.DBus", "org.freedesktop.DBus",
                                            "NameOwnerChanged", "/org/freedesktop/DBus",
                                            dbus_terminals[i].bus_name,
                                            G_DBUS_SIGNAL_FLAGS_NONE,
                                            on_name_owner_changed,
                                            (gpointer) dbus_terminals[i].bus_name, NULL);
    }

    list_names ("ListActivatableNames", state.activatable);
    list_names ("ListNames", state.owned);
}

gboolean
peregrine_terminal_has_dbus_terminal (void)
{
    return (state.initialized &&
            peregrine_terminal_pick_bus_name ((const char * const *) state.preferred,
                                              state.reachable) != NULL);
}

static char *
get_local_path (NautilusFile *folder)
{
    g_autoptr (GFile) location = nautilus_file_get_location (folder);

    return g_file_get_path (location);
}

/**
 * peregrine_terminal_can_open:
 * @folder: a folder
 *
 * Returns: whether a terminal can be started in @folder: there is one to
 *   start, and @folder has a local path (Trash, Recent or search results
 *   have none)
 */
gboolean
peregrine_terminal_can_open (NautilusFile *folder)
{
    g_autofree char *path = NULL;

    if (folder == NULL)
    {
        return FALSE;
    }

    if (state.spawn_program == NULL && !peregrine_terminal_has_dbus_terminal ())
    {
        return FALSE;
    }

    path = get_local_path (folder);

    return path != NULL;
}

static void
show_error (GtkWindow  *parent,
            const char *details)
{
    g_warning ("Could not open a terminal: %s", details);

    if (parent != NULL)
    {
        nautilus_show_ok_dialog (P_ ("Could not open a terminal"), details, GTK_WIDGET (parent));
    }
}

static char *
get_activation_token (GtkWindow *parent)
{
    g_autoptr (GdkAppLaunchContext) context = NULL;
    g_autoptr (GKeyFile) entry = NULL;
    g_autoptr (GDesktopAppInfo) info = NULL;

    if (parent == NULL)
    {
        return NULL;
    }

    /* Lets the terminal's window take the focus. GDK reads the desktop
     * entry of what starts, which the terminal's own may not be visible
     * from here (the flatpak); a plain one will do. */
    entry = g_key_file_new ();
    g_key_file_set_string (entry, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_TYPE,
                           G_KEY_FILE_DESKTOP_TYPE_APPLICATION);
    g_key_file_set_string (entry, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, "Terminal");
    g_key_file_set_string (entry, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, "true");
    g_key_file_set_boolean (entry, G_KEY_FILE_DESKTOP_GROUP,
                            G_KEY_FILE_DESKTOP_KEY_STARTUP_NOTIFY, TRUE);
    info = g_desktop_app_info_new_from_keyfile (entry);
    if (info == NULL)
    {
        return NULL;
    }

    context = gdk_display_get_app_launch_context (gtk_widget_get_display (GTK_WIDGET (parent)));

    return g_app_launch_context_get_startup_notify_id (G_APP_LAUNCH_CONTEXT (context),
                                                       G_APP_INFO (info), NULL);
}

static void
spawn_terminal (const char *path,
                const char *token,
                GtkWindow  *parent)
{
    g_autoptr (GSubprocessLauncher) launcher = g_subprocess_launcher_new (G_SUBPROCESS_FLAGS_NONE);
    g_autoptr (GSubprocess) process = NULL;
    g_autoptr (GError) error = NULL;
    g_autofree char *dir_arg = g_strconcat ("--dir=", path, NULL);

    g_subprocess_launcher_set_cwd (launcher, path);

    if (token != NULL)
    {
        g_subprocess_launcher_setenv (launcher, "XDG_ACTIVATION_TOKEN", token, TRUE);
        g_subprocess_launcher_setenv (launcher, "DESKTOP_STARTUP_ID", token, TRUE);
    }
    else
    {
        g_subprocess_launcher_unsetenv (launcher, "XDG_ACTIVATION_TOKEN");
        g_subprocess_launcher_unsetenv (launcher, "DESKTOP_STARTUP_ID");
    }

    process = g_subprocess_launcher_spawn (launcher, &error,
                                           state.spawn_program, dir_arg, NULL);
    if (process == NULL)
    {
        show_error (parent, error->message);
    }
}

static void
on_dbus_open_done (GObject      *source,
                   GAsyncResult *result,
                   gpointer      user_data)
{
    g_autoptr (GtkWindow) parent = user_data;
    g_autoptr (GError) error = NULL;
    g_autoptr (GVariant) reply = NULL;

    reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, &error);
    if (reply == NULL)
    {
        show_error (parent, error->message);
    }
}

static void
open_over_dbus (const char *bus_name,
                const char *path,
                const char *token,
                GtkWindow  *parent)
{
    /* GApplication's object path: dots become slashes, dashes underscores. */
    g_autofree char *object_path = g_strdelimit (g_strdelimit (g_strconcat ("/", bus_name, NULL),
                                                               ".", '/'),
                                                 "-", '_');
    g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
    const char *uris[] = { uri, NULL };
    GVariantBuilder platform_data;

    g_variant_builder_init (&platform_data, G_VARIANT_TYPE_VARDICT);
    if (token != NULL)
    {
        g_variant_builder_add (&platform_data, "{sv}", "activation-token", g_variant_new_string (token));
        g_variant_builder_add (&platform_data, "{sv}", "desktop-startup-id", g_variant_new_string (token));
    }

    g_dbus_connection_call (state.bus, bus_name, object_path,
                            "org.freedesktop.Application", "Open",
                            g_variant_new ("(^asa{sv})", uris, &platform_data),
                            NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                            on_dbus_open_done,
                            parent != NULL ? g_object_ref (parent) : NULL);
}

/**
 * peregrine_terminal_open:
 * @folder: a folder for which peregrine_terminal_can_open() is %TRUE
 * @parent: (nullable): the window to show an error over
 *
 * Opens a new terminal window in @folder.
 */
void
peregrine_terminal_open (NautilusFile *folder,
                         GtkWindow    *parent)
{
    g_autofree char *path = get_local_path (folder);
    g_autofree char *token = NULL;
    const char *bus_name;

    if (path == NULL)
    {
        show_error (parent, P_ ("The folder is not on this computer."));
        return;
    }

    token = get_activation_token (parent);

    if (state.spawn_program != NULL)
    {
        spawn_terminal (path, token, parent);
        return;
    }

    bus_name = peregrine_terminal_pick_bus_name ((const char * const *) state.preferred,
                                                 state.reachable);
    if (bus_name == NULL)
    {
        show_error (parent, P_ ("No terminal was found."));
        return;
    }

    open_over_dbus (bus_name, path, token, parent);
}

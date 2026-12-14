/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Typing a name selects the file.
 *
 * Upstream hands every key typed in the window to the search entry: the
 * slot makes the window the entry's input interceptor, and the first
 * letter opens the search. Here the window is the interceptor only while
 * the `type-to-search` key asks for upstream's way. Otherwise a key
 * controller on the files view, in the capture phase and ahead of the
 * view's Space for the preview window, gathers the letters typed within a
 * second of each other and selects the first file, from the top of the
 * view, whose name starts with them. Case and accents do not count. Space
 * is a letter too while a name is being typed; after a pause it opens the
 * preview again. When no name matches, the selection stays as it is.
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-type-select.h"

#include "peregrine-preferences.h"
#include "nautilus-file.h"
#include "nautilus-files-view.h"
#include "nautilus-list-base.h"
#include "nautilus-list-base-private.h"
#include "nautilus-view-item.h"
#include "nautilus-view-model.h"

#define TYPE_SELECT_KEY "peregrine-type-select"
#define INTERCEPTOR_KEY "peregrine-type-select-interceptor"

/* A pause longer than this starts a new name. */
static guint timeout_ms = 1000;

typedef struct
{
    GString *typed;
    gint64 last_key;
} TypeSelect;

static void
type_select_free (gpointer data)
{
    TypeSelect *self = data;

    g_string_free (self->typed, TRUE);
    g_free (self);
}

static gboolean
type_to_search (void)
{
    return g_settings_get_boolean (peregrine_preferences_get (),
                                   PEREGRINE_PREFERENCES_TYPE_TO_SEARCH);
}

/* The text with its accents taken off and its case folded. */
static char *
fold (const char *text)
{
    g_autofree char *decomposed = g_utf8_normalize (text, -1, G_NORMALIZE_NFD);
    g_autoptr (GString) bare = g_string_new (NULL);

    if (decomposed == NULL)
    {
        return g_utf8_casefold (text, -1);
    }

    for (const char *p = decomposed; *p != '\0'; p = g_utf8_next_char (p))
    {
        gunichar c = g_utf8_get_char (p);

        if (!g_unichar_ismark (c))
        {
            g_string_append_unichar (bare, c);
        }
    }

    return g_utf8_casefold (bare->str, -1);
}

/**
 * peregrine_type_select_matches:
 * @name: a file's name as shown
 * @typed: what was typed
 *
 * Returns: whether @name starts with @typed, case and accents aside.
 */
gboolean
peregrine_type_select_matches (const char *name,
                               const char *typed)
{
    g_autofree char *folded_name = NULL;
    g_autofree char *folded_typed = NULL;

    g_return_val_if_fail (name != NULL, FALSE);
    g_return_val_if_fail (typed != NULL, FALSE);

    if (*typed == '\0')
    {
        return FALSE;
    }

    folded_name = fold (name);
    folded_typed = fold (typed);

    return g_str_has_prefix (folded_name, folded_typed);
}

/* Selects the first row from the top whose name starts with @typed. */
static void
select_first_match (NautilusListBase *list_base,
                    const char       *typed)
{
    GListModel *model = G_LIST_MODEL (nautilus_list_base_get_model (list_base));
    guint n_items = g_list_model_get_n_items (model);

    for (guint i = 0; i < n_items; i++)
    {
        g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, i);
        g_autoptr (NautilusViewItem) item = NULL;
        NautilusFile *file;

        if (row == NULL)
        {
            continue;
        }
        item = gtk_tree_list_row_get_item (row);
        if (item == NULL)
        {
            continue;
        }
        file = nautilus_view_item_get_file (item);
        if (peregrine_type_select_matches (nautilus_file_get_display_name (file), typed))
        {
            nautilus_list_base_set_cursor (list_base, i, TRUE, TRUE);
            return;
        }
    }
}

static gboolean
on_key_pressed (GtkEventControllerKey *controller,
                guint                  keyval,
                guint                  keycode,
                GdkModifierType        state,
                gpointer               user_data)
{
    TypeSelect *self = user_data;
    GtkWidget *view = gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (controller));
    GtkRoot *root = gtk_widget_get_root (view);
    GtkWidget *focus = root != NULL ? gtk_root_get_focus (root) : NULL;
    NautilusListBase *list_base;
    gunichar c;
    gint64 now;
    gboolean typing;

    if (type_to_search ())
    {
        return GDK_EVENT_PROPAGATE;
    }

    /* The rename field and other entries take their own keys. */
    if (focus != NULL && GTK_IS_EDITABLE (focus))
    {
        return GDK_EVENT_PROPAGATE;
    }

    if ((state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK |
                  GDK_META_MASK | GDK_HYPER_MASK)) != 0)
    {
        return GDK_EVENT_PROPAGATE;
    }

    c = gdk_keyval_to_unicode (keyval);
    if (c == 0 || !g_unichar_isprint (c))
    {
        /* Arrows, Escape and the like end the name. */
        g_string_truncate (self->typed, 0);
        return GDK_EVENT_PROPAGATE;
    }

    now = g_get_monotonic_time ();
    typing = self->typed->len > 0 &&
             now - self->last_key <= (gint64) timeout_ms * 1000;
    if (!typing)
    {
        g_string_truncate (self->typed, 0);
        if (g_unichar_isspace (c))
        {
            /* Space opens the preview window. */
            return GDK_EVENT_PROPAGATE;
        }
    }

    list_base = nautilus_files_view_get_private_list_base (NAUTILUS_FILES_VIEW (view));
    if (list_base == NULL)
    {
        return GDK_EVENT_PROPAGATE;
    }

    g_string_append_unichar (self->typed, c);
    self->last_key = now;
    select_first_match (list_base, self->typed->str);

    return GDK_EVENT_STOP;
}

/**
 * peregrine_type_select_attach:
 * @files_view: a #NautilusFilesView
 *
 * Lets typing a name select the file in @files_view. Call it after the
 * view adds its Space shortcut: GTK runs a widget's controllers from the
 * last added, so this one sees the keys first.
 */
void
peregrine_type_select_attach (GtkWidget *files_view)
{
    TypeSelect *self;
    GtkEventController *controller;

    g_return_if_fail (NAUTILUS_IS_FILES_VIEW (files_view));

    self = g_new0 (TypeSelect, 1);
    self->typed = g_string_new (NULL);
    g_object_set_data_full (G_OBJECT (files_view), TYPE_SELECT_KEY, self, type_select_free);

    controller = gtk_event_controller_key_new ();
    gtk_event_controller_set_name (controller, TYPE_SELECT_KEY);
    gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
    g_signal_connect (controller, "key-pressed", G_CALLBACK (on_key_pressed), self);
    gtk_widget_add_controller (files_view, controller);
}

typedef struct
{
    GWeakRef window;
    gulong changed_id;
} Interceptor;

static void
interceptor_free (gpointer data)
{
    Interceptor *self = data;

    g_clear_signal_handler (&self->changed_id, peregrine_preferences_get ());
    g_weak_ref_clear (&self->window);
    g_free (self);
}

static void
apply_interceptor (NautilusQueryEditor *editor)
{
    Interceptor *self = g_object_get_data (G_OBJECT (editor), INTERCEPTOR_KEY);
    g_autoptr (GtkWidget) window = g_weak_ref_get (&self->window);

    nautilus_query_editor_set_input_interceptor (editor,
                                                 type_to_search () ? window : NULL);
}

static void
on_type_to_search_changed (GSettings           *settings,
                           const char          *key,
                           NautilusQueryEditor *editor)
{
    apply_interceptor (editor);
}

/**
 * peregrine_type_select_set_interceptor:
 * @editor: the slot's query editor
 * @window: (nullable): the window whose typing may start a search
 *
 * Stands for nautilus_query_editor_set_input_interceptor() in the slot:
 * @window becomes the interceptor only while `type-to-search` is set, and
 * follows the key when it changes.
 */
void
peregrine_type_select_set_interceptor (NautilusQueryEditor *editor,
                                       GtkWidget           *window)
{
    Interceptor *self;

    g_return_if_fail (NAUTILUS_IS_QUERY_EDITOR (editor));

    self = g_object_get_data (G_OBJECT (editor), INTERCEPTOR_KEY);
    if (self == NULL)
    {
        self = g_new0 (Interceptor, 1);
        g_weak_ref_init (&self->window, NULL);
        self->changed_id = g_signal_connect (peregrine_preferences_get (),
                                             "changed::" PEREGRINE_PREFERENCES_TYPE_TO_SEARCH,
                                             G_CALLBACK (on_type_to_search_changed), editor);
        g_object_set_data_full (G_OBJECT (editor), INTERCEPTOR_KEY, self, interceptor_free);
    }

    g_weak_ref_set (&self->window, window);
    apply_interceptor (editor);
}

void
peregrine_type_select_set_timeout_for_test (guint timeout)
{
    timeout_ms = timeout;
}

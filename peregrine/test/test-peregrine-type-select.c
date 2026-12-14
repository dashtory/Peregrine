/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Typing a name selects the file. The letters typed within a second of
 * each other select the first file from the top of the view whose name
 * starts with them; nothing changes when none does. Space is a letter while
 * a name is typed, and opens the preview window after a pause. Upstream
 * sent every key to the search entry instead: there is no such key
 * controller on its view, and the window stays the entry's input
 * interceptor.
 */

#include <config.h>

#include <test-utilities.h>

#include <glib/gstdio.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-list-base-private.h>
#include <nautilus-name-cell.h>
#include <nautilus-query-editor.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-inline-rename.h"
#include "peregrine/peregrine-preferences.h"
#include "peregrine/peregrine-type-select.h"

#define CONTROLLER_NAME "peregrine-type-select"

static GtkWidget *
find_widget (GtkWidget *widget,
             GType      type)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_widget (child, type);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static char *
path_of (const char *name)
{
    return g_build_filename (test_get_tmp_dir (), name, NULL);
}

static void
make_file (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_true (g_file_set_contents (path, name, -1, NULL));
}

static void
make_folder (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_cmpint (g_mkdir (path, 0755), ==, 0);
}

static gboolean
count_frame (GtkWidget     *widget,
             GdkFrameClock *clock,
             gpointer       user_data)
{
    (*(guint *) user_data)++;

    return G_SOURCE_CONTINUE;
}

static void
wait_for_frames (GtkWidget *widget)
{
    guint frames = 0;
    guint id = gtk_widget_add_tick_callback (widget, count_frame, &frames, NULL);

    ITER_CONTEXT_WHILE (frames < 3);
    gtk_widget_remove_tick_callback (widget, id);
}

static void
wait_ms (guint ms)
{
    gint64 end = g_get_monotonic_time () + ms * 1000;

    while (g_get_monotonic_time () < end)
    {
        g_main_context_iteration (NULL, FALSE);
        g_usleep (5000);
    }
}

typedef struct
{
    GtkWindow *window;
    NautilusWindowSlot *slot;
    NautilusFilesView *view;
    NautilusListBase *list_base;
} Fixture;

/* The files of @names (a name ending in "/" is a folder), shown in the
 * list. */
static void
fixture_open (Fixture     *f,
              const char **names)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());

    for (guint i = 0; names[i] != NULL; i++)
    {
        if (g_str_has_suffix (names[i], "/"))
        {
            make_folder (names[i]);
        }
        else
        {
            make_file (names[i]);
        }
    }

    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    f->window = GTK_WINDOW (gtk_window_new ());
    f->slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    gtk_window_set_default_size (f->window, 700, 400);
    gtk_window_set_child (f->window, GTK_WIDGET (f->slot));
    gtk_window_present (f->window);

    nautilus_window_slot_open_location_full (f->slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (f->slot) == NULL);
    f->view = nautilus_window_slot_get_current_view (f->slot);
    if (nautilus_files_view_get_view_id (f->view) != NAUTILUS_VIEW_LIST_ID)
    {
        nautilus_files_view_change (f->view, NAUTILUS_VIEW_LIST_ID);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (f->view));
    ITER_CONTEXT_WHILE ((f->list_base = NAUTILUS_LIST_BASE (find_widget (GTK_WIDGET (f->slot),
                                                                         NAUTILUS_TYPE_LIST_BASE))) == NULL);
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (f->list_base), NAUTILUS_TYPE_NAME_CELL) == NULL);
    wait_for_frames (GTK_WIDGET (f->list_base));
}

static void
fixture_close (Fixture *f)
{
    peregrine_inline_rename_cancel (f->list_base);
    gtk_window_destroy (f->window);
    g_object_unref (f->slot);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
    peregrine_type_select_set_timeout_for_test (1000);
    g_settings_reset (peregrine_preferences_get (), PEREGRINE_PREFERENCES_TYPE_TO_SEARCH);
}

static NautilusFile *
get_file (const char *name)
{
    g_autofree char *path = path_of (name);
    g_autoptr (GFile) location = g_file_new_for_path (path);

    return nautilus_file_get (location);
}

static void
select_file (Fixture    *f,
             const char *name)
{
    g_autolist (NautilusFile) selection = g_list_append (NULL, get_file (name));

    nautilus_files_view_set_selection (f->view, selection, NAUTILUS_SELECTION_SOURCE_MANUAL);
}

static gboolean
is_only_selected (Fixture    *f,
                  const char *name)
{
    g_autolist (NautilusFile) selected = nautilus_files_view_get_selection (f->view);
    g_autoptr (NautilusFile) file = get_file (name);

    return selected != NULL && selected->next == NULL && selected->data == file;
}

/* The view's type-select controller. Upstream's view has none. */
static GtkEventController *
get_controller (Fixture *f)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (GTK_WIDGET (f->view));

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

        if (g_strcmp0 (gtk_event_controller_get_name (controller), CONTROLLER_NAME) == 0)
        {
            return controller;
        }
    }

    return NULL;
}

/* A key as the view gets it on its way down to the list. GTK cannot be
 * sent key events in a test. */
static gboolean
press_key (Fixture         *f,
           guint            keyval,
           GdkModifierType  state)
{
    GtkEventController *controller = get_controller (f);
    gboolean handled = FALSE;

    g_assert_nonnull (controller);
    g_signal_emit_by_name (controller, "key-pressed", keyval, 0, state, &handled);

    return handled;
}

static void
type (Fixture    *f,
      const char *text)
{
    for (const char *p = text; *p != '\0'; p = g_utf8_next_char (p))
    {
        g_assert_true (press_key (f, gdk_unicode_to_keyval (g_utf8_get_char (p)), 0));
    }
}

static const char *letters[] = { "Alpha.txt", "beta.txt", "Bravo.txt", "gamma.txt", NULL };

/* "b" selects beta.txt, the first from the top; "br" goes on to
 * Bravo.txt; "BE" is beta.txt again, case aside. */
static void
test_first_match (void)
{
    Fixture f = { 0 };

    fixture_open (&f, letters);
    peregrine_type_select_set_timeout_for_test (500);

    type (&f, "b");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "beta.txt"));
    type (&f, "r");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "Bravo.txt"));

    wait_ms (600);
    type (&f, "BE");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "beta.txt"));
    g_assert_false (nautilus_window_slot_get_search_visible (f.slot));

    fixture_close (&f);
}

/* A pause starts a new name: "b", a pause, "g" is gamma.txt. */
static void
test_pause (void)
{
    Fixture f = { 0 };

    fixture_open (&f, letters);
    peregrine_type_select_set_timeout_for_test (100);

    type (&f, "b");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "beta.txt"));
    wait_ms (200);
    type (&f, "g");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "gamma.txt"));

    fixture_close (&f);
}

/* With no name to match the selection stays, and the key is still taken. */
static void
test_no_match (void)
{
    Fixture f = { 0 };

    fixture_open (&f, letters);
    select_file (&f, "beta.txt");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "beta.txt"));

    type (&f, "z");
    wait_ms (50);
    g_assert_true (is_only_selected (&f, "beta.txt"));
    /* The name goes on: "zg" matches nothing either, gamma.txt is not
     * selected. */
    type (&f, "g");
    wait_ms (50);
    g_assert_true (is_only_selected (&f, "beta.txt"));

    fixture_close (&f);
}

/* Accents do not count: "e" selects Élan.txt. */
static void
test_accents (void)
{
    Fixture f = { 0 };

    fixture_open (&f, (const char *[]) { "Alpha.txt", "Élan.txt", "zeta.txt", NULL });

    type (&f, "e");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "Élan.txt"));

    fixture_close (&f);
}

/* Space within a name is a letter; after a pause it is left to Quick
 * Look. */
static void
test_space (void)
{
    Fixture f = { 0 };

    fixture_open (&f, (const char *[]) { "my file.txt", "my notes.txt", "myth.txt", NULL });

    type (&f, "my n");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "my notes.txt"));

    peregrine_type_select_set_timeout_for_test (0);
    wait_ms (5);
    g_assert_false (press_key (&f, GDK_KEY_space, 0));
    g_assert_true (is_only_selected (&f, "my notes.txt"));

    fixture_close (&f);
}

/* In the tree, an open folder's files count: the first match from the top
 * is inside zeta, above apricot2.txt. */
static void
test_tree (void)
{
    Fixture f = { 0 };
    GtkWidget *column_view;
    GListModel *model;
    g_autoptr (GtkTreeListRow) row = NULL;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    make_folder ("zeta");
    make_file ("zeta/apricot.txt");
    fixture_open (&f, (const char *[]) { "apricot2.txt", NULL });

    column_view = find_widget (GTK_WIDGET (f.list_base), GTK_TYPE_COLUMN_VIEW);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 2);
    /* Folders first: zeta is the first row. */
    row = g_list_model_get_item (model, 0);
    gtk_tree_list_row_set_expanded (row, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 3);

    type (&f, "a");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "zeta/apricot.txt"));
    type (&f, "pricot2");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "apricot2.txt"));

    fixture_close (&f);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
}

/* Keys with Ctrl or Alt, and keys that are not letters, are left to the
 * view's shortcuts. */
static void
test_other_keys (void)
{
    Fixture f = { 0 };

    fixture_open (&f, letters);
    select_file (&f, "gamma.txt");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "gamma.txt"));

    g_assert_false (press_key (&f, GDK_KEY_b, GDK_CONTROL_MASK));
    g_assert_false (press_key (&f, GDK_KEY_b, GDK_ALT_MASK));
    g_assert_false (press_key (&f, GDK_KEY_Down, 0));
    g_assert_false (press_key (&f, GDK_KEY_Return, 0));
    g_assert_false (press_key (&f, GDK_KEY_Escape, 0));
    wait_ms (50);
    g_assert_true (is_only_selected (&f, "gamma.txt"));

    fixture_close (&f);
}

/* The view's controller runs before its Space shortcut for the preview
 * window. GTK runs a widget's controllers from the last added to the first,
 * and lists them in that order. */
static void
test_ahead_of_space (void)
{
    Fixture f = { 0 };
    g_autoptr (GListModel) controllers = NULL;
    int type_select = -1;
    int space = -1;

    fixture_open (&f, letters);
    controllers = gtk_widget_observe_controllers (GTK_WIDGET (f.view));
    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

        if (g_strcmp0 (gtk_event_controller_get_name (controller), CONTROLLER_NAME) == 0)
        {
            type_select = i;
        }
        else if (GTK_IS_SHORTCUT_CONTROLLER (controller) &&
                 gtk_event_controller_get_propagation_phase (controller) == GTK_PHASE_CAPTURE)
        {
            space = i;
        }
    }

    g_assert_cmpint (type_select, >=, 0);
    g_assert_cmpint (space, >=, 0);
    g_assert_cmpint (type_select, <, space);

    fixture_close (&f);
}

/* While a name is edited in place, the keys are the field's. */
static void
test_not_while_renaming (void)
{
    Fixture f = { 0 };
    GtkWidget *field = NULL;
    GtkWidget *focus;
    GActionGroup *actions;

    fixture_open (&f, letters);
    select_file (&f, "gamma.txt");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "gamma.txt"));
    actions = nautilus_files_view_get_private_action_group (f.view);
    g_action_group_activate_action (actions, "rename", NULL);
    ITER_CONTEXT_WHILE ((field = peregrine_inline_rename_get_field (f.list_base)) == NULL ||
                        !gtk_widget_get_mapped (field));
    ITER_CONTEXT_WHILE ((focus = gtk_root_get_focus (GTK_ROOT (f.window))) == NULL ||
                        (focus != field && !gtk_widget_is_ancestor (focus, field)));

    g_assert_false (press_key (&f, GDK_KEY_b, 0));
    g_assert_true (is_only_selected (&f, "gamma.txt"));

    fixture_close (&f);
}

/* With `type-to-search` set, typing is upstream's again: the view leaves
 * the keys alone. */
static void
test_type_to_search (void)
{
    Fixture f = { 0 };

    fixture_open (&f, letters);
    select_file (&f, "gamma.txt");
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "gamma.txt"));
    g_settings_set_boolean (peregrine_preferences_get (), PEREGRINE_PREFERENCES_TYPE_TO_SEARCH, TRUE);

    g_assert_false (press_key (&f, GDK_KEY_b, 0));
    wait_ms (50);
    g_assert_true (is_only_selected (&f, "gamma.txt"));

    fixture_close (&f);
}

/* The window intercepts typing for the search entry only while
 * `type-to-search` is set, and follows the key. */
static void
test_interceptor (void)
{
    GSettings *settings = peregrine_preferences_get ();
    GtkWidget *window = gtk_window_new ();
    GtkWidget *editor = g_object_ref_sink (nautilus_query_editor_new ());
    GtkEditable *text = GTK_EDITABLE (find_widget (editor, GTK_TYPE_TEXT));

    g_assert_nonnull (text);

    peregrine_type_select_set_interceptor (NAUTILUS_QUERY_EDITOR (editor), window);
    g_assert_null (gtk_editable_get_input_interceptor (text));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_TYPE_TO_SEARCH, TRUE);
    g_assert_true (gtk_editable_get_input_interceptor (text) == window);

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_TYPE_TO_SEARCH, FALSE);
    g_assert_null (gtk_editable_get_input_interceptor (text));

    /* The slot let go of the window. */
    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_TYPE_TO_SEARCH, TRUE);
    peregrine_type_select_set_interceptor (NAUTILUS_QUERY_EDITOR (editor), NULL);
    g_assert_null (gtk_editable_get_input_interceptor (text));

    g_settings_reset (settings, PEREGRINE_PREFERENCES_TYPE_TO_SEARCH);
    g_object_unref (editor);
    gtk_window_destroy (GTK_WINDOW (window));
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;

    test_isolate_user_dirs ();
    gtk_test_init (&argc, &argv, NULL);

    if (nautilus_application_is_sandboxed ())
    {
        g_message ("view tests don't work inside a sandbox.");

        return 77;
    }

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    adw_init ();
    peregrine_init ();

    g_test_add_func ("/peregrine/type-select/first-match", test_first_match);
    g_test_add_func ("/peregrine/type-select/pause", test_pause);
    g_test_add_func ("/peregrine/type-select/no-match", test_no_match);
    g_test_add_func ("/peregrine/type-select/accents", test_accents);
    g_test_add_func ("/peregrine/type-select/space", test_space);
    g_test_add_func ("/peregrine/type-select/tree", test_tree);
    g_test_add_func ("/peregrine/type-select/other-keys", test_other_keys);
    g_test_add_func ("/peregrine/type-select/ahead-of-space", test_ahead_of_space);
    g_test_add_func ("/peregrine/type-select/not-while-renaming", test_not_while_renaming);
    g_test_add_func ("/peregrine/type-select/type-to-search", test_type_to_search);
    g_test_add_func ("/peregrine/type-select/interceptor", test_interceptor);

    return g_test_run ();
}

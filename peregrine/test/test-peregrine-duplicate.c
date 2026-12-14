/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Duplicate and Copy Path. Ctrl+D duplicates the selected files beside
 * themselves as "name copy.ext" and selects the copies; Ctrl+Alt+C copies
 * their paths as text, or the folder's path with nothing selected. Upstream
 * had neither: Ctrl+D bookmarked the folder, and copies were named
 * "name (Copy).ext".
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
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-inline-rename.h"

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
exists (const char *name)
{
    g_autofree char *path = path_of (name);

    return g_file_test (path, G_FILE_TEST_EXISTS);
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

/* A folder with alpha.txt, gamma.txt and the folder beta (b1.txt), shown
 * in the list. */
static void
fixture_open (Fixture *f)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());

    make_file ("alpha.txt");
    make_file ("gamma.txt");
    make_folder ("beta");
    make_file ("beta/b1.txt");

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
}

static NautilusFile *
get_file (const char *name)
{
    g_autofree char *path = path_of (name);
    g_autoptr (GFile) location = g_file_new_for_path (path);

    return nautilus_file_get (location);
}

static void
select_files (Fixture     *f,
              const char **names)
{
    g_autolist (NautilusFile) selection = NULL;
    g_autolist (NautilusFile) selected = NULL;

    for (guint i = 0; names != NULL && names[i] != NULL; i++)
    {
        selection = g_list_append (selection, get_file (names[i]));
    }

    nautilus_files_view_set_selection (f->view, selection, NAUTILUS_SELECTION_SOURCE_MANUAL);
    selected = nautilus_files_view_get_selection (f->view);
    g_assert_cmpuint (g_list_length (selected), ==, g_list_length (selection));
}

static gboolean
is_only_selected (Fixture    *f,
                  const char *name)
{
    g_autolist (NautilusFile) selected = nautilus_files_view_get_selection (f->view);
    g_autoptr (NautilusFile) file = get_file (name);

    return selected != NULL && selected->next == NULL && selected->data == file;
}

static void
activate (Fixture    *f,
          const char *action)
{
    GActionGroup *actions = nautilus_files_view_get_private_action_group (f->view);

    g_assert_true (g_action_group_get_action_enabled (actions, action));
    g_action_group_activate_action (actions, action, NULL);
}

static gboolean
trigger_is (GtkShortcutTrigger *trigger,
            guint               keyval,
            GdkModifierType     modifiers)
{
    if (GTK_IS_ALTERNATIVE_TRIGGER (trigger))
    {
        return trigger_is (gtk_alternative_trigger_get_first (GTK_ALTERNATIVE_TRIGGER (trigger)), keyval, modifiers) ||
               trigger_is (gtk_alternative_trigger_get_second (GTK_ALTERNATIVE_TRIGGER (trigger)), keyval, modifiers);
    }

    return GTK_IS_KEYVAL_TRIGGER (trigger) &&
           gtk_keyval_trigger_get_keyval (GTK_KEYVAL_TRIGGER (trigger)) == keyval &&
           gtk_keyval_trigger_get_modifiers (GTK_KEYVAL_TRIGGER (trigger)) == modifiers;
}

/* Every shortcut for the key from the list up to the window, with the
 * widget that holds it. GTK cannot be sent key events in a test. */
static GPtrArray *
shortcuts_for (Fixture         *f,
               guint            keyval,
               GdkModifierType  modifiers,
               GPtrArray       *holders)
{
    GPtrArray *found = g_ptr_array_new_with_free_func (g_object_unref);

    for (GtkWidget *widget = GTK_WIDGET (f->list_base);
         widget != NULL;
         widget = gtk_widget_get_parent (widget))
    {
        g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

        for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
        {
            g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

            if (!GTK_IS_SHORTCUT_CONTROLLER (controller))
            {
                continue;
            }

            for (guint j = 0; j < g_list_model_get_n_items (G_LIST_MODEL (controller)); j++)
            {
                g_autoptr (GtkShortcut) shortcut = g_list_model_get_item (G_LIST_MODEL (controller), j);

                if (trigger_is (gtk_shortcut_get_trigger (shortcut), keyval, modifiers))
                {
                    g_ptr_array_add (found, g_object_ref (shortcut));
                    g_ptr_array_add (holders, widget);
                }
            }
        }
    }

    return found;
}

/* Presses the key the way the window would: its one shortcut, on the
 * widget that holds it. */
static void
press (Fixture         *f,
       guint            keyval,
       GdkModifierType  modifiers)
{
    g_autoptr (GPtrArray) holders = g_ptr_array_new ();
    g_autoptr (GPtrArray) found = shortcuts_for (f, keyval, modifiers, holders);
    GtkShortcut *shortcut;

    g_assert_cmpuint (found->len, ==, 1);
    shortcut = g_ptr_array_index (found, 0);
    g_assert_true (gtk_shortcut_action_activate (gtk_shortcut_get_action (shortcut), 0,
                                                 g_ptr_array_index (holders, 0), NULL));
}

/* Ctrl+D makes "alpha copy.txt" beside alpha.txt and selects it; again on
 * the original, "alpha copy 2.txt". */
static void
test_duplicate (void)
{
    Fixture f = { 0 };
    g_autofree char *copy_path = path_of ("alpha copy.txt");
    g_autofree char *contents = NULL;

    fixture_open (&f);
    select_files (&f, (const char *[]) { "alpha.txt", NULL });
    press (&f, GDK_KEY_d, GDK_CONTROL_MASK);

    ITER_CONTEXT_WHILE (!exists ("alpha copy.txt"));
    /* Selected once the copy is done. */
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "alpha copy.txt"));
    g_assert_true (g_file_get_contents (copy_path, &contents, NULL, NULL));
    g_assert_cmpstr (contents, ==, "alpha.txt");
    g_assert_true (exists ("alpha.txt"));

    select_files (&f, (const char *[]) { "alpha.txt", NULL });
    press (&f, GDK_KEY_d, GDK_CONTROL_MASK);
    ITER_CONTEXT_WHILE (!exists ("alpha copy 2.txt"));
    ITER_CONTEXT_WHILE (!is_only_selected (&f, "alpha copy 2.txt"));

    fixture_close (&f);
}

/* A copy of a copy is the next copy; folders are duplicated too. */
static void
test_duplicate_copy_and_folder (void)
{
    Fixture f = { 0 };

    make_file ("delta copy.txt");
    fixture_open (&f);
    select_files (&f, (const char *[]) { "delta copy.txt", "beta", NULL });
    activate (&f, "duplicate");

    ITER_CONTEXT_WHILE (!exists ("delta copy 2.txt") || !exists ("beta copy/b1.txt"));

    fixture_close (&f);
}

/* In the tree, items selected across levels are each duplicated in their
 * own folder. */
static void
test_duplicate_in_tree (void)
{
    Fixture f = { 0 };
    GtkWidget *column_view;
    GListModel *model;
    g_autoptr (GtkTreeListRow) row = NULL;

    g_settings_set_boolean (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE, TRUE);
    fixture_open (&f);

    column_view = find_widget (GTK_WIDGET (f.list_base), GTK_TYPE_COLUMN_VIEW);
    model = G_LIST_MODEL (gtk_column_view_get_model (GTK_COLUMN_VIEW (column_view)));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 3);
    /* Folders first: beta is the first row. */
    row = g_list_model_get_item (model, 0);
    gtk_tree_list_row_set_expanded (row, TRUE);
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) < 4);

    select_files (&f, (const char *[]) { "beta/b1.txt", "gamma.txt", NULL });
    activate (&f, "duplicate");

    ITER_CONTEXT_WHILE (!exists ("beta/b1 copy.txt") || !exists ("gamma copy.txt"));
    g_assert_false (exists ("b1 copy.txt"));
    g_assert_false (exists ("beta/gamma copy.txt"));

    fixture_close (&f);
    g_settings_reset (nautilus_list_view_preferences, NAUTILUS_PREFERENCES_LIST_VIEW_USE_TREE);
}

/* Copy and paste into the same folder names the copy as Duplicate does. */
static void
test_paste_in_place (void)
{
    Fixture f = { 0 };

    fixture_open (&f);
    select_files (&f, (const char *[]) { "gamma.txt", NULL });
    activate (&f, "copy");
    select_files (&f, NULL);
    activate (&f, "paste");

    ITER_CONTEXT_WHILE (!exists ("gamma copy.txt"));

    fixture_close (&f);
}

/* Ctrl+D is Duplicate alone: the bookmark action has no key now. */
static void
test_ctrl_d_is_duplicate_only (void)
{
    Fixture f = { 0 };
    g_autoptr (GPtrArray) holders = g_ptr_array_new ();
    g_autoptr (GPtrArray) found = NULL;
    GtkShortcutAction *action;

    fixture_open (&f);
    found = shortcuts_for (&f, GDK_KEY_d, GDK_CONTROL_MASK, holders);

    g_assert_cmpuint (found->len, ==, 1);
    action = gtk_shortcut_get_action (g_ptr_array_index (found, 0));
    g_assert_true (GTK_IS_NAMED_ACTION (action));
    g_assert_cmpstr (gtk_named_action_get_action_name (GTK_NAMED_ACTION (action)), ==, "view.duplicate");

    fixture_close (&f);
}

/* While a name is edited in place, Ctrl+D and Ctrl+Alt+C stay in the
 * field: no copy is made. */
static void
test_not_while_renaming (void)
{
    Fixture f = { 0 };
    GtkWidget *field = NULL;
    g_autoptr (GListModel) controllers = NULL;
    gboolean handled_d = FALSE;
    gboolean handled_c = FALSE;

    fixture_open (&f);
    select_files (&f, (const char *[]) { "alpha.txt", NULL });
    activate (&f, "rename");
    ITER_CONTEXT_WHILE ((field = peregrine_inline_rename_get_field (f.list_base)) == NULL ||
                        !gtk_widget_get_mapped (field));

    controllers = gtk_widget_observe_controllers (field);
    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (GTK_IS_EVENT_CONTROLLER_KEY (controller) &&
            gtk_event_controller_get_propagation_phase (GTK_EVENT_CONTROLLER (controller)) == GTK_PHASE_CAPTURE)
        {
            g_signal_emit_by_name (controller, "key-pressed", GDK_KEY_d, 0, GDK_CONTROL_MASK, &handled_d);
            g_signal_emit_by_name (controller, "key-pressed", GDK_KEY_c, 0,
                                   GDK_CONTROL_MASK | GDK_ALT_MASK, &handled_c);
        }
    }
    g_assert_true (handled_d);
    g_assert_true (handled_c);

    wait_ms (300);
    g_assert_false (exists ("alpha copy.txt"));
    g_assert_nonnull (peregrine_inline_rename_get_field (f.list_base));

    fixture_close (&f);
}

static void
on_text_read (GObject      *source,
              GAsyncResult *result,
              gpointer      user_data)
{
    char **text = user_data;

    *text = gdk_clipboard_read_text_finish (GDK_CLIPBOARD (source), result, NULL);
    g_assert_nonnull (*text);
}

static char *
clipboard_text (Fixture *f)
{
    GdkClipboard *clipboard = gtk_widget_get_clipboard (GTK_WIDGET (f->view));
    char *text = NULL;

    gdk_clipboard_read_text_async (clipboard, NULL, on_text_read, &text);
    ITER_CONTEXT_WHILE (text == NULL);

    return text;
}

/* Ctrl+Alt+C puts the paths on the clipboard, one per line, as text
 * only: no files to paste. */
static void
test_copy_pathnames (void)
{
    Fixture f = { 0 };
    g_autofree char *alpha = path_of ("alpha.txt");
    g_autofree char *gamma = path_of ("gamma.txt");
    g_autofree char *expected = g_strconcat (alpha, "\n", gamma, NULL);
    g_autofree char *text = NULL;
    GdkContentFormats *formats;

    fixture_open (&f);
    select_files (&f, (const char *[]) { "alpha.txt", "gamma.txt", NULL });
    press (&f, GDK_KEY_c, GDK_CONTROL_MASK | GDK_ALT_MASK);

    text = clipboard_text (&f);
    g_assert_cmpstr (text, ==, expected);
    formats = gdk_clipboard_get_formats (gtk_widget_get_clipboard (GTK_WIDGET (f.view)));
    g_assert_false (gdk_content_formats_contain_gtype (formats, GDK_TYPE_FILE_LIST));
    g_assert_false (gdk_content_formats_contain_mime_type (formats, "text/uri-list"));

    fixture_close (&f);
}

/* With nothing selected, the folder's own path. */
static void
test_copy_pathname_of_folder (void)
{
    Fixture f = { 0 };
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autofree char *expected = g_file_get_path (location);
    g_autofree char *text = NULL;

    fixture_open (&f);
    select_files (&f, NULL);
    activate (&f, "copy-pathname");

    text = clipboard_text (&f);
    g_assert_cmpstr (text, ==, expected);

    fixture_close (&f);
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

    g_test_add_func ("/peregrine/duplicate/ctrl-d", test_duplicate);
    g_test_add_func ("/peregrine/duplicate/copy-and-folder", test_duplicate_copy_and_folder);
    g_test_add_func ("/peregrine/duplicate/tree", test_duplicate_in_tree);
    g_test_add_func ("/peregrine/duplicate/paste-in-place", test_paste_in_place);
    g_test_add_func ("/peregrine/duplicate/ctrl-d-only", test_ctrl_d_is_duplicate_only);
    g_test_add_func ("/peregrine/duplicate/not-while-renaming", test_not_while_renaming);
    g_test_add_func ("/peregrine/duplicate/copy-pathnames", test_copy_pathnames);
    g_test_add_func ("/peregrine/duplicate/copy-pathname-of-folder", test_copy_pathname_of_folder);

    return g_test_run ();
}

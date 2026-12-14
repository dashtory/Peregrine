/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Tests of the conflict alert on screen: a real copy or move meets items of
 * the same name, and the alert is read and answered as a user would. What
 * the jobs do with each answer is tested in test-peregrine-conflict.c.
 */

#include <config.h>

#include <adwaita.h>
#include <glib/gstdio.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file-conflict-dialog.h>
#include <nautilus-file-operations.h>
#include <nautilus-file-utilities.h>
#include <nautilus-global-preferences.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-conflict.h"

static char *tmp_dir;
static GtkWindow *window;
static gboolean job_done;

static GFile *
path (const char *relative)
{
    return g_file_new_build_filename (tmp_dir, relative, NULL);
}

static void
write_file (const char *relative,
            const char *contents)
{
    g_autoptr (GFile) file = path (relative);
    g_autoptr (GFile) parent = g_file_get_parent (file);

    g_mkdir_with_parents (g_file_peek_path (parent), 0755);
    g_assert_true (g_file_set_contents (g_file_peek_path (file), contents, -1, NULL));
}

static char *
read_file (const char *relative)
{
    g_autoptr (GFile) file = path (relative);
    char *contents = NULL;

    g_file_get_contents (g_file_peek_path (file), &contents, NULL, NULL);

    return contents;
}

static gboolean
exists (const char *relative)
{
    g_autoptr (GFile) file = path (relative);

    return g_file_query_exists (file, NULL);
}

static void
setup (void)
{
    tmp_dir = g_dir_make_tmp ("peregrine-conflict-dialog-XXXXXX", NULL);
    g_assert_nonnull (tmp_dir);
    window = GTK_WINDOW (gtk_window_new ());
    gtk_window_set_default_size (window, 600, 400);
    gtk_window_present (window);
}

static void
teardown (void)
{
    g_autoptr (GFile) dir = g_file_new_for_path (tmp_dir);

    g_assert_true (peregrine_conflict_remove_destination (dir, NULL, NULL));
    g_clear_pointer (&tmp_dir, g_free);
    g_clear_pointer (&window, gtk_window_destroy);
}

static void
on_done (GHashTable *debuting_uris,
         gboolean    success,
         gpointer    user_data)
{
    job_done = TRUE;
}

/* Starts a job, and waits for its alert. */
static AdwAlertDialog *
start_job (gboolean    move,
           const char *into,
           const char *first,
           ...)
{
    g_autoptr (GFile) target = path (into);
    g_autolist (GFile) files = NULL;
    AdwDialog *dialog = NULL;
    va_list args;

    va_start (args, first);
    for (const char *name = first; name != NULL; name = va_arg (args, const char *))
    {
        files = g_list_append (files, path (name));
    }
    va_end (args);

    job_done = FALSE;
    if (move)
    {
        nautilus_file_operations_move_async (files, target, window, NULL, on_done, NULL);
    }
    else
    {
        nautilus_file_operations_copy_async (files, target, window, NULL, on_done, NULL);
    }

    ITER_CONTEXT_WHILE ((dialog = peregrine_conflict_get_dialog ()) == NULL);

    return ADW_ALERT_DIALOG (dialog);
}

static void
wait_for_job (void)
{
    ITER_CONTEXT_WHILE (!job_done);
}

static GtkWidget *
find_button (GtkWidget  *widget,
             const char *label)
{
    if (GTK_IS_BUTTON (widget) && g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), label) == 0)
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_button (child, label);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static void
click (AdwAlertDialog *dialog,
       const char     *label)
{
    GtkWidget *button = find_button (GTK_WIDGET (dialog), label);

    g_assert_nonnull (button);
    g_assert_true (gtk_widget_is_sensitive (button));
    /* gtk_widget_activate clicks later, through a timeout. */
    g_signal_emit_by_name (button, "clicked");
}

static GtkEventController *
key_controller (AdwAlertDialog *dialog)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (GTK_WIDGET (dialog));

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (GTK_IS_EVENT_CONTROLLER_KEY (controller) &&
            gtk_event_controller_get_propagation_phase (GTK_EVENT_CONTROLLER (controller)) == GTK_PHASE_CAPTURE)
        {
            return GTK_EVENT_CONTROLLER (controller);
        }
    }

    g_assert_not_reached ();
}

static void
alt (AdwAlertDialog *dialog,
     gboolean        pressed)
{
    GtkEventController *controller = key_controller (dialog);
    gboolean handled = FALSE;

    if (pressed)
    {
        g_signal_emit_by_name (controller, "key-pressed", GDK_KEY_Alt_L, 0, 0, &handled);
        /* Alt goes on to GTK's mnemonics. */
        g_assert_false (handled);
    }
    else
    {
        g_signal_emit_by_name (controller, "key-released", GDK_KEY_Alt_L, 0, GDK_ALT_MASK);
    }
}

static void
test_file (void)
{
    AdwAlertDialog *dialog;
    g_autofree char *kept = NULL;
    g_autofree char *old = NULL;

    setup ();
    write_file ("in/a.txt", "new");
    write_file ("out/a.txt", "old");

    dialog = start_job (FALSE, "out", "in/a.txt", NULL);

    g_assert_cmpstr (adw_alert_dialog_get_heading (dialog), ==,
                     "“a.txt” already exists in this folder.");
    g_assert_cmpstr (adw_alert_dialog_get_body (dialog), ==,
                     "Replace it with the one being copied?");
    g_assert_cmpstr (adw_alert_dialog_get_response_label (dialog, "keep-both"), ==, "_Keep Both");
    g_assert_cmpstr (adw_alert_dialog_get_response_label (dialog, "stop"), ==, "_Cancel");
    g_assert_cmpstr (adw_alert_dialog_get_response_label (dialog, "replace"), ==, "_Replace");
    g_assert_false (adw_alert_dialog_has_response (dialog, "merge"));
    g_assert_cmpstr (adw_alert_dialog_get_default_response (dialog), ==, "replace");
    g_assert_cmpstr (adw_alert_dialog_get_close_response (dialog), ==, "stop");
    g_assert_cmpint (adw_alert_dialog_get_response_appearance (dialog, "replace"), ==, ADW_RESPONSE_SUGGESTED);
    /* One item: nothing to apply to all. */
    g_assert_null (adw_alert_dialog_get_extra_child (dialog));

    click (dialog, "_Keep Both");
    wait_for_job ();

    g_assert_null (peregrine_conflict_get_dialog ());
    kept = read_file ("out/a 2.txt");
    g_assert_cmpstr (kept, ==, "new");
    old = read_file ("out/a.txt");
    g_assert_cmpstr (old, ==, "old");

    teardown ();
}

static void
test_folder_on_folder (void)
{
    AdwAlertDialog *dialog;

    setup ();
    write_file ("in/d/new-only", "new");
    write_file ("out/d/old-only", "old");

    dialog = start_job (TRUE, "out", "in/d", NULL);

    g_assert_cmpstr (adw_alert_dialog_get_body (dialog), ==,
                     "Replace it with the one being moved?");
    g_assert_cmpstr (adw_alert_dialog_get_response_label (dialog, "merge"), ==, "_Merge");
    /* Return merges; Replace removes a folder, and says so. */
    g_assert_cmpstr (adw_alert_dialog_get_default_response (dialog), ==, "merge");
    g_assert_cmpint (adw_alert_dialog_get_response_appearance (dialog, "replace"), ==, ADW_RESPONSE_DESTRUCTIVE);
    g_assert_true (GTK_IS_CHECK_BUTTON (adw_alert_dialog_get_extra_child (dialog)));

    click (dialog, "_Replace");
    wait_for_job ();

    g_assert_false (exists ("out/d/old-only"));
    g_assert_true (exists ("out/d/new-only"));
    g_assert_false (exists ("in/d"));

    teardown ();
}

static void
test_alt_skips (void)
{
    AdwAlertDialog *dialog;
    GtkWidget *apply_to_all;
    g_autofree char *a = NULL;
    g_autofree char *b = NULL;

    setup ();
    write_file ("in/a", "new");
    write_file ("in/b", "new");
    write_file ("in/c", "new");
    write_file ("out/a", "old");
    write_file ("out/b", "old");

    dialog = start_job (FALSE, "out", "in/a", "in/b", "in/c", NULL);

    /* Alt turns Keep Both into Skip, and back. */
    alt (dialog, TRUE);
    g_assert_cmpstr (adw_alert_dialog_get_response_label (dialog, "keep-both"), ==, "_Skip");
    alt (dialog, FALSE);
    g_assert_cmpstr (adw_alert_dialog_get_response_label (dialog, "keep-both"), ==, "_Keep Both");
    alt (dialog, TRUE);

    apply_to_all = adw_alert_dialog_get_extra_child (dialog);
    g_assert_true (GTK_IS_CHECK_BUTTON (apply_to_all));
    g_assert_cmpstr (gtk_check_button_get_label (GTK_CHECK_BUTTON (apply_to_all)), ==, "Apply to _All");
    gtk_check_button_set_active (GTK_CHECK_BUTTON (apply_to_all), TRUE);

    click (dialog, "_Skip");
    wait_for_job ();

    /* Skipped for both clashes, asked once; the free one went in. */
    a = read_file ("out/a");
    b = read_file ("out/b");
    g_assert_cmpstr (a, ==, "old");
    g_assert_cmpstr (b, ==, "old");
    g_assert_false (exists ("out/a 2"));
    g_assert_true (exists ("out/c"));

    teardown ();
}

static void
test_stop (void)
{
    AdwAlertDialog *dialog;

    setup ();
    write_file ("in/a", "new");
    write_file ("in/b", "new");
    write_file ("out/a", "old");

    dialog = start_job (FALSE, "out", "in/a", "in/b", NULL);
    click (dialog, "_Cancel");
    wait_for_job ();

    g_assert_false (exists ("out/b"));

    teardown ();
}

typedef struct
{
    GFile *src;
    GFile *dest;
    FileConflictResponse *answer;
} AskData;

static gpointer
ask_from_job_thread (gpointer user_data)
{
    AskData *data = user_data;

    data->answer = peregrine_conflict_ask (window, FALSE, data->src, data->dest, FALSE, FALSE, NULL);

    return NULL;
}

/* Only the main thread builds the alert. A job asks from its own thread;
 * when the main thread is not turning the loop just then, the job must
 * wait for it, not build and show the alert itself while the main thread
 * may already touch it (the tests' crash "Trying to add AdwAlertDialog"). */
static void
test_main_thread (void)
{
    AskData data = { 0 };
    AdwAlertDialog *dialog = NULL;
    GThread *thread;

    setup ();
    write_file ("in/a", "new");
    write_file ("out/a", "old");
    data.src = path ("in/a");
    data.dest = path ("out/a");

    thread = g_thread_new ("job", ask_from_job_thread, &data);
    /* The main thread does not turn the loop for a while. */
    g_usleep (300 * 1000);
    g_assert_null (peregrine_conflict_get_dialog ());

    ITER_CONTEXT_WHILE ((dialog = ADW_ALERT_DIALOG (peregrine_conflict_get_dialog ())) == NULL);
    click (dialog, "_Cancel");
    g_thread_join (thread);

    g_assert_nonnull (data.answer);
    g_assert_cmpint (data.answer->id, ==, CONFLICT_RESPONSE_CANCEL);
    g_clear_pointer (&data.answer, file_conflict_response_free);
    g_clear_object (&data.src);
    g_clear_object (&data.dest);

    teardown ();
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

    g_test_add_func ("/peregrine/conflict-dialog/file", test_file);
    g_test_add_func ("/peregrine/conflict-dialog/folder-on-folder", test_folder_on_folder);
    g_test_add_func ("/peregrine/conflict-dialog/alt-skips", test_alt_skips);
    g_test_add_func ("/peregrine/conflict-dialog/stop", test_stop);
    g_test_add_func ("/peregrine/conflict-dialog/main-thread", test_main_thread);

    return g_test_run ();
}

/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The conflict dialog.
 *
 * Upstream asks in a window of its own (nautilus-file-conflict-dialog.c)
 * with both items' details, a field for a new name, Cancel, Skip and
 * Replace, which reads Merge when a folder meets a folder; "name (1).ext"
 * is its new name. Peregrine asks in a short alert: Keep Both
 * ("name 2.ext"), Cancel and Replace, which removes a folder whole; Skip
 * shows in place of Keep Both while Alt is held. Merge (upstream's, asking
 * about each clashing item inside) is a button of its own when a folder
 * meets a folder: Linux has no habit of holding a key to find a button.
 *
 * The copy job asks from its own thread: what the alert says is worked
 * out there (it reads the disk), the alert runs on the main context, and
 * the thread waits for the answer, one alert at a time.
 */

#define G_LOG_DOMAIN "peregrine-conflict"

#include <config.h>

#include "peregrine-conflict.h"

#include <string.h>

#include "peregrine.h"
#include "nautilus-file-conflict-dialog.h"
#include "nautilus-file-utilities.h"
#include "nautilus-filename-utilities.h"

#define RESPONSE_KEEP_BOTH "keep-both"
#define RESPONSE_STOP "stop"
#define RESPONSE_MERGE "merge"
#define RESPONSE_REPLACE "replace"

void
peregrine_conflict_free (PeregrineConflict *conflict)
{
    if (conflict == NULL)
    {
        return;
    }

    g_free (conflict->heading);
    g_free (conflict->body);
    g_free (conflict->keep_both_name);
    g_free (conflict);
}

/**
 * peregrine_filename_for_keep_both:
 * @name: the name both items have
 * @count: the number to add, 2 or more
 * @max_length: the longest name allowed, in bytes, or -1
 * @ignore_extension: whether the whole name counts (for folders)
 *
 * The name for the item kept beside one of the same name:
 * "name 2.ext", "name 3.ext", … The extension is upstream's
 * (nautilus_filename_get_extension, so ".tar.gz" stays whole). @name is
 * not read for an earlier number: "a 2.txt" gives "a 2 2.txt".
 *
 * Returns: (transfer full): the new name.
 */
char *
peregrine_filename_for_keep_both (const char *name,
                                  int         count,
                                  int         max_length,
                                  gboolean    ignore_extension)
{
    g_return_val_if_fail (name != NULL && name[0] != '\0', NULL);
    g_return_val_if_fail (count >= 2, NULL);

    const char *extension = ignore_extension ? name + strlen (name) : nautilus_filename_get_extension (name);
    g_autofree char *base = g_strndup (name, extension - name);
    char *result = g_strdup_printf ("%s %d%s", base, count, extension);

    nautilus_filename_shorten_base (&result, base, max_length);

    return result;
}

/**
 * peregrine_keep_both_target:
 * @dest: the existing item
 * @is_folder: whether the item coming in is a folder
 * @cancellable: (nullable): a #GCancellable
 *
 * Reads the disk: call it from the job's thread.
 *
 * Returns: (transfer full): the first free "name N.ext" beside @dest.
 */
GFile *
peregrine_keep_both_target (GFile        *dest,
                            gboolean      is_folder,
                            GCancellable *cancellable)
{
    g_autoptr (GFile) dir = g_file_get_parent (dest);
    g_autofree char *name = g_file_get_basename (dest);
    int max_length = nautilus_get_max_child_name_length_for_location (dir);

    for (int count = 2;; count++)
    {
        g_autofree char *new_name = peregrine_filename_for_keep_both (name, count, max_length, is_folder);
        g_autoptr (GFile) target = g_file_get_child (dir, new_name);

        if (!g_file_query_exists (target, cancellable) ||
            g_cancellable_is_cancelled (cancellable))
        {
            return g_steal_pointer (&target);
        }
    }
}

static char *
make_body (gboolean is_move,
           int      age)
{
    if (age > 0)
    {
        return g_strdup (is_move ?
                         /* Translators: the existing item is newer than the one moved in. */
                         P_ ("Replace it with the older one being moved?") :
                         P_ ("Replace it with the older one being copied?"));
    }
    if (age < 0)
    {
        return g_strdup (is_move ?
                         P_ ("Replace it with the newer one being moved?") :
                         P_ ("Replace it with the newer one being copied?"));
    }

    return g_strdup (is_move ?
                     P_ ("Replace it with the one being moved?") :
                     P_ ("Replace it with the one being copied?"));
}

static char *
make_heading (const char *name,
              int         age)
{
    if (age > 0)
    {
        /* Translators: %s is the name both items have; the one already
         * there is newer. */
        return g_strdup_printf (P_ ("A newer “%s” already exists in this folder."), name);
    }
    if (age < 0)
    {
        return g_strdup_printf (P_ ("An older “%s” already exists in this folder."), name);
    }

    return g_strdup_printf (P_ ("“%s” already exists in this folder."), name);
}

/**
 * peregrine_conflict_new:
 * @src: the item coming in
 * @dest: the item already there, of the same name
 * @is_move: whether @src is being moved
 * @several: whether more conflicts may follow in the same operation
 * @cancellable: (nullable): a #GCancellable
 *
 * What the alert says and offers. Reads the disk: call it from the job's
 * thread.
 *
 * Returns: (transfer full): the conflict.
 */
PeregrineConflict *
peregrine_conflict_new (GFile        *src,
                        GFile        *dest,
                        gboolean      is_move,
                        gboolean      several,
                        GCancellable *cancellable)
{
    const char *attributes = G_FILE_ATTRIBUTE_STANDARD_TYPE ","
                             G_FILE_ATTRIBUTE_STANDARD_DISPLAY_NAME ","
                             G_FILE_ATTRIBUTE_TIME_MODIFIED;
    g_autoptr (GFileInfo) src_info = g_file_query_info (src, attributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                                        cancellable, NULL);
    g_autoptr (GFileInfo) dest_info = g_file_query_info (dest, attributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                                         cancellable, NULL);
    PeregrineConflict *conflict = g_new0 (PeregrineConflict, 1);
    gboolean src_is_folder = FALSE;
    g_autofree char *name = NULL;
    int age = 0;

    if (src_info != NULL)
    {
        src_is_folder = g_file_info_get_file_type (src_info) == G_FILE_TYPE_DIRECTORY;
    }
    if (dest_info != NULL)
    {
        conflict->replaces_folder = g_file_info_get_file_type (dest_info) == G_FILE_TYPE_DIRECTORY;
        name = g_strdup (g_file_info_get_display_name (dest_info));
    }
    if (name == NULL)
    {
        name = g_file_get_basename (dest);
    }
    if (src_info != NULL && dest_info != NULL &&
        g_file_info_has_attribute (src_info, G_FILE_ATTRIBUTE_TIME_MODIFIED) &&
        g_file_info_has_attribute (dest_info, G_FILE_ATTRIBUTE_TIME_MODIFIED))
    {
        guint64 src_time = g_file_info_get_attribute_uint64 (src_info, G_FILE_ATTRIBUTE_TIME_MODIFIED);
        guint64 dest_time = g_file_info_get_attribute_uint64 (dest_info, G_FILE_ATTRIBUTE_TIME_MODIFIED);

        age = dest_time > src_time ? 1 : dest_time < src_time ? -1 : 0;
    }

    conflict->can_merge = src_is_folder && conflict->replaces_folder;
    /* A merge asks again about the items inside. */
    conflict->several = several || conflict->can_merge;
    conflict->heading = make_heading (name, age);
    conflict->body = make_body (is_move, age);

    g_autoptr (GFile) keep_both = peregrine_keep_both_target (dest, src_is_folder, cancellable);
    conflict->keep_both_name = g_file_get_basename (keep_both);

    return conflict;
}

/**
 * peregrine_conflict_get_default:
 * @conflict: a conflict
 *
 * Replace, unless it would remove a folder: then Merge, or Keep Both, so
 * that Return never removes a folder.
 *
 * Returns: the default response's id.
 */
const char *
peregrine_conflict_get_default (const PeregrineConflict *conflict)
{
    if (!conflict->replaces_folder)
    {
        return RESPONSE_REPLACE;
    }

    return conflict->can_merge ? RESPONSE_MERGE : RESPONSE_KEEP_BOTH;
}

/**
 * peregrine_conflict_answer:
 * @conflict: a conflict
 * @response: the alert's response id
 * @alt_held: whether Alt was held, which makes Keep Both Skip
 * @apply_to_all: whether Apply to All was ticked
 *
 * Returns: (transfer full): the answer for the copy job.
 */
FileConflictResponse *
peregrine_conflict_answer (const PeregrineConflict *conflict,
                           const char              *response,
                           gboolean                 alt_held,
                           gboolean                 apply_to_all)
{
    FileConflictResponse *answer = g_slice_new0 (FileConflictResponse);

    answer->id = CONFLICT_RESPONSE_CANCEL;

    if (g_strcmp0 (response, RESPONSE_KEEP_BOTH) == 0)
    {
        if (alt_held)
        {
            answer->id = CONFLICT_RESPONSE_SKIP;
        }
        else
        {
            answer->id = CONFLICT_RESPONSE_RENAME;
            answer->new_name = g_strdup (conflict->keep_both_name);
        }
    }
    else if (g_strcmp0 (response, RESPONSE_MERGE) == 0 && conflict->can_merge)
    {
        answer->id = CONFLICT_RESPONSE_REPLACE;
    }
    else if (g_strcmp0 (response, RESPONSE_REPLACE) == 0)
    {
        answer->id = conflict->replaces_folder ?
                     PEREGRINE_CONFLICT_RESPONSE_REPLACE_WHOLE :
                     CONFLICT_RESPONSE_REPLACE;
    }

    answer->apply_to_all = conflict->several && apply_to_all &&
                           answer->id != CONFLICT_RESPONSE_CANCEL;

    return answer;
}

/* The alert, on the main context. */

typedef struct
{
    PeregrineConflict *conflict;
    GtkWindow *parent_window;
    gboolean start_inactive;

    FileConflictResponse *answer;
    GMutex mutex;
    GCond cond;
} Ask;

G_LOCK_DEFINE_STATIC (asking);

static PeregrineConflictAnswerFunc test_answer_func;
static gpointer test_answer_data;

/* Main context only. */
static AdwDialog *current_dialog;
static gboolean alt_held;

static void
set_alt_held (AdwAlertDialog *dialog,
              gboolean        held)
{
    if (alt_held == held)
    {
        return;
    }

    alt_held = held;
    adw_alert_dialog_set_response_label (dialog, RESPONSE_KEEP_BOTH,
                                         /* Translators: shown in place of "Keep Both"
                                          * while Alt is held. */
                                         held ? P_ ("_Skip") : P_ ("_Keep Both"));
}

static gboolean
is_alt (guint keyval)
{
    return keyval == GDK_KEY_Alt_L || keyval == GDK_KEY_Alt_R;
}

static gboolean
on_key_pressed (GtkEventControllerKey *controller,
                guint                  keyval,
                guint                  keycode,
                GdkModifierType        state,
                AdwAlertDialog        *dialog)
{
    if (is_alt (keyval))
    {
        set_alt_held (dialog, TRUE);
    }

    return GDK_EVENT_PROPAGATE;
}

static void
on_key_released (GtkEventControllerKey *controller,
                 guint                  keyval,
                 guint                  keycode,
                 GdkModifierType        state,
                 AdwAlertDialog        *dialog)
{
    if (is_alt (keyval))
    {
        set_alt_held (dialog, FALSE);
    }
}

static gboolean
on_modifiers (GtkEventControllerKey *controller,
              GdkModifierType        state,
              AdwAlertDialog        *dialog)
{
    set_alt_held (dialog, (state & GDK_ALT_MASK) != 0);

    return GDK_EVENT_PROPAGATE;
}

#define ASK_KEY "peregrine-conflict-ask"

/* Hands the answer to the waiting job, once: the job's thread goes on
 * and its Ask is gone after this. */
static void
answer_once (AdwDialog            *dialog,
             FileConflictResponse *answer)
{
    Ask *ask = g_object_steal_data (G_OBJECT (dialog), ASK_KEY);

    if (ask == NULL)
    {
        file_conflict_response_free (answer);
        return;
    }

    g_debug ("Answered %d, “%s”, for all: %d", answer->id, answer->new_name, answer->apply_to_all);
    if (current_dialog == dialog)
    {
        g_clear_weak_pointer (&current_dialog);
    }

    g_mutex_lock (&ask->mutex);
    ask->answer = answer;
    g_cond_signal (&ask->cond);
    g_mutex_unlock (&ask->mutex);
}

static void
on_response (AdwAlertDialog *dialog,
             const char     *response,
             gpointer        user_data)
{
    Ask *ask = g_object_get_data (G_OBJECT (dialog), ASK_KEY);
    GtkWidget *apply_to_all = adw_alert_dialog_get_extra_child (dialog);
    gboolean apply = apply_to_all != NULL &&
                     gtk_check_button_get_active (GTK_CHECK_BUTTON (apply_to_all));

    if (ask == NULL)
    {
        return;
    }

    answer_once (ADW_DIALOG (dialog),
                 peregrine_conflict_answer (ask->conflict, response, alt_held, apply));
}

static gboolean
stop_if_unanswered (gpointer dialog)
{
    Ask *ask = g_object_get_data (G_OBJECT (dialog), ASK_KEY);

    if (ask != NULL)
    {
        answer_once (dialog, peregrine_conflict_answer (ask->conflict, RESPONSE_STOP, FALSE, FALSE));
    }

    return G_SOURCE_REMOVE;
}

/* libadwaita closes the alert before it sends the response of the button
 * clicked; one closed with no response (its window destroyed) stops, as
 * Escape does. */
static void
on_closed (AdwDialog *dialog,
           gpointer   user_data)
{
    g_idle_add_full (G_PRIORITY_DEFAULT_IDLE, stop_if_unanswered, g_object_ref (dialog), g_object_unref);
}

static const char * const all_responses[] =
{
    RESPONSE_KEEP_BOTH, RESPONSE_STOP, RESPONSE_MERGE, RESPONSE_REPLACE,
};

static void
set_responses_enabled (AdwAlertDialog *dialog,
                       gboolean        enabled)
{
    for (gsize i = 0; i < G_N_ELEMENTS (all_responses); i++)
    {
        if (adw_alert_dialog_has_response (dialog, all_responses[i]))
        {
            adw_alert_dialog_set_response_enabled (dialog, all_responses[i], enabled);
        }
    }
}

static gboolean
enable_responses (gpointer dialog)
{
    set_responses_enabled (dialog, TRUE);

    return G_SOURCE_REMOVE;
}

static gboolean
present (gpointer user_data)
{
    Ask *ask = user_data;
    PeregrineConflict *conflict = ask->conflict;
    AdwAlertDialog *dialog = ADW_ALERT_DIALOG (adw_alert_dialog_new (conflict->heading, conflict->body));
    const char *default_response = peregrine_conflict_get_default (conflict);
    GtkEventController *keys;

    alt_held = FALSE;

    adw_alert_dialog_add_response (dialog, RESPONSE_KEEP_BOTH, P_ ("_Keep Both"));
    adw_alert_dialog_add_response (dialog, RESPONSE_STOP, P_ ("_Cancel"));
    if (conflict->can_merge)
    {
        adw_alert_dialog_add_response (dialog, RESPONSE_MERGE, P_ ("_Merge"));
    }
    adw_alert_dialog_add_response (dialog, RESPONSE_REPLACE, P_ ("_Replace"));

    adw_alert_dialog_set_response_appearance (dialog, RESPONSE_REPLACE,
                                              conflict->replaces_folder ?
                                              ADW_RESPONSE_DESTRUCTIVE :
                                              ADW_RESPONSE_SUGGESTED);
    if (conflict->can_merge)
    {
        adw_alert_dialog_set_response_appearance (dialog, RESPONSE_MERGE, ADW_RESPONSE_SUGGESTED);
    }
    adw_alert_dialog_set_default_response (dialog, default_response);
    adw_alert_dialog_set_close_response (dialog, RESPONSE_STOP);
    /* The buttons in a row, and staying so while Alt turns Keep Both into
     * Skip. */
    adw_alert_dialog_set_prefer_wide_layout (dialog, TRUE);

    if (conflict->several)
    {
        adw_alert_dialog_set_extra_child (dialog,
                                          gtk_check_button_new_with_mnemonic (P_ ("Apply to _All")));
    }

    if (ask->start_inactive)
    {
        /* A long job: a key pressed for something else must not answer. */
        set_responses_enabled (dialog, FALSE);
        g_timeout_add_seconds_full (G_PRIORITY_DEFAULT, BUTTON_ACTIVATION_DELAY_IN_SECONDS,
                                    enable_responses, g_object_ref (dialog), g_object_unref);
    }

    keys = gtk_event_controller_key_new ();
    gtk_event_controller_set_propagation_phase (keys, GTK_PHASE_CAPTURE);
    g_signal_connect (keys, "key-pressed", G_CALLBACK (on_key_pressed), dialog);
    g_signal_connect (keys, "key-released", G_CALLBACK (on_key_released), dialog);
    g_signal_connect (keys, "modifiers", G_CALLBACK (on_modifiers), dialog);
    gtk_widget_add_controller (GTK_WIDGET (dialog), keys);

    g_object_set_data (G_OBJECT (dialog), ASK_KEY, ask);
    g_signal_connect (dialog, "response", G_CALLBACK (on_response), NULL);
    g_signal_connect (dialog, "closed", G_CALLBACK (on_closed), NULL);
    g_set_weak_pointer (&current_dialog, ADW_DIALOG (dialog));

    adw_dialog_present (ADW_DIALOG (dialog), GTK_WIDGET (ask->parent_window));

    return G_SOURCE_REMOVE;
}

/**
 * peregrine_conflict_ask:
 * @parent_window: (nullable): the window the operation came from
 * @start_inactive: whether the buttons wait a moment before they work
 * @src: the item coming in
 * @dest: the item already there, of the same name
 * @is_move: whether @src is being moved
 * @several: whether more conflicts may follow in the same operation
 * @cancellable: (nullable): the job's #GCancellable
 *
 * Asks what to do, from the job's thread, and waits for the answer. Takes
 * the place of copy_move_conflict_ask_user_action.
 *
 * Returns: (transfer full): the answer, freed with
 *   file_conflict_response_free().
 */
FileConflictResponse *
peregrine_conflict_ask (GtkWindow    *parent_window,
                        gboolean      start_inactive,
                        GFile        *src,
                        GFile        *dest,
                        gboolean      is_move,
                        gboolean      several,
                        GCancellable *cancellable)
{
    g_autoptr (PeregrineConflict) conflict = peregrine_conflict_new (src, dest, is_move, several,
                                                                     cancellable);
    Ask ask = { 0 };

    if (test_answer_func != NULL)
    {
        return test_answer_func (conflict, test_answer_data);
    }

    /* One alert at a time, as upstream's dialogs: several jobs may meet a
     * conflict at once. */
    G_LOCK (asking);

    ask.conflict = conflict;
    ask.parent_window = parent_window;
    ask.start_inactive = start_inactive;
    g_mutex_init (&ask.mutex);
    g_cond_init (&ask.cond);

    g_mutex_lock (&ask.mutex);
    /* Queued, not g_main_context_invoke (), which runs present() at once
     * in this thread whenever no other thread holds the main context
     * (the tests turn the loop by hand and let it go between turns): GTK
     * belongs to the main thread alone. */
    g_idle_add_full (G_PRIORITY_DEFAULT, present, &ask, NULL);
    while (ask.answer == NULL)
    {
        g_cond_wait (&ask.cond, &ask.mutex);
    }
    g_mutex_unlock (&ask.mutex);

    g_mutex_clear (&ask.mutex);
    g_cond_clear (&ask.cond);

    G_UNLOCK (asking);

    return ask.answer;
}

/**
 * peregrine_conflict_remove_destination:
 * @dest: the item to remove, with all it holds
 * @cancellable: (nullable): a #GCancellable
 * @error: return location for an error
 *
 * Removes @dest for good, a folder with its contents (a link, not what it
 * points to), so that a Replace can put the new item in its place.
 *
 * Returns: whether it is gone.
 */
gboolean
peregrine_conflict_remove_destination (GFile         *dest,
                                       GCancellable  *cancellable,
                                       GError       **error)
{
    g_autoptr (GError) local_error = NULL;
    g_autoptr (GFileEnumerator) children = NULL;

    if (g_file_delete (dest, cancellable, &local_error))
    {
        return TRUE;
    }
    if (!g_error_matches (local_error, G_IO_ERROR, G_IO_ERROR_NOT_EMPTY))
    {
        g_propagate_error (error, g_steal_pointer (&local_error));
        return FALSE;
    }

    children = g_file_enumerate_children (dest, G_FILE_ATTRIBUTE_STANDARD_NAME,
                                          G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                          cancellable, error);
    if (children == NULL)
    {
        return FALSE;
    }

    while (TRUE)
    {
        GFile *child;

        if (!g_file_enumerator_iterate (children, NULL, &child, cancellable, error))
        {
            return FALSE;
        }
        if (child == NULL)
        {
            break;
        }
        if (!peregrine_conflict_remove_destination (child, cancellable, error))
        {
            return FALSE;
        }
    }

    return g_file_delete (dest, cancellable, error);
}

void
peregrine_conflict_set_answer_func_for_test (PeregrineConflictAnswerFunc func,
                                             gpointer                    user_data)
{
    test_answer_func = func;
    test_answer_data = user_data;
}

AdwDialog *
peregrine_conflict_get_dialog (void)
{
    return current_dialog;
}

gboolean
peregrine_conflict_get_alt_held (void)
{
    return alt_held;
}

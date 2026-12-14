/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Renaming many items at once, and undoing it.
 *
 * Upstream's nautilus_file_batch_rename() renames chains of items in
 * parallel threads, each from the location it had at the start. When a
 * folder and items inside it are renamed together (the tree with open
 * folders, Select All), the folder may go first and the items inside are
 * then not found; its undo step keeps where the items were renamed to
 * before their folder moved, so undoing fails the same way.
 *
 * Here one thread renames:
 * - the deepest items first, so a folder is renamed after what is in it,
 *   and each item's place at the end follows its folders' new names;
 * - in a folder, an item whose new name is still another item's name
 *   waits for that one to move; a ring of such items (a swap) goes round
 *   through a spare hidden name;
 * - a change of case alone goes through a spare name too: file systems
 *   that ignore case (FAT, exFAT, SMB) refuse it otherwise;
 * - nothing is ever overwritten (g_file_set_display_name() refuses a
 *   taken name); an item that fails is reported, keeps its name, and the
 *   others still go ahead.
 * Each rename is queued as a move for the window to follow, as copy and
 * move operations do, so the same NautilusFile follows its item and the
 * selection stays on it. The whole batch is one undo step.
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-batch-rename-job.h"

#include <string.h>

#include "peregrine.h"
#include "nautilus-file-changes-queue.h"
#include "nautilus-file-undo-manager.h"

#define SPARE_PREFIX ".peregrine-rename-"

typedef struct
{
    GFile *original;
    GFile *current;
    char *old_name;
    char *new_name;
    char *group;
    guint depth;
    gboolean at_spare;
    gboolean done;
    gboolean failed;
    /* Index into the list of renames done, of this item's last one. */
    guint rename_index;
} Entry;

typedef struct
{
    GFile *from;
    GFile *to;
} Rename;

static void
entry_free (gpointer data)
{
    Entry *entry = data;

    g_clear_object (&entry->original);
    g_clear_object (&entry->current);
    g_free (entry->old_name);
    g_free (entry->new_name);
    g_free (entry->group);
    g_free (entry);
}

static void
rename_free (gpointer data)
{
    Rename *rename = data;

    g_object_unref (rename->from);
    g_object_unref (rename->to);
    g_free (rename);
}

static void
failure_free (gpointer data)
{
    PeregrineRenameFailure *failure = data;

    g_free (failure->name);
    g_free (failure->message);
    g_free (failure);
}

void
peregrine_rename_outcome_free (PeregrineRenameOutcome *outcome)
{
    if (outcome == NULL)
    {
        return;
    }

    g_ptr_array_unref (outcome->old_locations);
    g_ptr_array_unref (outcome->new_locations);
    g_ptr_array_unref (outcome->old_names);
    g_ptr_array_unref (outcome->new_names);
    g_ptr_array_unref (outcome->failures);
    g_free (outcome);
}

static PeregrineRenameOutcome *
outcome_new (void)
{
    PeregrineRenameOutcome *outcome = g_new0 (PeregrineRenameOutcome, 1);

    outcome->old_locations = g_ptr_array_new_with_free_func (g_object_unref);
    outcome->new_locations = g_ptr_array_new_with_free_func (g_object_unref);
    outcome->old_names = g_ptr_array_new_with_free_func (g_free);
    outcome->new_names = g_ptr_array_new_with_free_func (g_free);
    outcome->failures = g_ptr_array_new_with_free_func (failure_free);

    return outcome;
}

static void
fail (PeregrineRenameOutcome *outcome,
      Entry                  *entry,
      const char             *message)
{
    PeregrineRenameFailure *failure = g_new0 (PeregrineRenameFailure, 1);

    failure->name = g_strdup (entry->old_name);
    failure->message = g_strdup (message);
    g_ptr_array_add (outcome->failures, failure);

    entry->failed = TRUE;
}

/* Renames @entry's item to @name; records the move. */
static gboolean
do_rename (Entry         *entry,
           const char    *name,
           GPtrArray     *renames,
           GCancellable  *cancellable,
           GError       **error)
{
    g_autoptr (GFile) renamed = g_file_set_display_name (entry->current, name, cancellable, error);
    Rename *rename;

    if (renamed == NULL)
    {
        return FALSE;
    }

    rename = g_new0 (Rename, 1);
    rename->from = g_object_ref (entry->current);
    rename->to = g_object_ref (renamed);
    g_ptr_array_add (renames, rename);
    entry->rename_index = renames->len - 1;

    nautilus_file_changes_queue_file_moved (rename->from, rename->to);
    g_set_object (&entry->current, renamed);

    return TRUE;
}

/* Moves @entry's item aside to a hidden name nobody uses. */
static gboolean
move_aside (Entry         *entry,
            GPtrArray     *renames,
            GCancellable  *cancellable,
            GError       **error)
{
    for (guint attempt = 0; attempt < 16; attempt++)
    {
        g_autofree char *spare = g_strdup_printf (SPARE_PREFIX "%08x", g_random_int ());
        g_autoptr (GError) local_error = NULL;

        if (do_rename (entry, spare, renames, cancellable, &local_error))
        {
            entry->at_spare = TRUE;

            return TRUE;
        }
        if (!g_error_matches (local_error, G_IO_ERROR, G_IO_ERROR_EXISTS))
        {
            g_propagate_error (error, g_steal_pointer (&local_error));

            return FALSE;
        }
    }

    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_EXISTS, "No spare name");

    return FALSE;
}

static gboolean
only_case_differs (const char *a,
                   const char *b)
{
    g_autofree char *folded_a = g_utf8_casefold (a, -1);
    g_autofree char *folded_b = g_utf8_casefold (b, -1);

    return !g_str_equal (a, b) && g_str_equal (folded_a, folded_b);
}

/* Gives @entry its new name; an item set aside that cannot get it goes
 * back to its old name if it can. */
static void
finish_entry (Entry                  *entry,
              GPtrArray              *renames,
              PeregrineRenameOutcome *outcome,
              GCancellable           *cancellable)
{
    g_autoptr (GError) error = NULL;

    if (do_rename (entry, entry->new_name, renames, cancellable, &error))
    {
        entry->done = TRUE;

        return;
    }

    if (entry->at_spare)
    {
        g_autoptr (GError) back_error = NULL;

        if (do_rename (entry, entry->old_name, renames, cancellable, &back_error))
        {
            entry->at_spare = FALSE;
        }
        else
        {
            g_warning ("Batch rename left “%s” as “%s”: %s", entry->old_name,
                       g_file_peek_path (entry->current) != NULL ? g_file_peek_path (entry->current) : "?",
                       back_error->message);
        }
    }

    fail (outcome, entry, error->message);
}

/* Renames the items of one folder. */
static void
rename_group (GPtrArray              *group,
              GPtrArray              *renames,
              PeregrineRenameOutcome *outcome,
              GCancellable           *cancellable)
{
    /* Names still taken by items of the group not renamed yet, and by
     * those that failed and keep them. */
    g_autoptr (GHashTable) taken = g_hash_table_new (g_str_hash, g_str_equal);
    g_autoptr (GHashTable) stuck = g_hash_table_new (g_str_hash, g_str_equal);
    guint pending = 0;
    guint passes = 0;

    for (guint i = 0; i < group->len; i++)
    {
        Entry *entry = g_ptr_array_index (group, i);

        g_hash_table_insert (taken, entry->old_name, entry);
        pending++;
    }

    while (pending > 0)
    {
        gboolean progress = FALSE;

        /* Each pass renames an item or sets one aside, which lets the next
         * pass rename one: this bound is never reached. */
        if (++passes > 4 * group->len + 16)
        {
            g_warning ("Batch rename gave up on a folder");
            for (guint i = 0; i < group->len; i++)
            {
                Entry *entry = g_ptr_array_index (group, i);

                if (!entry->done && !entry->failed)
                {
                    fail (outcome, entry, P_ ("The item could not be renamed."));
                }
            }

            return;
        }

        if (g_cancellable_is_cancelled (cancellable))
        {
            for (guint i = 0; i < group->len; i++)
            {
                Entry *entry = g_ptr_array_index (group, i);

                if (!entry->done && !entry->failed)
                {
                    fail (outcome, entry, P_ ("The operation was cancelled."));
                    if (entry->at_spare && do_rename (entry, entry->old_name, renames, NULL, NULL))
                    {
                        entry->at_spare = FALSE;
                    }
                }
            }

            return;
        }

        for (guint i = 0; i < group->len; i++)
        {
            Entry *entry = g_ptr_array_index (group, i);
            Entry *holder;

            if (entry->done || entry->failed)
            {
                continue;
            }

            if (g_hash_table_contains (stuck, entry->new_name))
            {
                if (entry->at_spare)
                {
                    finish_entry (entry, renames, outcome, cancellable);
                }
                else
                {
                    fail (outcome, entry, P_ ("An item with this name already exists."));
                    g_hash_table_add (stuck, entry->old_name);
                }
                g_hash_table_remove (taken, entry->old_name);
                pending--;
                progress = TRUE;
                continue;
            }

            holder = g_hash_table_lookup (taken, entry->new_name);
            if (holder != NULL && holder != entry)
            {
                continue;
            }

            if (!entry->at_spare && only_case_differs (entry->old_name, entry->new_name))
            {
                g_autoptr (GError) error = NULL;

                if (!move_aside (entry, renames, cancellable, &error))
                {
                    fail (outcome, entry, error->message);
                    g_hash_table_add (stuck, entry->old_name);
                    g_hash_table_remove (taken, entry->old_name);
                    pending--;
                    progress = TRUE;
                    continue;
                }
            }

            g_hash_table_remove (taken, entry->old_name);
            finish_entry (entry, renames, outcome, cancellable);
            if (entry->failed && !entry->at_spare)
            {
                /* It kept its old name. */
                g_hash_table_add (stuck, entry->old_name);
            }
            pending--;
            progress = TRUE;
        }

        if (!progress)
        {
            /* Every item left waits for another: a ring. Open it at an item
             * still holding its name (one always does, or a pass would have
             * renamed one). */
            for (guint i = 0; i < group->len; i++)
            {
                Entry *entry = g_ptr_array_index (group, i);
                g_autoptr (GError) error = NULL;

                if (entry->done || entry->failed || entry->at_spare)
                {
                    continue;
                }

                if (move_aside (entry, renames, cancellable, &error))
                {
                    g_hash_table_remove (taken, entry->old_name);
                }
                else
                {
                    fail (outcome, entry, error->message);
                    g_hash_table_add (stuck, entry->old_name);
                    g_hash_table_remove (taken, entry->old_name);
                    pending--;
                }
                break;
            }
        }
    }
}

static guint
depth_of (GFile *file)
{
    g_autofree char *uri = g_file_get_uri (file);
    guint depth = 0;

    for (const char *p = uri; *p != '\0'; p++)
    {
        depth += (*p == '/');
    }

    return depth;
}

static gint
deepest_first (gconstpointer a,
               gconstpointer b)
{
    const Entry *entry_a = *(Entry **) a;
    const Entry *entry_b = *(Entry **) b;

    if (entry_a->depth != entry_b->depth)
    {
        return entry_a->depth > entry_b->depth ? -1 : 1;
    }

    return g_strcmp0 (entry_a->group, entry_b->group);
}

/* Where @location is once the folders renamed after @from_index moved. */
static GFile *
final_location (GFile     *location,
                GPtrArray *renames,
                guint      from_index)
{
    GFile *result = g_object_ref (location);

    for (guint i = from_index; i < renames->len; i++)
    {
        Rename *rename = g_ptr_array_index (renames, i);
        g_autofree char *relative = g_file_get_relative_path (rename->from, result);

        if (relative != NULL)
        {
            GFile *moved = g_file_resolve_relative_path (rename->to, relative);

            g_object_unref (result);
            result = moved;
        }
    }

    return result;
}

/**
 * peregrine_batch_rename_run:
 * @locations: (array length=n_items): the items
 * @new_names: (array length=n_items): their new display names
 * @n_items: how many
 * @cancellable: (nullable): stops before the next item
 *
 * Renames, blocking; for a thread.
 *
 * Returns: (transfer full): what was done and what failed.
 */
PeregrineRenameOutcome *
peregrine_batch_rename_run (GFile             **locations,
                            const char * const *new_names,
                            guint               n_items,
                            GCancellable       *cancellable)
{
    PeregrineRenameOutcome *outcome = outcome_new ();
    g_autoptr (GPtrArray) entries = g_ptr_array_new_with_free_func (entry_free);
    g_autoptr (GPtrArray) renames = g_ptr_array_new_with_free_func (rename_free);
    g_autoptr (GHashTable) seen = g_hash_table_new (g_file_hash, (GEqualFunc) g_file_equal);
    g_autoptr (GHashTable) groups = g_hash_table_new_full (g_str_hash, g_str_equal, NULL,
                                                           (GDestroyNotify) g_ptr_array_unref);
    g_autoptr (GPtrArray) order = g_ptr_array_new ();

    for (guint i = 0; i < n_items; i++)
    {
        g_autoptr (GFileInfo) info = NULL;
        g_autoptr (GFile) parent = NULL;
        g_autoptr (GError) error = NULL;
        Entry *entry;

        if (g_hash_table_contains (seen, locations[i]))
        {
            continue;
        }
        g_hash_table_add (seen, locations[i]);

        info = g_file_query_info (locations[i], G_FILE_ATTRIBUTE_STANDARD_DISPLAY_NAME,
                                  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, &error);
        parent = g_file_get_parent (locations[i]);

        entry = g_new0 (Entry, 1);
        entry->original = g_object_ref (locations[i]);
        entry->current = g_object_ref (locations[i]);
        entry->old_name = info != NULL ? g_strdup (g_file_info_get_display_name (info)) : g_file_get_basename (locations[i]);
        entry->new_name = g_strdup (new_names[i]);
        entry->group = parent != NULL ? g_file_get_uri (parent) : g_strdup ("");
        entry->depth = depth_of (locations[i]);
        g_ptr_array_add (entries, entry);

        if (info == NULL)
        {
            fail (outcome, entry, error->message);
            continue;
        }
        if (g_str_equal (entry->old_name, entry->new_name))
        {
            entry->done = TRUE;
            continue;
        }
        if (*entry->new_name == '\0' || strchr (entry->new_name, '/') != NULL ||
            g_str_equal (entry->new_name, ".") || g_str_equal (entry->new_name, ".."))
        {
            fail (outcome, entry, P_ ("The name is not valid."));
            continue;
        }

        g_ptr_array_add (order, entry);
    }

    g_ptr_array_sort (order, deepest_first);
    for (guint i = 0; i < order->len; i++)
    {
        Entry *entry = g_ptr_array_index (order, i);
        GPtrArray *group = g_hash_table_lookup (groups, entry->group);

        if (group == NULL)
        {
            group = g_ptr_array_new ();
            g_hash_table_insert (groups, entry->group, group);
        }
        g_ptr_array_add (group, entry);
    }

    {
        /* Groups in the order of their deepest-first first item. */
        g_autoptr (GHashTable) ran = g_hash_table_new (g_str_hash, g_str_equal);

        for (guint i = 0; i < order->len; i++)
        {
            Entry *entry = g_ptr_array_index (order, i);

            if (g_hash_table_contains (ran, entry->group))
            {
                continue;
            }
            g_hash_table_add (ran, entry->group);
            rename_group (g_hash_table_lookup (groups, entry->group), renames, outcome, cancellable);
        }
    }

    for (guint i = 0; i < entries->len; i++)
    {
        Entry *entry = g_ptr_array_index (entries, i);

        if (!entry->done || g_str_equal (entry->old_name, entry->new_name))
        {
            continue;
        }

        g_ptr_array_add (outcome->old_locations, g_object_ref (entry->original));
        g_ptr_array_add (outcome->new_locations, final_location (entry->current, renames, entry->rename_index + 1));
        g_ptr_array_add (outcome->old_names, g_strdup (entry->old_name));
        g_ptr_array_add (outcome->new_names, g_strdup (entry->new_name));
    }

    return outcome;
}

typedef struct
{
    GPtrArray *locations;
    GStrv new_names;
    gboolean record_undo;
} RunData;

static void
run_data_free (gpointer data)
{
    RunData *run = data;

    g_ptr_array_unref (run->locations);
    g_strfreev (run->new_names);
    g_free (run);
}

static void
run_thread (GTask        *task,
            gpointer      source_object,
            gpointer      task_data,
            GCancellable *cancellable)
{
    RunData *run = task_data;
    PeregrineRenameOutcome *outcome;

    outcome = peregrine_batch_rename_run ((GFile **) run->locations->pdata,
                                          (const char * const *) run->new_names,
                                          run->locations->len, cancellable);
    g_task_return_pointer (task, outcome, (GDestroyNotify) peregrine_rename_outcome_free);
}

static void
on_run_done (GObject      *source,
             GAsyncResult *result,
             gpointer      user_data)
{
    GTask *task = G_TASK (result);
    RunData *run = g_task_get_task_data (task);
    GTask *outer = user_data;
    PeregrineRenameOutcome *outcome = g_task_propagate_pointer (task, NULL);

    /* The window follows the renames now, as after a move. */
    nautilus_file_changes_consume_changes ();

    /* Not while an undo or redo runs, as upstream's operations. */
    if (run->record_undo && outcome != NULL && outcome->old_locations->len > 0 &&
        !nautilus_file_undo_manager_is_operating ())
    {
        g_autoptr (NautilusFileUndoInfo) undo = peregrine_batch_rename_undo_new (outcome);

        nautilus_file_undo_manager_set_action (undo);
    }

    g_task_return_pointer (outer, outcome, (GDestroyNotify) peregrine_rename_outcome_free);
    g_object_unref (outer);
}

/**
 * peregrine_batch_rename_run_async:
 * @record_undo: whether the batch becomes an undo step
 *
 * Renames in a thread; the window follows and @callback is called on
 * this thread's main context when it is done.
 */
void
peregrine_batch_rename_run_async (GFile             **locations,
                                  const char * const *new_names,
                                  guint               n_items,
                                  gboolean            record_undo,
                                  GCancellable       *cancellable,
                                  GAsyncReadyCallback callback,
                                  gpointer            user_data)
{
    GTask *outer = g_task_new (NULL, cancellable, callback, user_data);
    g_autoptr (GTask) task = g_task_new (NULL, cancellable, on_run_done, outer);
    RunData *run = g_new0 (RunData, 1);
    GStrvBuilder *builder = g_strv_builder_new ();

    run->locations = g_ptr_array_new_full (n_items, g_object_unref);
    for (guint i = 0; i < n_items; i++)
    {
        g_ptr_array_add (run->locations, g_object_ref (locations[i]));
        g_strv_builder_add (builder, new_names[i]);
    }
    run->new_names = g_strv_builder_unref_to_strv (builder);
    run->record_undo = record_undo;

    g_task_set_source_tag (outer, peregrine_batch_rename_run_async);
    g_task_set_task_data (task, run, run_data_free);
    g_task_run_in_thread (task, run_thread);
}

/**
 * peregrine_batch_rename_run_finish:
 *
 * Returns: (transfer full): what was done and what failed.
 */
PeregrineRenameOutcome *
peregrine_batch_rename_run_finish (GAsyncResult *result)
{
    return g_task_propagate_pointer (G_TASK (result), NULL);
}

/* The undo step. */

struct _PeregrineBatchRenameUndo
{
    NautilusFileUndoInfo parent_instance;

    GPtrArray *old_locations;
    GPtrArray *new_locations;
    GStrv old_names;
    GStrv new_names;
};

G_DEFINE_FINAL_TYPE (PeregrineBatchRenameUndo, peregrine_batch_rename_undo, NAUTILUS_TYPE_FILE_UNDO_INFO)

static void
on_applied (GObject      *source,
            GAsyncResult *result,
            gpointer      user_data)
{
    g_autoptr (NautilusFileUndoInfo) self = user_data;
    g_autoptr (PeregrineRenameOutcome) outcome = peregrine_batch_rename_run_finish (result);

    nautilus_file_undo_info_complete (self, outcome != NULL && outcome->failures->len == 0, FALSE);
}

static void
apply (PeregrineBatchRenameUndo *self,
       gboolean                  undo)
{
    GPtrArray *locations = undo ? self->new_locations : self->old_locations;
    GStrv names = undo ? self->old_names : self->new_names;

    peregrine_batch_rename_run_async ((GFile **) locations->pdata, (const char * const *) names,
                                      locations->len, FALSE, NULL, on_applied, g_object_ref (self));
}

static void
undo_func (NautilusFileUndoInfo           *info,
           GtkWindow                      *parent_window,
           NautilusFileOperationsDBusData *dbus_data)
{
    apply (PEREGRINE_BATCH_RENAME_UNDO (info), TRUE);
}

static void
redo_func (NautilusFileUndoInfo           *info,
           GtkWindow                      *parent_window,
           NautilusFileOperationsDBusData *dbus_data)
{
    apply (PEREGRINE_BATCH_RENAME_UNDO (info), FALSE);
}

static gboolean
is_noop_func (NautilusFileUndoInfo *info)
{
    return PEREGRINE_BATCH_RENAME_UNDO (info)->old_locations->len == 0;
}

static void
strings_func (NautilusFileUndoInfo  *info,
              gchar                **undo_label,
              gchar                **undo_description,
              gchar                **redo_label,
              gchar                **redo_description)
{
    guint n = PEREGRINE_BATCH_RENAME_UNDO (info)->old_locations->len;

    *undo_description = g_strdup_printf (g_dngettext (PEREGRINE_GETTEXT_PACKAGE, "Rename %u item", "Rename %u items", n), n);
    *redo_description = g_strdup (*undo_description);
    *undo_label = g_strdup (P_ ("_Undo Rename"));
    *redo_label = g_strdup (P_ ("_Redo Rename"));
}

static void
peregrine_batch_rename_undo_finalize (GObject *object)
{
    PeregrineBatchRenameUndo *self = PEREGRINE_BATCH_RENAME_UNDO (object);

    g_ptr_array_unref (self->old_locations);
    g_ptr_array_unref (self->new_locations);
    g_strfreev (self->old_names);
    g_strfreev (self->new_names);

    G_OBJECT_CLASS (peregrine_batch_rename_undo_parent_class)->finalize (object);
}

static void
peregrine_batch_rename_undo_class_init (PeregrineBatchRenameUndoClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    NautilusFileUndoInfoClass *info_class = NAUTILUS_FILE_UNDO_INFO_CLASS (klass);

    object_class->finalize = peregrine_batch_rename_undo_finalize;
    info_class->undo_func = undo_func;
    info_class->redo_func = redo_func;
    info_class->is_noop_func = is_noop_func;
    info_class->strings_func = strings_func;
}

static void
peregrine_batch_rename_undo_init (PeregrineBatchRenameUndo *self)
{
}

static GStrv
strv_from (GPtrArray *names)
{
    GStrvBuilder *builder = g_strv_builder_new ();

    for (guint i = 0; i < names->len; i++)
    {
        g_strv_builder_add (builder, g_ptr_array_index (names, i));
    }

    return g_strv_builder_unref_to_strv (builder);
}

static GPtrArray *
files_from (GPtrArray *files)
{
    GPtrArray *copy = g_ptr_array_new_full (files->len, g_object_unref);

    for (guint i = 0; i < files->len; i++)
    {
        g_ptr_array_add (copy, g_object_ref (g_ptr_array_index (files, i)));
    }

    return copy;
}

/**
 * peregrine_batch_rename_undo_new:
 * @outcome: what a batch did
 *
 * Returns: (transfer full): an undo step that puts the renamed items'
 *   names back, and a redo that renames them again.
 */
NautilusFileUndoInfo *
peregrine_batch_rename_undo_new (PeregrineRenameOutcome *outcome)
{
    PeregrineBatchRenameUndo *self = g_object_new (PEREGRINE_TYPE_BATCH_RENAME_UNDO,
                                                   "op-type", NAUTILUS_FILE_UNDO_OP_BATCH_RENAME,
                                                   "item-count", (gint) outcome->old_locations->len,
                                                   NULL);

    self->old_locations = files_from (outcome->old_locations);
    self->new_locations = files_from (outcome->new_locations);
    self->old_names = strv_from (outcome->old_names);
    self->new_names = strv_from (outcome->new_names);

    return NAUTILUS_FILE_UNDO_INFO (self);
}

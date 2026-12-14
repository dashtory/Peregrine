/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The batch rename dialog.
 *
 * Rename with several items selected opens this instead of upstream's
 * NautilusBatchRenameDialog. On top, the fields: Find and Replace, Insert
 * Text and Format, and a fourth mode, a template with fields. Below, every
 * item's new name as it will be, with what stands in its way: a name taken
 * in its folder, the same new name twice, a name that cannot be. Rename
 * waits until nothing does, until the folders' contents are known and, for
 * a template using dates taken, the photos' EXIF data is read.
 *
 * The items are numbered in the window's order. Whether a rename may
 * change extensions is up to the user in Find and Replace and Insert Text
 * ("Apply To"); Format keeps them, the template sets them in a field of
 * its own. A batch that changes extensions asks once, for all of them, the
 * question a rename in place asks. The fields are kept for next time.
 *
 * Renaming itself is peregrine-batch-rename-job.c: one undo step.
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-batch-rename.h"

#include <string.h>

#include "peregrine.h"
#include "peregrine-batch-rename-job.h"
#include "peregrine-desktop-keys.h"
#include "peregrine-exif.h"
#include "peregrine-preferences.h"
#include "nautilus-directory.h"
#include "nautilus-file.h"

#define FIELDS_KEY "batch-rename-fields"
#define ALERT_KEEP "keep"
#define ALERT_USE "use"
#define MAX_FAILURES_SHOWN 8

/* The shown rows, one for each item. */

#define PEREGRINE_TYPE_BATCH_RENAME_ROW (peregrine_batch_rename_row_get_type ())
G_DECLARE_FINAL_TYPE (PeregrineBatchRenameRow, peregrine_batch_rename_row,
                      PEREGRINE, BATCH_RENAME_ROW, GObject)

struct _PeregrineBatchRenameRow
{
    GObject parent_instance;

    char *old_name;
    char *new_markup;
    char *detail;
    gboolean problem;
    gboolean unchanged;
};

G_DEFINE_FINAL_TYPE (PeregrineBatchRenameRow, peregrine_batch_rename_row, G_TYPE_OBJECT)

static void
peregrine_batch_rename_row_finalize (GObject *object)
{
    PeregrineBatchRenameRow *self = PEREGRINE_BATCH_RENAME_ROW (object);

    g_free (self->old_name);
    g_free (self->new_markup);
    g_free (self->detail);

    G_OBJECT_CLASS (peregrine_batch_rename_row_parent_class)->finalize (object);
}

static void
peregrine_batch_rename_row_class_init (PeregrineBatchRenameRowClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = peregrine_batch_rename_row_finalize;
}

static void
peregrine_batch_rename_row_init (PeregrineBatchRenameRow *self)
{
}

/* An item to rename, as the names need it. */
typedef struct
{
    NautilusFile *file;
    GFile *location;
    char *name;
    char *parent_name;
    char *grandparent_name;
    char *folder;
    gboolean is_folder;
    GDateTime *modified;
    GDateTime *created;
    GDateTime *taken;
} Item;

static void
item_free (gpointer data)
{
    Item *item = data;

    g_object_unref (item->file);
    g_object_unref (item->location);
    g_free (item->name);
    g_free (item->parent_name);
    g_free (item->grandparent_name);
    g_free (item->folder);
    g_clear_pointer (&item->modified, g_date_time_unref);
    g_clear_pointer (&item->created, g_date_time_unref);
    g_clear_pointer (&item->taken, g_date_time_unref);
    g_free (item);
}

static void
unref_if_set (gpointer object)
{
    if (object != NULL)
    {
        g_object_unref (object);
    }
}

static void
date_unref_if_set (gpointer date)
{
    if (date != NULL)
    {
        g_date_time_unref (date);
    }
}

struct _PeregrineBatchRenameDialog
{
    AdwDialog parent_instance;

    GtkBuilder *builder;
    GtkWidget *rename_button;
    GtkWidget *mode_dropdown;
    GtkWidget *mode_stack;
    GtkWidget *find_entry;
    GtkWidget *replace_entry;
    GtkWidget *match_case_check;
    GtkWidget *add_entry;
    GtkWidget *add_where_dropdown;
    GtkWidget *format_dropdown;
    GtkWidget *format_where_dropdown;
    GtkWidget *custom_format_entry;
    GtkWidget *start_label;
    GtkWidget *start_spin;
    GtkWidget *template_name_entry;
    GtkWidget *template_extension_entry;
    GtkWidget *counter_start_spin;
    GtkWidget *counter_step_spin;
    GtkWidget *counter_digits_spin;
    GtkWidget *date_source_dropdown;
    GtkWidget *case_dropdown;
    GtkWidget *then_find_entry;
    GtkWidget *then_replace_entry;
    GtkWidget *template_error_label;
    GtkWidget *scope_row;
    GtkWidget *scope_toggle;
    GtkWidget *example_label;
    GtkWidget *rows_view;

    /* (element-type Item), in the window's order. */
    GPtrArray *items;
    GListStore *rows;
    GDateTime *opened;
    gboolean use_24_hour;
    /* Where the dialog was presented, to report failures to once it is
     * gone: weak, as the window may close first. */
    GWeakRef parent;

    /* Folder key → the names in it, once its contents are known. */
    GHashTable *existing;
    /* NautilusDirectory → folder key, while waiting for its contents. */
    GHashTable *waiting;

    gboolean dates_loaded;
    gboolean dates_loading;
    GCancellable *cancellable;

    /* Replace and Add: over the whole name, or the name alone. */
    gboolean replace_whole_name;
    gboolean add_whole_name;

    /* After "Keep Extensions": new names keep the old extensions. */
    gboolean keep_extensions;

    gboolean loading_fields;
    gboolean renaming;
    guint update_id;
    GtkEditable *last_mask;

    /* The last update: new names, their problems, whether Rename may go. */
    GStrv new_names;
    PeregrineRenameProblem *problems;
    gboolean can_rename;
};

G_DEFINE_FINAL_TYPE (PeregrineBatchRenameDialog, peregrine_batch_rename_dialog, ADW_TYPE_DIALOG)

static PeregrineBatchRenameDialog *open_dialog = NULL;
static AdwDialog *open_alert = NULL;
static GDateTime *fixed_now = NULL;

static void update (PeregrineBatchRenameDialog *self);

static PeregrineRenameMode
get_mode (PeregrineBatchRenameDialog *self)
{
    return gtk_drop_down_get_selected (GTK_DROP_DOWN (self->mode_dropdown));
}

static const char *
text_of (GtkWidget *entry)
{
    return gtk_editable_get_text (GTK_EDITABLE (entry));
}

static guint
selected (GtkWidget *dropdown)
{
    return gtk_drop_down_get_selected (GTK_DROP_DOWN (dropdown));
}

static gint64
spin_value (GtkWidget *spin)
{
    return (gint64) gtk_spin_button_get_value (GTK_SPIN_BUTTON (spin));
}

static void
fill_params (PeregrineBatchRenameDialog *self,
             PeregrineRenameParams      *params)
{
    *params = (PeregrineRenameParams)
    {
        .mode = get_mode (self),
        .find = text_of (self->find_entry),
        .replace = text_of (self->replace_entry),
        .match_case = gtk_check_button_get_active (GTK_CHECK_BUTTON (self->match_case_check)),
        .replace_whole_name = self->replace_whole_name,
        .add_text = text_of (self->add_entry),
        .add_before = selected (self->add_where_dropdown) == 1,
        .add_whole_name = self->add_whole_name,
        .format = selected (self->format_dropdown),
        .format_before = selected (self->format_where_dropdown) == 1,
        .custom_format = text_of (self->custom_format_entry),
        .start_number = spin_value (self->start_spin),
        .now = self->opened,
        .use_24_hour = self->use_24_hour,
        .template_name = text_of (self->template_name_entry),
        .template_extension = text_of (self->template_extension_entry),
        .counter_start = spin_value (self->counter_start_spin),
        .counter_step = spin_value (self->counter_step_spin),
        .counter_digits = (guint) spin_value (self->counter_digits_spin),
        .date_source = selected (self->date_source_dropdown),
        .case_mode = selected (self->case_dropdown),
        .then_find = text_of (self->then_find_entry),
        .then_replace = text_of (self->then_replace_entry),
    };
}

static gboolean
waits_for_dates (PeregrineBatchRenameDialog  *self,
                 const PeregrineRenameParams *params)
{
    return !self->dates_loaded &&
           params->date_source == PEREGRINE_RENAME_DATE_TAKEN &&
           peregrine_rename_params_use_dates (params);
}

/* Dates taken, read in a thread. */

static void
read_dates_thread (GTask        *task,
                   gpointer      source_object,
                   gpointer      task_data,
                   GCancellable *cancellable)
{
    GPtrArray *locations = task_data;
    GPtrArray *dates = g_ptr_array_new_full (locations->len, date_unref_if_set);

    for (guint i = 0; i < locations->len; i++)
    {
        GFile *location = g_ptr_array_index (locations, i);

        g_ptr_array_add (dates, location != NULL ? peregrine_exif_get_date_taken (location, cancellable) : NULL);
    }

    g_task_return_pointer (task, dates, (GDestroyNotify) g_ptr_array_unref);
}

static void
on_dates_read (GObject      *source,
               GAsyncResult *result,
               gpointer      user_data)
{
    PeregrineBatchRenameDialog *self = PEREGRINE_BATCH_RENAME_DIALOG (source);
    g_autoptr (GPtrArray) dates = g_task_propagate_pointer (G_TASK (result), NULL);

    self->dates_loading = FALSE;
    if (dates == NULL || g_cancellable_is_cancelled (self->cancellable))
    {
        return;
    }

    for (guint i = 0; i < self->items->len && i < dates->len; i++)
    {
        Item *item = g_ptr_array_index (self->items, i);

        item->taken = g_steal_pointer (&dates->pdata[i]);
    }
    self->dates_loaded = TRUE;
    update (self);
}

static void
read_dates (PeregrineBatchRenameDialog *self)
{
    g_autoptr (GTask) task = NULL;
    GPtrArray *locations;

    if (self->dates_loading || self->dates_loaded)
    {
        return;
    }

    locations = g_ptr_array_new_full (self->items->len, unref_if_set);
    for (guint i = 0; i < self->items->len; i++)
    {
        Item *item = g_ptr_array_index (self->items, i);

        g_ptr_array_add (locations, item->is_folder ? NULL : g_object_ref (item->location));
    }

    self->dates_loading = TRUE;
    task = g_task_new (self, self->cancellable, on_dates_read, NULL);
    g_task_set_task_data (task, locations, (GDestroyNotify) g_ptr_array_unref);
    g_task_run_in_thread (task, read_dates_thread);
}

/* What is in the items' folders, to find names already taken. */

static void
on_directory_ready (NautilusDirectory *directory,
                    GList             *files,
                    gpointer           user_data)
{
    PeregrineBatchRenameDialog *self = user_data;
    const char *folder = g_hash_table_lookup (self->waiting, directory);
    GHashTable *names;

    if (folder == NULL)
    {
        return;
    }

    names = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    for (GList *l = files; l != NULL; l = l->next)
    {
        g_hash_table_add (names, g_strdup (nautilus_file_get_display_name (l->data)));
    }
    g_hash_table_insert (self->existing, g_strdup (folder), names);
    g_hash_table_remove (self->waiting, directory);

    update (self);
}

static void
watch_folders (PeregrineBatchRenameDialog *self)
{
    g_autoptr (GPtrArray) directories = g_ptr_array_new_with_free_func (g_object_unref);

    for (guint i = 0; i < self->items->len; i++)
    {
        Item *item = g_ptr_array_index (self->items, i);
        g_autoptr (GFile) parent = g_file_get_parent (item->location);
        NautilusDirectory *directory;

        if (parent == NULL || g_hash_table_contains (self->existing, item->folder))
        {
            continue;
        }

        directory = nautilus_directory_get (parent);
        if (g_hash_table_contains (self->waiting, directory))
        {
            nautilus_directory_unref (directory);
            continue;
        }
        g_hash_table_insert (self->waiting, directory, g_strdup (item->folder));
        g_ptr_array_add (directories, g_object_ref (directory));
    }

    /* Ready folders call back at once: ask only once all are listed. */
    for (guint i = 0; i < directories->len; i++)
    {
        nautilus_directory_call_when_ready (g_ptr_array_index (directories, i),
                                            NAUTILUS_ATTRIBUTE_INFO | NAUTILUS_ATTRIBUTE_FILE_LIST,
                                            on_directory_ready, self);
    }
}

static void
stop_watching_folders (PeregrineBatchRenameDialog *self)
{
    GHashTableIter iter;
    gpointer directory;

    g_hash_table_iter_init (&iter, self->waiting);
    while (g_hash_table_iter_next (&iter, &directory, NULL))
    {
        nautilus_directory_cancel_callback (directory, on_directory_ready, self);
    }
    g_hash_table_remove_all (self->waiting);
}

/* The new names. */

static char *
markup_new_name (const char *old_name,
                 const char *new_name)
{
    gsize old_length = strlen (old_name);
    gsize new_length = strlen (new_name);
    gsize prefix = 0;
    gsize suffix = 0;
    g_autofree char *head = NULL;
    g_autofree char *middle = NULL;
    g_autofree char *tail = NULL;

    while (prefix < old_length && prefix < new_length && old_name[prefix] == new_name[prefix])
    {
        prefix++;
    }
    while (suffix < old_length - prefix && suffix < new_length - prefix &&
           old_name[old_length - 1 - suffix] == new_name[new_length - 1 - suffix])
    {
        suffix++;
    }
    /* Whole characters only. */
    while (prefix > 0 && (new_name[prefix] & 0xC0) == 0x80)
    {
        prefix--;
    }
    while (suffix > 0 && (new_name[new_length - suffix] & 0xC0) == 0x80)
    {
        suffix--;
    }

    head = g_markup_escape_text (new_name, prefix);
    middle = g_markup_escape_text (new_name + prefix, new_length - prefix - suffix);
    tail = g_markup_escape_text (new_name + new_length - suffix, suffix);

    if (*middle == '\0')
    {
        return g_strconcat (head, tail, NULL);
    }

    return g_strdup_printf ("%s<span background=\"#3584e4\" bgalpha=\"28%%\">%s</span>%s", head, middle, tail);
}

static const char *
problem_text (PeregrineRenameProblem problem)
{
    switch (problem)
    {
        case PEREGRINE_RENAME_PROBLEM_EMPTY:
        {
            return P_ ("The name is empty");
        }

        case PEREGRINE_RENAME_PROBLEM_SLASH:
        {
            return P_ ("Names cannot contain “/”");
        }

        case PEREGRINE_RENAME_PROBLEM_DOTS:
        {
            return P_ ("“.” and “..” are not names an item can have");
        }

        case PEREGRINE_RENAME_PROBLEM_TOO_LONG:
        {
            return P_ ("The name is too long");
        }

        case PEREGRINE_RENAME_PROBLEM_DUPLICATE:
        {
            return P_ ("Another item gets the same name");
        }

        case PEREGRINE_RENAME_PROBLEM_EXISTS:
        {
            return P_ ("An item with this name already exists");
        }

        case PEREGRINE_RENAME_PROBLEM_NONE:
        default:
        {
            return NULL;
        }
    }
}


/* The new name with the item's old extension put back. */
static char *
keep_extension (const Item *item,
                const char *new_name)
{
    const char *new_extension = peregrine_rename_get_extension (new_name, item->is_folder);
    const char *old_extension = peregrine_rename_get_extension (item->name, item->is_folder);
    g_autofree char *base = g_strndup (new_name, new_extension - new_name);

    return g_strconcat (base, old_extension, NULL);
}

static char *
describe_notes (const Item           *item,
                const char           *new_name,
                PeregrineRenameNotes  notes)
{
    g_autoptr (GPtrArray) parts = g_ptr_array_new ();

    if (new_name[0] == '.' && item->name[0] != '.')
    {
        g_ptr_array_add (parts, (gpointer) P_ ("Hidden: the name starts with a dot"));
    }
    if (peregrine_rename_extension_changes (item->name, new_name, item->is_folder))
    {
        g_ptr_array_add (parts, (gpointer) P_ ("The extension changes"));
    }
    if (notes & PEREGRINE_RENAME_NOTE_DATE_FALLBACK)
    {
        g_ptr_array_add (parts, (gpointer) P_ ("No date for this item: Date Modified is used"));
    }
    if (parts->len == 0)
    {
        return NULL;
    }

    g_ptr_array_add (parts, NULL);

    return g_strjoinv (" · ", (char **) parts->pdata);
}

static gboolean
is_ready (PeregrineBatchRenameDialog  *self,
          const PeregrineRenameParams *params)
{
    return g_hash_table_size (self->waiting) == 0 && !waits_for_dates (self, params);
}

static void
update (PeregrineBatchRenameDialog *self)
{
    PeregrineRenameParams params;
    guint n = self->items->len;
    g_autofree const char **old_names = g_new0 (const char *, n + 1);
    g_autofree const char **folders = g_new0 (const char *, n + 1);
    g_autoptr (GPtrArray) rows = g_ptr_array_new_full (n, g_object_unref);
    g_autofree PeregrineRenameNotes *notes = g_new0 (PeregrineRenameNotes, n);
    g_autofree char *unknown_field = NULL;
    gboolean template_ok = TRUE;
    gboolean ready;
    guint n_changed = 0;
    guint n_problems = 0;
    const char *example = NULL;

    if (self->loading_fields)
    {
        return;
    }

    fill_params (self, &params);

    g_clear_pointer (&self->new_names, g_strfreev);
    g_clear_pointer (&self->problems, g_free);
    self->new_names = g_new0 (char *, n + 1);
    self->problems = g_new0 (PeregrineRenameProblem, n);

    if (params.mode == PEREGRINE_RENAME_TEMPLATE)
    {
        template_ok = peregrine_rename_template_check (params.template_name, &unknown_field);
        if (template_ok)
        {
            template_ok = peregrine_rename_template_check (params.template_extension, &unknown_field);
        }
        if (template_ok && params.date_source == PEREGRINE_RENAME_DATE_TAKEN &&
            peregrine_rename_params_use_dates (&params))
        {
            read_dates (self);
        }
    }

    for (guint i = 0; i < n; i++)
    {
        Item *item = g_ptr_array_index (self->items, i);
        PeregrineRenameItem name_item =
        {
            .name = item->name,
            .is_folder = item->is_folder,
            .parent_name = item->parent_name,
            .grandparent_name = item->grandparent_name,
            .modified = item->modified,
            .created = item->created,
            .taken = item->taken,
        };
        char *new_name = peregrine_rename_new_name (&params, &name_item, i, &notes[i]);

        if (self->keep_extensions)
        {
            char *kept = keep_extension (item, new_name);

            g_free (new_name);
            new_name = kept;
        }

        self->new_names[i] = new_name;
        old_names[i] = item->name;
        folders[i] = item->folder;
    }

    peregrine_rename_find_problems (n, old_names, (const char * const *) self->new_names,
                                    folders, self->existing, self->problems);

    for (guint i = 0; i < n; i++)
    {
        Item *item = g_ptr_array_index (self->items, i);
        const char *new_name = self->new_names[i];
        PeregrineBatchRenameRow *row = g_object_new (PEREGRINE_TYPE_BATCH_RENAME_ROW, NULL);
        const char *problem = problem_text (self->problems[i]);

        row->old_name = g_strdup (item->name);
        row->unchanged = g_strcmp0 (item->name, new_name) == 0;
        row->new_markup = markup_new_name (item->name, new_name);
        row->problem = problem != NULL;
        row->detail = problem != NULL ? g_strdup (problem) : describe_notes (item, new_name, notes[i]);

        if (!row->unchanged)
        {
            n_changed++;
            if (example == NULL)
            {
                example = new_name;
            }
        }
        if (problem != NULL)
        {
            n_problems++;
        }

        g_ptr_array_add (rows, row);
    }

    g_list_store_splice (self->rows, 0, g_list_model_get_n_items (G_LIST_MODEL (self->rows)),
                         rows->pdata, rows->len);

    /* The template's fault. */
    if (!template_ok)
    {
        g_autofree char *text = g_strdup_printf (P_ ("“%s” is not a field"), unknown_field);

        gtk_label_set_text (GTK_LABEL (self->template_error_label), text);
    }
    gtk_widget_set_visible (self->template_error_label, !template_ok);

    /* The line above the list. */
    ready = is_ready (self, &params);
    if (!template_ok)
    {
        gtk_label_set_text (GTK_LABEL (self->example_label), "");
    }
    else if (!ready)
    {
        gtk_label_set_text (GTK_LABEL (self->example_label), P_ ("Checking the names…"));
    }
    else if (n_problems > 0)
    {
        g_autofree char *text = g_strdup_printf (g_dngettext (PEREGRINE_GETTEXT_PACKAGE,
                                                              "%u name needs another choice",
                                                              "%u names need another choice",
                                                              n_problems),
                                                 n_problems);

        gtk_label_set_text (GTK_LABEL (self->example_label), text);
    }
    else
    {
        g_autofree char *text = g_strdup_printf (P_ ("Example: %s"),
                                                 example != NULL ? example : self->new_names[0]);

        gtk_label_set_text (GTK_LABEL (self->example_label), text);
    }

    self->can_rename = template_ok && ready && n_problems == 0 && n_changed > 0 && !self->renaming;
    gtk_widget_set_sensitive (self->rename_button, self->can_rename);
}

/* The rows. */

static void
on_row_setup (GtkSignalListItemFactory *factory,
              GtkListItem              *list_item,
              gpointer                  user_data)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *old_label = gtk_label_new (NULL);
    GtkWidget *new_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *new_label = gtk_label_new (NULL);
    GtkWidget *detail_label = gtk_label_new (NULL);

    gtk_box_set_homogeneous (GTK_BOX (box), TRUE);
    gtk_widget_set_margin_start (box, 12);
    gtk_widget_set_margin_end (box, 12);
    gtk_widget_set_margin_top (box, 3);
    gtk_widget_set_margin_bottom (box, 3);

    for (guint i = 0; i < 3; i++)
    {
        GtkWidget *label = (GtkWidget *[]) {
            old_label, new_label, detail_label
        }[i];

        gtk_label_set_xalign (GTK_LABEL (label), 0);
        gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_single_line_mode (GTK_LABEL (label), TRUE);
    }
    gtk_widget_add_css_class (old_label, "dim-label");
    gtk_widget_add_css_class (detail_label, "caption");

    gtk_box_append (GTK_BOX (new_box), new_label);
    gtk_box_append (GTK_BOX (new_box), detail_label);
    gtk_box_append (GTK_BOX (box), old_label);
    gtk_box_append (GTK_BOX (box), new_box);

    g_object_set_data (G_OBJECT (box), "old", old_label);
    g_object_set_data (G_OBJECT (box), "new", new_label);
    g_object_set_data (G_OBJECT (box), "detail", detail_label);

    gtk_list_item_set_child (list_item, box);
    gtk_list_item_set_activatable (list_item, FALSE);
    gtk_list_item_set_selectable (list_item, FALSE);
    gtk_list_item_set_focusable (list_item, FALSE);
}

static void
on_row_bind (GtkSignalListItemFactory *factory,
             GtkListItem              *list_item,
             gpointer                  user_data)
{
    PeregrineBatchRenameRow *row = gtk_list_item_get_item (list_item);
    GtkWidget *box = gtk_list_item_get_child (list_item);
    GtkWidget *old_label = g_object_get_data (G_OBJECT (box), "old");
    GtkWidget *new_label = g_object_get_data (G_OBJECT (box), "new");
    GtkWidget *detail_label = g_object_get_data (G_OBJECT (box), "detail");

    gtk_label_set_text (GTK_LABEL (old_label), row->old_name);
    gtk_label_set_markup (GTK_LABEL (new_label), row->new_markup);
    gtk_label_set_text (GTK_LABEL (detail_label), row->detail != NULL ? row->detail : "");
    gtk_widget_set_visible (detail_label, row->detail != NULL);

    gtk_widget_set_tooltip_text (old_label, row->old_name);
    gtk_widget_set_tooltip_markup (new_label, row->new_markup);

    if (row->problem)
    {
        gtk_widget_add_css_class (new_label, "error");
        gtk_widget_add_css_class (detail_label, "error");
        gtk_widget_remove_css_class (detail_label, "dim-label");
    }
    else
    {
        gtk_widget_remove_css_class (new_label, "error");
        gtk_widget_remove_css_class (detail_label, "error");
        gtk_widget_add_css_class (detail_label, "dim-label");
    }

    if (row->unchanged)
    {
        gtk_widget_add_css_class (new_label, "dim-label");
    }
    else
    {
        gtk_widget_remove_css_class (new_label, "dim-label");
    }
}

/* The fields: shown as the mode needs, and kept for next time. */

static void
show_scope (PeregrineBatchRenameDialog *self)
{
    PeregrineRenameMode mode = get_mode (self);
    gboolean shown = mode == PEREGRINE_RENAME_REPLACE || mode == PEREGRINE_RENAME_ADD;
    gboolean whole = mode == PEREGRINE_RENAME_REPLACE ? self->replace_whole_name : self->add_whole_name;
    gboolean loading = self->loading_fields;

    gtk_widget_set_visible (self->scope_row, shown);
    self->loading_fields = TRUE;
    adw_toggle_group_set_active_name (ADW_TOGGLE_GROUP (self->scope_toggle), whole ? "whole" : "name");
    self->loading_fields = loading;
}

static void
show_mode (PeregrineBatchRenameDialog *self)
{
    static const char * const pages[] = { "replace", "add", "format", "template" };
    PeregrineRenameMode mode = get_mode (self);
    PeregrineRenameFormat format = selected (self->format_dropdown);
    gboolean numbers = format != PEREGRINE_RENAME_FORMAT_DATE;

    gtk_stack_set_visible_child_name (GTK_STACK (self->mode_stack), pages[MIN (mode, G_N_ELEMENTS (pages) - 1)]);
    gtk_widget_set_visible (self->start_label, numbers);
    gtk_widget_set_visible (self->start_spin, numbers);
    show_scope (self);
}

static void
on_changed (PeregrineBatchRenameDialog *self)
{
    if (self->loading_fields)
    {
        return;
    }

    /* "Keep Extensions" was for the names as they were. */
    self->keep_extensions = FALSE;
    show_mode (self);
    update (self);
}

static void
on_scope_changed (PeregrineBatchRenameDialog *self)
{
    gboolean whole;

    if (self->loading_fields)
    {
        return;
    }

    whole = g_strcmp0 (adw_toggle_group_get_active_name (ADW_TOGGLE_GROUP (self->scope_toggle)), "whole") == 0;
    if (get_mode (self) == PEREGRINE_RENAME_ADD)
    {
        self->add_whole_name = whole;
    }
    else
    {
        self->replace_whole_name = whole;
    }

    on_changed (self);
}

static void
set_text (GtkWidget    *entry,
          GVariantDict *dict,
          const char   *key,
          const char   *fallback)
{
    const char *text = fallback;

    g_variant_dict_lookup (dict, key, "&s", &text);
    gtk_editable_set_text (GTK_EDITABLE (entry), text);
}

static void
set_choice (GtkWidget    *dropdown,
            GVariantDict *dict,
            const char   *key)
{
    guint32 value = 0;
    guint n = g_list_model_get_n_items (gtk_drop_down_get_model (GTK_DROP_DOWN (dropdown)));

    g_variant_dict_lookup (dict, key, "u", &value);
    gtk_drop_down_set_selected (GTK_DROP_DOWN (dropdown), value < n ? value : 0);
}

static void
set_number (GtkWidget    *spin,
            GVariantDict *dict,
            const char   *key,
            gint64        fallback)
{
    gint64 value = fallback;

    g_variant_dict_lookup (dict, key, "x", &value);
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (spin), (double) value);
}

static gboolean
get_flag (GVariantDict *dict,
          const char   *key,
          gboolean      fallback)
{
    gboolean value = fallback;

    g_variant_dict_lookup (dict, key, "b", &value);

    return value;
}

static void
load_fields (PeregrineBatchRenameDialog *self)
{
    g_autoptr (GVariant) saved = g_settings_get_value (peregrine_preferences_get (), FIELDS_KEY);
    g_auto (GVariantDict) dict;

    g_variant_dict_init (&dict, saved);
    self->loading_fields = TRUE;

    set_choice (self->mode_dropdown, &dict, "mode");
    set_text (self->find_entry, &dict, "find", "");
    set_text (self->replace_entry, &dict, "replace", "");
    gtk_check_button_set_active (GTK_CHECK_BUTTON (self->match_case_check), get_flag (&dict, "match-case", FALSE));
    self->replace_whole_name = get_flag (&dict, "replace-whole-name", TRUE);
    set_text (self->add_entry, &dict, "add-text", "");
    set_choice (self->add_where_dropdown, &dict, "add-where");
    self->add_whole_name = get_flag (&dict, "add-whole-name", FALSE);
    set_choice (self->format_dropdown, &dict, "format");
    set_choice (self->format_where_dropdown, &dict, "format-where");
    set_text (self->custom_format_entry, &dict, "custom-format", "");
    set_number (self->start_spin, &dict, "start-number", 1);
    set_text (self->template_name_entry, &dict, "template-name", "[N]");
    set_text (self->template_extension_entry, &dict, "template-extension", "[E]");
    set_number (self->counter_start_spin, &dict, "counter-start", 1);
    set_number (self->counter_step_spin, &dict, "counter-step", 1);
    set_number (self->counter_digits_spin, &dict, "counter-digits", 1);
    set_choice (self->date_source_dropdown, &dict, "date-source");
    set_choice (self->case_dropdown, &dict, "case");
    set_text (self->then_find_entry, &dict, "then-find", "");
    set_text (self->then_replace_entry, &dict, "then-replace", "");

    self->loading_fields = FALSE;
}

static void
save_fields (PeregrineBatchRenameDialog *self)
{
    g_auto (GVariantBuilder) builder = G_VARIANT_BUILDER_INIT (G_VARIANT_TYPE_VARDICT);

#define ADD(key, value) g_variant_builder_add (&builder, "{sv}", key, value)
    ADD ("mode", g_variant_new_uint32 (get_mode (self)));
    ADD ("find", g_variant_new_string (text_of (self->find_entry)));
    ADD ("replace", g_variant_new_string (text_of (self->replace_entry)));
    ADD ("match-case", g_variant_new_boolean (gtk_check_button_get_active (GTK_CHECK_BUTTON (self->match_case_check))));
    ADD ("replace-whole-name", g_variant_new_boolean (self->replace_whole_name));
    ADD ("add-text", g_variant_new_string (text_of (self->add_entry)));
    ADD ("add-where", g_variant_new_uint32 (selected (self->add_where_dropdown)));
    ADD ("add-whole-name", g_variant_new_boolean (self->add_whole_name));
    ADD ("format", g_variant_new_uint32 (selected (self->format_dropdown)));
    ADD ("format-where", g_variant_new_uint32 (selected (self->format_where_dropdown)));
    ADD ("custom-format", g_variant_new_string (text_of (self->custom_format_entry)));
    ADD ("start-number", g_variant_new_int64 (spin_value (self->start_spin)));
    ADD ("template-name", g_variant_new_string (text_of (self->template_name_entry)));
    ADD ("template-extension", g_variant_new_string (text_of (self->template_extension_entry)));
    ADD ("counter-start", g_variant_new_int64 (spin_value (self->counter_start_spin)));
    ADD ("counter-step", g_variant_new_int64 (spin_value (self->counter_step_spin)));
    ADD ("counter-digits", g_variant_new_int64 (spin_value (self->counter_digits_spin)));
    ADD ("date-source", g_variant_new_uint32 (selected (self->date_source_dropdown)));
    ADD ("case", g_variant_new_uint32 (selected (self->case_dropdown)));
    ADD ("then-find", g_variant_new_string (text_of (self->then_find_entry)));
    ADD ("then-replace", g_variant_new_string (text_of (self->then_replace_entry)));
#undef ADD

    g_settings_set_value (peregrine_preferences_get (), FIELDS_KEY, g_variant_builder_end (&builder));
}

/* Insert ▸ a field, where the cursor is in the last mask used. */

static void
on_mask_focused (GtkEventControllerFocus *controller,
                 gpointer                 user_data)
{
    PeregrineBatchRenameDialog *self = user_data;

    self->last_mask = GTK_EDITABLE (gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (controller)));
}

static void
on_insert (GSimpleAction *action,
           GVariant      *parameter,
           gpointer       user_data)
{
    PeregrineBatchRenameDialog *self = user_data;
    GtkEditable *mask = self->last_mask;
    const char *field = g_variant_get_string (parameter, NULL);
    int start;
    int end;
    int position;

    if (gtk_editable_get_selection_bounds (mask, &start, &end))
    {
        gtk_editable_delete_text (mask, start, end);
    }
    position = gtk_editable_get_position (mask);
    gtk_editable_insert_text (mask, field, -1, &position);
    gtk_widget_grab_focus (GTK_WIDGET (mask));
    gtk_editable_set_position (mask, position);
}

/* Renaming. */

static void
on_renamed (GObject      *source,
            GAsyncResult *result,
            gpointer      user_data)
{
    GWeakRef *parent_ref = user_data;
    g_autoptr (GtkWidget) parent = g_weak_ref_get (parent_ref);
    g_autoptr (PeregrineRenameOutcome) outcome = peregrine_batch_rename_run_finish (result);
    g_autoptr (GString) body = NULL;
    AdwDialog *alert;
    guint n_failures;

    g_weak_ref_clear (parent_ref);
    g_free (parent_ref);

    if (outcome == NULL || outcome->failures->len == 0)
    {
        return;
    }

    n_failures = outcome->failures->len;
    body = g_string_new (NULL);
    for (guint i = 0; i < n_failures && i < MAX_FAILURES_SHOWN; i++)
    {
        PeregrineRenameFailure *failure = g_ptr_array_index (outcome->failures, i);

        if (body->len > 0)
        {
            g_string_append_c (body, '\n');
        }
        /* TRANSLATORS: an item's name, then why it was not renamed. */
        g_string_append_printf (body, P_ ("“%s”: %s"), failure->name, failure->message);
    }
    if (n_failures > MAX_FAILURES_SHOWN)
    {
        g_string_append_c (body, '\n');
        g_string_append_printf (body,
                                g_dngettext (PEREGRINE_GETTEXT_PACKAGE, "And %u more item", "And %u more items",
                                             n_failures - MAX_FAILURES_SHOWN),
                                n_failures - MAX_FAILURES_SHOWN);
    }

    alert = adw_alert_dialog_new (g_dngettext (PEREGRINE_GETTEXT_PACKAGE,
                                               "An Item Could Not Be Renamed",
                                               "Some Items Could Not Be Renamed",
                                               n_failures),
                                  body->str);
    adw_alert_dialog_add_response (ADW_ALERT_DIALOG (alert), "close", P_ ("_OK"));
    g_set_weak_pointer (&open_alert, alert);

    /* Not a reference to the window: it may be closed while renaming. */
    if (parent != NULL && gtk_widget_get_root (parent) != NULL)
    {
        adw_dialog_present (alert, parent);
    }
    else
    {
        g_object_ref_sink (alert);
        g_object_unref (alert);
    }
}

static void
rename_now (PeregrineBatchRenameDialog *self)
{
    g_autoptr (GPtrArray) locations = g_ptr_array_new ();
    g_autoptr (GPtrArray) names = g_ptr_array_new ();
    GWeakRef *parent_ref = g_new0 (GWeakRef, 1);

    g_autoptr (GObject) parent = g_weak_ref_get (&self->parent);

    g_weak_ref_init (parent_ref, parent);
    for (guint i = 0; i < self->items->len; i++)
    {
        Item *item = g_ptr_array_index (self->items, i);

        if (g_strcmp0 (item->name, self->new_names[i]) != 0)
        {
            g_ptr_array_add (locations, item->location);
            g_ptr_array_add (names, self->new_names[i]);
        }
    }

    self->renaming = TRUE;
    save_fields (self);
    peregrine_batch_rename_run_async ((GFile **) locations->pdata,
                                      (const char * const *) names->pdata,
                                      locations->len, TRUE, NULL,
                                      on_renamed, parent_ref);
    adw_dialog_force_close (ADW_DIALOG (self));
}

static void
on_extension_response (AdwAlertDialog *alert,
                       const char     *response,
                       gpointer        user_data)
{
    PeregrineBatchRenameDialog *self = user_data;

    if (g_strcmp0 (response, ALERT_USE) == 0)
    {
        if (self->can_rename)
        {
            rename_now (self);
        }
        return;
    }

    if (g_strcmp0 (response, ALERT_KEEP) != 0)
    {
        return;
    }

    /* The old extensions back: the names may now clash, so look again,
     * and rename only if nothing does. */
    self->keep_extensions = TRUE;
    update (self);
    if (self->can_rename)
    {
        rename_now (self);
    }
}

static void
ask_about_extensions (PeregrineBatchRenameDialog *self,
                      guint                       n_changing)
{
    g_autofree char *heading = g_strdup_printf (g_dngettext (PEREGRINE_GETTEXT_PACKAGE,
                                                             "Change the Extension of %u Item?",
                                                             "Change the Extensions of %u Items?",
                                                             n_changing),
                                                n_changing);
    AdwDialog *alert = adw_alert_dialog_new (heading,
                                             P_ ("The files may then open in a different app."));

    adw_alert_dialog_add_responses (ADW_ALERT_DIALOG (alert),
                                    "cancel", P_ ("_Cancel"),
                                    ALERT_KEEP, P_ ("_Keep Extensions"),
                                    ALERT_USE, P_ ("_Use New Extensions"),
                                    NULL);
    adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (alert), ALERT_KEEP, ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response (ADW_ALERT_DIALOG (alert), ALERT_KEEP);
    adw_alert_dialog_set_close_response (ADW_ALERT_DIALOG (alert), "cancel");
    g_signal_connect_object (alert, "response", G_CALLBACK (on_extension_response), self, G_CONNECT_DEFAULT);
    g_set_weak_pointer (&open_alert, alert);

    adw_dialog_present (alert, GTK_WIDGET (self));
}

static void
on_rename (PeregrineBatchRenameDialog *self)
{
    guint n_changing = 0;

    update (self);
    if (!self->can_rename)
    {
        return;
    }

    if (g_settings_get_boolean (peregrine_preferences_get (),
                                PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE))
    {
        for (guint i = 0; i < self->items->len; i++)
        {
            Item *item = g_ptr_array_index (self->items, i);

            n_changing += peregrine_rename_extension_changes (item->name, self->new_names[i], item->is_folder);
        }
    }

    if (n_changing > 0)
    {
        ask_about_extensions (self, n_changing);
    }
    else
    {
        rename_now (self);
    }
}

static void
on_cancel (PeregrineBatchRenameDialog *self)
{
    adw_dialog_close (ADW_DIALOG (self));
}

/* The dialog. */

static void
on_closed (PeregrineBatchRenameDialog *self)
{
    if (!self->renaming)
    {
        save_fields (self);
    }
    g_cancellable_cancel (self->cancellable);
    stop_watching_folders (self);
}

static void
peregrine_batch_rename_dialog_dispose (GObject *object)
{
    PeregrineBatchRenameDialog *self = PEREGRINE_BATCH_RENAME_DIALOG (object);

    g_cancellable_cancel (self->cancellable);
    stop_watching_folders (self);
    if (open_dialog == self)
    {
        open_dialog = NULL;
    }

    G_OBJECT_CLASS (peregrine_batch_rename_dialog_parent_class)->dispose (object);
}

static void
peregrine_batch_rename_dialog_finalize (GObject *object)
{
    PeregrineBatchRenameDialog *self = PEREGRINE_BATCH_RENAME_DIALOG (object);

    g_clear_object (&self->builder);
    g_clear_pointer (&self->items, g_ptr_array_unref);
    g_clear_object (&self->rows);
    g_clear_pointer (&self->opened, g_date_time_unref);
    g_weak_ref_clear (&self->parent);
    g_clear_pointer (&self->existing, g_hash_table_unref);
    g_clear_pointer (&self->waiting, g_hash_table_unref);
    g_clear_object (&self->cancellable);
    g_clear_pointer (&self->new_names, g_strfreev);
    g_clear_pointer (&self->problems, g_free);

    G_OBJECT_CLASS (peregrine_batch_rename_dialog_parent_class)->finalize (object);
}

static void
peregrine_batch_rename_dialog_class_init (PeregrineBatchRenameDialogClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->dispose = peregrine_batch_rename_dialog_dispose;
    object_class->finalize = peregrine_batch_rename_dialog_finalize;
}

static void
peregrine_batch_rename_dialog_init (PeregrineBatchRenameDialog *self)
{
    self->items = g_ptr_array_new_with_free_func (item_free);
    self->rows = g_list_store_new (PEREGRINE_TYPE_BATCH_RENAME_ROW);
    self->existing = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
                                            (GDestroyNotify) g_hash_table_unref);
    self->waiting = g_hash_table_new_full (g_direct_hash, g_direct_equal,
                                           (GDestroyNotify) nautilus_directory_unref, g_free);
    self->cancellable = g_cancellable_new ();
    g_weak_ref_init (&self->parent, NULL);
}

#define UI_RESOURCE "/io/github/dashtory/Peregrine/ui/peregrine-batch-rename-dialog.ui"

static GtkWidget *
take (PeregrineBatchRenameDialog *self,
      const char                 *name)
{
    GObject *object = gtk_builder_get_object (self->builder, name);

    g_assert (object != NULL);

    return GTK_WIDGET (object);
}

static void
connect_changed (PeregrineBatchRenameDialog *self,
                 GtkWidget                  *widget)
{
    if (GTK_IS_EDITABLE (widget) && !GTK_IS_SPIN_BUTTON (widget))
    {
        g_signal_connect_swapped (widget, "changed", G_CALLBACK (on_changed), self);
    }
    else if (GTK_IS_SPIN_BUTTON (widget))
    {
        g_signal_connect_swapped (widget, "value-changed", G_CALLBACK (on_changed), self);
    }
    else if (GTK_IS_DROP_DOWN (widget))
    {
        g_signal_connect_swapped (widget, "notify::selected", G_CALLBACK (on_changed), self);
    }
    else if (GTK_IS_CHECK_BUTTON (widget))
    {
        g_signal_connect_swapped (widget, "notify::active", G_CALLBACK (on_changed), self);
    }
    else
    {
        g_assert_not_reached ();
    }
}

static void
build (PeregrineBatchRenameDialog *self)
{
    static const char * const fields[] =
    {
        "mode_dropdown", "find_entry", "replace_entry", "match_case_check", "add_entry",
        "add_where_dropdown", "format_dropdown", "format_where_dropdown", "custom_format_entry",
        "start_spin", "template_name_entry", "template_extension_entry", "counter_start_spin",
        "counter_step_spin", "counter_digits_spin", "date_source_dropdown", "case_dropdown",
        "then_find_entry", "then_replace_entry",
    };
    const GActionEntry actions[] =
    {
        { .name = "insert", .activate = on_insert, .parameter_type = "s" },
    };
    g_autoptr (GSimpleActionGroup) group = g_simple_action_group_new ();
    g_autoptr (GError) error = NULL;
    GtkWidget *content;

    self->builder = gtk_builder_new ();
    gtk_builder_set_translation_domain (self->builder, PEREGRINE_GETTEXT_PACKAGE);
    if (!gtk_builder_add_from_resource (self->builder, UI_RESOURCE, &error))
    {
        g_error ("Could not build the batch rename dialog: %s", error->message);
    }

    content = take (self, "content");
    self->rename_button = take (self, "rename_button");
    self->mode_dropdown = take (self, "mode_dropdown");
    self->mode_stack = take (self, "mode_stack");
    self->find_entry = take (self, "find_entry");
    self->replace_entry = take (self, "replace_entry");
    self->match_case_check = take (self, "match_case_check");
    self->add_entry = take (self, "add_entry");
    self->add_where_dropdown = take (self, "add_where_dropdown");
    self->format_dropdown = take (self, "format_dropdown");
    self->format_where_dropdown = take (self, "format_where_dropdown");
    self->custom_format_entry = take (self, "custom_format_entry");
    self->start_label = take (self, "start_label");
    self->start_spin = take (self, "start_spin");
    self->template_name_entry = take (self, "template_name_entry");
    self->template_extension_entry = take (self, "template_extension_entry");
    self->counter_start_spin = take (self, "counter_start_spin");
    self->counter_step_spin = take (self, "counter_step_spin");
    self->counter_digits_spin = take (self, "counter_digits_spin");
    self->date_source_dropdown = take (self, "date_source_dropdown");
    self->case_dropdown = take (self, "case_dropdown");
    self->then_find_entry = take (self, "then_find_entry");
    self->then_replace_entry = take (self, "then_replace_entry");
    self->template_error_label = take (self, "template_error_label");
    self->scope_row = take (self, "scope_row");
    self->scope_toggle = take (self, "scope_toggle");
    self->example_label = take (self, "example_label");
    self->rows_view = take (self, "rows_view");

    adw_dialog_set_child (ADW_DIALOG (self), content);
    adw_dialog_set_content_width (ADW_DIALOG (self), 640);
    adw_dialog_set_content_height (ADW_DIALOG (self), 680);
    adw_dialog_set_default_widget (ADW_DIALOG (self), self->rename_button);

    g_signal_connect_swapped (take (self, "cancel_button"), "clicked", G_CALLBACK (on_cancel), self);
    g_signal_connect_swapped (self->rename_button, "clicked", G_CALLBACK (on_rename), self);
    g_signal_connect_swapped (self->scope_toggle, "notify::active-name", G_CALLBACK (on_scope_changed), self);
    for (guint i = 0; i < G_N_ELEMENTS (fields); i++)
    {
        connect_changed (self, take (self, fields[i]));
    }
    g_signal_connect (self, "closed", G_CALLBACK (on_closed), NULL);

    for (guint i = 0; i < 2; i++)
    {
        GtkWidget *mask = i == 0 ? self->template_name_entry : self->template_extension_entry;
        GtkEventController *focus = gtk_event_controller_focus_new ();

        g_signal_connect (focus, "enter", G_CALLBACK (on_mask_focused), self);
        gtk_widget_add_controller (mask, focus);
    }
    self->last_mask = GTK_EDITABLE (self->template_name_entry);

    g_action_map_add_action_entries (G_ACTION_MAP (group), actions, G_N_ELEMENTS (actions), self);
    gtk_widget_insert_action_group (GTK_WIDGET (self), "rename", G_ACTION_GROUP (group));

    {
        GtkListItemFactory *factory = GTK_LIST_ITEM_FACTORY (gtk_builder_get_object (self->builder, "row_factory"));
        g_autoptr (GtkNoSelection) selection = gtk_no_selection_new (G_LIST_MODEL (g_object_ref (self->rows)));

        g_signal_connect (factory, "setup", G_CALLBACK (on_row_setup), NULL);
        g_signal_connect (factory, "bind", G_CALLBACK (on_row_bind), NULL);
        gtk_list_view_set_model (GTK_LIST_VIEW (self->rows_view), GTK_SELECTION_MODEL (selection));
    }
}

static GDateTime *
date_from_unix (gint64 seconds)
{
    return seconds > 0 ? g_date_time_new_from_unix_local (seconds) : NULL;
}

static char *
folder_name (NautilusFile *folder)
{
    return folder != NULL ? g_strdup (nautilus_file_get_display_name (folder)) : g_strdup ("");
}

static void
add_item (PeregrineBatchRenameDialog *self,
          NautilusFile               *file)
{
    Item *item = g_new0 (Item, 1);
    g_autoptr (NautilusFile) parent = nautilus_file_get_parent (file);
    g_autoptr (NautilusFile) grandparent = parent != NULL ? nautilus_file_get_parent (parent) : NULL;
    g_autoptr (GFile) parent_location = NULL;

    item->file = nautilus_file_ref (file);
    item->location = nautilus_file_get_location (file);
    item->name = g_strdup (nautilus_file_get_display_name (file));
    item->is_folder = nautilus_file_is_directory (file);
    item->parent_name = folder_name (parent);
    item->grandparent_name = folder_name (grandparent);
    parent_location = g_file_get_parent (item->location);
    item->folder = parent_location != NULL ? g_file_get_uri (parent_location) : g_strdup ("");
    item->modified = date_from_unix (nautilus_file_get_mtime (file));
    item->created = date_from_unix (nautilus_file_get_btime (file));

    g_ptr_array_add (self->items, item);
}

static GtkWidget *
first_field (PeregrineBatchRenameDialog *self)
{
    switch (get_mode (self))
    {
        case PEREGRINE_RENAME_ADD:
        {
            return self->add_entry;
        }

        case PEREGRINE_RENAME_FORMAT:
        {
            return self->format_dropdown;
        }

        case PEREGRINE_RENAME_TEMPLATE:
        {
            return self->template_name_entry;
        }

        case PEREGRINE_RENAME_REPLACE:
        default:
        {
            return self->find_entry;
        }
    }
}

gboolean
peregrine_batch_rename_present (GList     *selection,
                                GtkWidget *parent)
{
    PeregrineBatchRenameDialog *self;
    g_autofree char *title = NULL;
    g_autoptr (GHashTable) seen = g_hash_table_new (g_direct_hash, g_direct_equal);

    g_return_val_if_fail (GTK_IS_WIDGET (parent), FALSE);

    self = g_object_new (PEREGRINE_TYPE_BATCH_RENAME_DIALOG, NULL);
    build (self);

    for (GList *l = selection; l != NULL; l = l->next)
    {
        if (g_hash_table_add (seen, l->data))
        {
            add_item (self, l->data);
        }
    }

    g_weak_ref_set (&self->parent, parent);
    self->opened = fixed_now != NULL ? g_date_time_ref (fixed_now) : g_date_time_new_now_local ();
    self->use_24_hour = peregrine_desktop_keys_uses_24_hour_clock ();

    title = g_strdup_printf (g_dngettext (PEREGRINE_GETTEXT_PACKAGE, "Rename %u Item", "Rename %u Items",
                                          self->items->len),
                             self->items->len);
    adw_dialog_set_title (ADW_DIALOG (self), title);

    load_fields (self);
    show_mode (self);
    /* The dialog opens with the cursor in the mode's first field. */
    adw_dialog_set_focus (ADW_DIALOG (self), first_field (self));
    watch_folders (self);
    update (self);

    g_set_weak_pointer (&open_dialog, self);
    adw_dialog_present (ADW_DIALOG (self), parent);

    return TRUE;
}

/* For tests. */

PeregrineBatchRenameDialog *
peregrine_batch_rename_get_dialog (void)
{
    return open_dialog;
}

GtkWidget *
peregrine_batch_rename_dialog_get_widget (PeregrineBatchRenameDialog *self,
                                          const char                 *name)
{
    return GTK_WIDGET (gtk_builder_get_object (self->builder, name));
}

gboolean
peregrine_batch_rename_dialog_can_rename (PeregrineBatchRenameDialog *self)
{
    return self->can_rename;
}

const char * const *
peregrine_batch_rename_dialog_get_new_names (PeregrineBatchRenameDialog *self)
{
    return (const char * const *) self->new_names;
}

PeregrineRenameProblem
peregrine_batch_rename_dialog_get_problem (PeregrineBatchRenameDialog *self,
                                           guint                       index)
{
    g_return_val_if_fail (index < self->items->len, PEREGRINE_RENAME_PROBLEM_NONE);

    return self->problems[index];
}

gboolean
peregrine_batch_rename_dialog_is_ready (PeregrineBatchRenameDialog *self)
{
    PeregrineRenameParams params;

    fill_params (self, &params);

    return is_ready (self, &params);
}

AdwDialog *
peregrine_batch_rename_get_alert (void)
{
    return open_alert;
}

void
peregrine_batch_rename_set_now (GDateTime *now)
{
    g_clear_pointer (&fixed_now, g_date_time_unref);
    fixed_now = now != NULL ? g_date_time_ref (now) : NULL;
}

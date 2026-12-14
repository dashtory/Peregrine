/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-inline-rename.h"

#include <glib/gi18n.h>

#include "nautilus-directory.h"
#include "nautilus-file.h"
#include "nautilus-file-operations.h"
#include "nautilus-file-private.h"
#include "nautilus-filename-utilities.h"
#include "nautilus-filename-validator.h"
#include "nautilus-global-preferences.h"
#include "nautilus-grid-cell.h"
#include "nautilus-grid-view.h"
#include "nautilus-list-base.h"
#include "nautilus-list-base-private.h"
#include "nautilus-list-view.h"
#include "nautilus-name-cell.h"
#include "nautilus-view-cell.h"
#include "nautilus-view-item.h"
#include "nautilus-view-model.h"

#include "peregrine.h"
#include "peregrine-preferences.h"

/* A file is renamed where its name is drawn: the name becomes a text
 * field of the same font, the part before the extension selected. Return
 * renames, Escape keeps the old name, and so does a name that cannot be
 * used when the pointer goes elsewhere; a click elsewhere renames.
 *
 * The field is not put in the cell: the cell's own click, drag and
 * rubberband gestures (and, in the grid, peregrine-grid-hit.c, which
 * leaves only the icon and the name's text to the pointer) would take the
 * presses meant for the text. It lies in the view's overlay, above the
 * scrolled list, and follows the name on every frame: rows are recycled
 * while the list scrolls or folders open in the tree, so the name is looked
 * up again through the view item each time. While the name is out of
 * sight the field hides; when the file leaves the view (another folder,
 * moved, deleted) the rename ends without a change.
 *
 * Shortcuts that the window and the view handle before the field sees a
 * key (the application's accelerators, such as Ctrl+Z for the file undo,
 * and the view's Space for the preview window) are paused while the field
 * is open, so the keys edit the text.
 *
 * Tab and Shift+Tab keep the name and go on to the next or previous file,
 * round the ends of the list; a name that changes, adds or takes off the
 * extension is asked about first. */

#define RENAME_KEY "peregrine-inline-rename"
/* Room left between the field's text and the name's text: the field's
 * border and padding in peregrine.css. */
#define FIELD_INSET 3

typedef struct
{
    NautilusListBase *list_base;
    GtkWidget *overlay;
    GtkWidget *field;
    GtkWidget *feedback;
    GtkWidget *feedback_label;
    GtkWidget *label;
    GtkWidget *root;
    GtkEventController *outside_click;
    GPtrArray *paused;

    NautilusFile *file;
    NautilusViewItem *item;
    NautilusFilenameValidator *validator;
    NautilusRenameCallback callback;
    gpointer callback_data;
    char *original_name;

    guint tick_id;
    guint leave_id;
    gboolean grid;
    gboolean visible;
    gboolean focused;
    gboolean ending;
    /* Tab (+1) or Shift+Tab (-1): where to go once the name is in. */
    int advance;
    /* The question about the extension, while it is open. */
    AdwDialog *alert;
    /* The name in the field was asked about already. */
    gboolean extension_checked;
    /* Where the name's text is, and how far the field may grow, in the
     * overlay's coordinates. */
    graphene_rect_t name;
    graphene_rect_t room;
    guint name_lines;
} Rename;

static void end_rename (Rename  *self,
                        gboolean keep_focus);

static Rename *
get_rename (NautilusListBase *list_base)
{
    return list_base != NULL ? g_object_get_data (G_OBJECT (list_base), RENAME_KEY) : NULL;
}

/* The name's label in a list or grid cell: the first label in the box that
 * holds the name (upstream's "column-name-labels-box" in the list,
 * "icon-ui-labels-box" in the grid). */
static GtkWidget *
find_first_label (GtkWidget *widget)
{
    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found;

        if (GTK_IS_LABEL (child))
        {
            return child;
        }

        found = find_first_label (child);
        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static GtkWidget *
find_name_label (GtkWidget *widget)
{
    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found;

        if (gtk_widget_has_css_class (child, "column-name-labels-box") ||
            gtk_widget_has_css_class (child, "icon-ui-labels-box"))
        {
            return find_first_label (child);
        }

        found = find_name_label (child);
        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

/* The list or grid that scrolls under the overlay: its bounds are what can
 * be seen of the rows. In the list, the column headers lie outside it. */
static GtkWidget *
find_scrolling_list (GtkWidget *widget)
{
    for (; widget != NULL; widget = gtk_widget_get_parent (widget))
    {
        if (GTK_IS_LIST_VIEW (widget) || GTK_IS_GRID_VIEW (widget))
        {
            return widget;
        }
    }

    return NULL;
}

static void
set_label (Rename    *self,
           GtkWidget *label)
{
    if (self->label == label)
    {
        return;
    }

    if (self->label != NULL)
    {
        gtk_widget_set_opacity (self->label, 1.0);
    }
    g_set_weak_pointer (&self->label, label);
    if (self->label != NULL)
    {
        /* The field may be narrower than a name of several lines. */
        gtk_widget_set_opacity (self->label, 0.0);
    }
}

/* Finds the name of the file being renamed and where it is now. */
static gboolean
locate_name (Rename *self)
{
    GtkWidget *cell = nautilus_view_item_get_item_ui (self->item);
    GtkWidget *label = cell != NULL ? find_name_label (cell) : NULL;
    GtkWidget *list = label != NULL ? find_scrolling_list (label) : NULL;
    graphene_rect_t name;
    graphene_rect_t in_list;
    graphene_rect_t room;
    GtkWidget *room_widget;

    if (list == NULL || !gtk_widget_get_mapped (label) ||
        !gtk_widget_compute_bounds (label, self->overlay, &name) ||
        !gtk_widget_compute_bounds (label, list, &in_list) ||
        in_list.origin.y < 0 ||
        in_list.origin.y + in_list.size.height > gtk_widget_get_height (list))
    {
        set_label (self, NULL);
        return FALSE;
    }

    /* In the list the field may grow up to the end of the name's column;
     * in the grid, across the item's column. */
    room_widget = self->grid ? cell : gtk_widget_get_parent (label);
    if (!gtk_widget_compute_bounds (room_widget, self->overlay, &room))
    {
        set_label (self, NULL);
        return FALSE;
    }

    set_label (self, label);
    self->name = name;
    self->room = room;
    self->name_lines = MAX (1, pango_layout_get_line_count (gtk_label_get_layout (GTK_LABEL (label))));

    return TRUE;
}

static gboolean
on_get_child_position (GtkOverlay   *overlay,
                       GtkWidget    *widget,
                       GdkRectangle *allocation,
                       Rename       *self)
{
    int natural_width;
    int height;
    double line_height;
    double min_width;
    double max_width;
    double width;
    double x;
    double y;

    if (widget != self->field)
    {
        return FALSE;
    }

    gtk_widget_measure (widget, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &natural_width, NULL, NULL);
    gtk_widget_measure (widget, GTK_ORIENTATION_VERTICAL, -1, NULL, &height, NULL, NULL);

    if (self->grid)
    {
        min_width = MIN (self->name.size.width + 2 * FIELD_INSET, self->room.size.width);
        max_width = self->room.size.width;
        width = CLAMP (natural_width, min_width, max_width);
        x = self->name.origin.x + self->name.size.width / 2 - width / 2;
        x = CLAMP (x, self->room.origin.x, self->room.origin.x + self->room.size.width - width);
        /* Over the name's first line. */
        line_height = self->name.size.height / self->name_lines;
        y = self->name.origin.y + (line_height - height) / 2;
    }
    else
    {
        x = self->name.origin.x - FIELD_INSET;
        max_width = self->room.origin.x + self->room.size.width - x;
        min_width = MIN (self->name.size.width + 2 * FIELD_INSET, max_width);
        width = CLAMP (natural_width, min_width, max_width);
        y = self->name.origin.y + (self->name.size.height - height) / 2;
    }

    allocation->x = round (x);
    allocation->y = round (y);
    allocation->width = MAX (1, round (width));
    allocation->height = height;

    return TRUE;
}

static void
select_name (Rename *self)
{
    const char *text = gtk_editable_get_text (GTK_EDITABLE (self->field));

    if (nautilus_file_is_regular_file (self->file))
    {
        /* The name without its extension. */
        gtk_editable_select_region (GTK_EDITABLE (self->field), 0,
                                    nautilus_filename_get_extension_char_offset (text));
    }
    else
    {
        gtk_editable_select_region (GTK_EDITABLE (self->field), 0, -1);
    }
}

static gboolean
on_tick (GtkWidget     *overlay,
         GdkFrameClock *clock,
         gpointer       user_data)
{
    Rename *self = user_data;
    NautilusViewModel *model = nautilus_list_base_get_model (self->list_base);
    graphene_rect_t old_name = self->name;
    graphene_rect_t old_room = self->room;
    gboolean visible;

    if (model == NULL || nautilus_view_model_get_item_for_file (model, self->file) != self->item ||
        nautilus_file_is_gone (self->file))
    {
        /* The file left the view: another folder, moved, deleted. */
        self->tick_id = 0;
        end_rename (self, FALSE);
        return G_SOURCE_REMOVE;
    }

    visible = locate_name (self);
    if (visible != self->visible)
    {
        self->visible = visible;
        gtk_widget_set_child_visible (self->field, visible);
        gtk_widget_queue_allocate (overlay);
    }
    else if (visible && (!graphene_rect_equal (&old_name, &self->name) ||
                         !graphene_rect_equal (&old_room, &self->room)))
    {
        gtk_widget_queue_allocate (overlay);
    }

    if (visible && !self->focused && gtk_widget_get_mapped (self->field) &&
        gtk_widget_grab_focus (self->field))
    {
        self->focused = TRUE;
        select_name (self);
    }

    if (gtk_widget_get_visible (self->feedback))
    {
        gtk_popover_present (GTK_POPOVER (self->feedback));
    }

    return G_SOURCE_CONTINUE;
}

/* Shortcuts handled on the way down to the field, before it sees a key. */
static void
pause_shortcuts (Rename *self)
{
    for (GtkWidget *widget = self->overlay; widget != NULL; widget = gtk_widget_get_parent (widget))
    {
        g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

        for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
        {
            g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

            if (GTK_IS_SHORTCUT_CONTROLLER (controller) &&
                gtk_event_controller_get_propagation_phase (controller) == GTK_PHASE_CAPTURE)
            {
                gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_NONE);
                g_ptr_array_add (self->paused, g_object_ref (controller));
            }
        }
    }
}

static void
resume_shortcuts (Rename *self)
{
    for (guint i = 0; i < self->paused->len; i++)
    {
        gtk_event_controller_set_propagation_phase (g_ptr_array_index (self->paused, i), GTK_PHASE_CAPTURE);
    }
    g_ptr_array_set_size (self->paused, 0);
}

static void
rename_free (Rename *self)
{
    self->ending = TRUE;
    g_clear_handle_id (&self->leave_id, g_source_remove);

    if (self->overlay != NULL)
    {
        if (self->tick_id != 0)
        {
            gtk_widget_remove_tick_callback (self->overlay, self->tick_id);
        }
        g_signal_handlers_disconnect_by_data (self->overlay, self);
    }
    set_label (self, NULL);
    resume_shortcuts (self);
    g_ptr_array_unref (self->paused);

    if (self->root != NULL && self->outside_click != NULL)
    {
        gtk_widget_remove_controller (self->root, self->outside_click);
    }
    g_clear_weak_pointer (&self->root);
    g_clear_weak_pointer (&self->outside_click);

    if (self->alert != NULL)
    {
        /* The file went away while the question was open. */
        g_signal_handlers_disconnect_by_data (self->alert, self);
        adw_dialog_force_close (self->alert);
        g_clear_weak_pointer (&self->alert);
    }

    if (self->field != NULL)
    {
        g_signal_handlers_disconnect_by_data (self->field, self);
        g_clear_pointer (&self->feedback, gtk_widget_unparent);
        if (self->overlay != NULL && gtk_widget_get_parent (self->field) == self->overlay)
        {
            gtk_overlay_remove_overlay (GTK_OVERLAY (self->overlay), self->field);
        }
    }
    g_clear_weak_pointer (&self->field);
    g_clear_weak_pointer (&self->overlay);

    /* Not now: this may run from the validator's own "name-accepted". */
    g_signal_handlers_disconnect_by_data (self->validator, self);
    g_idle_add_once ((GSourceOnceFunc) g_object_unref, g_steal_pointer (&self->validator));
    g_clear_object (&self->file);
    g_clear_object (&self->item);
    g_free (self->original_name);
    g_free (self);
}

static void
end_rename (Rename   *self,
            gboolean  keep_focus)
{
    NautilusListBase *list_base = self->list_base;
    gboolean had_focus;

    if (self->ending)
    {
        return;
    }
    self->ending = TRUE;

    had_focus = self->field != NULL && gtk_widget_is_focus (self->field);
    if (keep_focus && had_focus)
    {
        /* Back to the file, so the keyboard goes on from there; before the
         * field goes, so GTK never loses the focus. */
        gtk_widget_grab_focus (GTK_WIDGET (list_base));
    }

    g_object_set_data (G_OBJECT (list_base), RENAME_KEY, NULL);
}

static void
accept_name (Rename     *self,
             const char *name,
             gboolean    keep_focus)
{
    NautilusRenameCallback callback = self->callback;
    gpointer callback_data = self->callback_data;
    g_autoptr (NautilusFile) file = g_object_ref (self->file);
    gboolean changed = g_strcmp0 (name, self->original_name) != 0;

    end_rename (self, keep_focus);

    if (changed)
    {
        callback (file, name, callback_data);
    }
}

static guint
find_position (Rename *self)
{
    GListModel *model = G_LIST_MODEL (nautilus_list_base_get_model (self->list_base));
    guint n_items = model != NULL ? g_list_model_get_n_items (model) : 0;

    for (guint i = 0; i < n_items; i++)
    {
        g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, i);
        g_autoptr (GObject) item = gtk_tree_list_row_get_item (row);

        if (item == G_OBJECT (self->item))
        {
            return i;
        }
    }

    return GTK_INVALID_LIST_POSITION;
}

/* Tab or Shift+Tab: @name is in; on to the next or previous row, round the
 * ends of the list, and rename that one. */
static void
move_on (Rename     *self,
         const char *name)
{
    NautilusListBase *list_base = self->list_base;
    NautilusRenameCallback callback = self->callback;
    gpointer callback_data = self->callback_data;
    GListModel *model = G_LIST_MODEL (nautilus_list_base_get_model (list_base));
    guint n_items = model != NULL ? g_list_model_get_n_items (model) : 0;
    guint position = find_position (self);
    g_autoptr (NautilusFile) file = g_object_ref (self->file);
    g_autoptr (NautilusFile) next_file = NULL;
    g_autofree char *new_name = g_strdup (name);
    gboolean changed = g_strcmp0 (name, self->original_name) != 0;
    guint next;

    if (position == GTK_INVALID_LIST_POSITION || n_items < 2)
    {
        accept_name (self, new_name, TRUE);
        return;
    }

    next = (position + n_items + self->advance) % n_items;
    {
        g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, next);
        g_autoptr (NautilusViewItem) item = gtk_tree_list_row_get_item (row);

        if (item != NULL && nautilus_view_item_get_file (item) != NULL)
        {
            next_file = g_object_ref (nautilus_view_item_get_file (item));
        }
    }
    if (next_file == NULL)
    {
        accept_name (self, new_name, TRUE);
        return;
    }

    end_rename (self, TRUE);

    if (changed)
    {
        /* Not through the callback: upstream's selects the renamed file
         * once the view sees the change, which would take the selection
         * back from the next one. Undo is the same. */
        g_autoptr (GFile) location = nautilus_file_get_location (file);

        nautilus_file_operations_rename (location, new_name, GTK_WIDGET (list_base), NULL, NULL, NULL);
    }

    nautilus_list_base_set_cursor (list_base, next, TRUE, TRUE);
    peregrine_inline_rename_start (list_base, next_file, callback, callback_data);
}

static void
finish (Rename     *self,
        const char *name,
        gboolean    keep_focus)
{
    if (self->advance != 0)
    {
        move_on (self, name);
    }
    else
    {
        accept_name (self, name, keep_focus);
    }
}

static gboolean
same_extension (const char *a,
                const char *b)
{
    g_autofree char *folded_a = g_utf8_casefold (nautilus_filename_get_extension (a), -1);
    g_autofree char *folded_b = g_utf8_casefold (nautilus_filename_get_extension (b), -1);

    /* Case aside: file types are matched on it either way. */
    return g_strcmp0 (folded_a, folded_b) == 0;
}

/* An extension for a response's label, whose underscores mark the
 * mnemonic. */
static char *
escape_underscores (const char *extension)
{
    g_auto (GStrv) parts = g_strsplit (extension, "_", -1);

    return g_strjoinv ("__", parts);
}

static void
on_alert_closed (AdwDialog        *dialog,
                 NautilusListBase *list_base)
{
    Rename *open = get_rename (list_base);

    /* The keyboard back to the field still open (a kept name that is taken,
     * the next file after Tab), else to the files. */
    if (open != NULL && open->field != NULL)
    {
        gtk_widget_grab_focus (open->field);
    }
    else
    {
        gtk_widget_grab_focus (GTK_WIDGET (list_base));
    }
}

static void
on_alert_response (AdwAlertDialog *dialog,
                   const char     *response,
                   Rename         *self)
{
    g_autofree char *name = g_strdup (g_object_get_data (G_OBJECT (dialog), "name"));
    g_autofree char *base = NULL;
    g_autofree char *kept = NULL;
    int advance = self->advance;

    g_signal_handlers_disconnect_by_data (dialog, self);
    g_clear_weak_pointer (&self->alert);

    if (g_strcmp0 (response, "use") == 0)
    {
        finish (self, name, TRUE);
        return;
    }

    /* Keep: the typed name with the old extension, or without the one
     * added. */
    base = nautilus_filename_strip_extension (name);
    kept = g_strconcat (base, nautilus_filename_get_extension (self->original_name), NULL);
    if (g_strcmp0 (kept, self->original_name) == 0)
    {
        if (advance != 0)
        {
            move_on (self, kept);
        }
        else
        {
            end_rename (self, TRUE);
        }
        return;
    }

    /* It may be taken: checked as Return checks a name. */
    gtk_editable_set_text (GTK_EDITABLE (self->field), kept);
    self->advance = advance;
    self->extension_checked = TRUE;
    nautilus_filename_validator_try_accept (self->validator);
}

/* Asks before a name changes, adds or takes off the extension: the file
 * may open in another application. */
static void
ask_about_extension (Rename     *self,
                     const char *name)
{
    const char *old_extension = nautilus_filename_get_extension (self->original_name);
    const char *new_extension = nautilus_filename_get_extension (name);
    g_autofree char *old_label = escape_underscores (old_extension);
    g_autofree char *new_label = escape_underscores (new_extension);
    g_autofree char *heading = NULL;
    g_autofree char *keep = NULL;
    g_autofree char *use = NULL;
    AdwDialog *dialog;

    if (*old_extension == '\0')
    {
        heading = g_strdup_printf (P_ ("Add the extension “%s” to the name?"),
                                   new_extension);
        keep = g_strdup (P_ ("_Don't Add"));
        use = g_strdup (P_ ("_Add"));
    }
    else if (*new_extension == '\0')
    {
        heading = g_strdup_printf (P_ ("Remove the extension “%s”?"), old_extension);
        /* TRANSLATORS: %s is an extension, such as ".txt". */
        keep = g_strdup_printf (P_ ("_Keep %s"), old_label);
        use = g_strdup (P_ ("_Remove"));
    }
    else
    {
        heading = g_strdup_printf (P_ ("Change the extension from “%s” to “%s”?"),
                                   old_extension, new_extension);
        keep = g_strdup_printf (P_ ("_Keep %s"), old_label);
        /* TRANSLATORS: %s is an extension, such as ".md". */
        use = g_strdup_printf (P_ ("_Use %s"), new_label);
    }

    dialog = adw_alert_dialog_new (heading,
                                   P_ ("The file may then open in a different app."));
    adw_alert_dialog_add_responses (ADW_ALERT_DIALOG (dialog),
                                    "keep", keep,
                                    "use", use,
                                    NULL);
    adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dialog), "keep", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response (ADW_ALERT_DIALOG (dialog), "keep");
    adw_alert_dialog_set_close_response (ADW_ALERT_DIALOG (dialog), "keep");
    g_object_set_data_full (G_OBJECT (dialog), "name", g_strdup (name), g_free);
    g_signal_connect (dialog, "response", G_CALLBACK (on_alert_response), self);
    g_signal_connect_object (dialog, "closed", G_CALLBACK (on_alert_closed), self->list_base, G_CONNECT_DEFAULT);
    g_set_weak_pointer (&self->alert, dialog);

    adw_dialog_present (dialog, GTK_WIDGET (self->list_base));
}

/* A name that can be used is in: ask about the extension if it changes,
 * then rename. */
static void
commit (Rename     *self,
        const char *name,
        gboolean    keep_focus)
{
    if (g_strcmp0 (name, self->original_name) != 0 &&
        !self->extension_checked &&
        !nautilus_file_is_directory (self->file) &&
        !same_extension (name, self->original_name) &&
        g_settings_get_boolean (peregrine_preferences_get (),
                                PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE))
    {
        ask_about_extension (self, name);
        return;
    }

    finish (self, name, keep_focus);
}

static void
on_name_accepted (NautilusFilenameValidator *validator,
                  Rename                    *self)
{
    g_autofree char *name = nautilus_filename_validator_get_new_name (validator);

    if (self->alert != NULL)
    {
        return;
    }

    commit (self, name, TRUE);
}

/* The pointer or the focus went elsewhere: rename if the name can be used,
 * else keep the old one. */
static gboolean
on_leave_idle (gpointer user_data)
{
    Rename *self = user_data;
    g_autofree char *name = NULL;
    gboolean passed;

    self->leave_id = 0;
    if (self->ending || self->alert != NULL)
    {
        return G_SOURCE_REMOVE;
    }

    name = nautilus_filename_validator_get_new_name (self->validator);
    g_object_get (self->validator, "passed", &passed, NULL);
    self->advance = 0;

    if (passed && g_strcmp0 (name, self->original_name) != 0)
    {
        commit (self, name, FALSE);
    }
    else
    {
        end_rename (self, FALSE);
    }

    return G_SOURCE_REMOVE;
}

/* Not at once: GTK is still moving the focus away from the field, and
 * takes it out from under GTK when the rename ends. */
static void
leave (Rename *self)
{
    /* The question about the extension took the keyboard. */
    if (self->ending || !self->focused || self->leave_id != 0 || self->alert != NULL)
    {
        return;
    }

    self->leave_id = g_idle_add (on_leave_idle, self);
}

static void
on_field_activate (GtkText *field,
                   Rename  *self)
{
    self->advance = 0;
    if (g_strcmp0 (gtk_editable_get_text (GTK_EDITABLE (field)), self->original_name) == 0)
    {
        end_rename (self, TRUE);
        return;
    }

    nautilus_filename_validator_try_accept (self->validator);
}

static void
on_field_changed (GtkEditable *field,
                  Rename      *self)
{
    self->extension_checked = FALSE;
    nautilus_filename_validator_validate (self->validator);
}

static gboolean
on_field_key_pressed (GtkEventControllerKey *controller,
                      guint                  keyval,
                      guint                  keycode,
                      GdkModifierType        state,
                      Rename                *self)
{
    if (keyval == GDK_KEY_Escape)
    {
        end_rename (self, TRUE);
        return GDK_EVENT_STOP;
    }

    if ((keyval == GDK_KEY_Tab || keyval == GDK_KEY_KP_Tab || keyval == GDK_KEY_ISO_Left_Tab) &&
        (state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) == 0)
    {
        /* Not GTK's move of the focus, which would rename and stop. A bad
         * or taken name stays in the field, as with Return. */
        self->advance = (keyval == GDK_KEY_ISO_Left_Tab || (state & GDK_SHIFT_MASK) != 0) ? -1 : 1;
        if (g_strcmp0 (gtk_editable_get_text (GTK_EDITABLE (self->field)), self->original_name) == 0)
        {
            move_on (self, self->original_name);
        }
        else
        {
            nautilus_filename_validator_try_accept (self->validator);
        }
        return GDK_EVENT_STOP;
    }

    /* The view's keys for Duplicate (Ctrl+D) and Copy Path (Ctrl+Alt+C):
     * the text does not use them, so they would go on up to the view and
     * act on the files while the name is being edited. */
    if ((state & GDK_CONTROL_MASK) != 0 &&
        (gdk_keyval_to_lower (keyval) == GDK_KEY_d ||
         (gdk_keyval_to_lower (keyval) == GDK_KEY_c && (state & GDK_ALT_MASK) != 0)))
    {
        return GDK_EVENT_STOP;
    }

    return GDK_EVENT_PROPAGATE;
}

static void
on_field_leave (GtkEventControllerFocus *controller,
                Rename                  *self)
{
    leave (self);
}

static void
on_outside_pressed (GtkGestureClick *gesture,
                    int              n_press,
                    double           x,
                    double           y,
                    Rename          *self)
{
    graphene_rect_t bounds;

    if (self->field != NULL && self->visible &&
        gtk_widget_compute_bounds (self->field, self->root, &bounds) &&
        graphene_rect_contains_point (&bounds, &GRAPHENE_POINT_INIT (x, y)))
    {
        return;
    }

    leave (self);
}

static void
on_feedback_changed (NautilusFilenameValidator *validator,
                     GParamSpec                *pspec,
                     Rename                    *self)
{
    g_autofree char *text = NULL;

    g_object_get (validator, "feedback-text", &text, NULL);

    if (text != NULL && self->visible)
    {
        gtk_label_set_text (GTK_LABEL (self->feedback_label), text);
        gtk_popover_popup (GTK_POPOVER (self->feedback));
    }
    else
    {
        gtk_popover_popdown (GTK_POPOVER (self->feedback));
    }
}

/* The view is going away with the field in it. */
static void
on_field_destroy (GtkWidget *field,
                  Rename    *self)
{
    g_clear_pointer (&self->feedback, gtk_widget_unparent);
}

static GtkWidget *
build_feedback (Rename *self)
{
    GtkWidget *popover = gtk_popover_new ();

    self->feedback_label = gtk_label_new (NULL);
    gtk_label_set_wrap (GTK_LABEL (self->feedback_label), TRUE);
    gtk_label_set_max_width_chars (GTK_LABEL (self->feedback_label), 40);
    gtk_label_set_xalign (GTK_LABEL (self->feedback_label), 0);
    gtk_popover_set_child (GTK_POPOVER (popover), self->feedback_label);
    gtk_popover_set_autohide (GTK_POPOVER (popover), FALSE);
    gtk_popover_set_position (GTK_POPOVER (popover), GTK_POS_BOTTOM);
    gtk_widget_set_can_focus (popover, FALSE);
    gtk_widget_set_parent (popover, self->field);

    return popover;
}

static NautilusDirectory *
get_containing_directory (NautilusFile *file)
{
    /* As upstream's rename popover does. */
    if (!nautilus_file_is_self_owned (file))
    {
        return nautilus_directory_ref (nautilus_file_get_directory (file));
    }

    return nautilus_directory_get_for_file (file);
}

/**
 * peregrine_inline_rename_start:
 * @list_base: the view
 * @file: the file to rename, the only one selected
 * @callback: what renames the file
 * @callback_data: data for @callback
 *
 * Turns the name of @file into a text field.
 *
 * Returns: %FALSE when the view has no names to edit in place (the network
 * view); the caller then shows upstream's popover.
 */
gboolean
peregrine_inline_rename_start (NautilusListBase       *list_base,
                               NautilusFile           *file,
                               NautilusRenameCallback  callback,
                               gpointer                callback_data)
{
    g_autoptr (NautilusDirectory) directory = NULL;
    NautilusViewModel *model;
    NautilusViewItem *item;
    GtkEventController *controller;
    GtkWidget *cell;
    Rename *self;

    if (!NAUTILUS_IS_LIST_VIEW (list_base) && !NAUTILUS_IS_GRID_VIEW (list_base))
    {
        return FALSE;
    }

    model = nautilus_list_base_get_model (list_base);
    item = model != NULL ? nautilus_view_model_get_item_for_file (model, file) : NULL;
    if (item == NULL)
    {
        return FALSE;
    }

    /* Brings the file into sight. */
    cell = nautilus_list_base_get_selected_item_ui (list_base);
    if (cell != NULL && find_name_label (cell) == NULL)
    {
        return FALSE;
    }

    /* One at a time: an open one keeps its new name, as a click elsewhere
     * would. */
    if (get_rename (list_base) != NULL)
    {
        Rename *open = get_rename (list_base);

        if (open->alert != NULL)
        {
            /* Its question first. */
            return TRUE;
        }
        if (open->focused)
        {
            g_clear_handle_id (&open->leave_id, g_source_remove);
            on_leave_idle (open);
        }
        if (get_rename (list_base) != NULL && get_rename (list_base)->alert != NULL)
        {
            return TRUE;
        }
        peregrine_inline_rename_cancel (list_base);
    }

    self = g_new0 (Rename, 1);
    self->list_base = list_base;
    self->grid = NAUTILUS_IS_GRID_VIEW (list_base);
    self->file = g_object_ref (file);
    self->item = g_object_ref (item);
    self->callback = callback;
    self->callback_data = callback_data;
    self->original_name = g_strdup (nautilus_file_get_edit_name (file));
    self->paused = g_ptr_array_new_with_free_func (g_object_unref);
    g_object_set_data_full (G_OBJECT (list_base), RENAME_KEY, self, (GDestroyNotify) rename_free);

    self->validator = g_object_new (NAUTILUS_TYPE_FILENAME_VALIDATOR, NULL);
    directory = get_containing_directory (file);
    nautilus_filename_validator_set_containing_directory (self->validator, directory);
    nautilus_filename_validator_set_target_is_folder (self->validator, nautilus_file_is_directory (file));
    nautilus_filename_validator_set_original_name (self->validator, nautilus_file_get_display_name (file));
    g_signal_connect (self->validator, "name-accepted", G_CALLBACK (on_name_accepted), self);
    g_signal_connect (self->validator, "notify::feedback-text", G_CALLBACK (on_feedback_changed), self);

    self->field = gtk_text_new ();
    g_object_add_weak_pointer (G_OBJECT (self->field), (gpointer *) &self->field);
    gtk_widget_add_css_class (self->field, PEREGRINE_INLINE_RENAME_CLASS);
    gtk_text_set_propagate_text_width (GTK_TEXT (self->field), TRUE);
    gtk_editable_set_alignment (GTK_EDITABLE (self->field), self->grid ? 0.5 : 0.0);
    gtk_editable_set_text (GTK_EDITABLE (self->field), self->original_name);
    gtk_accessible_update_property (GTK_ACCESSIBLE (self->field),
                                    GTK_ACCESSIBLE_PROPERTY_LABEL, _("New Filename"),
                                    -1);
    g_object_bind_property (self->field, "text", self->validator, "new-name", G_BINDING_SYNC_CREATE);
    g_signal_connect (self->field, "changed", G_CALLBACK (on_field_changed), self);
    g_signal_connect (self->field, "activate", G_CALLBACK (on_field_activate), self);
    g_signal_connect (self->field, "destroy", G_CALLBACK (on_field_destroy), self);

    controller = gtk_event_controller_key_new ();
    gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
    g_signal_connect (controller, "key-pressed", G_CALLBACK (on_field_key_pressed), self);
    gtk_widget_add_controller (self->field, controller);

    controller = gtk_event_controller_focus_new ();
    g_signal_connect (controller, "leave", G_CALLBACK (on_field_leave), self);
    gtk_widget_add_controller (self->field, controller);

    nautilus_list_base_add_overlay (list_base, self->field);
    self->overlay = gtk_widget_get_parent (self->field);
    g_object_add_weak_pointer (G_OBJECT (self->overlay), (gpointer *) &self->overlay);
    g_signal_connect (self->overlay, "get-child-position", G_CALLBACK (on_get_child_position), self);
    self->feedback = build_feedback (self);

    /* Hidden until the name is found, on the next frame at the latest. */
    self->visible = locate_name (self);
    gtk_widget_set_child_visible (self->field, self->visible);
    self->tick_id = gtk_widget_add_tick_callback (self->overlay, on_tick, self, NULL);

    pause_shortcuts (self);

    g_set_weak_pointer (&self->root, GTK_WIDGET (gtk_widget_get_root (GTK_WIDGET (list_base))));
    if (self->root != NULL)
    {
        GtkGesture *gesture = gtk_gesture_click_new ();

        gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (gesture), 0);
        gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (gesture), GTK_PHASE_CAPTURE);
        g_signal_connect (gesture, "pressed", G_CALLBACK (on_outside_pressed), self);
        gtk_widget_add_controller (self->root, GTK_EVENT_CONTROLLER (gesture));
        g_set_weak_pointer (&self->outside_click, GTK_EVENT_CONTROLLER (gesture));
    }

    /* The field takes the keyboard on its first frame on screen. */

    return TRUE;
}

GtkWidget *
peregrine_inline_rename_get_field (NautilusListBase *list_base)
{
    Rename *self = get_rename (list_base);

    return self != NULL ? self->field : NULL;
}

GtkWidget *
peregrine_inline_rename_get_feedback (NautilusListBase *list_base)
{
    Rename *self = get_rename (list_base);

    return self != NULL ? self->feedback : NULL;
}

AdwDialog *
peregrine_inline_rename_get_alert (NautilusListBase *list_base)
{
    Rename *self = get_rename (list_base);

    return self != NULL ? self->alert : NULL;
}

/* Escape: the file keeps its name. */
void
peregrine_inline_rename_cancel (NautilusListBase *list_base)
{
    Rename *self = get_rename (list_base);

    if (self != NULL)
    {
        end_rename (self, TRUE);
    }
}

/* Slow second click: a click on the name of the only selected file, not
 * followed by another within the double-click time, starts renaming it. */

static struct
{
    GtkWidget *cell;
    NautilusListBase *list_base;
    NautilusViewItem *item;
    gboolean armed;
    guint timeout_id;
} slow_click;

guint
peregrine_inline_rename_slow_click_ms (void)
{
    int double_click_ms = 400;

    g_object_get (gtk_settings_get_default (), "gtk-double-click-time", &double_click_ms, NULL);

    return MAX (double_click_ms, 250) + 300;
}

static void
disarm_slow_click (void)
{
    g_clear_handle_id (&slow_click.timeout_id, g_source_remove);
    g_clear_weak_pointer (&slow_click.cell);
    g_clear_weak_pointer (&slow_click.list_base);
    g_clear_object (&slow_click.item);
    slow_click.armed = FALSE;
}

/* The item of the only selected row, or NULL. */
static NautilusViewItem *
get_only_selected_item (NautilusListBase *list_base)
{
    NautilusViewModel *model = nautilus_list_base_get_model (list_base);
    g_autoptr (GtkBitset) selected = NULL;
    g_autoptr (GObject) row = NULL;

    if (model == NULL)
    {
        return NULL;
    }

    selected = gtk_selection_model_get_selection (GTK_SELECTION_MODEL (model));
    if (gtk_bitset_get_size (selected) != 1)
    {
        return NULL;
    }

    row = g_list_model_get_item (G_LIST_MODEL (model), gtk_bitset_get_minimum (selected));
    if (GTK_IS_TREE_LIST_ROW (row))
    {
        return gtk_tree_list_row_get_item (GTK_TREE_LIST_ROW (row));
    }

    return NAUTILUS_VIEW_ITEM (g_steal_pointer (&row));
}

static gboolean
on_slow_click_timeout (gpointer user_data)
{
    NautilusListBase *list_base = slow_click.list_base;
    g_autoptr (NautilusViewItem) selected = NULL;

    slow_click.timeout_id = 0;

    if (list_base != NULL && gtk_widget_get_mapped (GTK_WIDGET (list_base)))
    {
        selected = get_only_selected_item (list_base);

        if (selected == slow_click.item && selected != NULL && get_rename (list_base) == NULL)
        {
            gtk_widget_activate_action (GTK_WIDGET (list_base), "view.rename", NULL);
        }
    }

    disarm_slow_click ();

    return G_SOURCE_REMOVE;
}

static gboolean
press_is_on_name (GtkWidget *cell,
                  double     x,
                  double     y)
{
    GtkWidget *label = find_name_label (cell);
    graphene_rect_t bounds;

    return label != NULL && gtk_widget_get_mapped (label) &&
           gtk_widget_compute_bounds (label, cell, &bounds) &&
           graphene_rect_contains_point (&bounds, &GRAPHENE_POINT_INIT (x, y));
}

static void
on_slow_click_pressed (GtkGestureClick *gesture,
                       int              n_press,
                       double           x,
                       double           y,
                       gpointer         user_data)
{
    NautilusViewCell *cell = user_data;
    NautilusListBase *list_base = nautilus_view_cell_get_view (cell);
    GdkModifierType modifiers = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (gesture));
    g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (cell);
    g_autoptr (NautilusViewItem) selected = NULL;

    disarm_slow_click ();

    if (list_base == NULL || item == NULL || n_press != 1 ||
        (modifiers & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) != 0 ||
        g_settings_get_enum (nautilus_preferences, NAUTILUS_PREFERENCES_CLICK_POLICY) == NAUTILUS_CLICK_POLICY_SINGLE ||
        get_rename (list_base) != NULL ||
        !press_is_on_name (GTK_WIDGET (cell), x, y))
    {
        return;
    }

    /* The cell sees the press before the list selects the row: was the
     * file already selected, alone? */
    selected = get_only_selected_item (list_base);
    if (selected != item)
    {
        return;
    }

    g_set_weak_pointer (&slow_click.cell, GTK_WIDGET (cell));
    g_set_weak_pointer (&slow_click.list_base, list_base);
    slow_click.item = g_steal_pointer (&item);
    slow_click.armed = TRUE;
}

static void
on_slow_click_released (GtkGestureClick *gesture,
                        int              n_press,
                        double           x,
                        double           y,
                        gpointer         user_data)
{
    if (!slow_click.armed || slow_click.cell != user_data || n_press != 1)
    {
        disarm_slow_click ();
        return;
    }

    slow_click.armed = FALSE;
    slow_click.timeout_id = g_timeout_add (peregrine_inline_rename_slow_click_ms (),
                                           on_slow_click_timeout, NULL);
}

static void
on_slow_click_cancel (GtkGesture       *gesture,
                      GdkEventSequence *sequence,
                      gpointer          user_data)
{
    if (slow_click.cell == user_data)
    {
        disarm_slow_click ();
    }
}

/**
 * peregrine_inline_rename_track_cell:
 * @cell: a cell of the list or the grid
 *
 * Lets a slow second click on the name of the only selected file start
 * renaming it in place. Cells of other columns are left alone.
 */
void
peregrine_inline_rename_track_cell (NautilusViewCell *cell)
{
    GtkGesture *gesture;

    if (!NAUTILUS_IS_NAME_CELL (cell) && !NAUTILUS_IS_GRID_CELL (cell))
    {
        return;
    }

    gesture = gtk_gesture_click_new ();
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (gesture), GDK_BUTTON_PRIMARY);
    gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (gesture), FALSE);
    gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (gesture), GTK_PHASE_BUBBLE);
    g_signal_connect (gesture, "pressed", G_CALLBACK (on_slow_click_pressed), cell);
    g_signal_connect (gesture, "released", G_CALLBACK (on_slow_click_released), cell);
    g_signal_connect (gesture, "cancel", G_CALLBACK (on_slow_click_cancel), cell);
    gtk_widget_add_controller (GTK_WIDGET (cell), GTK_EVENT_CONTROLLER (gesture));
}

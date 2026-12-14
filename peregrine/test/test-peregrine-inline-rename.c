/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Renaming in place: F2, the Rename item and a slow second click on the
 * name of the only selected file turn the name into a text field on its row
 * or under its icon. Upstream asked for the new name in a popover. Tab and
 * Shift+Tab go on to the next and previous file, and a changed extension is
 * asked about.
 */

#include <config.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-list-base-private.h>
#include <nautilus-list-view.h>
#include <nautilus-name-cell.h>
#include <nautilus-grid-cell.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
#include <nautilus-view-info.h>
#include <nautilus-view-item.h>
#include <nautilus-view-model.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-inline-rename.h"
#include "peregrine/peregrine-preferences.h"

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

static void
make_file (const char *name)
{
    g_autofree char *path = g_build_filename (test_get_tmp_dir (), name, NULL);

    g_assert_true (g_file_set_contents (path, "", 0, NULL));
}

static gboolean
exists (const char *name)
{
    g_autofree char *path = g_build_filename (test_get_tmp_dir (), name, NULL);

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

/* A folder with alpha.txt, gamma.txt and the folder beta, shown in
 * @view_id. */
static void
fixture_open (Fixture *f,
              guint    view_id)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) beta = g_file_get_child (location, "beta");

    make_file ("alpha.txt");
    make_file ("gamma.txt");
    g_assert_true (g_file_make_directory (beta, NULL, NULL));

    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    f->window = GTK_WINDOW (gtk_window_new ());
    f->slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    gtk_window_set_default_size (f->window, 700, 400);
    gtk_window_set_child (f->window, GTK_WIDGET (f->slot));
    gtk_window_present (f->window);

    nautilus_window_slot_open_location_full (f->slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (f->slot) == NULL);
    f->view = nautilus_window_slot_get_current_view (f->slot);
    if (nautilus_files_view_get_view_id (f->view) != view_id)
    {
        nautilus_files_view_change (f->view, view_id);
    }
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (f->view));
    ITER_CONTEXT_WHILE ((f->list_base = NAUTILUS_LIST_BASE (find_widget (GTK_WIDGET (f->slot),
                                                                         NAUTILUS_TYPE_LIST_BASE))) == NULL);
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (f->list_base),
                                     view_id == NAUTILUS_VIEW_GRID_ID ? NAUTILUS_TYPE_GRID_CELL :
                                                                        NAUTILUS_TYPE_NAME_CELL) == NULL);
    wait_for_frames (GTK_WIDGET (f->list_base));
}

static void
fixture_close (Fixture *f)
{
    gtk_window_destroy (f->window);
    g_object_unref (f->slot);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

static NautilusFile *
get_file (const char *name)
{
    g_autofree char *path = g_build_filename (test_get_tmp_dir (), name, NULL);
    g_autoptr (GFile) location = g_file_new_for_path (path);

    return nautilus_file_get (location);
}

static void
select_only (Fixture    *f,
             const char *name)
{
    g_autolist (NautilusFile) selection = g_list_prepend (NULL, get_file (name));
    g_autolist (NautilusFile) selected = NULL;

    nautilus_files_view_set_selection (f->view, selection, NAUTILUS_SELECTION_SOURCE_MANUAL);
    selected = nautilus_files_view_get_selection (f->view);
    g_assert_cmpuint (g_list_length (selected), ==, 1);
}

/* The field, once it is on screen and has the keyboard. */
static GtkWidget *
wait_for_field (Fixture *f)
{
    GtkWidget *field = NULL;

    ITER_CONTEXT_WHILE ((field = peregrine_inline_rename_get_field (f->list_base)) == NULL ||
                        !gtk_widget_get_mapped (field) ||
                        !gtk_widget_is_focus (field));
    wait_for_frames (field);

    return field;
}

static GtkWidget *
start_rename (Fixture    *f,
              const char *name)
{
    GActionGroup *actions = nautilus_files_view_get_private_action_group (f->view);

    select_only (f, name);
    g_action_group_activate_action (actions, "rename", NULL);

    return wait_for_field (f);
}

/* The name's label of @name's cell. */
static GtkWidget *
find_label_of (Fixture    *f,
               const char *name)
{
    GtkWidget *cell = NULL;

    /* Depth-first over every label of the view. */
    {
        g_autoptr (GPtrArray) stack = g_ptr_array_new ();

        g_ptr_array_add (stack, f->list_base);
        while (stack->len > 0)
        {
            GtkWidget *widget = g_ptr_array_steal_index (stack, stack->len - 1);

            if (GTK_IS_LABEL (widget) && gtk_widget_get_mapped (widget) &&
                g_strcmp0 (gtk_label_get_text (GTK_LABEL (widget)), name) == 0 &&
                gtk_widget_get_ancestor (widget, NAUTILUS_TYPE_VIEW_CELL) != NULL)
            {
                cell = widget;
                break;
            }
            for (GtkWidget *child = gtk_widget_get_first_child (widget);
                 child != NULL;
                 child = gtk_widget_get_next_sibling (child))
            {
                g_ptr_array_add (stack, child);
            }
        }
    }

    return cell;
}

static void
assert_no_capture_shortcuts (GtkWidget *widget,
                             gboolean   expect_none)
{
    gboolean found = FALSE;

    for (; widget != NULL; widget = gtk_widget_get_parent (widget))
    {
        g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

        for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
        {
            g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

            found = found || (GTK_IS_SHORTCUT_CONTROLLER (controller) &&
                              gtk_event_controller_get_propagation_phase (controller) == GTK_PHASE_CAPTURE);
        }
    }

    g_assert_true (found == !expect_none);
}

/* F2 on a file in the list: a field over its name with the name selected
 * up to the extension; Return renames. The keys reach the field: the
 * window's and the view's shortcuts that come first (Ctrl+Z, Space for
 * the preview window) are paused, and back afterwards. */
static void
test_list_return_renames (void)
{
    Fixture f = { 0 };
    GtkWidget *field;
    GtkWidget *label;
    graphene_rect_t field_bounds;
    graphene_rect_t label_bounds;
    int start;
    int end;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    field = start_rename (&f, "alpha.txt");

    g_assert_true (GTK_IS_TEXT (field));
    g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (field)), ==, "alpha.txt");
    g_assert_true (gtk_editable_get_selection_bounds (GTK_EDITABLE (field), &start, &end));
    g_assert_cmpint (start, ==, 0);
    g_assert_cmpint (end, ==, 5);

    /* Over the name, from where its text starts. */
    label = find_label_of (&f, "alpha.txt");
    g_assert_nonnull (label);
    g_assert_true (gtk_widget_compute_bounds (field, GTK_WIDGET (f.window), &field_bounds));
    g_assert_true (gtk_widget_compute_bounds (label, GTK_WIDGET (f.window), &label_bounds));
    g_assert_cmpfloat (fabs (field_bounds.origin.x + 3 - label_bounds.origin.x), <=, 1);
    g_assert_cmpfloat (fabs ((field_bounds.origin.y + field_bounds.size.height / 2) -
                             (label_bounds.origin.y + label_bounds.size.height / 2)), <=, 1);
    g_assert_cmpfloat (field_bounds.size.width, >=, label_bounds.size.width);
    g_assert_cmpfloat (gtk_widget_get_opacity (label), ==, 0.0);

    assert_no_capture_shortcuts (field, TRUE);

    gtk_editable_set_text (GTK_EDITABLE (field), "delta.txt");
    g_signal_emit_by_name (field, "activate");
    ITER_CONTEXT_WHILE (!exists ("delta.txt"));
    g_assert_false (exists ("alpha.txt"));
    g_assert_null (peregrine_inline_rename_get_field (f.list_base));
    g_assert_cmpfloat (gtk_widget_get_opacity (label), ==, 1.0);
    assert_no_capture_shortcuts (GTK_WIDGET (f.list_base), FALSE);

    fixture_close (&f);
}

/* Escape keeps the old name. */
static void
test_cancel_keeps_name (void)
{
    Fixture f = { 0 };
    GtkWidget *field;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    field = start_rename (&f, "alpha.txt");

    gtk_editable_set_text (GTK_EDITABLE (field), "zeta.txt");
    peregrine_inline_rename_cancel (f.list_base);
    g_assert_null (peregrine_inline_rename_get_field (f.list_base));
    wait_ms (300);
    g_assert_true (exists ("alpha.txt"));
    g_assert_false (exists ("zeta.txt"));

    fixture_close (&f);
}

/* A name that is taken or cannot be used: Return says why below the field
 * and renames nothing; the field stays open. */
static void
test_bad_name_says_why (void)
{
    Fixture f = { 0 };
    GtkWidget *field;
    GtkWidget *feedback;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    field = start_rename (&f, "alpha.txt");
    feedback = peregrine_inline_rename_get_feedback (f.list_base);

    gtk_editable_set_text (GTK_EDITABLE (field), "gamma.txt");
    g_signal_emit_by_name (field, "activate");
    ITER_CONTEXT_WHILE (!gtk_widget_get_visible (feedback));
    g_assert_true (peregrine_inline_rename_get_field (f.list_base) == field);

    gtk_editable_set_text (GTK_EDITABLE (field), "a/b");
    g_signal_emit_by_name (field, "activate");
    wait_ms (300);
    g_assert_true (gtk_widget_get_visible (feedback));
    g_assert_true (peregrine_inline_rename_get_field (f.list_base) == field);
    g_assert_true (exists ("alpha.txt"));
    g_assert_true (exists ("gamma.txt"));

    /* The keyboard going elsewhere with a bad name keeps the old one. */
    gtk_widget_grab_focus (GTK_WIDGET (f.list_base));
    ITER_CONTEXT_WHILE (peregrine_inline_rename_get_field (f.list_base) != NULL);
    wait_ms (300);
    g_assert_true (exists ("alpha.txt"));

    fixture_close (&f);
}

/* The keyboard going elsewhere (a click on another file) renames. */
static void
test_leaving_renames (void)
{
    Fixture f = { 0 };
    GtkWidget *field;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    field = start_rename (&f, "beta");

    /* A folder: the whole name is selected. */
    {
        int start;
        int end;

        g_assert_true (gtk_editable_get_selection_bounds (GTK_EDITABLE (field), &start, &end));
        g_assert_cmpint (start, ==, 0);
        g_assert_cmpint (end, ==, 4);
    }

    gtk_editable_set_text (GTK_EDITABLE (field), "epsilon");
    /* Let the name be checked. */
    wait_ms (200);
    gtk_widget_grab_focus (GTK_WIDGET (f.list_base));
    ITER_CONTEXT_WHILE (!exists ("epsilon"));
    g_assert_false (exists ("beta"));

    fixture_close (&f);
}

/* Under an icon in the grid: centred on the name. */
static void
test_grid_return_renames (void)
{
    Fixture f = { 0 };
    GtkWidget *field;
    GtkWidget *label;
    graphene_rect_t field_bounds;
    graphene_rect_t label_bounds;

    fixture_open (&f, NAUTILUS_VIEW_GRID_ID);
    field = start_rename (&f, "gamma.txt");

    label = find_label_of (&f, "gamma.txt");
    g_assert_nonnull (label);
    g_assert_true (gtk_widget_compute_bounds (field, GTK_WIDGET (f.window), &field_bounds));
    g_assert_true (gtk_widget_compute_bounds (label, GTK_WIDGET (f.window), &label_bounds));
    g_assert_cmpfloat (fabs ((field_bounds.origin.x + field_bounds.size.width / 2) -
                             (label_bounds.origin.x + label_bounds.size.width / 2)), <=, 1);
    g_assert_cmpfloat (gtk_editable_get_alignment (GTK_EDITABLE (field)), ==, 0.5);

    gtk_editable_set_text (GTK_EDITABLE (field), "omega.txt");
    g_signal_emit_by_name (field, "activate");
    ITER_CONTEXT_WHILE (!exists ("omega.txt"));
    g_assert_false (exists ("gamma.txt"));

    fixture_close (&f);
}

/* Peregrine's click gesture on @name's cell. GTK cannot be sent pointer
 * events in a test, so its signals are emitted. */
static GtkGesture *
find_slow_click (Fixture    *f,
                 const char *name,
                 double     *x,
                 double     *y)
{
    GtkWidget *label = find_label_of (f, name);
    GtkWidget *cell = gtk_widget_get_ancestor (label, NAUTILUS_TYPE_VIEW_CELL);
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (cell);
    graphene_rect_t bounds;

    g_assert_true (gtk_widget_compute_bounds (label, cell, &bounds));
    *x = bounds.origin.x + bounds.size.width / 2;
    *y = bounds.origin.y + bounds.size.height / 2;

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);

        if (GTK_IS_GESTURE_CLICK (controller) &&
            gtk_gesture_single_get_button (GTK_GESTURE_SINGLE (controller)) == GDK_BUTTON_PRIMARY)
        {
            return GTK_GESTURE (controller);
        }
    }

    g_assert_not_reached ();
}

static void
click (GtkGesture *gesture,
       int         n_press,
       double      x,
       double      y)
{
    g_signal_emit_by_name (gesture, "pressed", n_press, x, y);
    g_signal_emit_by_name (gesture, "released", n_press, x, y);
}

/* A click on the name of the only selected file starts renaming it once
 * the double-click time is over; a double click does not. */
static void
test_slow_click (void)
{
    Fixture f = { 0 };
    GtkGesture *gesture;
    double x;
    double y;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);

    /* Not selected yet: the click selects, nothing more. */
    select_only (&f, "gamma.txt");
    gesture = find_slow_click (&f, "alpha.txt", &x, &y);
    click (gesture, 1, x, y);
    wait_ms (peregrine_inline_rename_slow_click_ms () + 200);
    g_assert_null (peregrine_inline_rename_get_field (f.list_base));

    /* Selected alone, then a double click: it opens, no rename. */
    select_only (&f, "alpha.txt");
    gesture = find_slow_click (&f, "alpha.txt", &x, &y);
    click (gesture, 1, x, y);
    g_signal_emit_by_name (gesture, "pressed", 2, x, y);
    wait_ms (peregrine_inline_rename_slow_click_ms () + 200);
    g_assert_null (peregrine_inline_rename_get_field (f.list_base));

    /* Selected alone, one click on the name. */
    click (gesture, 1, x, y);
    g_assert_null (peregrine_inline_rename_get_field (f.list_base));
    wait_ms (peregrine_inline_rename_slow_click_ms () + 200);
    g_assert_true (GTK_IS_TEXT (wait_for_field (&f)));
    peregrine_inline_rename_cancel (f.list_base);

    fixture_close (&f);
}

/* The name of the file on the view's row @position, in the order on
 * screen. */
static char *
name_at (Fixture *f,
         guint    position)
{
    GListModel *model = G_LIST_MODEL (nautilus_list_base_get_model (f->list_base));
    g_autoptr (GtkTreeListRow) row = g_list_model_get_item (model, position);
    g_autoptr (NautilusViewItem) item = gtk_tree_list_row_get_item (row);

    return g_strdup (nautilus_file_get_name (nautilus_view_item_get_file (item)));
}

static guint
position_of (Fixture    *f,
             const char *name)
{
    GListModel *model = G_LIST_MODEL (nautilus_list_base_get_model (f->list_base));

    for (guint i = 0; i < g_list_model_get_n_items (model); i++)
    {
        g_autofree char *at = name_at (f, i);

        if (g_strcmp0 (at, name) == 0)
        {
            return i;
        }
    }

    g_assert_not_reached ();
}

static guint
n_rows (Fixture *f)
{
    return g_list_model_get_n_items (G_LIST_MODEL (nautilus_list_base_get_model (f->list_base)));
}

/* A key as the field's own key controller gets it, first. GTK cannot be
 * sent key events in a test. */
static void
press_key (GtkWidget       *field,
           guint            keyval,
           GdkModifierType  state)
{
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (field);

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++)
    {
        g_autoptr (GObject) controller = g_list_model_get_item (controllers, i);
        gboolean handled = FALSE;

        if (GTK_IS_EVENT_CONTROLLER_KEY (controller) &&
            gtk_event_controller_get_propagation_phase (GTK_EVENT_CONTROLLER (controller)) == GTK_PHASE_CAPTURE)
        {
            g_signal_emit_by_name (controller, "key-pressed", keyval, 0, state, &handled);
            g_assert_true (handled);
            return;
        }
    }

    g_assert_not_reached ();
}

/* The field, once it is open on @name. */
static GtkWidget *
wait_for_field_on (Fixture    *f,
                   const char *name)
{
    GtkWidget *field = NULL;

    ITER_CONTEXT_WHILE ((field = peregrine_inline_rename_get_field (f->list_base)) == NULL ||
                        g_strcmp0 (gtk_editable_get_text (GTK_EDITABLE (field)), name) != 0);

    return wait_for_field (f);
}

static void
assert_only_selected (Fixture    *f,
                      const char *name)
{
    g_autolist (NautilusFile) selected = nautilus_files_view_get_selection (f->view);

    g_assert_cmpuint (g_list_length (selected), ==, 1);
    g_assert_cmpstr (nautilus_file_get_name (selected->data), ==, name);
}

/* Tab keeps the typed name and opens the next file's; the selection goes
 * with it and stays there once the rename lands. */
static void
test_tab_goes_to_next (void)
{
    Fixture f = { 0 };
    GtkWidget *field;
    g_autofree char *next = NULL;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    field = start_rename (&f, "alpha.txt");
    next = name_at (&f, (position_of (&f, "alpha.txt") + 1) % n_rows (&f));

    gtk_editable_set_text (GTK_EDITABLE (field), "alpha2.txt");
    press_key (field, GDK_KEY_Tab, 0);
    field = wait_for_field_on (&f, next);
    assert_only_selected (&f, next);

    ITER_CONTEXT_WHILE (!exists ("alpha2.txt"));
    g_assert_false (exists ("alpha.txt"));
    /* Let the view see the change. */
    wait_ms (500);
    assert_only_selected (&f, next);
    g_assert_true (peregrine_inline_rename_get_field (f.list_base) == field);
    g_assert_true (gtk_widget_is_focus (field));

    peregrine_inline_rename_cancel (f.list_base);
    fixture_close (&f);
}

/* Shift+Tab goes back; both go round the ends of the list. */
static void
test_tab_wraps (void)
{
    Fixture f = { 0 };
    GtkWidget *field;
    g_autofree char *first = NULL;
    g_autofree char *last = NULL;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    first = name_at (&f, 0);
    last = name_at (&f, n_rows (&f) - 1);

    field = start_rename (&f, first);
    press_key (field, GDK_KEY_ISO_Left_Tab, GDK_SHIFT_MASK);
    field = wait_for_field_on (&f, last);
    assert_only_selected (&f, last);

    press_key (field, GDK_KEY_Tab, 0);
    field = wait_for_field_on (&f, first);
    assert_only_selected (&f, first);

    /* Nothing was renamed on the way. */
    g_assert_true (exists ("alpha.txt"));
    g_assert_true (exists ("beta"));
    g_assert_true (exists ("gamma.txt"));

    peregrine_inline_rename_cancel (f.list_base);
    fixture_close (&f);
}

/* Tab with a taken name: the field stays and says why. */
static void
test_tab_with_taken_name_stays (void)
{
    Fixture f = { 0 };
    GtkWidget *field;
    GtkWidget *feedback;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    field = start_rename (&f, "alpha.txt");
    feedback = peregrine_inline_rename_get_feedback (f.list_base);

    gtk_editable_set_text (GTK_EDITABLE (field), "gamma.txt");
    press_key (field, GDK_KEY_Tab, 0);
    ITER_CONTEXT_WHILE (!gtk_widget_get_visible (feedback));
    g_assert_true (peregrine_inline_rename_get_field (f.list_base) == field);
    g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (field)), ==, "gamma.txt");
    assert_only_selected (&f, "alpha.txt");
    g_assert_true (exists ("alpha.txt"));

    peregrine_inline_rename_cancel (f.list_base);
    fixture_close (&f);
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

/* Types @new_name over @old_name and presses @key; the question about the
 * extension must come, with @heading. */
static AdwDialog *
rename_to_asking (Fixture    *f,
                  const char *old_name,
                  const char *new_name,
                  guint       key,
                  const char *heading)
{
    GtkWidget *field = start_rename (f, old_name);
    AdwDialog *alert = NULL;

    gtk_editable_set_text (GTK_EDITABLE (field), new_name);
    if (key == GDK_KEY_Return)
    {
        g_signal_emit_by_name (field, "activate");
    }
    else
    {
        press_key (field, key, 0);
    }
    ITER_CONTEXT_WHILE ((alert = peregrine_inline_rename_get_alert (f->list_base)) == NULL);
    g_assert_cmpstr (adw_alert_dialog_get_heading (ADW_ALERT_DIALOG (alert)), ==, heading);
    g_assert_cmpstr (adw_alert_dialog_get_default_response (ADW_ALERT_DIALOG (alert)), ==, "keep");
    g_assert_cmpstr (adw_alert_dialog_get_close_response (ADW_ALERT_DIALOG (alert)), ==, "keep");
    /* Nothing renamed while it asks. */
    wait_ms (200);
    g_assert_true (exists (old_name));
    g_assert_true (peregrine_inline_rename_get_alert (f->list_base) == alert);

    return alert;
}

static void
answer (AdwDialog  *alert,
        const char *button_label)
{
    GtkWidget *button = find_button (GTK_WIDGET (alert), button_label);

    g_assert_nonnull (button);
    gtk_widget_activate (button);
}

/* A changed extension: "Keep .txt" gives the typed name with the old
 * extension, "Use .md" the new one. */
static void
test_extension_change (void)
{
    Fixture f = { 0 };
    AdwDialog *alert;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);

    alert = rename_to_asking (&f, "alpha.txt", "delta.md", GDK_KEY_Return,
                              "Change the extension from “.txt” to “.md”?");
    answer (alert, "_Keep .txt");
    ITER_CONTEXT_WHILE (!exists ("delta.txt"));
    g_assert_false (exists ("alpha.txt"));
    g_assert_false (exists ("delta.md"));
    ITER_CONTEXT_WHILE (peregrine_inline_rename_get_field (f.list_base) != NULL);

    alert = rename_to_asking (&f, "gamma.txt", "omega.md", GDK_KEY_Return,
                              "Change the extension from “.txt” to “.md”?");
    answer (alert, "_Use .md");
    ITER_CONTEXT_WHILE (!exists ("omega.md"));
    g_assert_false (exists ("gamma.txt"));

    fixture_close (&f);
}

/* An extension added or taken off is asked about too; "Don't Add" and
 * "Keep" leave the extension as it was. */
static void
test_extension_add_remove (void)
{
    Fixture f = { 0 };
    AdwDialog *alert;

    make_file ("notes");
    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);

    alert = rename_to_asking (&f, "notes", "notes.md", GDK_KEY_Return,
                              "Add the extension “.md” to the name?");
    answer (alert, "_Don't Add");
    /* The name as it was: nothing to rename. */
    ITER_CONTEXT_WHILE (peregrine_inline_rename_get_field (f.list_base) != NULL);
    wait_ms (300);
    g_assert_true (exists ("notes"));
    g_assert_false (exists ("notes.md"));

    alert = rename_to_asking (&f, "notes", "notes.md", GDK_KEY_Return,
                              "Add the extension “.md” to the name?");
    answer (alert, "_Add");
    ITER_CONTEXT_WHILE (!exists ("notes.md"));

    alert = rename_to_asking (&f, "alpha.txt", "alpha", GDK_KEY_Return,
                              "Remove the extension “.txt”?");
    answer (alert, "_Keep .txt");
    ITER_CONTEXT_WHILE (peregrine_inline_rename_get_field (f.list_base) != NULL);
    wait_ms (300);
    g_assert_true (exists ("alpha.txt"));

    alert = rename_to_asking (&f, "gamma.txt", "kappa", GDK_KEY_Return,
                              "Remove the extension “.txt”?");
    answer (alert, "_Remove");
    ITER_CONTEXT_WHILE (!exists ("kappa"));
    g_assert_false (exists ("gamma.txt"));

    fixture_close (&f);
}

/* Tab waits for the answer, then goes on. */
static void
test_extension_then_tab (void)
{
    Fixture f = { 0 };
    AdwDialog *alert;
    g_autofree char *next = NULL;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);
    select_only (&f, "alpha.txt");
    next = name_at (&f, (position_of (&f, "alpha.txt") + 1) % n_rows (&f));

    alert = rename_to_asking (&f, "alpha.txt", "delta.md", GDK_KEY_Tab,
                              "Change the extension from “.txt” to “.md”?");
    answer (alert, "_Use .md");
    wait_for_field_on (&f, next);
    ITER_CONTEXT_WHILE (!exists ("delta.md"));
    assert_only_selected (&f, next);

    peregrine_inline_rename_cancel (f.list_base);
    fixture_close (&f);
}

/* No question for folders, nor with the warning turned off. */
static void
test_extension_not_asked (void)
{
    Fixture f = { 0 };
    GSettings *settings = peregrine_preferences_get ();
    GtkWidget *field;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);

    field = start_rename (&f, "beta");
    gtk_editable_set_text (GTK_EDITABLE (field), "beta.app");
    g_signal_emit_by_name (field, "activate");
    ITER_CONTEXT_WHILE (!exists ("beta.app"));
    g_assert_null (peregrine_inline_rename_get_alert (f.list_base));

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE, FALSE);
    field = start_rename (&f, "alpha.txt");
    gtk_editable_set_text (GTK_EDITABLE (field), "alpha.md");
    g_signal_emit_by_name (field, "activate");
    ITER_CONTEXT_WHILE (!exists ("alpha.md"));
    g_assert_null (peregrine_inline_rename_get_alert (f.list_base));
    g_settings_reset (settings, PEREGRINE_PREFERENCES_WARN_EXTENSION_CHANGE);

    /* Case alone is no change of type. */
    field = start_rename (&f, "gamma.txt");
    gtk_editable_set_text (GTK_EDITABLE (field), "gamma.TXT");
    g_signal_emit_by_name (field, "activate");
    ITER_CONTEXT_WHILE (!exists ("gamma.TXT"));
    g_assert_null (peregrine_inline_rename_get_alert (f.list_base));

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

    g_test_add_func ("/peregrine/inline-rename/list-return-renames", test_list_return_renames);
    g_test_add_func ("/peregrine/inline-rename/cancel-keeps-name", test_cancel_keeps_name);
    g_test_add_func ("/peregrine/inline-rename/bad-name-says-why", test_bad_name_says_why);
    g_test_add_func ("/peregrine/inline-rename/leaving-renames", test_leaving_renames);
    g_test_add_func ("/peregrine/inline-rename/grid-return-renames", test_grid_return_renames);
    g_test_add_func ("/peregrine/inline-rename/slow-click", test_slow_click);
    g_test_add_func ("/peregrine/inline-rename/tab-goes-to-next", test_tab_goes_to_next);
    g_test_add_func ("/peregrine/inline-rename/tab-wraps", test_tab_wraps);
    g_test_add_func ("/peregrine/inline-rename/tab-with-taken-name-stays", test_tab_with_taken_name_stays);
    g_test_add_func ("/peregrine/inline-rename/extension-change", test_extension_change);
    g_test_add_func ("/peregrine/inline-rename/extension-add-remove", test_extension_add_remove);
    g_test_add_func ("/peregrine/inline-rename/extension-then-tab", test_extension_then_tab);
    g_test_add_func ("/peregrine/inline-rename/extension-not-asked", test_extension_not_asked);

    return g_test_run ();
}

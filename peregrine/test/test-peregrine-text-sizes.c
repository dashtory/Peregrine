/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Text sizes in the files and the sidebar: names at 87% of the system font
 * (13px with the usual 11pt), the grid's names at 80% (12px), section and
 * column titles at 75% (11px). Shares, not pixels, so a larger system font
 * makes all of them larger.
 */

#include <config.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-grid-cell.h>
#include <nautilus-list-base.h>
#include <nautilus-name-cell.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
#include <nautilus-view-info.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-inline-rename.h"
#include "peregrine/peregrine-sidebar.h"
#include "peregrine/peregrine-sidebar-model.h"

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

/* The first mapped label under @widget whose text is @text, or, with @text
 * NULL, the first mapped label under it. */
static GtkWidget *
find_label (GtkWidget  *widget,
            const char *text)
{
    if (GTK_IS_LABEL (widget) && gtk_widget_get_mapped (widget) &&
        (text == NULL || g_strcmp0 (gtk_label_get_text (GTK_LABEL (widget)), text) == 0))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_label (child, text);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static gboolean
count_frame (GtkWidget     *widget,
             GdkFrameClock *clock,
             gpointer       user_data)
{
    guint *frames = user_data;

    (*frames)++;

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

/* The size of the font @widget draws its text in, in Pango units of
 * device pixels. */
static double
get_text_size (GtkWidget *widget)
{
    const PangoFontDescription *font = pango_context_get_font_description (gtk_widget_get_pango_context (widget));
    double size = pango_font_description_get_size (font);

    /* GTK sets CSS sizes as absolute ones; a size in points is turned into
     * pixels at the screen's resolution, as GTK does. */
    if (!pango_font_description_get_size_is_absolute (font))
    {
        size *= pango_cairo_context_get_resolution (gtk_widget_get_pango_context (widget)) / 72.0;
    }

    return size;
}

/* A plain label in @window, which takes the system font. */
static GtkWidget *
add_plain_label (GtkWidget *box)
{
    GtkWidget *label = gtk_label_new ("plain");

    gtk_box_append (GTK_BOX (box), label);

    return label;
}

static void
assert_share (GtkWidget  *widget,
              GtkWidget  *plain,
              double      share,
              const char *what)
{
    double size = get_text_size (widget);
    double base = get_text_size (plain);

    g_test_message ("%s: %.2fpx of %.2fpx, %.3f", what, size / PANGO_SCALE, base / PANGO_SCALE, size / base);
    g_assert_cmpfloat_with_epsilon (size / base, share, 0.006);
}

typedef struct
{
    GtkWindow *window;
    GtkWidget *plain;
    NautilusWindowSlot *slot;
    NautilusFilesView *view;
    NautilusListBase *list_base;
} Fixture;

/* The test folder, with alpha.txt and the folder beta, in @view_id. */
static void
fixture_open (Fixture *f,
              guint    view_id)
{
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) alpha = g_file_get_child (location, "alpha.txt");
    g_autoptr (GFile) beta = g_file_get_child (location, "beta");
    g_autoptr (GFileOutputStream) stream = g_file_create (alpha, G_FILE_CREATE_NONE, NULL, NULL);
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

    g_assert_nonnull (stream);
    g_assert_true (g_file_make_directory (beta, NULL, NULL));

    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
    f->window = GTK_WINDOW (gtk_window_new ());
    f->slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    f->plain = add_plain_label (box);
    gtk_widget_set_vexpand (GTK_WIDGET (f->slot), TRUE);
    gtk_box_append (GTK_BOX (box), GTK_WIDGET (f->slot));
    gtk_window_set_default_size (f->window, 700, 400);
    gtk_window_set_child (f->window, box);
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
    ITER_CONTEXT_WHILE (find_label (GTK_WIDGET (f->list_base), "alpha.txt") == NULL);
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

/* Renames alpha.txt in place and returns the field. */
static GtkWidget *
start_rename (Fixture *f)
{
    g_autofree char *path = g_build_filename (test_get_tmp_dir (), "alpha.txt", NULL);
    g_autoptr (GFile) location = g_file_new_for_path (path);
    g_autolist (NautilusFile) selection = g_list_prepend (NULL, nautilus_file_get (location));
    GtkWidget *field = NULL;

    nautilus_files_view_set_selection (f->view, selection, NAUTILUS_SELECTION_SOURCE_MANUAL);
    g_action_group_activate_action (nautilus_files_view_get_private_action_group (f->view), "rename", NULL);
    ITER_CONTEXT_WHILE ((field = peregrine_inline_rename_get_field (f->list_base)) == NULL ||
                        !gtk_widget_get_mapped (field));
    wait_for_frames (field);

    return field;
}

/* The title of the list's first column. */
static GtkWidget *
get_column_title (Fixture *f)
{
    GtkWidget *column_view = find_widget (GTK_WIDGET (f->list_base), GTK_TYPE_COLUMN_VIEW);

    for (GtkWidget *child = gtk_widget_get_first_child (column_view);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "header") == 0)
        {
            return find_label (child, NULL);
        }
    }

    g_assert_not_reached ();
}

static void
check_list (void)
{
    Fixture f = { 0 };
    GtkWidget *name;
    GtkWidget *title;

    fixture_open (&f, NAUTILUS_VIEW_LIST_ID);

    name = find_label (GTK_WIDGET (f.list_base), "alpha.txt");
    g_assert_nonnull (gtk_widget_get_ancestor (name, NAUTILUS_TYPE_NAME_CELL));
    assert_share (name, f.plain, 0.87, "list name");
    /* Every other column's text too, such as the size. */
    assert_share (find_label (GTK_WIDGET (f.list_base), "0 bytes"), f.plain, 0.87, "list size");
    title = get_column_title (&f);
    g_assert_nonnull (title);
    assert_share (title, f.plain, 0.75, "column title");
    /* The field over a name being renamed is as large as the name. */
    assert_share (start_rename (&f), f.plain, 0.87, "list rename field");
    peregrine_inline_rename_cancel (f.list_base);

    fixture_close (&f);
}

static void
test_list (void)
{
    check_list ();
}

static void
test_grid (void)
{
    Fixture f = { 0 };
    GtkWidget *name;

    fixture_open (&f, NAUTILUS_VIEW_GRID_ID);

    name = find_label (GTK_WIDGET (f.list_base), "alpha.txt");
    g_assert_nonnull (gtk_widget_get_ancestor (name, NAUTILUS_TYPE_GRID_CELL));
    assert_share (name, f.plain, 0.80, "grid name");
    assert_share (start_rename (&f), f.plain, 0.80, "grid rename field");
    peregrine_inline_rename_cancel (f.list_base);

    fixture_close (&f);
}

/* The label of the sidebar row whose first label reads @text. */
static GtkWidget *
find_sidebar_label (GtkWidget  *sidebar,
                    const char *text)
{
    GtkWidget *label = NULL;

    ITER_CONTEXT_WHILE ((label = find_label (sidebar, text)) == NULL);

    return label;
}

static void
test_sidebar (void)
{
    g_autoptr (NautilusBookmarkList) bookmarks = nautilus_bookmark_list_new ();
    g_autoptr (PeregrineSidebarModel) model = peregrine_sidebar_model_new (bookmarks);
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *plain = add_plain_label (box);
    GtkWidget *sidebar = peregrine_sidebar_new (model);

    gtk_widget_set_vexpand (sidebar, TRUE);
    gtk_box_append (GTK_BOX (box), sidebar);
    gtk_window_set_default_size (window, 240, 600);
    gtk_window_set_child (window, box);
    gtk_window_present (window);

    assert_share (find_sidebar_label (sidebar, "Home"), plain, 0.87, "sidebar name");
    assert_share (find_sidebar_label (sidebar, "Favorites"), plain, 0.75, "sidebar section title");

    gtk_window_destroy (window);
}

/* A larger system font makes everything larger by the same shares. */
static void
test_follows_system_font (void)
{
    GtkSettings *settings = gtk_settings_get_default ();
    g_autofree char *font_name = NULL;
    g_autoptr (PangoFontDescription) font = NULL;
    g_autofree char *larger = NULL;

    g_object_get (settings, "gtk-font-name", &font_name, NULL);
    font = pango_font_description_from_string (font_name);
    pango_font_description_set_size (font, pango_font_description_get_size (font) * 3 / 2);
    larger = pango_font_description_to_string (font);
    g_object_set (settings, "gtk-font-name", larger, NULL);

    check_list ();
    test_sidebar ();

    g_object_set (settings, "gtk-font-name", font_name, NULL);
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

    g_test_add_func ("/peregrine/text-sizes/list", test_list);
    g_test_add_func ("/peregrine/text-sizes/grid", test_grid);
    g_test_add_func ("/peregrine/text-sizes/sidebar", test_sidebar);
    g_test_add_func ("/peregrine/text-sizes/follows-system-font", test_follows_system_font);

    return g_test_run ();
}

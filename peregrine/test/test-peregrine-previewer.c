/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The preview window. Upstream handed the file to Sushi over D-Bus, so
 * without Sushi the space bar did nothing: nautilus_previewer_is_visible ()
 * stayed false.
 */

#include <config.h>

#include <cairo-pdf.h>
#include <glib/gstdio.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-previewer.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-window-slot.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-previewer.h"

#define TEXT "Hello, preview.\n"

typedef struct
{
    GtkWindow *window;
    NautilusWindowSlot *slot;
    NautilusFilesView *view;
    GFile *location;
} Fixture;

static void
wait_for_location (NautilusWindowSlot *slot,
                   GFile              *location)
{
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_location (slot) == NULL ||
                        !g_file_equal (nautilus_window_slot_get_location (slot), location));
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (nautilus_window_slot_get_current_view (slot)));
}

static void
write_pdf (const char *path,
           guint       n_pages)
{
    cairo_surface_t *surface = cairo_pdf_surface_create (path, 200, 300);
    cairo_t *cr = cairo_create (surface);

    for (guint i = 0; i < n_pages; i++)
    {
        cairo_move_to (cr, 20, 40);
        cairo_show_text (cr, "Page");
        cairo_show_page (cr);
    }
    cairo_destroy (cr);
    cairo_surface_finish (surface);
    g_assert_cmpint (cairo_surface_status (surface), ==, CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy (surface);
}

static void
fixture_set_up (Fixture       *fixture,
                gconstpointer  user_data)
{
    const char *texts[] = { "1-first.txt", "2-second.txt", "3-third.txt" };
    g_autofree char *zip = NULL;
    g_autofree char *pdf = NULL;

    fixture->location = g_file_new_build_filename (test_get_tmp_dir (), "Preview", NULL);
    g_assert_true (g_file_make_directory_with_parents (fixture->location, NULL, NULL));

    for (guint i = 0; i < G_N_ELEMENTS (texts); i++)
    {
        g_autoptr (GFile) child = g_file_get_child (fixture->location, texts[i]);
        g_autofree char *path = g_file_get_path (child);

        g_assert_true (g_file_set_contents (path, TEXT, -1, NULL));
    }

    zip = g_build_filename (test_get_tmp_dir (), "Preview", "4-archive.zip", NULL);
    g_assert_true (g_file_set_contents (zip, "PK\005\006" "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 22, NULL));
    pdf = g_build_filename (test_get_tmp_dir (), "Preview", "5-document.pdf", NULL);
    write_pdf (pdf, 2);

    fixture->window = GTK_WINDOW (gtk_window_new ());
    fixture->slot = g_object_ref_sink (nautilus_window_slot_new (NAUTILUS_MODE_BROWSE));
    gtk_window_set_default_size (fixture->window, 600, 400);
    gtk_window_set_child (fixture->window, GTK_WIDGET (fixture->slot));
    gtk_window_present (fixture->window);
    /* The view follows the selection only while its slot is active. */
    nautilus_window_slot_set_active (fixture->slot, TRUE);
    nautilus_window_slot_open_location_full (fixture->slot, fixture->location, NULL);
    wait_for_location (fixture->slot, fixture->location);
    fixture->view = nautilus_window_slot_get_current_view (fixture->slot);
}

static void
fixture_tear_down (Fixture       *fixture,
                   gconstpointer  user_data)
{
    if (nautilus_previewer_is_visible ())
    {
        gtk_widget_set_visible (GTK_WIDGET (peregrine_previewer_get_window ()), FALSE);
    }
    gtk_window_destroy (fixture->window);
    g_clear_object (&fixture->slot);
    g_clear_object (&fixture->location);
    test_clear_tmp_dir ();
}

static void
select_files (Fixture    *fixture,
              const char *first,
              ...)
{
    g_autolist (NautilusFile) files = NULL;
    va_list args;

    va_start (args, first);
    for (const char *name = first; name != NULL; name = va_arg (args, const char *))
    {
        g_autoptr (GFile) child = g_file_get_child (fixture->location, name);

        files = g_list_append (files, nautilus_file_get (child));
    }
    va_end (args);

    nautilus_files_view_set_selection (fixture->view, files, NAUTILUS_SELECTION_SOURCE_MANUAL);
}

static void
press_space (Fixture *fixture)
{
    GActionGroup *actions = nautilus_files_view_get_private_action_group (fixture->view);

    g_assert_true (g_action_group_get_action_enabled (actions, "preview-selection"));
    g_action_group_activate_action (actions, "preview-selection", NULL);
}

static void
wait_for_page (void)
{
    ITER_CONTEXT_WHILE (g_str_equal (peregrine_preview_content_get_page (peregrine_previewer_get_content ()),
                                     "loading"));
}

static GtkWidget *
find_child (GtkWidget *widget,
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
        GtkWidget *found = find_child (child, type);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static void
test_toggle (Fixture       *fixture,
             gconstpointer  user_data)
{
    GtkTextView *text_view;
    GtkTextBuffer *buffer;
    GtkTextIter start, end;
    g_autofree char *text = NULL;

    select_files (fixture, "1-first.txt", NULL);
    g_assert_false (nautilus_previewer_is_visible ());

    press_space (fixture);
    g_assert_true (nautilus_previewer_is_visible ());

    wait_for_page ();
    g_assert_cmpstr (peregrine_preview_content_get_page (peregrine_previewer_get_content ()), ==, "text");
    g_assert_cmpstr (gtk_window_get_title (peregrine_previewer_get_window ()), ==, "1-first.txt");
    text_view = GTK_TEXT_VIEW (find_child (GTK_WIDGET (peregrine_previewer_get_content ()),
                                           GTK_TYPE_TEXT_VIEW));
    buffer = gtk_text_view_get_buffer (text_view);
    gtk_text_buffer_get_bounds (buffer, &start, &end);
    text = gtk_text_buffer_get_text (buffer, &start, &end, FALSE);
    g_assert_cmpstr (text, ==, TEXT);

    /* The space bar again closes it. */
    press_space (fixture);
    g_assert_false (nautilus_previewer_is_visible ());
}

static void
test_follows_selection (Fixture       *fixture,
                        gconstpointer  user_data)
{
    g_autolist (NautilusFile) selection = NULL;

    select_files (fixture, "1-first.txt", NULL);
    press_space (fixture);
    g_assert_cmpuint (peregrine_previewer_get_n_items (), ==, 1);

    /* One file selected: the arrow moves the view's selection, and the
     * preview follows it. */
    peregrine_previewer_move (GTK_DIR_RIGHT);
    ITER_CONTEXT_WHILE (g_strcmp0 (gtk_window_get_title (peregrine_previewer_get_window ()),
                                   "2-second.txt") != 0);

    selection = nautilus_files_view_get_selection (fixture->view);
    g_assert_cmpuint (g_list_length (selection), ==, 1);
    g_assert_cmpstr (nautilus_file_get_name (selection->data), ==, "2-second.txt");
}

static void
test_multiple (Fixture       *fixture,
               gconstpointer  user_data)
{
    g_autolist (NautilusFile) selection = NULL;

    select_files (fixture, "1-first.txt", "2-second.txt", "3-third.txt", NULL);
    press_space (fixture);
    g_assert_cmpuint (peregrine_previewer_get_n_items (), ==, 3);
    g_assert_cmpuint (peregrine_previewer_get_current (), ==, 0);

    /* Several selected: the arrows page through them, wrapping around, and
     * the selection stays. */
    peregrine_previewer_move (GTK_DIR_RIGHT);
    g_assert_cmpuint (peregrine_previewer_get_current (), ==, 1);
    g_assert_cmpstr (gtk_window_get_title (peregrine_previewer_get_window ()), ==, "2-second.txt");
    peregrine_previewer_move (GTK_DIR_LEFT);
    peregrine_previewer_move (GTK_DIR_LEFT);
    g_assert_cmpuint (peregrine_previewer_get_current (), ==, 2);

    selection = nautilus_files_view_get_selection (fixture->view);
    g_assert_cmpuint (g_list_length (selection), ==, 3);

    /* The view reports its selection again, with its first file, as it
     * does whenever it becomes active: the page stays where it was. */
    {
        g_autoptr (GFile) first = g_file_get_child (fixture->location, "1-first.txt");
        g_autofree char *uri = g_file_get_uri (first);

        nautilus_previewer_call_show_file (uri, fixture->slot, FALSE);
        g_assert_cmpuint (peregrine_previewer_get_n_items (), ==, 3);
        g_assert_cmpuint (peregrine_previewer_get_current (), ==, 2);
    }

    /* The overview shows all of them; nothing plays behind it. */
    peregrine_previewer_show_sheet (TRUE);
    g_assert_cmpuint (g_list_model_get_n_items (peregrine_previewer_get_sheet ()), ==, 3);
    g_assert_null (peregrine_preview_content_get_file (peregrine_previewer_get_content ()));
    g_assert_cmpstr (gtk_window_get_title (peregrine_previewer_get_window ()), ==, "3 Items");

    peregrine_previewer_show_sheet (FALSE);
    g_assert_nonnull (peregrine_preview_content_get_file (peregrine_previewer_get_content ()));
}

static void
test_open_button (Fixture       *fixture,
                  gconstpointer  user_data)
{
    GtkButton *open;

    /* Also with no default application known, as in a sandbox, where the
     * file opens through the portal. */
    select_files (fixture, "1-first.txt", NULL);
    press_space (fixture);
    open = peregrine_previewer_get_open_button ();
    g_assert_true (gtk_widget_get_visible (GTK_WIDGET (open)));
    g_assert_true (g_str_has_prefix (gtk_button_get_label (open), "Open"));
}

/* An archive opens by extracting it, as a double click does. */
static void
test_open_button_archive (Fixture       *fixture,
                          gconstpointer  user_data)
{
    GtkButton *open;

    select_files (fixture, "4-archive.zip", NULL);
    press_space (fixture);
    open = peregrine_previewer_get_open_button ();
    g_assert_true (gtk_widget_get_visible (GTK_WIDGET (open)));
    g_assert_cmpstr (gtk_button_get_label (open), ==, "Extract");
}

static void
test_info (Fixture       *fixture,
           gconstpointer  user_data)
{
    select_files (fixture, "4-archive.zip", NULL);
    press_space (fixture);
    wait_for_page ();

    /* No page of its own: the icon beside name, kind, size and date. */
    g_assert_cmpstr (peregrine_preview_content_get_page (peregrine_previewer_get_content ()), ==, "info");
    g_assert_cmpstr (gtk_window_get_title (peregrine_previewer_get_window ()), ==, "4-archive.zip");
}

static void
test_pdf (Fixture       *fixture,
          gconstpointer  user_data)
{
#ifdef PEREGRINE_HAVE_POPPLER
    GtkListView *pages;

    select_files (fixture, "5-document.pdf", NULL);
    press_space (fixture);
    wait_for_page ();

    g_assert_cmpstr (peregrine_preview_content_get_page (peregrine_previewer_get_content ()), ==, "pdf");
    pages = GTK_LIST_VIEW (find_child (GTK_WIDGET (peregrine_previewer_get_content ()),
                                       GTK_TYPE_LIST_VIEW));
    g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (gtk_list_view_get_model (pages))), ==, 2);
#else
    g_test_skip ("Built without poppler");
#endif
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;
    g_autoptr (GTestDBus) test_bus = NULL;

    test_isolate_user_dirs ();
    gtk_test_init (&argc, &argv, NULL);

    if (nautilus_application_is_sandboxed ())
    {
        g_message ("view tests don't work inside a sandbox.");

        return 77;
    }

    /* A bus of our own, so a previewer on the host's bus plays no part. */
    test_bus = g_test_dbus_new (G_TEST_DBUS_NONE);
    g_test_dbus_up (test_bus);

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    adw_init ();
    peregrine_init ();

    g_test_add ("/peregrine/previewer/toggle", Fixture, NULL,
                fixture_set_up, test_toggle, fixture_tear_down);
    g_test_add ("/peregrine/previewer/follows-selection", Fixture, NULL,
                fixture_set_up, test_follows_selection, fixture_tear_down);
    g_test_add ("/peregrine/previewer/multiple", Fixture, NULL,
                fixture_set_up, test_multiple, fixture_tear_down);
    g_test_add ("/peregrine/previewer/open-button", Fixture, NULL,
                fixture_set_up, test_open_button, fixture_tear_down);
    g_test_add ("/peregrine/previewer/open-button-archive", Fixture, NULL,
                fixture_set_up, test_open_button_archive, fixture_tear_down);
    g_test_add ("/peregrine/previewer/info", Fixture, NULL,
                fixture_set_up, test_info, fixture_tear_down);
    g_test_add ("/peregrine/previewer/pdf", Fixture, NULL,
                fixture_set_up, test_pdf, fixture_tear_down);

    int result = g_test_run ();

    /* The app holds the session bus to the end; GTestDBus ends its daemon
     * when the process exits. */
    (void) g_steal_pointer (&test_bus);

    return result;
}

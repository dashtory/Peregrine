/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Badges on file icons: a volume shows as its drive, a link, an unreadable
 * or a read-only item has a small badge on its icon's lower corner, and
 * nothing is shown after the name. Upstream drew a folder with the mount's
 * symbolic icon after the name, and every emblem there too.
 */

#include <config.h>

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-file-private.h>
#include <nautilus-file-utilities.h>
#include <nautilus-global-preferences.h>
#include <nautilus-grid-cell.h>
#include <nautilus-image.h>
#include <nautilus-name-cell.h>
#include <nautilus-resources.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-item.h>

#include "peregrine/peregrine.h"
#include "peregrine/peregrine-icon-badges.h"

typedef enum
{
    CELL_LIST,
    CELL_GRID,
} CellKind;

static GQuark no_captions[NAUTILUS_GRID_CELL_N_CAPTIONS] = { 0 };

static GtkWidget *
find_widget (GtkWidget  *widget,
             GType       type,
             const char *css_class)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type) &&
        (css_class == NULL || gtk_widget_has_css_class (widget, css_class)))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_widget (child, type, css_class);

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

/* A cell of @kind showing @file, in a window of its own. */
static GtkWidget *
show_cell (CellKind           kind,
           NautilusFile      *file,
           GtkTextDirection   direction,
           GtkWindow        **window)
{
    g_autoptr (NautilusViewItem) item = nautilus_view_item_new (file);
    GtkWidget *cell;

    if (kind == CELL_LIST)
    {
        cell = GTK_WIDGET (nautilus_name_cell_new (NULL));
        g_object_set (cell, "icon-size", NAUTILUS_LIST_ICON_SIZE_SMALL, NULL);
    }
    else
    {
        cell = GTK_WIDGET (nautilus_grid_cell_new (NULL, no_captions));
        g_object_set (cell, "icon-size", NAUTILUS_GRID_ICON_SIZE_SMALL_PLUS, NULL);
    }

    /* Children take the default direction, not their parent's. */
    gtk_widget_set_default_direction (direction);
    *window = GTK_WINDOW (gtk_window_new ());
    gtk_window_set_default_size (*window, 400, 200);
    gtk_window_set_child (*window, cell);
    g_object_set (cell, "item", item, NULL);
    gtk_window_present (*window);
    wait_for_frames (cell);

    return cell;
}

static GtkWidget *
cell_icon (GtkWidget *cell)
{
    return find_widget (cell, NAUTILUS_TYPE_IMAGE, NULL);
}

/* What upstream shows after the name (list) or beside the icon (grid). */
static guint
n_emblems_shown (GtkWidget *cell)
{
    GtkWidget *box = find_widget (cell, GTK_TYPE_BOX, "dimmed");
    guint n = 0;

    g_assert_nonnull (box);
    for (GtkWidget *child = gtk_widget_get_first_child (box);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        n++;
    }

    return n;
}

static guchar *
render (GskRenderNode *node,
        int            width,
        int            height)
{
    g_autoptr (GskRenderer) renderer = gsk_cairo_renderer_new ();
    g_autoptr (GdkTexture) texture = NULL;
    guchar *pixels = g_malloc0 (width * height * 4);

    g_assert_true (gsk_renderer_realize_for_display (renderer, gdk_display_get_default (), NULL));
    texture = gsk_renderer_render_texture (renderer, node, &GRAPHENE_RECT_INIT (0, 0, width, height));
    gsk_renderer_unrealize (renderer);
    gdk_texture_download (texture, pixels, width * 4);

    return pixels;
}

/* Whether drawing @image changes the bare icon inside @rect, and only there. */
static gboolean
draws_only_at (GtkWidget             *image,
               const graphene_rect_t *rect)
{
    int width = gtk_widget_get_width (image);
    int height = gtk_widget_get_height (image);
    GdkPaintable *icon = nautilus_image_get_fallback (NAUTILUS_IMAGE (image));
    g_autoptr (GdkPaintable) widget_paintable = gtk_widget_paintable_new (image);
    GtkSnapshot *snapshot = gtk_snapshot_new ();
    g_autoptr (GskRenderNode) node = NULL;
    g_autoptr (GskRenderNode) bare_node = NULL;
    g_autofree guchar *drawn = NULL;
    g_autofree guchar *bare = NULL;
    gboolean changed_inside = FALSE;

    gdk_paintable_snapshot (widget_paintable, snapshot, width, height);
    node = gtk_snapshot_free_to_node (snapshot);
    snapshot = gtk_snapshot_new ();
    gdk_paintable_snapshot (icon, snapshot,
                            gdk_paintable_get_intrinsic_width (icon),
                            gdk_paintable_get_intrinsic_height (icon));
    bare_node = gtk_snapshot_free_to_node (snapshot);
    g_assert_nonnull (node);
    g_assert_nonnull (bare_node);
    drawn = render (node, width, height);
    bare = render (bare_node, width, height);

    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            gboolean inside = graphene_rect_contains_point (rect, &GRAPHENE_POINT_INIT (x + 0.5, y + 0.5));
            gboolean same = memcmp (drawn + (y * width + x) * 4, bare + (y * width + x) * 4, 4) == 0;

            if (!same && !inside)
            {
                return FALSE;
            }
            changed_inside |= !same;
        }
    }

    return changed_inside;
}

static const char *
badge_icon_name (PeregrineBadges badge)
{
    switch (badge)
    {
        case PEREGRINE_BADGE_LINK:
        {
            return "emblem-symbolic-link";
        }

        case PEREGRINE_BADGE_NO_ACCESS:
        {
            return "emblem-unreadable";
        }

        case PEREGRINE_BADGE_READ_ONLY:
        {
            return "emblem-readonly";
        }

        default:
        {
            g_assert_not_reached ();
        }
    }
}

static gboolean
theme_has (const char *icon_name)
{
    return gtk_icon_theme_has_icon (gtk_icon_theme_get_for_display (gdk_display_get_default ()),
                                    icon_name);
}

/* @badge sits on the lower corner of the icon, start or end, and is drawn. */
static void
assert_badge (GtkWidget       *cell,
              PeregrineBadges  badge,
              gboolean         at_left)
{
    GtkWidget *image = cell_icon (cell);
    int width = gtk_widget_get_width (image);
    int height = gtk_widget_get_height (image);
    graphene_rect_t rect;

    g_assert_cmpuint (peregrine_icon_badges_get (image), ==, badge);
    g_assert_true (peregrine_icon_badges_get_rect (image, badge, &rect));
    g_assert_cmpfloat (rect.size.width, >=, 8);
    g_assert_cmpfloat (rect.size.width, <, width);
    g_assert_cmpfloat (rect.origin.x, ==, at_left ? 0 : width - rect.size.width);
    g_assert_cmpfloat (rect.origin.y, ==, height - rect.size.height);
    if (theme_has (badge_icon_name (badge)))
    {
        g_assert_true (draws_only_at (image, &rect));
    }
    else
    {
        /* As in flatpak-builder's test run, where the portal names the
         * host's theme and no theme is found. */
        g_test_message ("The icon theme has no %s; drawing not checked", badge_icon_name (badge));
    }
}

static NautilusFile *
load_file (GFile *location)
{
    NautilusFile *file = nautilus_file_get (location);

    file_load_attributes (file, NAUTILUS_ATTRIBUTE_INFO | NAUTILUS_ATTRIBUTE_MOUNT);

    return file;
}

static GFile *
tmp_child (const char *name)
{
    return g_file_new_build_filename (test_get_tmp_dir (), name, NULL);
}

static void
close_window (GtkWindow *window)
{
    gtk_window_destroy (window);
    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
    test_clear_tmp_dir ();
}

/* The root shows as the system disk, with no drive glyph after its name. */
static void
test_root_is_a_drive (void)
{
    g_autoptr (GFile) root = g_file_new_for_path ("/");
    g_autoptr (NautilusFile) file = load_file (root);
    GtkWindow *window;
    GtkWidget *cell = show_cell (CELL_LIST, file, GTK_TEXT_DIR_LTR, &window);
    GdkPaintable *icon = nautilus_image_get_fallback (NAUTILUS_IMAGE (cell_icon (cell)));

    g_assert_true (GTK_IS_ICON_PAINTABLE (icon));
    g_assert_true (g_str_has_prefix (gtk_icon_paintable_get_icon_name (GTK_ICON_PAINTABLE (icon)),
                                     "drive-harddisk"));
    g_assert_cmpuint (n_emblems_shown (cell), ==, 0);

    close_window (window);
}

/* A folder that cannot be read: the badge on the lower end corner. */
static void
check_no_access (CellKind kind)
{
    g_autoptr (GFile) location = tmp_child ("locked");
    g_autoptr (NautilusFile) file = NULL;
    GtkWindow *window;
    GtkWidget *cell;

    g_assert_true (g_file_make_directory (location, NULL, NULL));
    g_assert_true (g_file_set_attribute_uint32 (location, G_FILE_ATTRIBUTE_UNIX_MODE, 0000,
                                                G_FILE_QUERY_INFO_NONE, NULL, NULL));
    file = load_file (location);
    /* Tests may run as root, who reads it anyway. */
    file->details->can_read = FALSE;

    cell = show_cell (kind, file, GTK_TEXT_DIR_LTR, &window);
    assert_badge (cell, PEREGRINE_BADGE_NO_ACCESS, FALSE);
    g_assert_cmpuint (n_emblems_shown (cell), ==, 0);

    g_file_set_attribute_uint32 (location, G_FILE_ATTRIBUTE_UNIX_MODE, 0755,
                                 G_FILE_QUERY_INFO_NONE, NULL, NULL);
    close_window (window);
}

static void
test_list_no_access (void)
{
    check_no_access (CELL_LIST);
}

static void
test_grid_no_access (void)
{
    check_no_access (CELL_GRID);
}

/* A link: the badge on the lower start corner, the right one in RTL. */
static void
check_link (GtkTextDirection direction)
{
    g_autoptr (GFile) target = tmp_child ("notes.txt");
    g_autoptr (GFile) location = tmp_child ("notes link.txt");
    g_autoptr (NautilusFile) file = NULL;
    GtkWindow *window;
    GtkWidget *cell;

    g_assert_true (g_file_set_contents (g_file_peek_path (target), "notes", -1, NULL));
    g_assert_true (g_file_make_symbolic_link (location, "notes.txt", NULL, NULL));
    file = load_file (location);

    cell = show_cell (CELL_LIST, file, direction, &window);
    assert_badge (cell, PEREGRINE_BADGE_LINK, direction == GTK_TEXT_DIR_LTR);
    g_assert_cmpuint (n_emblems_shown (cell), ==, 0);

    close_window (window);
    gtk_widget_set_default_direction (GTK_TEXT_DIR_LTR);
}

static void
test_link (void)
{
    check_link (GTK_TEXT_DIR_LTR);
}

static void
test_link_rtl (void)
{
    check_link (GTK_TEXT_DIR_RTL);
}

/* A file that cannot be written, in a folder that can: the lock. */
static void
test_read_only (void)
{
    g_autoptr (GFile) location = tmp_child ("read-only.txt");
    g_autoptr (NautilusFile) file = NULL;
    GtkWindow *window;
    GtkWidget *cell;

    g_assert_true (g_file_set_contents (g_file_peek_path (location), "text", -1, NULL));
    g_assert_true (g_file_set_attribute_uint32 (location, G_FILE_ATTRIBUTE_UNIX_MODE, 0444,
                                                G_FILE_QUERY_INFO_NONE, NULL, NULL));
    file = load_file (location);
    /* Tests may run as root, who writes it anyway. */
    file->details->can_write = FALSE;

    cell = show_cell (CELL_LIST, file, GTK_TEXT_DIR_LTR, &window);
    assert_badge (cell, PEREGRINE_BADGE_READ_ONLY, FALSE);
    g_assert_cmpuint (n_emblems_shown (cell), ==, 0);

    close_window (window);
}

/* An extension's emblem is not shown, after the name or on the icon. */
static void
test_extension_emblem (void)
{
    g_autoptr (GFile) location = tmp_child ("shared.txt");
    g_autoptr (NautilusFile) file = NULL;
    GtkWindow *window;
    GtkWidget *cell;

    g_assert_true (g_file_set_contents (g_file_peek_path (location), "text", -1, NULL));
    file = load_file (location);
    file->details->extension_emblems = g_list_prepend (file->details->extension_emblems,
                                                       g_strdup ("shared"));

    cell = show_cell (CELL_LIST, file, GTK_TEXT_DIR_LTR, &window);
    g_assert_cmpuint (peregrine_icon_badges_get (cell_icon (cell)), ==, PEREGRINE_BADGE_NONE);
    g_assert_cmpuint (n_emblems_shown (cell), ==, 0);

    close_window (window);
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;

    test_isolate_user_dirs ();
    gtk_test_init (&argc, &argv, NULL);

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    adw_init ();
    peregrine_init ();

    g_test_add_func ("/peregrine/icon-badges/root-is-a-drive", test_root_is_a_drive);
    g_test_add_func ("/peregrine/icon-badges/list-no-access", test_list_no_access);
    g_test_add_func ("/peregrine/icon-badges/grid-no-access", test_grid_no_access);
    g_test_add_func ("/peregrine/icon-badges/link", test_link);
    g_test_add_func ("/peregrine/icon-badges/link-rtl", test_link_rtl);
    g_test_add_func ("/peregrine/icon-badges/read-only", test_read_only);
    g_test_add_func ("/peregrine/icon-badges/extension-emblem", test_extension_emblem);

    return g_test_run ();
}

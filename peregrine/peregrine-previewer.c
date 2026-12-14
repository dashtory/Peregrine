/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The preview window: one floating window for the application, opened and
 * closed with the space bar. Upstream handed the file to Sushi over D-Bus,
 * which is often not installed outside GNOME; this file is built instead of
 * src/nautilus-previewer.c and keeps its functions, so the files view calls
 * it unchanged.
 *
 * With one file selected, the arrow keys move the selection in the files
 * view and the preview follows it. With several, they page through those
 * files and the selection stays; the overview shows them all at once.
 */

#define G_LOG_DOMAIN "peregrine-previewer"

#include <config.h>

#include "peregrine-previewer.h"

#include <adwaita.h>

#include "peregrine.h"
#include "nautilus-file.h"
#include "nautilus-files-view.h"
#include "nautilus-mime-actions.h"
#include "nautilus-previewer.h"
#include "nautilus-window-slot.h"

#define DEFAULT_WIDTH 960
#define DEFAULT_HEIGHT 720
#define SHEET_ICON_SIZE 128

#define PEREGRINE_TYPE_PREVIEWER (peregrine_previewer_get_type ())
G_DECLARE_FINAL_TYPE (PeregrinePreviewer, peregrine_previewer, PEREGRINE, PREVIEWER, AdwWindow)

struct _PeregrinePreviewer
{
    AdwWindow parent_instance;

    GtkStack *stack;
    PeregrinePreviewContent *content;
    AdwWindowTitle *title;
    GtkWidget *nav_box;
    GtkToggleButton *sheet_button;
    GtkWidget *open_button;
    GtkButton *fullscreen_button;
    GtkGridView *sheet_view;

    GListStore *items; /* NautilusFile */
    guint current;

    NautilusWindowSlot *slot; /* weak */
};

G_DEFINE_FINAL_TYPE (PeregrinePreviewer, peregrine_previewer, ADW_TYPE_WINDOW)

static PeregrinePreviewer *previewer = NULL; /* weak */

static NautilusFile *
get_current_file (PeregrinePreviewer *self)
{
    if (self->current >= g_list_model_get_n_items (G_LIST_MODEL (self->items)))
    {
        return NULL;
    }

    /* The store holds its own reference. */
    g_autoptr (NautilusFile) file = g_list_model_get_item (G_LIST_MODEL (self->items), self->current);

    return file;
}

static void
update_open_button (PeregrinePreviewer *self,
                    NautilusFile       *file)
{
    g_autoptr (GAppInfo) app = NULL;
    g_autofree char *label = NULL;

    /* Opens in, or from, the window the file was chosen in. */
    gtk_widget_set_visible (self->open_button, self->slot != NULL);

    if (nautilus_file_is_directory (file))
    {
        gtk_button_set_label (GTK_BUTTON (self->open_button), P_ ("Open"));
        return;
    }

    /* An archive opens by extracting it, as a double click does. */
    if (nautilus_mime_file_extracts (file))
    {
        /* TRANSLATORS: the preview window's button for an archive. */
        gtk_button_set_label (GTK_BUTTON (self->open_button), P_ ("Extract"));
        return;
    }

    /* In a sandbox the default application is unknown: the file opens
     * through the portal, which asks. */
    app = nautilus_mime_get_default_application_for_file (file);
    if (app != NULL)
    {
        /* TRANSLATORS: the preview window's button, as in "Open with Image
         * Viewer". */
        label = g_strdup_printf (P_ ("Open with %s"), g_app_info_get_display_name (app));
    }
    gtk_button_set_label (GTK_BUTTON (self->open_button), label != NULL ? label : P_ ("Open"));
}

static void
update_title (PeregrinePreviewer *self)
{
    NautilusFile *file = get_current_file (self);
    guint n_items = g_list_model_get_n_items (G_LIST_MODEL (self->items));

    if (gtk_toggle_button_get_active (self->sheet_button))
    {
        g_autofree char *count = g_strdup_printf (g_dngettext (PEREGRINE_GETTEXT_PACKAGE,
                                                               "%u Item", "%u Items", n_items),
                                                  n_items);

        adw_window_title_set_title (self->title, count);
        gtk_window_set_title (GTK_WINDOW (self), count);
        gtk_widget_set_visible (self->open_button, FALSE);
        return;
    }

    if (file == NULL)
    {
        return;
    }

    adw_window_title_set_title (self->title, nautilus_file_get_display_name (file));
    gtk_window_set_title (GTK_WINDOW (self), nautilus_file_get_display_name (file));
    update_open_button (self, file);
}

static void
show_current (PeregrinePreviewer *self)
{
    peregrine_preview_content_set_file (self->content, get_current_file (self));
    update_title (self);
}

static void
set_files (PeregrinePreviewer *self,
           GList              *files,
           NautilusFile       *current)
{
    guint n_items = g_list_model_get_n_items (G_LIST_MODEL (self->items));
    gboolean same = n_items == g_list_length (files);
    guint position = 0;

    for (GList *l = files; same && l != NULL; l = l->next, position++)
    {
        g_autoptr (NautilusFile) file = g_list_model_get_item (G_LIST_MODEL (self->items), position);

        same = (file == l->data);
    }

    if (!same)
    {
        g_list_store_remove_all (self->items);
        for (GList *l = files; l != NULL; l = l->next)
        {
            g_list_store_append (self->items, l->data);
        }
        gtk_toggle_button_set_active (self->sheet_button, FALSE);
        self->current = 0;
    }

    /* The selection reported again (the view does so whenever it becomes
     * active) keeps the file the user paged to. */
    if (!same || g_list_length (files) == 1)
    {
        g_list_store_find (self->items, current, &self->current);
    }

    gtk_widget_set_visible (self->nav_box, g_list_length (files) > 1);
    show_current (self);
}

/**
 * peregrine_previewer_move:
 * @direction: an arrow key's direction
 *
 * What an arrow key does in the window: pages through the selected files,
 * or with one file selected, moves the selection in the files view.
 */
void
peregrine_previewer_move (GtkDirectionType direction)
{
    PeregrinePreviewer *self = previewer;
    guint n_items;

    if (self == NULL)
    {
        return;
    }

    n_items = g_list_model_get_n_items (G_LIST_MODEL (self->items));
    if (n_items > 1)
    {
        gboolean back = (direction == GTK_DIR_UP || direction == GTK_DIR_LEFT);

        self->current = (self->current + (back ? n_items - 1 : 1)) % n_items;
        show_current (self);
        return;
    }

    if (self->slot != NULL)
    {
        NautilusFilesView *view = nautilus_window_slot_get_current_view (self->slot);

        if (view != NULL)
        {
            nautilus_files_view_preview_selection_event (view, direction);
        }
    }
}

/**
 * peregrine_previewer_show_sheet:
 * @show: whether to show the overview instead of the current file
 */
void
peregrine_previewer_show_sheet (gboolean show)
{
    if (previewer != NULL)
    {
        gtk_toggle_button_set_active (previewer->sheet_button, show);
    }
}

GListModel *
peregrine_previewer_get_sheet (void)
{
    if (previewer == NULL)
    {
        return NULL;
    }

    return G_LIST_MODEL (gtk_grid_view_get_model (previewer->sheet_view));
}

static void
on_sheet_toggled (PeregrinePreviewer *self)
{
    gboolean sheet = gtk_toggle_button_get_active (self->sheet_button);

    gtk_stack_set_visible_child_name (self->stack, sheet ? "sheet" : "file");
    if (sheet)
    {
        /* Nothing plays behind the sheet. */
        peregrine_preview_content_set_file (self->content, NULL);
        gtk_widget_grab_focus (GTK_WIDGET (self->sheet_view));
    }
    else
    {
        show_current (self);
    }
    update_title (self);
}

static void
on_sheet_activate (GtkGridView *view,
                   guint        position,
                   gpointer     user_data)
{
    PeregrinePreviewer *self = user_data;

    self->current = position;
    gtk_toggle_button_set_active (self->sheet_button, FALSE);
}

static void
sheet_setup (GtkSignalListItemFactory *factory,
             GtkListItem              *item,
             gpointer                  user_data)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *picture = gtk_picture_new ();
    GtkWidget *label = gtk_label_new (NULL);

    gtk_picture_set_content_fit (GTK_PICTURE (picture), GTK_CONTENT_FIT_SCALE_DOWN);
    gtk_widget_set_size_request (picture, SHEET_ICON_SIZE, SHEET_ICON_SIZE);
    gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars (GTK_LABEL (label), 18);
    gtk_box_append (GTK_BOX (box), picture);
    gtk_box_append (GTK_BOX (box), label);
    gtk_list_item_set_child (item, box);
}

static void
sheet_bind (GtkSignalListItemFactory *factory,
            GtkListItem              *item,
            gpointer                  user_data)
{
    NautilusFile *file = gtk_list_item_get_item (item);
    GtkWidget *box = gtk_list_item_get_child (item);
    GtkWidget *picture = gtk_widget_get_first_child (box);
    GtkWidget *label = gtk_widget_get_next_sibling (picture);
    g_autoptr (GdkPaintable) icon = NULL;

    icon = nautilus_file_get_icon_paintable (file, SHEET_ICON_SIZE, gtk_widget_get_scale_factor (box),
                                             NAUTILUS_FILE_ICON_FLAGS_USE_THUMBNAILS);
    gtk_picture_set_paintable (GTK_PICTURE (picture), icon);
    gtk_label_set_text (GTK_LABEL (label), nautilus_file_get_display_name (file));
}

static void
action_previous (GtkWidget  *widget,
                 const char *action_name,
                 GVariant   *parameter)
{
    peregrine_previewer_move (GTK_DIR_LEFT);
}

static void
action_next (GtkWidget  *widget,
             const char *action_name,
             GVariant   *parameter)
{
    peregrine_previewer_move (GTK_DIR_RIGHT);
}

static void
action_fullscreen (GtkWidget  *widget,
                   const char *action_name,
                   GVariant   *parameter)
{
    GtkWindow *window = GTK_WINDOW (widget);

    if (gtk_window_is_fullscreen (window))
    {
        gtk_window_unfullscreen (window);
    }
    else
    {
        gtk_window_fullscreen (window);
    }
}

static void
on_fullscreen_changed (PeregrinePreviewer *self)
{
    gboolean fullscreen = gtk_window_is_fullscreen (GTK_WINDOW (self));

    gtk_button_set_icon_name (self->fullscreen_button,
                              fullscreen ? "view-restore-symbolic" : "view-fullscreen-symbolic");
    gtk_widget_set_tooltip_text (GTK_WIDGET (self->fullscreen_button),
                                 fullscreen ? P_ ("Leave Full Screen") : P_ ("Full Screen"));
}

static void
action_open (GtkWidget  *widget,
             const char *action_name,
             GVariant   *parameter)
{
    PeregrinePreviewer *self = PEREGRINE_PREVIEWER (widget);
    NautilusFile *file = get_current_file (self);

    if (file == NULL || self->slot == NULL)
    {
        return;
    }

    if (nautilus_file_is_directory (file))
    {
        g_autoptr (GFile) location = nautilus_file_get_location (file);

        nautilus_window_slot_open_location_full (self->slot, location, NULL);
    }
    else if (nautilus_mime_file_extracts (file))
    {
        /* The view extracts beside the archive; the activation below
         * refuses archives. */
        NautilusFilesView *view = nautilus_window_slot_get_current_view (self->slot);

        if (view != NULL)
        {
            nautilus_files_view_activate_file (view, file, NAUTILUS_OPEN_FLAG_NORMAL);
        }
    }
    else
    {
        /* As a double click does, so it also works in a sandbox. */
        g_autoptr (GList) files = g_list_prepend (NULL, file);
        g_autofree char *directory = nautilus_file_get_parent_uri (file);
        GtkWindow *parent = gtk_window_get_transient_for (GTK_WINDOW (self));

        nautilus_mime_activate_files (parent != NULL ? parent : GTK_WINDOW (self), self->slot,
                                      files, directory, NAUTILUS_OPEN_FLAG_NORMAL, TRUE);
    }

    gtk_widget_set_visible (widget, FALSE);
}

static gboolean
on_key_pressed (GtkEventControllerKey *controller,
                guint                  keyval,
                guint                  keycode,
                GdkModifierType        state,
                gpointer               user_data)
{
    PeregrinePreviewer *self = user_data;
    gboolean sheet = gtk_toggle_button_get_active (self->sheet_button);

    if ((state & gtk_accelerator_get_default_mod_mask ()) != 0)
    {
        return GDK_EVENT_PROPAGATE;
    }

    switch (keyval)
    {
        case GDK_KEY_space:
        case GDK_KEY_Escape:
        {
            gtk_widget_set_visible (GTK_WIDGET (self), FALSE);
            return GDK_EVENT_STOP;
        }

        case GDK_KEY_Up:
        case GDK_KEY_KP_Up:
        {
            if (!sheet)
            {
                peregrine_previewer_move (GTK_DIR_UP);
                return GDK_EVENT_STOP;
            }
        }
        break;

        case GDK_KEY_Down:
        case GDK_KEY_KP_Down:
        {
            if (!sheet)
            {
                peregrine_previewer_move (GTK_DIR_DOWN);
                return GDK_EVENT_STOP;
            }
        }
        break;

        case GDK_KEY_Left:
        case GDK_KEY_KP_Left:
        {
            if (!sheet)
            {
                peregrine_previewer_move (GTK_DIR_LEFT);
                return GDK_EVENT_STOP;
            }
        }
        break;

        case GDK_KEY_Right:
        case GDK_KEY_KP_Right:
        {
            if (!sheet)
            {
                peregrine_previewer_move (GTK_DIR_RIGHT);
                return GDK_EVENT_STOP;
            }
        }
        break;

        default:
        {
        }
        break;
    }

    return GDK_EVENT_PROPAGATE;
}

static void
on_visible_changed (PeregrinePreviewer *self)
{
    if (gtk_widget_get_visible (GTK_WIDGET (self)))
    {
        return;
    }

    /* Stops playback and frees what was loaded. */
    peregrine_preview_content_set_file (self->content, NULL);
    g_list_store_remove_all (self->items);
    gtk_toggle_button_set_active (self->sheet_button, FALSE);
    gtk_widget_remove_css_class (GTK_WIDGET (self), "peregrine-previewer-appear");
    if (gtk_window_is_fullscreen (GTK_WINDOW (self)))
    {
        gtk_window_unfullscreen (GTK_WINDOW (self));
    }
}

static GtkWidget *
icon_button (const char *icon_name,
             const char *tooltip,
             const char *action_name)
{
    GtkWidget *button = gtk_button_new_from_icon_name (icon_name);

    gtk_widget_set_tooltip_text (button, tooltip);
    gtk_actionable_set_action_name (GTK_ACTIONABLE (button), action_name);

    return button;
}

static void
peregrine_previewer_init (PeregrinePreviewer *self)
{
    GtkWidget *toolbar_view = adw_toolbar_view_new ();
    GtkWidget *header_bar = adw_header_bar_new ();
    GtkWidget *scrolled = gtk_scrolled_window_new ();
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new ();
    GtkEventController *keys = gtk_event_controller_key_new ();
    GtkNoSelection *selection;

    gtk_window_set_default_size (GTK_WINDOW (self), DEFAULT_WIDTH, DEFAULT_HEIGHT);
    gtk_window_set_hide_on_close (GTK_WINDOW (self), TRUE);
    gtk_window_set_destroy_with_parent (GTK_WINDOW (self), TRUE);
    gtk_widget_add_css_class (GTK_WIDGET (self), "peregrine-previewer");

    self->items = g_list_store_new (NAUTILUS_TYPE_FILE);

    /* Header: close and paging on the left, the name in the middle, open
     * and full screen on the right. */
    adw_header_bar_set_show_start_title_buttons (ADW_HEADER_BAR (header_bar), FALSE);
    adw_header_bar_set_show_end_title_buttons (ADW_HEADER_BAR (header_bar), FALSE);
    adw_header_bar_pack_start (ADW_HEADER_BAR (header_bar),
                               icon_button ("window-close-symbolic", P_ ("Close"), "window.close"));

    self->nav_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class (self->nav_box, "linked");
    gtk_box_append (GTK_BOX (self->nav_box),
                    icon_button ("go-previous-symbolic", P_ ("Previous"), "previewer.previous"));
    gtk_box_append (GTK_BOX (self->nav_box),
                    icon_button ("go-next-symbolic", P_ ("Next"), "previewer.next"));
    self->sheet_button = GTK_TOGGLE_BUTTON (gtk_toggle_button_new ());
    gtk_button_set_icon_name (GTK_BUTTON (self->sheet_button), "view-grid-symbolic");
    gtk_widget_set_tooltip_text (GTK_WIDGET (self->sheet_button), P_ ("Overview"));
    gtk_widget_set_margin_start (GTK_WIDGET (self->sheet_button), 6);
    gtk_box_append (GTK_BOX (self->nav_box), GTK_WIDGET (self->sheet_button));
    gtk_widget_set_visible (self->nav_box, FALSE);
    adw_header_bar_pack_start (ADW_HEADER_BAR (header_bar), self->nav_box);
    g_signal_connect_swapped (self->sheet_button, "toggled", G_CALLBACK (on_sheet_toggled), self);

    self->title = ADW_WINDOW_TITLE (adw_window_title_new ("", ""));
    adw_header_bar_set_title_widget (ADW_HEADER_BAR (header_bar), GTK_WIDGET (self->title));

    self->fullscreen_button = GTK_BUTTON (icon_button ("view-fullscreen-symbolic", P_ ("Full Screen"),
                                                       "previewer.fullscreen"));
    adw_header_bar_pack_end (ADW_HEADER_BAR (header_bar), GTK_WIDGET (self->fullscreen_button));
    self->open_button = gtk_button_new ();
    gtk_actionable_set_action_name (GTK_ACTIONABLE (self->open_button), "previewer.open");
    gtk_widget_set_visible (self->open_button, FALSE);
    adw_header_bar_pack_end (ADW_HEADER_BAR (header_bar), self->open_button);

    adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (toolbar_view), header_bar);

    /* Body: the file, or the sheet of all selected files. */
    self->stack = GTK_STACK (gtk_stack_new ());
    self->content = PEREGRINE_PREVIEW_CONTENT (peregrine_preview_content_new ());
    gtk_stack_add_named (self->stack, GTK_WIDGET (self->content), "file");

    g_signal_connect (factory, "setup", G_CALLBACK (sheet_setup), self);
    g_signal_connect (factory, "bind", G_CALLBACK (sheet_bind), self);
    selection = gtk_no_selection_new (g_object_ref (G_LIST_MODEL (self->items)));
    self->sheet_view = GTK_GRID_VIEW (gtk_grid_view_new (GTK_SELECTION_MODEL (selection), factory));
    gtk_grid_view_set_single_click_activate (self->sheet_view, TRUE);
    gtk_grid_view_set_max_columns (self->sheet_view, 8);
    gtk_widget_add_css_class (GTK_WIDGET (self->sheet_view), "peregrine-previewer-sheet");
    g_signal_connect (self->sheet_view, "activate", G_CALLBACK (on_sheet_activate), self);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), GTK_WIDGET (self->sheet_view));
    gtk_stack_add_named (self->stack, scrolled, "sheet");

    adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (toolbar_view), GTK_WIDGET (self->stack));
    adw_window_set_content (ADW_WINDOW (self), toolbar_view);

    /* Before any child, so the arrows page through files even where the
     * focus would take them. */
    gtk_event_controller_set_propagation_phase (keys, GTK_PHASE_CAPTURE);
    g_signal_connect (keys, "key-pressed", G_CALLBACK (on_key_pressed), self);
    gtk_widget_add_controller (GTK_WIDGET (self), keys);

    g_signal_connect (self, "notify::visible", G_CALLBACK (on_visible_changed), NULL);
    g_signal_connect (self, "notify::fullscreened", G_CALLBACK (on_fullscreen_changed), NULL);
}

static void
peregrine_previewer_dispose (GObject *object)
{
    PeregrinePreviewer *self = PEREGRINE_PREVIEWER (object);

    g_clear_weak_pointer (&self->slot);
    if (self->content != NULL)
    {
        peregrine_preview_content_set_file (self->content, NULL);
    }

    G_OBJECT_CLASS (peregrine_previewer_parent_class)->dispose (object);
}

static void
peregrine_previewer_finalize (GObject *object)
{
    PeregrinePreviewer *self = PEREGRINE_PREVIEWER (object);

    g_clear_object (&self->items);

    G_OBJECT_CLASS (peregrine_previewer_parent_class)->finalize (object);
}

static void
peregrine_previewer_class_init (PeregrinePreviewerClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    object_class->dispose = peregrine_previewer_dispose;
    object_class->finalize = peregrine_previewer_finalize;

    gtk_widget_class_install_action (widget_class, "previewer.previous", NULL, action_previous);
    gtk_widget_class_install_action (widget_class, "previewer.next", NULL, action_next);
    gtk_widget_class_install_action (widget_class, "previewer.open", NULL, action_open);
    gtk_widget_class_install_action (widget_class, "previewer.fullscreen", NULL, action_fullscreen);
}

static void
on_last_window_closed (void)
{
    if (previewer != NULL)
    {
        gtk_widget_set_visible (GTK_WIDGET (previewer), FALSE);
    }
}

static PeregrinePreviewer *
ensure_previewer (void)
{
    GApplication *application = g_application_get_default ();

    if (previewer != NULL)
    {
        return previewer;
    }

    previewer = g_object_new (PEREGRINE_TYPE_PREVIEWER, NULL);
    g_object_add_weak_pointer (G_OBJECT (previewer), (gpointer *) &previewer);

    if (application != NULL &&
        g_signal_lookup ("last-window-closed", G_OBJECT_TYPE (application)) != 0)
    {
        g_signal_connect_object (application, "last-window-closed",
                                 G_CALLBACK (on_last_window_closed), previewer, G_CONNECT_DEFAULT);
    }

    return previewer;
}

/* Upstream's interface, src/nautilus-previewer.h */

void
nautilus_previewer_call_show_file (const gchar        *uri,
                                   NautilusWindowSlot *slot,
                                   gboolean            close_if_already_visible)
{
    PeregrinePreviewer *self;
    g_autoptr (NautilusFile) file = NULL;
    g_autolist (NautilusFile) selection = NULL;
    NautilusFilesView *view;
    GtkRoot *root;

    if (nautilus_previewer_is_visible () && close_if_already_visible)
    {
        gtk_widget_set_visible (GTK_WIDGET (previewer), FALSE);
        return;
    }

    self = ensure_previewer ();
    file = nautilus_file_get_by_uri (uri);
    g_set_weak_pointer (&self->slot, slot);

    root = slot != NULL ? gtk_widget_get_root (GTK_WIDGET (slot)) : NULL;
    if (GTK_IS_WINDOW (root) && GTK_WINDOW (root) != gtk_window_get_transient_for (GTK_WINDOW (self)))
    {
        gtk_window_set_transient_for (GTK_WINDOW (self), GTK_WINDOW (root));
    }

    view = slot != NULL ? nautilus_window_slot_get_current_view (slot) : NULL;
    if (view != NULL)
    {
        selection = nautilus_files_view_get_selection (view);
    }

    if (g_list_length (selection) > 1 && g_list_find (selection, file) != NULL)
    {
        set_files (self, selection, file);
    }
    else
    {
        g_autoptr (GList) single = g_list_prepend (NULL, file);

        set_files (self, single, file);
    }

    if (!gtk_widget_get_visible (GTK_WIDGET (self)))
    {
        gtk_widget_add_css_class (GTK_WIDGET (self), "peregrine-previewer-appear");
    }
    gtk_window_present (GTK_WINDOW (self));
}

gboolean
nautilus_previewer_is_visible (void)
{
    return previewer != NULL && gtk_widget_get_visible (GTK_WIDGET (previewer));
}

void
nautilus_previewer_setup (void)
{
    /* The window is made on first use. */
}

void
nautilus_previewer_teardown (GDBusConnection *connection)
{
    if (previewer != NULL)
    {
        gtk_window_destroy (GTK_WINDOW (previewer));
    }
}

/* For tests */

GtkWindow *
peregrine_previewer_get_window (void)
{
    return GTK_WINDOW (previewer);
}

PeregrinePreviewContent *
peregrine_previewer_get_content (void)
{
    return previewer != NULL ? previewer->content : NULL;
}

GtkButton *
peregrine_previewer_get_open_button (void)
{
    return previewer != NULL ? GTK_BUTTON (previewer->open_button) : NULL;
}

guint
peregrine_previewer_get_n_items (void)
{
    return previewer != NULL ? g_list_model_get_n_items (G_LIST_MODEL (previewer->items)) : 0;
}

guint
peregrine_previewer_get_current (void)
{
    return previewer != NULL ? previewer->current : 0;
}

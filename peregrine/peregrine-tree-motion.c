/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-tree-motion.h"

#include <adwaita.h>

#include "nautilus-view-cell.h"
#include "nautilus-view-item.h"

#define MOTION_KEY "peregrine-tree-motion"
#define DURATION 200
/* libadwaita's --window-radius for a floating window with its own
 * decorations. */
#define WINDOW_RADIUS 15

/* A folder opening in the tree inserts its items after it, and closing
 * removes them: GtkColumnView lays the rows out again at once, and has no
 * item animations. Here everything below the folder slides down from
 * under it, or up under it.
 *
 * A row cannot be clipped to the folder's edge in GTK, and the rows of a
 * closing folder are gone before they can be drawn. So this layer over
 * the list keeps an image of the scrolled list from before the change and
 * one from after it, and for a moment draws the area below the folder
 * from them, on the view's background (which the window paints, further
 * up): the two slide past each other, clipped at the folder's bottom
 * edge. The time is fixed, so a longer list moves faster. Two images
 * moving cost next to nothing; the list itself does not move.
 *
 * Only a folder opening or closing slides. Files added, removed or moved
 * change the stores of the view's items, which pass the change up to the
 * tree; the tree opening or closing a folder changes no store. The one
 * store change that slides is the first filling of an empty folder just
 * opened, whose items arrive once loaded, and only if nothing else
 * changed with it: the image from before would still show the other
 * change undone. */

G_DECLARE_FINAL_TYPE (PeregrineTreeMotion, peregrine_tree_motion, PEREGRINE, TREE_MOTION, GtkWidget)

struct _PeregrineTreeMotion
{
    GtkWidget parent_instance;

    /* Not owned: the layer goes with the column view. */
    GtkWidget *column_view;
    GtkWidget *list;
    gulong hook_id;
    /* The scrolled list as it was last drawn. A widget's own cached
     * drawing is dropped as soon as anything in it asks to be redrawn, as
     * the rows of a closing folder do before the view hears of the change;
     * a paintable keeps the last frame. */
    GdkPaintable *content;
    AdwAnimation *animation;
    double progress;
    GdkRGBA background;

    /* The motion in progress. */
    gboolean opening;
    guint position;
    guint count;
    /* The folder row's bottom edge, in the list's coordinates. */
    float top;
    /* How far everything below moves: as far as the folder's items
     * reach, but no further than the bottom of the list. */
    float extent;
    GdkPaintable *before;
    GdkPaintable *after;
    GdkFrameClock *clock;
    gulong paint_id;
    guint settle_id;
    gboolean settled;

    /* A store of items changed, and the tree has not passed it up yet. */
    gboolean store_pending;
    /* That change filled an empty store. */
    gboolean store_filled;
    /* Some other store changed since the main loop last went idle. */
    gboolean stores_changed;
    guint idle_id;
};

G_DEFINE_FINAL_TYPE (PeregrineTreeMotion, peregrine_tree_motion, GTK_TYPE_WIDGET)

enum
{
    PROP_0,
    PROP_PROGRESS,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

static guint
get_row_position (GtkWidget *widget)
{
    if (NAUTILUS_IS_VIEW_CELL (widget))
    {
        return nautilus_view_cell_get_position (NAUTILUS_VIEW_CELL (widget));
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        guint position = get_row_position (child);

        if (position != GTK_INVALID_LIST_POSITION)
        {
            return position;
        }
    }

    return GTK_INVALID_LIST_POSITION;
}

/* The row widget showing @position, if it is laid out. */
static GtkWidget *
find_row (GtkWidget *list,
          guint      position)
{
    for (GtkWidget *row = gtk_widget_get_first_child (list);
         row != NULL;
         row = gtk_widget_get_next_sibling (row))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (row), "row") == 0 &&
            gtk_widget_get_mapped (row) &&
            gtk_widget_get_height (row) > 0 &&
            get_row_position (row) == position)
        {
            return row;
        }
    }

    return NULL;
}

static float
get_list_bottom (GtkWidget *list)
{
    graphene_rect_t box;

    if (!gtk_widget_compute_bounds (list, list, &box))
    {
        return 0;
    }

    return box.origin.y + box.size.height;
}

/* How far the rows after the folder's items are from its first one: how
 * far everything moves. Rows out of sight move the whole way down. */
static float
measure_extent (PeregrineTreeMotion *self)
{
    float most = get_list_bottom (self->list) - self->top;
    GtkWidget *first = find_row (self->list, self->position);
    GtkWidget *next = find_row (self->list, self->position + self->count);
    graphene_rect_t first_bounds, next_bounds;

    if (first == NULL || next == NULL ||
        !gtk_widget_compute_bounds (first, self->list, &first_bounds) ||
        !gtk_widget_compute_bounds (next, self->list, &next_bounds))
    {
        return most;
    }

    return MIN (next_bounds.origin.y - first_bounds.origin.y, most);
}

/* The scrolled list below this layer. */
static GtkWidget *
get_content (PeregrineTreeMotion *self)
{
    GtkWidget *overlay = gtk_widget_get_parent (GTK_WIDGET (self));

    return GTK_IS_OVERLAY (overlay) ? gtk_overlay_get_child (GTK_OVERLAY (overlay)) : NULL;
}

/* Right after a frame is drawn, the list's own drawing is fresh, while
 * the paintable takes it up a little later. */
static GdkPaintable *
take_drawn_image (PeregrineTreeMotion *self)
{
    g_autoptr (GdkPaintable) drawn = gtk_widget_paintable_new (get_content (self));

    return gdk_paintable_get_current_image (drawn);
}

static void
stop_waiting (PeregrineTreeMotion *self)
{
    if (self->paint_id != 0)
    {
        g_signal_handler_disconnect (self->clock, self->paint_id);
        self->paint_id = 0;
    }
    g_clear_handle_id (&self->settle_id, g_source_remove);
    g_clear_object (&self->clock);
}

static void
finish (PeregrineTreeMotion *self)
{
    stop_waiting (self);
    if (adw_animation_get_state (self->animation) == ADW_ANIMATION_PLAYING ||
        adw_animation_get_state (self->animation) == ADW_ANIMATION_PAUSED)
    {
        adw_animation_reset (self->animation);
    }
    g_clear_object (&self->before);
    g_clear_object (&self->after);
    gtk_widget_set_visible (GTK_WIDGET (self), FALSE);
}

static gboolean
on_settled (gpointer user_data)
{
    PeregrineTreeMotion *self = user_data;

    self->settle_id = 0;
    self->settled = TRUE;
    gtk_widget_queue_draw (GTK_WIDGET (self));

    return G_SOURCE_REMOVE;
}

/* The view lays the rows out again and draws them in the frame after the
 * change, under this layer, which still shows the image from before. The
 * stripes below the last row follow from an idle callback
 * (peregrine-list-stripes.c), so the image after is taken in the frame
 * after the idle ones have run. */
static void
on_after_paint (PeregrineTreeMotion *self)
{
    if (!self->settled)
    {
        if (self->settle_id == 0)
        {
            self->settle_id = g_idle_add_full (G_PRIORITY_LOW, on_settled, self, NULL);
        }
        return;
    }

    stop_waiting (self);
    self->after = take_drawn_image (self);
    if (self->opening)
    {
        self->extent = measure_extent (self);
    }
    if (self->extent <= 0)
    {
        finish (self);
        return;
    }

    adw_animation_play (self->animation);
}

static GtkTreeListRow *
get_tree_row (GListModel *model,
              guint       position)
{
    g_autoptr (GObject) item = g_list_model_get_item (model, position);

    /* The model keeps the item. */
    return GTK_IS_TREE_LIST_ROW (item) ? GTK_TREE_LIST_ROW (item) : NULL;
}

/* Called as the model announces the change, before the view has seen it:
 * the list still shows the rows from before. */
static void
start (PeregrineTreeMotion *self,
       GListModel          *model,
       guint                position,
       guint                removed,
       guint                added)
{
    GtkTreeListRow *tree_row;
    GtkWidget *folder;
    graphene_rect_t bounds;

    finish (self);

    if (position == 0 ||
        !gtk_widget_get_mapped (self->list) ||
        !adw_get_enable_animations (self->list))
    {
        return;
    }

    if (removed == 0 && added > 0)
    {
        /* Items of a folder in the tree, not of the folder on view. */
        g_autoptr (GtkTreeListRow) parent = NULL;
        GtkTreeListRow *folder_row = get_tree_row (model, position - 1);

        tree_row = get_tree_row (model, position);
        if (tree_row == NULL || gtk_tree_list_row_get_depth (tree_row) == 0)
        {
            return;
        }
        parent = gtk_tree_list_row_get_parent (tree_row);
        if (parent == NULL || parent != folder_row)
        {
            return;
        }
        self->opening = TRUE;
        self->count = added;
    }
    else if (added == 0 && removed > 0)
    {
        tree_row = get_tree_row (model, position - 1);
        if (tree_row == NULL ||
            !gtk_tree_list_row_is_expandable (tree_row) ||
            gtk_tree_list_row_get_expanded (tree_row))
        {
            return;
        }
        self->opening = FALSE;
        self->count = removed;
    }
    else
    {
        return;
    }

    /* The folder keeps its position: it is before the change. */
    folder = find_row (self->list, position - 1);
    if (folder == NULL || !gtk_widget_compute_bounds (folder, self->list, &bounds))
    {
        return;
    }
    self->position = position;
    self->top = bounds.origin.y + bounds.size.height;
    if (self->top >= get_list_bottom (self->list))
    {
        return;
    }

    /* Closing, the rows are still where they were before. */
    self->extent = self->opening ? 0 : measure_extent (self);
    self->before = gdk_paintable_get_current_image (self->content);
    self->progress = 0;
    /* The window's content has the .view style class. */
    if (!gtk_style_context_lookup_color (gtk_widget_get_style_context (GTK_WIDGET (self)), "view_bg_color",
                                         &self->background))
    {
        gdk_rgba_parse (&self->background, "white");
    }
    gtk_widget_set_visible (GTK_WIDGET (self), TRUE);

    self->settled = FALSE;
    self->clock = g_object_ref (gtk_widget_get_frame_clock (self->list));
    self->paint_id = g_signal_connect_object (self->clock, "after-paint", G_CALLBACK (on_after_paint), self,
                                              G_CONNECT_SWAPPED);
}

static gboolean
on_idle (gpointer user_data)
{
    PeregrineTreeMotion *self = user_data;

    self->idle_id = 0;
    self->store_pending = FALSE;
    self->stores_changed = FALSE;

    return G_SOURCE_REMOVE;
}

/* A store of the view's items changed: the tree passes it up next, in the
 * same emission. The flags last until the main loop is idle, which a
 * change that never reaches the tree (in a closed folder) needs. */
static void
note_store_change (PeregrineTreeMotion *self,
                   GListModel          *store,
                   guint                removed,
                   guint                added)
{
    gboolean filled = removed == 0 && added > 0 && g_list_model_get_n_items (store) == added;

    if (!filled)
    {
        self->stores_changed = TRUE;
    }
    self->store_pending = TRUE;
    self->store_filled = filled;
    if (self->idle_id == 0)
    {
        self->idle_id = g_idle_add (on_idle, self);
    }
}

/* An emission hook runs before the signal's handlers, so before the view
 * updates its rows. */
static gboolean
on_items_changed_hook (GSignalInvocationHint *hint,
                       guint                  n_values,
                       const GValue          *values,
                       gpointer               user_data)
{
    PeregrineTreeMotion *self = user_data;
    gpointer instance = g_value_peek_pointer (&values[0]);
    guint position = g_value_get_uint (&values[1]);
    guint removed = g_value_get_uint (&values[2]);
    guint added = g_value_get_uint (&values[3]);

    if (self->column_view == NULL || instance == NULL)
    {
        return TRUE;
    }

    if (G_IS_LIST_STORE (instance) &&
        g_list_model_get_item_type (G_LIST_MODEL (instance)) == NAUTILUS_TYPE_VIEW_ITEM)
    {
        note_store_change (self, G_LIST_MODEL (instance), removed, added);
    }
    else if (instance == (gpointer) gtk_column_view_get_model (GTK_COLUMN_VIEW (self->column_view)))
    {
        gboolean from_store = self->store_pending;
        gboolean slides = !from_store || (self->store_filled && !self->stores_changed);

        self->store_pending = FALSE;
        if (slides)
        {
            start (self, G_LIST_MODEL (instance), position, removed, added);
        }
        else
        {
            finish (self);
        }
    }

    return TRUE;
}

static void
draw_image (GtkSnapshot           *snapshot,
            GdkPaintable          *image,
            const graphene_rect_t *box,
            float                  dy)
{
    gtk_snapshot_save (snapshot);
    gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT (box->origin.x, box->origin.y + dy));
    gdk_paintable_snapshot (image, snapshot, box->size.width, box->size.height);
    gtk_snapshot_restore (snapshot);
}

/* @image moved down by @dy, seen through the band from @y, @height high,
 * on the view's background: the images' rows are see-through. */
static void
draw_band (GtkSnapshot           *snapshot,
           const GdkRGBA         *background,
           GdkPaintable          *image,
           const graphene_rect_t *box,
           float                  dy,
           float                  y,
           float                  height,
           const graphene_rect_t *area)
{
    graphene_rect_t band = GRAPHENE_RECT_INIT (area->origin.x, y, area->size.width, height);

    if (height <= 0)
    {
        return;
    }

    gtk_snapshot_push_clip (snapshot, &band);
    gtk_snapshot_append_color (snapshot, background, &band);
    draw_image (snapshot, image, box, dy);
    gtk_snapshot_pop (snapshot);
}

/* The list reaches the window's bottom corners, which the window rounds by
 * painting its background so; children are not clipped to them. */
static float
get_window_radius (GtkWidget *root)
{
    const char *square[] =
    {
        "maximized", "fullscreen", "tiled", "tiled-top", "tiled-left",
        "tiled-right", "tiled-bottom", "solid-csd"
    };

    if (!gtk_widget_has_css_class (root, "csd"))
    {
        return 0;
    }
    for (guint i = 0; i < G_N_ELEMENTS (square); i++)
    {
        if (gtk_widget_has_css_class (root, square[i]))
        {
            return 0;
        }
    }

    return WINDOW_RADIUS;
}

static void
peregrine_tree_motion_snapshot (GtkWidget   *widget,
                                GtkSnapshot *snapshot)
{
    PeregrineTreeMotion *self = PEREGRINE_TREE_MOTION (widget);
    GtkWidget *root;
    graphene_rect_t view_box, list_box, area, root_box;
    graphene_point_t top;
    float shift;

    if (self->before == NULL || self->column_view == NULL || get_content (self) == NULL ||
        !gtk_widget_compute_bounds (get_content (self), widget, &view_box) ||
        !gtk_widget_compute_bounds (self->list, widget, &list_box) ||
        !gtk_widget_compute_point (self->list, widget, &GRAPHENE_POINT_INIT (0, self->top), &top))
    {
        return;
    }

    /* Below the folder, inside the list. */
    graphene_rect_init (&area, list_box.origin.x, top.y,
                        list_box.size.width, list_box.origin.y + list_box.size.height - top.y);
    if (area.size.height <= 0)
    {
        return;
    }

    shift = self->progress * self->extent;
    root = GTK_WIDGET (gtk_widget_get_root (widget));
    if (gtk_widget_compute_bounds (root, widget, &root_box))
    {
        GskRoundedRect window_shape;
        float radius = get_window_radius (root);

        gsk_rounded_rect_init_from_rect (&window_shape, &root_box, radius);
        gtk_snapshot_push_rounded_clip (snapshot, &window_shape);
    }
    else
    {
        gtk_snapshot_push_clip (snapshot, &area);
    }
    gtk_snapshot_push_clip (snapshot, &area);
    if (self->after == NULL)
    {
        draw_band (snapshot, &self->background, self->before, &view_box, 0,
                   area.origin.y, area.size.height, &area);
    }
    else if (self->opening)
    {
        /* The folder's items come down from under the folder, and push the
         * old rows down. */
        draw_band (snapshot, &self->background, self->after, &view_box, shift - self->extent,
                   area.origin.y, area.size.height - (self->extent - shift), &area);
        draw_band (snapshot, &self->background, self->before, &view_box, shift,
                   area.origin.y + area.size.height - (self->extent - shift), self->extent - shift, &area);
    }
    else
    {
        /* The folder's items go up under the folder, and the rows below
         * come up after them. */
        draw_band (snapshot, &self->background, self->before, &view_box, -shift,
                   area.origin.y, self->extent - shift, &area);
        draw_band (snapshot, &self->background, self->after, &view_box, self->extent - shift,
                   area.origin.y + self->extent - shift, area.size.height - (self->extent - shift), &area);
    }
    gtk_snapshot_pop (snapshot);
    gtk_snapshot_pop (snapshot);
}

static void
peregrine_tree_motion_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
    PeregrineTreeMotion *self = PEREGRINE_TREE_MOTION (object);

    switch (prop_id)
    {
        case PROP_PROGRESS:
        {
            g_value_set_double (value, self->progress);
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
peregrine_tree_motion_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
    PeregrineTreeMotion *self = PEREGRINE_TREE_MOTION (object);

    switch (prop_id)
    {
        case PROP_PROGRESS:
        {
            self->progress = g_value_get_double (value);
            gtk_widget_queue_draw (GTK_WIDGET (self));
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
peregrine_tree_motion_dispose (GObject *object)
{
    PeregrineTreeMotion *self = PEREGRINE_TREE_MOTION (object);

    if (self->hook_id != 0)
    {
        g_signal_remove_emission_hook (g_signal_lookup ("items-changed", G_TYPE_LIST_MODEL), self->hook_id);
        self->hook_id = 0;
    }
    g_clear_handle_id (&self->idle_id, g_source_remove);
    if (self->animation != NULL)
    {
        finish (self);
        g_clear_object (&self->animation);
    }
    g_clear_object (&self->content);

    G_OBJECT_CLASS (peregrine_tree_motion_parent_class)->dispose (object);
}

static void
peregrine_tree_motion_class_init (PeregrineTreeMotionClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    object_class->get_property = peregrine_tree_motion_get_property;
    object_class->set_property = peregrine_tree_motion_set_property;
    object_class->dispose = peregrine_tree_motion_dispose;
    widget_class->snapshot = peregrine_tree_motion_snapshot;

    properties[PROP_PROGRESS] = g_param_spec_double ("progress", NULL, NULL, 0, 1, 0,
                                                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                                                     G_PARAM_EXPLICIT_NOTIFY);
    g_object_class_install_properties (object_class, N_PROPS, properties);

    gtk_widget_class_set_css_name (widget_class, PEREGRINE_TREE_MOTION_CSS_NAME);
}

static void
peregrine_tree_motion_init (PeregrineTreeMotion *self)
{
    gtk_widget_set_can_target (GTK_WIDGET (self), FALSE);
    gtk_widget_set_can_focus (GTK_WIDGET (self), FALSE);
    gtk_widget_set_visible (GTK_WIDGET (self), FALSE);

    self->animation = adw_timed_animation_new (GTK_WIDGET (self), 0, 1, DURATION,
                                               adw_property_animation_target_new (G_OBJECT (self), "progress"));
    adw_timed_animation_set_easing (ADW_TIMED_ANIMATION (self->animation), ADW_EASE_OUT_CUBIC);
    g_signal_connect_swapped (self->animation, "done", G_CALLBACK (finish), self);
    g_object_set_data (G_OBJECT (self), PEREGRINE_TREE_MOTION_ANIMATION_KEY, self->animation);
}

static void
untrack (gpointer data)
{
    PeregrineTreeMotion *self = data;
    GtkWidget *overlay = gtk_widget_get_parent (GTK_WIDGET (self));

    self->column_view = NULL;
    self->list = NULL;
    finish (self);
    if (GTK_IS_OVERLAY (overlay))
    {
        gtk_overlay_remove_overlay (GTK_OVERLAY (overlay), GTK_WIDGET (self));
    }
    g_object_unref (self);
}

/**
 * peregrine_tree_motion_track:
 * @column_view: the list view's column view, in the view's overlay
 *
 * Slides folders open and closed in @column_view's tree. Once per column
 * view; later calls do nothing.
 */
void
peregrine_tree_motion_track (GtkColumnView *column_view)
{
    GtkWidget *overlay = gtk_widget_get_ancestor (GTK_WIDGET (column_view), GTK_TYPE_OVERLAY);
    GtkAdjustment *vadjustment = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (column_view));
    GtkWidget *list = NULL;
    PeregrineTreeMotion *self;

    for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (column_view));
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        if (g_strcmp0 (gtk_widget_get_css_name (child), "listview") == 0)
        {
            list = child;
        }
    }

    if (g_object_get_data (G_OBJECT (column_view), MOTION_KEY) != NULL || overlay == NULL || list == NULL)
    {
        return;
    }

    self = g_object_new (peregrine_tree_motion_get_type (), NULL);
    g_object_ref_sink (self);
    self->column_view = GTK_WIDGET (column_view);
    self->list = list;

    gtk_overlay_add_overlay (GTK_OVERLAY (overlay), GTK_WIDGET (self));
    self->content = gtk_widget_paintable_new (get_content (self));
    g_object_set_data_full (G_OBJECT (column_view), MOTION_KEY, self, untrack);

    self->hook_id = g_signal_add_emission_hook (g_signal_lookup ("items-changed", G_TYPE_LIST_MODEL), 0,
                                                on_items_changed_hook, self, NULL);
    /* The images would no longer match the list. */
    if (vadjustment != NULL)
    {
        g_signal_connect_object (vadjustment, "value-changed", G_CALLBACK (finish), self, G_CONNECT_SWAPPED);
    }
    g_signal_connect_object (column_view, "notify::model", G_CALLBACK (finish), self, G_CONNECT_SWAPPED);
}

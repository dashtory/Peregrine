/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include "peregrine-grid-layout.h"

#include "nautilus-list-base.h"

#define GRID_LAYOUT_KEY "peregrine-grid-layout"

/* The column pitch is 110 for icons of 32 to 64; larger icons keep the
 * margin of 46 that the 64px icons have. */
#define MIN_PITCH 110
#define PITCH_MARGIN 46

/* GtkGridView stretches its columns once it reaches max-columns; upstream
 * sets 20, which a wide window passes at this pitch. */
#define MAX_COLUMNS 64

/* GtkGridView shares its whole width out among its columns: the number of
 * columns is the width over the items' minimum width, and each column gets
 * an equal part. Peregrine keeps the columns at a fixed pitch and leaves
 * the rest of the row empty. So the items have the pitch as their minimum
 * width (peregrine.css, per icon size), and the grid lays its items out in
 * a whole number of pitches (grid_size_allocate). */
typedef struct
{
    int pitch;
    char *level_class;
} GridLayout;

static void (*grid_size_allocate_orig) (GtkWidget *widget,
                                        int        width,
                                        int        height,
                                        int        baseline);

static int
get_pitch (guint icon_size)
{
    /* Keep in step with the peregrine-grid-* rules in peregrine.css. */
    return MAX (MIN_PITCH, (int) icon_size + PITCH_MARGIN);
}

/* GtkGridView takes its column width from the width it is given here
 * (gtk_grid_view_size_allocate: (width + spacing) / columns - spacing,
 * with no spacing between columns in peregrine.css), while its adjustments, its
 * children and the rubberband keep to the content box it really has. So
 * giving it a multiple of the pitch packs the columns at the start of the
 * row, in the same frame as the new width, and the spare part stays the
 * grid's own: clicks and selection rectangles start there as on any empty
 * space. In right-to-left text GTK mirrors the items in the content box,
 * which puts the spare part on the left. */
static void
grid_size_allocate (GtkWidget *widget,
                    int        width,
                    int        height,
                    int        baseline)
{
    GridLayout *self = g_object_get_data (G_OBJECT (widget), GRID_LAYOUT_KEY);

    if (self != NULL && width >= self->pitch)
    {
        width = CLAMP (width / self->pitch, 1, MAX_COLUMNS) * self->pitch;
    }

    grid_size_allocate_orig (widget, width, height, baseline);
}

static void
install_size_allocate (void)
{
    GtkWidgetClass *klass = g_type_class_ref (GTK_TYPE_GRID_VIEW);

    if (klass->size_allocate != grid_size_allocate)
    {
        grid_size_allocate_orig = klass->size_allocate;
        klass->size_allocate = grid_size_allocate;
    }

    g_type_class_unref (klass);
}

static void
update_pitch (GtkWidget  *grid,
              GParamSpec *pspec,
              GObject    *view)
{
    GridLayout *self = g_object_get_data (G_OBJECT (grid), GRID_LAYOUT_KEY);
    guint icon_size;

    g_object_get (view, "icon-size", &icon_size, NULL);
    if (self->level_class != NULL)
    {
        gtk_widget_remove_css_class (GTK_WIDGET (view), self->level_class);
        g_free (self->level_class);
    }
    self->level_class = g_strdup_printf ("peregrine-grid-%u", icon_size);
    gtk_widget_add_css_class (GTK_WIDGET (view), self->level_class);
    self->pitch = get_pitch (icon_size);

    gtk_widget_queue_allocate (grid);
}

static void
grid_layout_free (gpointer data)
{
    GridLayout *self = data;

    g_free (self->level_class);
    g_free (self);
}

static void
on_cell_map (GtkWidget *cell)
{
    GtkWidget *grid = gtk_widget_get_ancestor (cell, GTK_TYPE_GRID_VIEW);
    GtkWidget *view;
    GridLayout *self;

    if (grid == NULL || g_object_get_data (G_OBJECT (grid), GRID_LAYOUT_KEY) != NULL)
    {
        return;
    }

    view = gtk_widget_get_ancestor (grid, NAUTILUS_TYPE_LIST_BASE);
    if (view == NULL)
    {
        return;
    }

    self = g_new0 (GridLayout, 1);
    g_object_set_data_full (G_OBJECT (grid), GRID_LAYOUT_KEY, self, grid_layout_free);
    gtk_grid_view_set_max_columns (GTK_GRID_VIEW (grid), MAX_COLUMNS);

    /* The handler goes with the grid. */
    g_signal_connect_object (view, "notify::icon-size", G_CALLBACK (update_pitch), grid, G_CONNECT_SWAPPED);
    update_pitch (grid, NULL, G_OBJECT (view));
}

/**
 * peregrine_grid_layout_track_cell:
 * @cell: a cell of the grid view
 *
 * Lays out @cell's grid once the first cell is shown in it: columns of a
 * fixed pitch per icon size, packed at the start of the row.
 */
void
peregrine_grid_layout_track_cell (NautilusViewCell *cell)
{
    install_size_allocate ();
    g_signal_connect (cell, "map", G_CALLBACK (on_cell_map), NULL);
}

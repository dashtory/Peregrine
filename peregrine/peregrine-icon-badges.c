/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Badges on file icons.
 *
 * Upstream lists a file's emblems after its name in the list and beside its
 * icon in the grid: a mount's symbolic icon, "cannot read", "cannot write",
 * "symbolic link" and the emblems of extensions. Here a small badge is drawn
 * on the icon's lower corner instead, and a volume shows as the drive it is:
 * a symbolic link has the theme's link emblem on the lower start corner, and
 * a file that cannot be read or written has its emblem on the lower end
 * corner, about 40% of the icon's size. Mount roots get their mount's icon
 * from the views' icon flags, so the mount emblem is gone; the emblems of
 * extensions are not shown.
 *
 * The cells keep the badges on their NautilusImage, which draws them over
 * the icon or the thumbnail.
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-icon-badges.h"

#include "nautilus-icon-info.h"
#include "nautilus-image.h"

#define BADGES_KEY "peregrine-icon-badges"

/* A badge's side against the icon's, and the smallest one still legible. */
#define BADGE_FRACTION 0.4
#define BADGE_MIN_SIZE 8

static const struct
{
    PeregrineBadges badge;
    const char *icon_name;
    gboolean at_start;
} badges_info[] =
{
    { PEREGRINE_BADGE_LINK, "emblem-symbolic-link", TRUE },
    { PEREGRINE_BADGE_NO_ACCESS, "emblem-unreadable", FALSE },
    { PEREGRINE_BADGE_READ_ONLY, "emblem-readonly", FALSE },
};

/**
 * peregrine_icon_badges_for_file:
 *
 * The badges @file shows. A file that cannot be read shows "no access"; one
 * that can be read but not written shows "read only", unless its folder is
 * not writable either (system folders) or it is in the Trash: upstream's
 * rule for its emblems (get_automatic_emblem_keywords).
 */
PeregrineBadges
peregrine_icon_badges_for_file (NautilusFile *file)
{
    PeregrineBadges badges = PEREGRINE_BADGE_NONE;

    g_return_val_if_fail (NAUTILUS_IS_FILE (file), PEREGRINE_BADGE_NONE);

    if (nautilus_file_is_symbolic_link (file))
    {
        badges |= PEREGRINE_BADGE_LINK;
    }

    if (!nautilus_file_can_read (file))
    {
        badges |= PEREGRINE_BADGE_NO_ACCESS;
    }
    else if (!nautilus_file_can_write (file) && !nautilus_file_is_in_trash (file))
    {
        g_autoptr (NautilusFile) parent = nautilus_file_get_parent (file);

        if (parent == NULL || nautilus_file_can_write (parent))
        {
            badges |= PEREGRINE_BADGE_READ_ONLY;
        }
    }

    return badges;
}

/**
 * peregrine_icon_badges_update:
 * @image: a cell's NautilusImage
 *
 * Puts @file's badges on @image. Returns TRUE: the cell shows no emblems
 * of its own.
 */
gboolean
peregrine_icon_badges_update (GtkWidget    *image,
                              NautilusFile *file)
{
    PeregrineBadges badges = peregrine_icon_badges_for_file (file);

    g_return_val_if_fail (NAUTILUS_IS_IMAGE (image), FALSE);

    if (badges != peregrine_icon_badges_get (image))
    {
        g_object_set_data (G_OBJECT (image), BADGES_KEY, GUINT_TO_POINTER (badges));
        gtk_widget_queue_draw (image);
    }

    return TRUE;
}

PeregrineBadges
peregrine_icon_badges_get (GtkWidget *image)
{
    return GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (image), BADGES_KEY));
}

static int
badge_size (GtkWidget *image)
{
    int icon_size = nautilus_image_get_size (NAUTILUS_IMAGE (image));

    return MAX (BADGE_MIN_SIZE, (int) round (icon_size * BADGE_FRACTION));
}

/**
 * peregrine_icon_badges_get_rect:
 *
 * Where @badge goes on @image, in @image's coordinates: its lower start or
 * end corner. Returns FALSE when @image does not show @badge.
 */
gboolean
peregrine_icon_badges_get_rect (GtkWidget       *image,
                                PeregrineBadges  badge,
                                graphene_rect_t *rect)
{
    int size = badge_size (image);
    int width = gtk_widget_get_width (image);
    int height = gtk_widget_get_height (image);
    gboolean rtl = gtk_widget_get_direction (image) == GTK_TEXT_DIR_RTL;

    if ((peregrine_icon_badges_get (image) & badge) == 0)
    {
        return FALSE;
    }

    for (guint i = 0; i < G_N_ELEMENTS (badges_info); i++)
    {
        if (badges_info[i].badge == badge)
        {
            gboolean at_left = badges_info[i].at_start != rtl;

            graphene_rect_init (rect, at_left ? 0 : width - size, height - size, size, size);

            return TRUE;
        }
    }

    return FALSE;
}

/**
 * peregrine_icon_badges_snapshot:
 *
 * Draws @image's badges over what it has drawn. Called at the end of
 * NautilusImage's snapshot.
 */
void
peregrine_icon_badges_snapshot (GtkWidget   *image,
                                GtkSnapshot *snapshot)
{
    PeregrineBadges badges = peregrine_icon_badges_get (image);
    GtkIconTheme *theme;
    int scale;

    if (badges == PEREGRINE_BADGE_NONE)
    {
        return;
    }

    theme = gtk_icon_theme_get_for_display (gtk_widget_get_display (image));
    scale = gtk_widget_get_scale_factor (image);

    for (guint i = 0; i < G_N_ELEMENTS (badges_info); i++)
    {
        g_autoptr (GIcon) icon = NULL;
        g_autoptr (GdkPaintable) paintable = NULL;
        graphene_rect_t rect;

        if (!peregrine_icon_badges_get_rect (image, badges_info[i].badge, &rect))
        {
            continue;
        }

        icon = g_themed_icon_new (badges_info[i].icon_name);
        if (!gtk_icon_theme_has_gicon (theme, icon))
        {
            continue;
        }

        paintable = nautilus_icon_info_lookup (icon, rect.size.width, scale);

        gtk_snapshot_save (snapshot);
        gtk_snapshot_translate (snapshot, &rect.origin);
        gdk_paintable_snapshot (paintable, GDK_SNAPSHOT (snapshot),
                                rect.size.width, rect.size.height);
        gtk_snapshot_restore (snapshot);
    }
}

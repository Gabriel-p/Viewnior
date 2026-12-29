/*
 * Copyright © 2009-2018 Siyan Panayotov <contact@siyanpanayotov.com>
 *
 * Based on code by (see README for details):
 * - Björn Lindqvist <bjourne@gmail.com>
 *
 * This file is part of Viewnior.
 *
 * Viewnior is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Viewnior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Viewnior.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <config.h>

#include "uni-nav.h"
#include "uni-texture.h"

struct _UniNav {
    GtkWidget parent;

    UniImageView *view;
    int size;
    gboolean interactive;

    double start_x;
    double start_y;
};

G_DEFINE_FINAL_TYPE (UniNav, uni_nav, GTK_TYPE_WIDGET)

static gboolean
get_thumbnail_rect (UniNav *nav, graphene_rect_t *rect)
{
    GdkTexture *texture = uni_image_view_get_texture (nav->view);
    double width, height, zoom;

    if (!texture)
        return FALSE;

    width = gdk_texture_get_width (texture);
    height = gdk_texture_get_height (texture);
    zoom = MIN (1.0, nav->size / MAX (width, height));
    width = MAX (width * zoom, 1);
    height = MAX (height * zoom, 1);

    graphene_rect_init (rect, (gtk_widget_get_width (GTK_WIDGET (nav)) - width) / 2,
                        (gtk_widget_get_height (GTK_WIDGET (nav)) - height) / 2,
                        width, height);
    return TRUE;
}

static void
uni_nav_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
    UniNav *nav = UNI_NAV (widget);
    graphene_rect_t rect, part;

    if (!get_thumbnail_rect (nav, &rect))
        return;

    uni_texture_snapshot (uni_image_view_get_texture (nav->view), widget, snapshot, &rect, TRUE);

    if (nav->interactive)
    {
        const GdkRGBA black = { 0, 0, 0, 1 }, white = { 1, 1, 1, 1 };
        GskRoundedRect frame;

        uni_image_view_get_viewport (nav->view, &part);
        graphene_rect_init (&part, rect.origin.x + part.origin.x * rect.size.width,
                            rect.origin.y + part.origin.y * rect.size.height,
                            part.size.width * rect.size.width,
                            part.size.height * rect.size.height);

        /* Two colors, to stand out from any image */
        gsk_rounded_rect_init_from_rect (&frame, &part, 0);
        gtk_snapshot_append_border (snapshot, &frame, (float[4]) { 2, 2, 2, 2 },
                                    (GdkRGBA[4]) { black, black, black, black });
        graphene_rect_inset (&part, 1, 1);
        gsk_rounded_rect_init_from_rect (&frame, &part, 0);
        gtk_snapshot_append_border (snapshot, &frame, (float[4]) { 1, 1, 1, 1 },
                                    (GdkRGBA[4]) { white, white, white, white });
    }
}

static void
uni_nav_measure (GtkWidget *widget, GtkOrientation orientation, int for_size,
                 int *minimum, int *natural, int *minimum_baseline, int *natural_baseline)
{
    *minimum = *natural = UNI_NAV (widget)->size;
}

static void
scroll_to (UniNav *nav, double x, double y)
{
    graphene_rect_t rect;

    if (get_thumbnail_rect (nav, &rect))
        uni_image_view_center_on (nav->view, (x - rect.origin.x) / rect.size.width,
                                  (y - rect.origin.y) / rect.size.height);
}

static void
drag_begin_cb (GtkGestureDrag *gesture, double x, double y, UniNav *nav)
{
    nav->start_x = x;
    nav->start_y = y;
    scroll_to (nav, x, y);
}

static void
drag_update_cb (GtkGestureDrag *gesture, double dx, double dy, UniNav *nav)
{
    scroll_to (nav, nav->start_x + dx, nav->start_y + dy);
}

static void
uni_nav_class_init (UniNavClass *klass)
{
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    widget_class->snapshot = uni_nav_snapshot;
    widget_class->measure = uni_nav_measure;
}

static void
uni_nav_init (UniNav *nav)
{
}

GtkWidget *
uni_nav_new (UniImageView *view, int size, gboolean interactive)
{
    UniNav *nav = g_object_new (UNI_TYPE_NAV, NULL);
    GtkAdjustment *hadj, *vadj;

    nav->view = view;
    nav->size = size;
    nav->interactive = interactive;

    g_signal_connect_object (view, "view-changed", G_CALLBACK (gtk_widget_queue_draw),
                             nav, G_CONNECT_SWAPPED);

    if (interactive)
    {
        GtkGesture *drag = gtk_gesture_drag_new ();

        g_object_get (view, "hadjustment", &hadj, "vadjustment", &vadj, NULL);
        g_signal_connect_object (hadj, "value-changed", G_CALLBACK (gtk_widget_queue_draw),
                                 nav, G_CONNECT_SWAPPED);
        g_signal_connect_object (vadj, "value-changed", G_CALLBACK (gtk_widget_queue_draw),
                                 nav, G_CONNECT_SWAPPED);
        g_object_unref (hadj);
        g_object_unref (vadj);

        g_signal_connect (drag, "drag-begin", G_CALLBACK (drag_begin_cb), nav);
        g_signal_connect (drag, "drag-update", G_CALLBACK (drag_update_cb), nav);
        gtk_widget_add_controller (GTK_WIDGET (nav), GTK_EVENT_CONTROLLER (drag));
    }

    return GTK_WIDGET (nav);
}

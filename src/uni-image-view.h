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

#ifndef __UNI_IMAGE_VIEW_H__
#define __UNI_IMAGE_VIEW_H__

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define UNI_ZOOM_MIN 0.02
#define UNI_ZOOM_MAX 20.0
#define UNI_ZOOM_STEP 1.1

typedef enum {
    UNI_FITTING_NONE,   /* Fitting disabled */
    UNI_FITTING_NORMAL, /* Fitting enabled. Max zoom: 1x */
    UNI_FITTING_FULL,   /* Fitting enabled. Max zoom: UNI_ZOOM_MAX */
} UniFittingMode;

#define UNI_TYPE_IMAGE_VIEW (uni_image_view_get_type ())
G_DECLARE_FINAL_TYPE (UniImageView, uni_image_view, UNI, IMAGE_VIEW, GtkWidget)

GtkWidget     *uni_image_view_new             (void);

void           uni_image_view_set_texture     (UniImageView *view, GdkTexture *texture);
void           uni_image_view_set_animation   (UniImageView *view, GdkPixbufAnimation *anim);
GdkTexture    *uni_image_view_get_texture     (UniImageView *view);
void           uni_image_view_toggle_running  (UniImageView *view);
void           uni_image_view_step            (UniImageView *view);

double         uni_image_view_get_zoom        (UniImageView *view);
void           uni_image_view_set_zoom        (UniImageView *view, double zoom);
void           uni_image_view_set_zoom_at     (UniImageView *view, double zoom, double x, double y);
void           uni_image_view_zoom_smoothly   (UniImageView *view, double factor, double x, double y);
UniFittingMode uni_image_view_get_fitting     (UniImageView *view);
void           uni_image_view_set_fitting     (UniImageView *view, UniFittingMode fitting);

gboolean       uni_image_view_fits            (UniImageView *view);
void           uni_image_view_scroll_by       (UniImageView *view, double dx, double dy);
void           uni_image_view_get_viewport    (UniImageView *view, graphene_rect_t *part);
void           uni_image_view_center_on       (UniImageView *view, double x, double y);

void           uni_image_view_set_smooth      (UniImageView *view, gboolean smooth);
void           uni_image_view_set_background  (UniImageView *view, const GdkRGBA *color);
void           uni_image_view_request_size    (UniImageView *view, int max_width, int max_height);
double         uni_image_view_get_scale       (UniImageView *view);


G_END_DECLS
#endif /* __UNI_IMAGE_VIEW_H__ */

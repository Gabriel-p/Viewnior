/*
 * Copyright © 2009-2018 Siyan Panayotov <contact@siyanpanayotov.com>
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

#ifndef __VNR_CROP_H__
#define __VNR_CROP_H__

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef void (*VnrCropFunc) (const GdkRectangle *area, gpointer data);

/* Lets the user select a part of @texture. @callback gets it in image pixels;
 * it isn't called if the dialog is cancelled or everything stays selected. */
void vnr_crop_show_dialog (GtkWindow *parent, GdkTexture *texture,
                           int max_width, int max_height,
                           VnrCropFunc callback, gpointer data);

G_END_DECLS
#endif /* __VNR_CROP_H__ */

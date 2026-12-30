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

#ifndef __VNR_IMAGE_H__
#define __VNR_IMAGE_H__

#include <gdk/gdk.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

G_BEGIN_DECLS

#define VNR_TYPE_IMAGE (vnr_image_get_type ())
G_DECLARE_FINAL_TYPE (VnrImage, vnr_image, VNR, IMAGE, GObject)

/* One of the eight ways an image can be turned: mirror it horizontally first
 * (if @flip), then rotate it clockwise by @turns quarter turns. */
typedef struct {
    guint8 turns;
    guint8 flip;
} VnrOrientation;

typedef enum {
    VNR_ROTATE_CW,
    VNR_ROTATE_CCW,
    VNR_FLIP_HORIZONTAL,
    VNR_FLIP_VERTICAL,
} VnrTransform;

struct _VnrImage {
    GObject parent;

    char *path;
    gboolean ready;             /* decoding finished, with or without error */
    GError *error;

    GdkPixbuf *pixbuf;          /* upright pixels, NULL on error */
    GdkPixbufAnimation *anim;   /* only set for real animations */
    GdkTexture *texture;        /* shares memory with @pixbuf, made on demand */

    gint64 mtime;
    gint64 size;

    /* Changes since the image was loaded or last saved */
    VnrOrientation orientation;
    gboolean cropped;
};

VnrImage   *vnr_image_load          (const char *path);
GdkTexture *vnr_image_get_texture   (VnrImage *image);
gboolean    vnr_image_is_fresh      (VnrImage *image);
gboolean    vnr_image_is_modified   (VnrImage *image);
char       *vnr_image_get_writable_format (VnrImage *image);

gboolean    vnr_image_transform     (VnrImage *image, VnrTransform transform);
gboolean    vnr_image_crop          (VnrImage *image, const GdkRectangle *area);

void        vnr_image_save_async    (VnrImage *image, const char *format,
                                     int jpeg_quality, int png_compression,
                                     GAsyncReadyCallback callback, gpointer data);
gboolean    vnr_image_save_finish   (VnrImage *image, GAsyncResult *result,
                                     GError **error);

/* @tag is the value of the EXIF tag */
VnrOrientation vnr_orientation_from_exif (int tag);
GdkPixbuf  *vnr_pixbuf_orient       (GdkPixbuf *pixbuf, VnrOrientation orientation);

G_END_DECLS
#endif /* __VNR_IMAGE_H__ */

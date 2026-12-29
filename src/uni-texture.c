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

#include <math.h>

#include "uni-texture.h"

/* Large images come with smaller versions of themselves, each half the size of
 * the one before. Drawing starts from the closest one, so it takes about as long
 * for a 50 megapixel photo as for a screenshot. */

#define CHECK_SIZE 8
/* Images that are smaller than this don't need smaller versions */
#define SMALLEST_LEVEL 512

static GQuark
half_quark (void)
{
    return g_quark_from_static_string ("uni-half");
}

static GQuark
pixbuf_quark (void)
{
    return g_quark_from_static_string ("uni-pixbuf");
}

/*************************************************************/
/***** Making the smaller versions ***************************/
/*************************************************************/

static inline void
halve_opaque (const guchar *a, const guchar *b, guchar *dst, int width)
{
    for (int x = 0; x < width; x++, a += 6, b += 6, dst += 3)
        for (int c = 0; c < 3; c++)
            dst[c] = (a[c] + a[c + 3] + b[c] + b[c + 3] + 2) >> 2;
}

/* Colours count as much as they are visible, or edges would get fringes in the
 * colour that transparent pixels happen to have. */
static inline void
halve_transparent (const guchar *a, const guchar *b, guchar *dst, int width)
{
    for (int x = 0; x < width; x++, a += 8, b += 8, dst += 4)
    {
        guint alpha = a[3] + a[7] + b[3] + b[7];

        for (int c = 0; c < 3; c++)
            dst[c] = alpha ? (a[c] * a[3] + a[c + 4] * a[7] + b[c] * b[3] + b[c + 4] * b[7]
                              + alpha / 2) / alpha
                           : a[c];
        dst[3] = (alpha + 2) >> 2;
    }
}

/* An odd last row or column is dropped. That is less than a pixel on the screen. */
static GdkPixbuf *
halve (GdkPixbuf *pixbuf)
{
    int width = gdk_pixbuf_get_width (pixbuf) / 2;
    int height = gdk_pixbuf_get_height (pixbuf) / 2;
    gboolean has_alpha = gdk_pixbuf_get_has_alpha (pixbuf);
    gsize stride = gdk_pixbuf_get_rowstride (pixbuf), half_stride;
    const guchar *src = gdk_pixbuf_read_pixels (pixbuf);
    GdkPixbuf *half;
    guchar *dst;

    if (width < 1 || height < 1)
        return NULL;
    half = gdk_pixbuf_new (GDK_COLORSPACE_RGB, has_alpha, 8, width, height);
    if (!half)
        return NULL;
    dst = gdk_pixbuf_get_pixels (half);
    half_stride = gdk_pixbuf_get_rowstride (half);

    for (int y = 0; y < height; y++, src += 2 * stride, dst += half_stride)
        if (has_alpha)
            halve_transparent (src, src + stride, dst, width);
        else
            halve_opaque (src, src + stride, dst, width);
    return half;
}

/* Prepares @pixbuf for uni_texture_new(). Works on any thread. */
void
uni_pixbuf_add_levels (GdkPixbuf *pixbuf)
{
    while (MAX (gdk_pixbuf_get_width (pixbuf), gdk_pixbuf_get_height (pixbuf))
           >= 2 * SMALLEST_LEVEL)
    {
        GdkPixbuf *half = halve (pixbuf);

        if (!half)
            return;
        g_object_set_qdata_full (G_OBJECT (pixbuf), half_quark (), half, g_object_unref);
        pixbuf = half;
    }
}

/*************************************************************/
/***** Drawing ***********************************************/
/*************************************************************/

/* A texture for a part of @pixbuf. It borrows the pixels, nothing is copied. */
static GdkTexture *
wrap_pixels (GdkPixbuf *pixbuf, int x, int y, int width, int height)
{
    gboolean has_alpha = gdk_pixbuf_get_has_alpha (pixbuf);
    gsize stride = gdk_pixbuf_get_rowstride (pixbuf);
    int channels = has_alpha ? 4 : 3;
    const guchar *start = gdk_pixbuf_read_pixels (pixbuf) + y * stride + (gsize) x * channels;
    GBytes *bytes = g_bytes_new_with_free_func (start,
                                                (height - 1) * stride + (gsize) width * channels,
                                                g_object_unref, g_object_ref (pixbuf));
    GdkTexture *texture = gdk_memory_texture_new (width, height,
                                                  has_alpha ? GDK_MEMORY_R8G8B8A8
                                                            : GDK_MEMORY_R8G8B8,
                                                  bytes, stride);
    g_bytes_unref (bytes);
    return texture;
}

GdkTexture *
uni_texture_new (GdkPixbuf *pixbuf)
{
    GdkPixbuf *half = g_object_get_qdata (G_OBJECT (pixbuf), half_quark ());
    GdkTexture *texture = wrap_pixels (pixbuf, 0, 0, gdk_pixbuf_get_width (pixbuf),
                                       gdk_pixbuf_get_height (pixbuf));

    g_object_set_qdata_full (G_OBJECT (texture), pixbuf_quark (),
                             g_object_ref (pixbuf), g_object_unref);
    if (half)
        g_object_set_qdata_full (G_OBJECT (texture), half_quark (),
                                 uni_texture_new (half), g_object_unref);
    return texture;
}

/* Light and dark squares behind anything that may be transparent */
static void
snapshot_checks (GtkSnapshot *snapshot, const graphene_rect_t *bounds)
{
    const GdkRGBA light = { 0.8, 0.8, 0.8, 1 }, dark = { 0.5, 0.5, 0.5, 1 };
    const int s = CHECK_SIZE;
    float x = bounds->origin.x, y = bounds->origin.y;

    gtk_snapshot_push_repeat (snapshot, bounds, &GRAPHENE_RECT_INIT (x, y, 2 * s, 2 * s));
    gtk_snapshot_append_color (snapshot, &light, &GRAPHENE_RECT_INIT (x, y, 2 * s, 2 * s));
    gtk_snapshot_append_color (snapshot, &dark, &GRAPHENE_RECT_INIT (x + s, y, s, s));
    gtk_snapshot_append_color (snapshot, &dark, &GRAPHENE_RECT_INIT (x, y + s, s, s));
    gtk_snapshot_pop (snapshot);
}

/* Draws a texture from uni_texture_new() into @bounds, which may be larger than
 * @widget */
void
uni_texture_snapshot (GdkTexture *texture, GtkWidget *widget, GtkSnapshot *snapshot,
                      const graphene_rect_t *bounds, gboolean smooth)
{
    GtkNative *native = gtk_widget_get_native (widget);
    double scale = gdk_surface_get_scale (gtk_native_get_surface (native));
    graphene_rect_t area = GRAPHENE_RECT_INIT (0, 0, gtk_widget_get_width (widget),
                                               gtk_widget_get_height (widget));
    graphene_rect_t visible;
    GdkTexture *half, *part = NULL;
    GskScalingFilter filter;
    int width, height;
    double unit_x, unit_y;

    if (!graphene_rect_intersection (bounds, &area, &visible))
        return;

    while (smooth && (half = g_object_get_qdata (G_OBJECT (texture), half_quark ()))
           && gdk_texture_get_width (half) >= bounds->size.width * scale - 0.5
           && gdk_texture_get_height (half) >= bounds->size.height * scale - 0.5)
        texture = half;

    width = gdk_texture_get_width (texture);
    height = gdk_texture_get_height (texture);
    unit_x = bounds->size.width / width;
    unit_y = bounds->size.height / height;

    if (!smooth || (fabs (unit_x * scale * width - width) < 0.01
                    && fabs (unit_y * scale * height - height) < 0.01))
        filter = GSK_SCALING_FILTER_NEAREST;
    else if (MIN (unit_x, unit_y) * scale < 0.5)
        filter = GSK_SCALING_FILTER_TRILINEAR;
    else
        filter = GSK_SCALING_FILTER_LINEAR;     /* still looks at every pixel */

    gtk_snapshot_push_clip (snapshot, &visible);
    if (gdk_texture_get_format (texture) != GDK_MEMORY_R8G8B8)
        snapshot_checks (snapshot, bounds);

    /* The Cairo renderer converts whole textures, every time. The others keep
     * them in graphics memory. */
    if (GSK_IS_CAIRO_RENDERER (gtk_native_get_renderer (native)))
    {
        int x1 = MAX (floor ((visible.origin.x - bounds->origin.x) / unit_x) - 2, 0);
        int y1 = MAX (floor ((visible.origin.y - bounds->origin.y) / unit_y) - 2, 0);
        int x2 = MIN (ceil ((visible.origin.x + visible.size.width - bounds->origin.x)
                            / unit_x) + 2, width);
        int y2 = MIN (ceil ((visible.origin.y + visible.size.height - bounds->origin.y)
                            / unit_y) + 2, height);

        if (x2 > x1 && y2 > y1 && (x2 - x1 < width || y2 - y1 < height))
        {
            part = wrap_pixels (g_object_get_qdata (G_OBJECT (texture), pixbuf_quark ()),
                                x1, y1, x2 - x1, y2 - y1);
            gtk_snapshot_append_scaled_texture (snapshot, part, filter,
                &GRAPHENE_RECT_INIT (bounds->origin.x + x1 * unit_x,
                                     bounds->origin.y + y1 * unit_y,
                                     (x2 - x1) * unit_x, (y2 - y1) * unit_y));
            g_object_unref (part);
        }
    }
    if (!part)
        gtk_snapshot_append_scaled_texture (snapshot, texture, filter, bounds);
    gtk_snapshot_pop (snapshot);
}

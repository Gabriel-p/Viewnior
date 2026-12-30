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

#include <config.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>

#include "vnr-image.h"
#include "vnr-webp.h"
#include "uni-exiv2.hpp"
#include "uni-texture.h"

/* An image file, decoded on a worker thread. The struct fields are filled in on
 * the main thread, right before "loaded" is emitted. */

G_DEFINE_FINAL_TYPE (VnrImage, vnr_image, G_TYPE_OBJECT)

enum { LOADED, LAST_SIGNAL };
static guint signals[LAST_SIGNAL];

typedef struct {
    GdkPixbuf *pixbuf;
    GdkPixbufAnimation *anim;
    gint64 mtime;
    gint64 size;
} Decoded;

typedef struct {
    GdkPixbuf *pixbuf;
    char *format;
    int jpeg_quality;
    int png_compression;
} SaveJob;

/*************************************************************/
/***** Pixels ************************************************/
/*************************************************************/

/* Copies @src into @dst, starting at @dst + @origin and moving by @step_x bytes
 * per source column and @step_y per source row. Working in small blocks keeps
 * quarter turns of large photos inside the CPU cache. */
static inline void
copy_blocks (const guchar *src, gsize src_stride, int width, int height, int channels,
             guchar *dst, gssize origin, gssize step_x, gssize step_y)
{
    const int block = 32;

    for (int by = 0; by < height; by += block)
        for (int bx = 0; bx < width; bx += block)
        {
            int ey = MIN (by + block, height), ex = MIN (bx + block, width);

            for (int y = by; y < ey; y++)
            {
                const guchar *s = src + y * src_stride + (gsize) bx * channels;
                guchar *d = dst + origin + y * step_y + bx * step_x;

                for (int x = bx; x < ex; x++, s += channels, d += step_x)
                    memcpy (d, s, channels);
            }
        }
}

GdkPixbuf *
vnr_pixbuf_orient (GdkPixbuf *pixbuf, VnrOrientation orientation)
{
    int width = gdk_pixbuf_get_width (pixbuf);
    int height = gdk_pixbuf_get_height (pixbuf);
    int channels = gdk_pixbuf_get_n_channels (pixbuf);
    gboolean swap = orientation.turns & 1;
    GdkPixbuf *result;
    gssize stride, origin = 0, step_x = 0, step_y = 0;

    if (!orientation.turns && !orientation.flip)
        return g_object_ref (pixbuf);

    result = gdk_pixbuf_new (GDK_COLORSPACE_RGB, channels == 4, 8,
                             swap ? height : width, swap ? width : height);
    if (!result)
        return NULL;

    stride = gdk_pixbuf_get_rowstride (result);

    switch (orientation.turns)
    {
        case 0: step_x = channels;  step_y = stride;    break;
        case 1: step_x = stride;    step_y = -channels;
                origin = (gssize) (height - 1) * channels; break;
        case 2: step_x = -channels; step_y = -stride;
                origin = (height - 1) * stride + (gssize) (width - 1) * channels; break;
        case 3: step_x = -stride;   step_y = channels;
                origin = (width - 1) * stride; break;
    }
    if (orientation.flip)
    {
        origin += (width - 1) * step_x;
        step_x = -step_x;
    }

    /* Constant channel counts let the compiler drop the memcpy() calls */
    if (channels == 4)
        copy_blocks (gdk_pixbuf_read_pixels (pixbuf), gdk_pixbuf_get_rowstride (pixbuf),
                     width, height, 4, gdk_pixbuf_get_pixels (result), origin, step_x, step_y);
    else
        copy_blocks (gdk_pixbuf_read_pixels (pixbuf), gdk_pixbuf_get_rowstride (pixbuf),
                     width, height, 3, gdk_pixbuf_get_pixels (result), origin, step_x, step_y);

    gdk_pixbuf_copy_options (pixbuf, result);
    gdk_pixbuf_remove_option (result, "orientation");
    return result;
}

VnrOrientation
vnr_orientation_from_exif (int tag)
{
    static const VnrOrientation map[] = {
        { 0, 0 }, { 0, 0 }, { 0, 1 }, { 2, 0 }, { 2, 1 },
        { 3, 1 }, { 1, 0 }, { 1, 1 }, { 3, 0 },
    };

    return map[tag >= 1 && tag <= 8 ? tag : 0];
}

/*************************************************************/
/***** Loading ***********************************************/
/*************************************************************/

static void
decoded_free (Decoded *decoded)
{
    g_clear_object (&decoded->pixbuf);
    g_clear_object (&decoded->anim);
    g_free (decoded);
}

static void
stat_file (const char *path, gint64 *mtime, gint64 *size)
{
    GStatBuf st;

    if (g_stat (path, &st) == 0)
    {
        *mtime = (gint64) st.st_mtim.tv_sec * G_USEC_PER_SEC + st.st_mtim.tv_nsec / 1000;
        *size = st.st_size;
    }
    else
        *mtime = *size = -1;
}

static void
decode_thread (GTask *task, gpointer source, gpointer path, GCancellable *cancellable)
{
    Decoded *decoded = g_new0 (Decoded, 1);
    GError *error = NULL;
    GdkPixbufAnimation *anim;

    /* Before decoding, so that a later change is never missed */
    stat_file (path, &decoded->mtime, &decoded->size);

    if (vnr_webp_check (path))
    {
        if (vnr_webp_load (path, &decoded->pixbuf, &decoded->anim, &error))
        {
            if (decoded->pixbuf)
                uni_pixbuf_add_levels (decoded->pixbuf);
            g_task_return_pointer (task, decoded, (GDestroyNotify) decoded_free);
        }
        else
        {
            decoded_free (decoded);
            g_task_return_error (task, error);
        }
        return;
    }

    anim = gdk_pixbuf_animation_new_from_file (path, &error);
    if (!anim)
    {
        decoded_free (decoded);
        g_task_return_error (task, error);
        return;
    }

    if (gdk_pixbuf_animation_is_static_image (anim))
    {
        GdkPixbuf *raw = gdk_pixbuf_animation_get_static_image (anim);

        if (raw)
        {
            const char *tag = gdk_pixbuf_get_option (raw, "orientation");

            decoded->pixbuf = vnr_pixbuf_orient (raw,
                                  vnr_orientation_from_exif (tag ? atoi (tag) : 1));
        }
        g_object_unref (anim);

        if (!decoded->pixbuf)
        {
            decoded_free (decoded);
            g_task_return_new_error (task, GDK_PIXBUF_ERROR,
                                     GDK_PIXBUF_ERROR_INSUFFICIENT_MEMORY,
                                     "%s", _("Not enough virtual memory."));
            return;
        }
        uni_pixbuf_add_levels (decoded->pixbuf);
    }
    else
        decoded->anim = anim;

    g_task_return_pointer (task, decoded, (GDestroyNotify) decoded_free);
}

static void
decode_done (GObject *source, GAsyncResult *result, gpointer data)
{
    VnrImage *image = VNR_IMAGE (source);
    Decoded *decoded = g_task_propagate_pointer (G_TASK (result), &image->error);

    if (decoded)
    {
        image->pixbuf = g_steal_pointer (&decoded->pixbuf);
        image->anim = g_steal_pointer (&decoded->anim);
        image->mtime = decoded->mtime;
        image->size = decoded->size;
        decoded_free (decoded);
    }

    image->ready = TRUE;
    g_signal_emit (image, signals[LOADED], 0);
}

/* Starts decoding @path right away. May be called before gtk_init(). */
VnrImage *
vnr_image_load (const char *path)
{
    VnrImage *image = g_object_new (VNR_TYPE_IMAGE, NULL);
    GTask *task = g_task_new (image, NULL, decode_done, NULL);

    image->path = g_strdup (path);
    g_task_set_task_data (task, g_strdup (path), g_free);
    g_task_run_in_thread (task, decode_thread);
    g_object_unref (task);
    return image;
}

GdkTexture *
vnr_image_get_texture (VnrImage *image)
{
    if (!image->texture && image->pixbuf)
        image->texture = uni_texture_new (image->pixbuf);
    return image->texture;
}

/* Whether the file is still the one that was decoded */
gboolean
vnr_image_is_fresh (VnrImage *image)
{
    gint64 mtime, size;

    if (!image->ready)
        return TRUE;
    if (image->error || vnr_image_is_modified (image))
        return FALSE;

    stat_file (image->path, &mtime, &size);
    return mtime == image->mtime && size == image->size;
}

/*************************************************************/
/***** Editing ***********************************************/
/*************************************************************/

gboolean
vnr_image_is_modified (VnrImage *image)
{
    return image->cropped || image->orientation.turns || image->orientation.flip;
}

/* The name of the format to save in, or NULL if it can't be written */
char *
vnr_image_get_writable_format (VnrImage *image)
{
    GdkPixbufFormat *format;

    if (vnr_webp_check (image->path))
        return g_strdup ("webp");
    format = gdk_pixbuf_get_file_info (image->path, NULL, NULL);
    if (!format || !gdk_pixbuf_format_is_writable (format))
        return NULL;
    return gdk_pixbuf_format_get_name (format);
}

static void
take_pixbuf (VnrImage *image, GdkPixbuf *pixbuf)
{
    g_object_unref (image->pixbuf);
    image->pixbuf = pixbuf;
    uni_pixbuf_add_levels (pixbuf);
    g_clear_object (&image->texture);
}

gboolean
vnr_image_transform (VnrImage *image, VnrTransform transform)
{
    VnrOrientation change = { 0, 0 };
    VnrOrientation *total = &image->orientation;
    GdkPixbuf *result;

    switch (transform)
    {
        case VNR_ROTATE_CW:       change.turns = 1; break;
        case VNR_ROTATE_CCW:      change.turns = 3; break;
        case VNR_FLIP_HORIZONTAL: change.flip = 1;  break;
        case VNR_FLIP_VERTICAL:   change.flip = 1; change.turns = 2; break;
    }

    result = vnr_pixbuf_orient (image->pixbuf, change);
    if (!result)
        return FALSE;
    take_pixbuf (image, result);

    /* A mirror reverses the direction of the turns that came before it */
    if (change.flip)
        total->turns = (4 - total->turns) & 3;
    total->turns = (total->turns + change.turns) & 3;
    total->flip ^= change.flip;
    return TRUE;
}

gboolean
vnr_image_crop (VnrImage *image, const GdkRectangle *area)
{
    GdkPixbuf *part, *result;

    part = gdk_pixbuf_new_subpixbuf (image->pixbuf, area->x, area->y,
                                     area->width, area->height);
    result = part ? gdk_pixbuf_copy (part) : NULL;
    g_clear_object (&part);
    if (!result)
        return FALSE;

    gdk_pixbuf_copy_options (image->pixbuf, result);
    take_pixbuf (image, result);
    image->cropped = TRUE;
    return TRUE;
}

/*************************************************************/
/***** Saving ************************************************/
/*************************************************************/

static void
save_job_free (SaveJob *job)
{
    g_object_unref (job->pixbuf);
    g_free (job->format);
    g_free (job);
}

static void
save_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
    SaveJob *job = data;
    const char *path = VNR_IMAGE (source)->path;
    const char *icc = gdk_pixbuf_get_option (job->pixbuf, "icc-profile");
    char *keys[3] = { NULL }, *values[3] = { NULL };
    char number[16];
    char *buffer = NULL;
    gsize length = 0;
    GError *error = NULL;
    int n = 0;

    if (g_str_equal (job->format, "jpeg"))
    {
        g_snprintf (number, sizeof number, "%i", job->jpeg_quality);
        keys[n] = "quality";
        values[n++] = number;
    }
    else if (g_str_equal (job->format, "png"))
    {
        g_snprintf (number, sizeof number, "%i", job->png_compression);
        keys[n] = "compression";
        values[n++] = number;
    }
    if (icc && (n > 0 || g_str_equal (job->format, "tiff")))
    {
        keys[n] = "icc-profile";
        values[n++] = (char *) icc;
    }

    /* Everything is prepared in memory and swapped in at the end, so a failure
     * half way through can't destroy the original file. */
    if (g_str_equal (job->format, "webp")
        ? vnr_webp_save (job->pixbuf, path, job->jpeg_quality, &buffer, &length, &error)
        : gdk_pixbuf_save_to_bufferv (job->pixbuf, &buffer, &length, job->format,
                                      keys, values, &error))
    {
        GFile *file = g_file_new_for_path (path);

        uni_exiv2_copy_metadata (path, &buffer, &length);
        g_file_replace_contents (file, buffer, length, NULL, FALSE,
                                 G_FILE_CREATE_NONE, NULL, NULL, &error);
        g_object_unref (file);
    }
    g_free (buffer);

    if (error)
        g_task_return_error (task, error);
    else
        g_task_return_boolean (task, TRUE);
}

/* The image must not be edited until the save has finished. */
void
vnr_image_save_async (VnrImage *image, const char *format,
                      int jpeg_quality, int png_compression,
                      GAsyncReadyCallback callback, gpointer data)
{
    GTask *task = g_task_new (image, NULL, callback, data);
    SaveJob *job = g_new0 (SaveJob, 1);

    job->pixbuf = g_object_ref (image->pixbuf);
    job->format = g_strdup (format);
    job->jpeg_quality = jpeg_quality;
    job->png_compression = png_compression;

    g_task_set_task_data (task, job, (GDestroyNotify) save_job_free);
    g_task_run_in_thread (task, save_thread);
    g_object_unref (task);
}

gboolean
vnr_image_save_finish (VnrImage *image, GAsyncResult *result, GError **error)
{
    if (!g_task_propagate_boolean (G_TASK (result), error))
        return FALSE;

    image->orientation = (VnrOrientation) { 0, 0 };
    image->cropped = FALSE;
    stat_file (image->path, &image->mtime, &image->size);
    return TRUE;
}

/*************************************************************/
/***** Stuff that deals with the type ************************/
/*************************************************************/

static void
vnr_image_finalize (GObject *object)
{
    VnrImage *image = VNR_IMAGE (object);

    g_free (image->path);
    g_clear_error (&image->error);
    g_clear_object (&image->texture);
    g_clear_object (&image->pixbuf);
    g_clear_object (&image->anim);
    G_OBJECT_CLASS (vnr_image_parent_class)->finalize (object);
}

static void
vnr_image_class_init (VnrImageClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = vnr_image_finalize;

    signals[LOADED] = g_signal_new ("loaded", G_TYPE_FROM_CLASS (klass),
                                    G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                    G_TYPE_NONE, 0);
}

static void
vnr_image_init (VnrImage *image)
{
}

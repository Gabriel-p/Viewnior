/*
 * Copyright © 2026 Gabriel-p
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

/* WebP images. The loader of gdk-pixbuf for them is a separate package that is
 * often missing, can't save lossless files as such and doesn't know about the
 * orientation, so libwebp is used directly. */

#define GDK_PIXBUF_ENABLE_BACKEND   /* to derive an animation type */

#include <config.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>
#include <webp/decode.h>
#include <webp/demux.h>
#include <webp/encode.h>
#include <webp/mux.h>

#include "vnr-image.h"
#include "vnr-webp.h"
#include "uni-exiv2.hpp"

/* Browsers show frames that claim to last up to 10 ms for 100 ms */
#define SHORTEST_DELAY 10
#define FALLBACK_DELAY 100

static void
set_damaged_error (GError **error)
{
    g_set_error_literal (error, GDK_PIXBUF_ERROR, GDK_PIXBUF_ERROR_CORRUPT_IMAGE,
                         _("The WebP image is damaged or incomplete."));
}

static void
set_memory_error (GError **error)
{
    g_set_error_literal (error, GDK_PIXBUF_ERROR, GDK_PIXBUF_ERROR_INSUFFICIENT_MEMORY,
                         _("Not enough virtual memory."));
}

/*************************************************************/
/***** Animation *********************************************/
/*************************************************************/
G_GNUC_BEGIN_IGNORE_DEPRECATIONS    /* GTimeVal */

#define VNR_TYPE_WEBP_ANIM (vnr_webp_anim_get_type ())
G_DECLARE_FINAL_TYPE (VnrWebpAnim, vnr_webp_anim, VNR, WEBP_ANIM, GdkPixbufAnimation)

struct _VnrWebpAnim {
    GdkPixbufAnimation parent;

    char *data;                 /* the whole file */
    gsize length;
    WebPAnimInfo info;
};

G_DEFINE_FINAL_TYPE (VnrWebpAnim, vnr_webp_anim, GDK_TYPE_PIXBUF_ANIMATION)

#define VNR_TYPE_WEBP_ITER (vnr_webp_iter_get_type ())
G_DECLARE_FINAL_TYPE (VnrWebpIter, vnr_webp_iter, VNR, WEBP_ITER, GdkPixbufAnimationIter)

struct _VnrWebpIter {
    GdkPixbufAnimationIter parent;

    VnrWebpAnim *anim;
    WebPAnimDecoder *decoder;
    GdkPixbuf *frame;           /* uses the memory of @decoder */
    int timestamp;              /* end of the frame, from the start of the loop */
    int delay;                  /* -1 after the last frame of the last loop */
    guint loops;
    gint64 frame_end;           /* on the clock of the caller */
};

G_DEFINE_FINAL_TYPE (VnrWebpIter, vnr_webp_iter, GDK_TYPE_PIXBUF_ANIMATION_ITER)

static WebPAnimDecoder *
new_decoder (const char *data, gsize length)
{
    WebPAnimDecoderOptions options;
    WebPData webp = { (const uint8_t *) data, length };

    if (!WebPAnimDecoderOptionsInit (&options))
        return NULL;
    options.color_mode = MODE_RGBA;
    options.use_threads = 1;
    return WebPAnimDecoderNew (&webp, &options);
}

static gint64
to_milliseconds (const GTimeVal *time)
{
    return (gint64) time->tv_sec * 1000 + time->tv_usec / 1000;
}

/* Decodes the next frame. After the last one it goes on with the first. */
static gboolean
next_frame (VnrWebpIter *iter)
{
    const WebPAnimInfo *info = &iter->anim->info;
    uint8_t *pixels;
    int timestamp;

    if (!iter->decoder)
        return FALSE;
    if (!WebPAnimDecoderHasMoreFrames (iter->decoder))
    {
        iter->loops++;
        if (info->loop_count && iter->loops >= info->loop_count)
            return FALSE;
        WebPAnimDecoderReset (iter->decoder);
        iter->timestamp = 0;
    }
    if (!WebPAnimDecoderGetNext (iter->decoder, &pixels, &timestamp))
        return FALSE;

    iter->delay = timestamp - iter->timestamp;
    if (iter->delay <= SHORTEST_DELAY)
        iter->delay = FALLBACK_DELAY;
    iter->timestamp = timestamp;

    g_clear_object (&iter->frame);
    iter->frame = gdk_pixbuf_new_from_data (pixels, GDK_COLORSPACE_RGB, TRUE, 8,
                                            info->canvas_width, info->canvas_height,
                                            info->canvas_width * 4, NULL, NULL);
    return TRUE;
}

static int
vnr_webp_iter_get_delay_time (GdkPixbufAnimationIter *base)
{
    return VNR_WEBP_ITER (base)->delay;
}

static GdkPixbuf *
vnr_webp_iter_get_pixbuf (GdkPixbufAnimationIter *base)
{
    return VNR_WEBP_ITER (base)->frame;
}

static gboolean
vnr_webp_iter_on_currently_loading_frame (GdkPixbufAnimationIter *base)
{
    return FALSE;
}

/* Goes on by one frame at most, as the view never skips any */
static gboolean
vnr_webp_iter_advance (GdkPixbufAnimationIter *base, const GTimeVal *time)
{
    VnrWebpIter *iter = VNR_WEBP_ITER (base);

    if (iter->delay < 0 || to_milliseconds (time) < iter->frame_end)
        return FALSE;
    if (!next_frame (iter))
    {
        iter->delay = -1;
        return FALSE;
    }
    iter->frame_end += iter->delay;
    return TRUE;
}

static void
vnr_webp_iter_finalize (GObject *object)
{
    VnrWebpIter *iter = VNR_WEBP_ITER (object);

    g_clear_object (&iter->frame);
    g_clear_pointer (&iter->decoder, WebPAnimDecoderDelete);
    g_clear_object (&iter->anim);
    G_OBJECT_CLASS (vnr_webp_iter_parent_class)->finalize (object);
}

static void
vnr_webp_iter_class_init (VnrWebpIterClass *klass)
{
    GdkPixbufAnimationIterClass *iter_class = GDK_PIXBUF_ANIMATION_ITER_CLASS (klass);

    G_OBJECT_CLASS (klass)->finalize = vnr_webp_iter_finalize;
    iter_class->get_delay_time = vnr_webp_iter_get_delay_time;
    iter_class->get_pixbuf = vnr_webp_iter_get_pixbuf;
    iter_class->on_currently_loading_frame = vnr_webp_iter_on_currently_loading_frame;
    iter_class->advance = vnr_webp_iter_advance;
}

static void
vnr_webp_iter_init (VnrWebpIter *iter)
{
}

static gboolean
vnr_webp_anim_is_static_image (GdkPixbufAnimation *base)
{
    return FALSE;
}

static GdkPixbuf *
vnr_webp_anim_get_static_image (GdkPixbufAnimation *base)
{
    return NULL;
}

static void
vnr_webp_anim_get_size (GdkPixbufAnimation *base, int *width, int *height)
{
    VnrWebpAnim *anim = VNR_WEBP_ANIM (base);

    if (width)
        *width = anim->info.canvas_width;
    if (height)
        *height = anim->info.canvas_height;
}

static GdkPixbufAnimationIter *
vnr_webp_anim_get_iter (GdkPixbufAnimation *base, const GTimeVal *start)
{
    VnrWebpIter *iter = g_object_new (VNR_TYPE_WEBP_ITER, NULL);

    iter->anim = g_object_ref (VNR_WEBP_ANIM (base));
    iter->decoder = new_decoder (iter->anim->data, iter->anim->length);
    if (!next_frame (iter))
    {
        /* It worked in vnr_webp_load(), so there is no memory left */
        iter->delay = -1;
        iter->frame = gdk_pixbuf_new (GDK_COLORSPACE_RGB, TRUE, 8, 1, 1);
        gdk_pixbuf_fill (iter->frame, 0);
    }
    iter->frame_end = to_milliseconds (start) + iter->delay;
    return GDK_PIXBUF_ANIMATION_ITER (iter);
}

static void
vnr_webp_anim_finalize (GObject *object)
{
    g_free (VNR_WEBP_ANIM (object)->data);
    G_OBJECT_CLASS (vnr_webp_anim_parent_class)->finalize (object);
}

static void
vnr_webp_anim_class_init (VnrWebpAnimClass *klass)
{
    GdkPixbufAnimationClass *anim_class = GDK_PIXBUF_ANIMATION_CLASS (klass);

    G_OBJECT_CLASS (klass)->finalize = vnr_webp_anim_finalize;
    anim_class->is_static_image = vnr_webp_anim_is_static_image;
    anim_class->get_static_image = vnr_webp_anim_get_static_image;
    anim_class->get_size = vnr_webp_anim_get_size;
    anim_class->get_iter = vnr_webp_anim_get_iter;
}

static void
vnr_webp_anim_init (VnrWebpAnim *anim)
{
}

G_GNUC_END_IGNORE_DEPRECATIONS

/*************************************************************/
/***** Loading ***********************************************/
/*************************************************************/

/* Whether the file contains a WebP image, whatever its name is */
gboolean
vnr_webp_check (const char *path)
{
    char header[12];
    gboolean result;
    GStatBuf st;
    FILE *file;

    /* What is read from a pipe would be missing later */
    if (g_stat (path, &st) != 0 || !S_ISREG (st.st_mode))
        return FALSE;
    file = g_fopen (path, "rb");
    if (!file)
        return FALSE;
    result = fread (header, sizeof header, 1, file) == 1
             && memcmp (header, "RIFF", 4) == 0 && memcmp (header + 8, "WEBP", 4) == 0;
    fclose (file);
    return result;
}

static int
read_orientation (const char *data, gsize length)
{
    WebPData webp = { (const uint8_t *) data, length };
    WebPDemuxer *demuxer = WebPDemux (&webp);
    WebPChunkIterator chunk;
    int orientation = 1;

    if (!demuxer)
        return orientation;
    if ((WebPDemuxGetI (demuxer, WEBP_FF_FORMAT_FLAGS) & EXIF_FLAG)
        && WebPDemuxGetChunk (demuxer, "EXIF", 1, &chunk))
    {
        orientation = uni_exiv2_get_orientation (chunk.chunk.bytes, chunk.chunk.size);
        WebPDemuxReleaseChunkIterator (&chunk);
    }
    WebPDemuxDelete (demuxer);
    return orientation;
}

static GdkPixbuf *
load_static (const char *data, gsize length, const WebPBitstreamFeatures *features,
             GError **error)
{
    WebPDecoderConfig config;
    GdkPixbuf *raw, *upright;
    VP8StatusCode status;

    raw = gdk_pixbuf_new (GDK_COLORSPACE_RGB, features->has_alpha, 8,
                          features->width, features->height);
    if (!raw || !WebPInitDecoderConfig (&config))
    {
        g_clear_object (&raw);
        set_memory_error (error);
        return NULL;
    }

    config.options.use_threads = 1;
    config.output.colorspace = features->has_alpha ? MODE_RGBA : MODE_RGB;
    config.output.is_external_memory = 1;
    config.output.u.RGBA.rgba = gdk_pixbuf_get_pixels (raw);
    config.output.u.RGBA.stride = gdk_pixbuf_get_rowstride (raw);
    config.output.u.RGBA.size = gdk_pixbuf_get_byte_length (raw);
    status = WebPDecode ((const uint8_t *) data, length, &config);
    WebPFreeDecBuffer (&config.output);
    if (status != VP8_STATUS_OK)
    {
        if (status == VP8_STATUS_OUT_OF_MEMORY)
            set_memory_error (error);
        else
            set_damaged_error (error);
        g_object_unref (raw);
        return NULL;
    }

    upright = vnr_pixbuf_orient (raw,
                  vnr_orientation_from_exif (read_orientation (data, length)));
    if (!upright)
        set_memory_error (error);
    g_object_unref (raw);
    return upright;
}

gboolean
vnr_webp_load (const char *path, GdkPixbuf **pixbuf, GdkPixbufAnimation **anim, GError **error)
{
    WebPBitstreamFeatures features;
    WebPAnimDecoder *decoder;
    WebPAnimInfo info;
    uint8_t *pixels;
    int timestamp;
    char *data;
    gsize length;

    if (!g_file_get_contents (path, &data, &length, error))
        return FALSE;
    if (WebPGetFeatures ((const uint8_t *) data, length, &features) != VP8_STATUS_OK)
    {
        set_damaged_error (error);
        g_free (data);
        return FALSE;
    }
    if (!features.has_animation)
    {
        *pixbuf = load_static (data, length, &features, error);
        g_free (data);
        return *pixbuf != NULL;
    }

    /* Errors have to be found now, as the frames are only decoded when they are
     * about to be shown */
    decoder = new_decoder (data, length);
    if (!decoder || !WebPAnimDecoderGetInfo (decoder, &info)
        || !WebPAnimDecoderGetNext (decoder, &pixels, &timestamp))
    {
        set_damaged_error (error);
        g_clear_pointer (&decoder, WebPAnimDecoderDelete);
        g_free (data);
        return FALSE;
    }

    if (info.frame_count > 1)
    {
        VnrWebpAnim *result = g_object_new (VNR_TYPE_WEBP_ANIM, NULL);

        result->data = g_steal_pointer (&data);
        result->length = length;
        result->info = info;
        *anim = GDK_PIXBUF_ANIMATION (result);
    }
    else
    {
        GdkPixbuf *frame = gdk_pixbuf_new_from_data (pixels, GDK_COLORSPACE_RGB, TRUE, 8,
                                                     info.canvas_width, info.canvas_height,
                                                     info.canvas_width * 4, NULL, NULL);

        *pixbuf = gdk_pixbuf_copy (frame);
        if (!*pixbuf)
            set_memory_error (error);
        g_object_unref (frame);
    }
    WebPAnimDecoderDelete (decoder);
    g_free (data);
    return *pixbuf || *anim;
}

/*************************************************************/
/***** Saving ************************************************/
/*************************************************************/

/* Finds out what has to stay the same when the file is replaced */
static void
examine_original (const char *path, gboolean *lossy, GBytes **icc)
{
    WebPBitstreamFeatures features;
    WebPChunkIterator chunk;
    WebPDemuxer *demuxer;
    WebPData webp;
    char *data;
    gsize length;

    *lossy = FALSE;
    *icc = NULL;
    if (!g_file_get_contents (path, &data, &length, NULL))
        return;

    if (WebPGetFeatures ((const uint8_t *) data, length, &features) == VP8_STATUS_OK)
        *lossy = features.format == 1;

    webp = (WebPData) { (const uint8_t *) data, length };
    demuxer = WebPDemux (&webp);
    if (demuxer)
    {
        if (WebPDemuxGetChunk (demuxer, "ICCP", 1, &chunk))
        {
            *icc = g_bytes_new (chunk.chunk.bytes, chunk.chunk.size);
            WebPDemuxReleaseChunkIterator (&chunk);
        }
        WebPDemuxDelete (demuxer);
    }
    g_free (data);
}

/* Combines an encoded image with a colour profile, if there is one */
static gboolean
assemble (const WebPMemoryWriter *writer, GBytes *icc, char **buffer, gsize *length)
{
    WebPData image = { writer->mem, writer->size }, profile, result;
    WebPMux *mux;
    gboolean done;

    if (!icc)
    {
        *buffer = g_memdup2 (writer->mem, writer->size);
        *length = writer->size;
        return TRUE;
    }

    mux = WebPMuxCreate (&image, 0);
    if (!mux)
        return FALSE;
    profile.bytes = g_bytes_get_data (icc, &profile.size);
    WebPDataInit (&result);
    done = WebPMuxSetChunk (mux, "ICCP", &profile, 0) == WEBP_MUX_OK
           && WebPMuxAssemble (mux, &result) == WEBP_MUX_OK;
    if (done)
    {
        *buffer = g_memdup2 (result.bytes, result.size);
        *length = result.size;
    }
    WebPDataClear (&result);
    WebPMuxDelete (mux);
    return done;
}

gboolean
vnr_webp_save (GdkPixbuf *pixbuf, const char *path, int quality,
               char **buffer, gsize *length, GError **error)
{
    const guchar *pixels = gdk_pixbuf_read_pixels (pixbuf);
    int stride = gdk_pixbuf_get_rowstride (pixbuf);
    WebPMemoryWriter writer;
    WebPPicture picture;
    WebPConfig config;
    gboolean done, lossy;
    GBytes *icc;

    if (!WebPConfigInit (&config) || !WebPPictureInit (&picture))
    {
        set_memory_error (error);
        return FALSE;
    }
    examine_original (path, &lossy, &icc);
    if (lossy)
        config.quality = quality;
    else
    {
        WebPConfigLosslessPreset (&config, 6);
        config.exact = 1;       /* keeps the colour of transparent pixels */
    }
    config.thread_level = 1;

    WebPMemoryWriterInit (&writer);
    picture.use_argb = config.lossless;
    picture.width = gdk_pixbuf_get_width (pixbuf);
    picture.height = gdk_pixbuf_get_height (pixbuf);
    picture.writer = WebPMemoryWrite;
    picture.custom_ptr = &writer;

    done = (gdk_pixbuf_get_has_alpha (pixbuf)
                ? WebPPictureImportRGBA (&picture, pixels, stride)
                : WebPPictureImportRGB (&picture, pixels, stride))
           && WebPEncode (&config, &picture);
    if (done)
    {
        done = assemble (&writer, icc, buffer, length);
        if (!done)
            set_memory_error (error);
    }
    else if (picture.error_code == VP8_ENC_ERROR_OUT_OF_MEMORY
             || picture.error_code == VP8_ENC_ERROR_BITSTREAM_OUT_OF_MEMORY)
        set_memory_error (error);
    else
        g_set_error (error, GDK_PIXBUF_ERROR, GDK_PIXBUF_ERROR_FAILED,
                     _("Saving the WebP image failed (error %i)."), picture.error_code);

    WebPMemoryWriterClear (&writer);
    WebPPictureFree (&picture);
    g_clear_pointer (&icc, g_bytes_unref);
    return done;
}

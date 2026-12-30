/*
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

/* Tests for everything that touches the pixels or the files of the user */

#include <config.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>
#include <webp/decode.h>

#include "vnr-file.h"
#include "uni-texture.h"
#include "vnr-image.h"
#include "vnr-webp.h"
#include "uni-exiv2.hpp"

static char *dir;

/* Not square and without any symmetry, so that every wrong turn is noticed */
static GdkPixbuf *
make_pixbuf (gboolean alpha, int width, int height)
{
    GdkPixbuf *pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, alpha, 8, width, height);
    guchar *pixels = gdk_pixbuf_get_pixels (pixbuf);
    int channels = gdk_pixbuf_get_n_channels (pixbuf);

    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
        {
            guchar *p = pixels + y * gdk_pixbuf_get_rowstride (pixbuf) + x * channels;

            p[0] = x * 255 / width;
            p[1] = y * 255 / height;
            p[2] = (x * 7 + y * 13) & 255;
            if (alpha)
                p[3] = 128 + ((x + y) & 127);
        }
    return pixbuf;
}

static void
assert_same_pixels (GdkPixbuf *a, GdkPixbuf *b)
{
    int row = gdk_pixbuf_get_width (a) * gdk_pixbuf_get_n_channels (a);

    g_assert_cmpint (gdk_pixbuf_get_width (a), ==, gdk_pixbuf_get_width (b));
    g_assert_cmpint (gdk_pixbuf_get_height (a), ==, gdk_pixbuf_get_height (b));
    g_assert_cmpint (gdk_pixbuf_get_n_channels (a), ==, gdk_pixbuf_get_n_channels (b));
    for (int y = 0; y < gdk_pixbuf_get_height (a); y++)
        g_assert_cmpmem (gdk_pixbuf_read_pixels (a) + y * gdk_pixbuf_get_rowstride (a), row,
                         gdk_pixbuf_read_pixels (b) + y * gdk_pixbuf_get_rowstride (b), row);
}

static VnrImage *
load (const char *path)
{
    VnrImage *image = vnr_image_load (path);

    while (!image->ready)
        g_main_context_iteration (NULL, TRUE);
    return image;
}

static void
saved_cb (GObject *source, GAsyncResult *result, gpointer data)
{
    GError *error = NULL;

    vnr_image_save_finish (VNR_IMAGE (source), result, &error);
    g_assert_no_error (error);
    *(gboolean *) data = TRUE;
}

static void
save (VnrImage *image)
{
    char *format = vnr_image_get_writable_format (image);
    gboolean done = FALSE;

    vnr_image_save_async (image, format, 100, 1, saved_cb, &done);
    while (!done)
        g_main_context_iteration (NULL, TRUE);
    g_free (format);
}

/* Adds an EXIF block with an orientation and a description to a JPEG file */
static void
add_exif (const char *path, int orientation)
{
    guchar exif[] = {
        0xff, 0xe1, 0, 58, 'E', 'x', 'i', 'f', 0, 0,
        'M', 'M', 0, 42, 0, 0, 0, 8,
        0, 2,
        0x01, 0x0e, 0, 2, 0, 0, 0, 12, 0, 0, 0, 38,         /* ImageDescription */
        0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, orientation, 0, 0, /* Orientation */
        0, 0, 0, 0,
        'k', 'e', 'e', 'p', ' ', 't', 'h', 'i', 's', '!', '!', 0
    };
    GByteArray *out = g_byte_array_new ();
    char *data;
    gsize length;

    g_assert_cmpint (sizeof exif, ==, 60);
    g_assert_true (g_file_get_contents (path, &data, &length, NULL));
    g_byte_array_append (out, (guchar *) data, 2);
    g_byte_array_append (out, exif, sizeof exif);
    g_byte_array_append (out, (guchar *) data + 2, length - 2);
    g_assert_true (g_file_set_contents (path, (char *) out->data, out->len, NULL));
    g_byte_array_unref (out);
    g_free (data);
}

static void
test_exif_orientation (void)
{
    char *path = g_build_filename (dir, "exif.jpg", NULL);
    GdkPixbuf *source = make_pixbuf (FALSE, 70, 45);

    for (int orientation = 1; orientation <= 8; orientation++)
    {
        GdkPixbuf *raw, *expected;
        VnrImage *image;

        g_assert_true (gdk_pixbuf_save (source, path, "jpeg", NULL, NULL));
        add_exif (path, orientation);

        raw = gdk_pixbuf_new_from_file (path, NULL);
        expected = gdk_pixbuf_apply_embedded_orientation (raw);
        image = load (path);
        g_assert_no_error (image->error);
        assert_same_pixels (image->pixbuf, expected);
        g_assert_false (vnr_image_is_modified (image));

        g_object_unref (image);
        g_object_unref (expected);
        g_object_unref (raw);
    }
    g_object_unref (source);
    g_free (path);
}

/* The smaller versions must average the pixels, and not let the colour of
 * transparent ones shine through */
static void
test_levels (void)
{
    for (int alpha = 0; alpha < 2; alpha++)
    {
        GdkPixbuf *pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, alpha, 8, 2051, 1025);
        int stride = gdk_pixbuf_get_rowstride (pixbuf), channels = 3 + alpha;
        guchar *pixels = gdk_pixbuf_get_pixels (pixbuf);
        const int widths[] = { 1025, 512 }, heights[] = { 512, 256 };

        /* Columns of 200 and 100. With alpha, the second kind is transparent. */
        for (int y = 0; y < 1025; y++)
            for (int x = 0; x < 2051; x++)
            {
                guchar *p = pixels + y * stride + x * channels;

                p[0] = p[1] = p[2] = x % 2 ? 100 : 200;
                if (alpha)
                    p[3] = x % 2 ? 0 : 255;
            }

        uni_pixbuf_add_levels (pixbuf);
        for (int i = 0; i < 2; i++)
        {
            GdkPixbuf *half = g_object_get_data (G_OBJECT (i ? g_object_get_data (
                                  G_OBJECT (pixbuf), "uni-half") : pixbuf), "uni-half");
            const guchar *p;

            g_assert_nonnull (half);
            g_assert_cmpint (gdk_pixbuf_get_width (half), ==, widths[i]);
            g_assert_cmpint (gdk_pixbuf_get_height (half), ==, heights[i]);
            p = gdk_pixbuf_read_pixels (half) + (heights[i] - 1) * gdk_pixbuf_get_rowstride (half)
                + (widths[i] - 1) * channels;
            g_assert_cmpint (p[0], ==, alpha ? 200 : 150);
            g_assert_cmpint (p[2], ==, alpha ? 200 : 150);
            if (alpha)
                g_assert_cmpint (p[3], ==, 128);
        }
        g_object_unref (pixbuf);
    }
}

static void
test_transforms (void)
{
    char *path = g_build_filename (dir, "transform.png", NULL);

    for (int alpha = 0; alpha < 2; alpha++)
    {
        GdkPixbuf *source = make_pixbuf (alpha, 101, 67);
        GRand *rand = g_rand_new_with_seed (1);
        GdkPixbuf *expected = g_object_ref (source);
        VnrImage *image;

        g_assert_true (gdk_pixbuf_save (source, path, "png", NULL, NULL));
        image = load (path);

        for (int i = 0; i < 200; i++)
        {
            VnrTransform transform = g_rand_int_range (rand, 0, 4);
            GdkPixbuf *next =
                transform == VNR_ROTATE_CW
                    ? gdk_pixbuf_rotate_simple (expected, GDK_PIXBUF_ROTATE_CLOCKWISE)
                : transform == VNR_ROTATE_CCW
                    ? gdk_pixbuf_rotate_simple (expected, GDK_PIXBUF_ROTATE_COUNTERCLOCKWISE)
                    : gdk_pixbuf_flip (expected, transform == VNR_FLIP_HORIZONTAL);
            gboolean same;

            g_object_unref (expected);
            expected = next;
            g_assert_true (vnr_image_transform (image, transform));
            assert_same_pixels (image->pixbuf, expected);

            /* "Modified" has to mean exactly "different from the file" */
            same = gdk_pixbuf_get_width (expected) == 101
                   && memcmp (gdk_pixbuf_read_pixels (expected),
                              gdk_pixbuf_read_pixels (source), 101 * 3) == 0
                   && memcmp (gdk_pixbuf_read_pixels (expected)
                                  + 66 * gdk_pixbuf_get_rowstride (expected),
                              gdk_pixbuf_read_pixels (source)
                                  + 66 * gdk_pixbuf_get_rowstride (source), 101 * 3) == 0;
            g_assert_cmpint (vnr_image_is_modified (image), ==, !same);
        }
        g_object_unref (image);
        g_object_unref (expected);
        g_object_unref (source);
        g_rand_free (rand);
    }
    g_free (path);
}

static void
test_crop (void)
{
    char *path = g_build_filename (dir, "crop.png", NULL);
    GdkPixbuf *source = make_pixbuf (TRUE, 90, 50);
    GdkPixbuf *expected = gdk_pixbuf_new_subpixbuf (source, 10, 20, 33, 11);
    VnrImage *image, *reloaded;

    g_assert_true (gdk_pixbuf_save (source, path, "png", NULL, NULL));
    image = load (path);
    g_assert_true (vnr_image_crop (image, &(GdkRectangle) { 10, 20, 33, 11 }));
    assert_same_pixels (image->pixbuf, expected);
    g_assert_true (vnr_image_is_modified (image));

    save (image);
    g_assert_false (vnr_image_is_modified (image));
    g_assert_true (vnr_image_is_fresh (image));
    reloaded = load (path);
    assert_same_pixels (reloaded->pixbuf, expected);

    g_object_unref (reloaded);
    g_object_unref (image);
    g_object_unref (expected);
    g_object_unref (source);
    g_free (path);
}

static void
count_description (const char *label, const char *value, void *data)
{
    if (strcmp (value, "keep this!!") == 0)
        (*(int *) data)++;
}

/* Saving a photo that was displayed turned by its EXIF orientation must neither
 * lose the metadata nor turn it again when it is opened the next time. */
static void
test_save_keeps_metadata (void)
{
    char *path = g_build_filename (dir, "photo.jpg", NULL);
    char *link = g_build_filename (dir, "link.jpg", NULL);
    GdkPixbuf *source = make_pixbuf (FALSE, 80, 40);
    VnrImage *image, *reloaded;
    GStatBuf st;
    int found = 0;

    g_assert_true (gdk_pixbuf_save (source, path, "jpeg", NULL, NULL));
    add_exif (path, 6);
    g_chmod (path, 0640);
    g_assert_cmpint (symlink (path, link), ==, 0);

    image = load (link);
    g_assert_cmpint (gdk_pixbuf_get_width (image->pixbuf), ==, 40);
    g_assert_true (vnr_image_transform (image, VNR_FLIP_HORIZONTAL));
    save (image);

    reloaded = load (path);
    g_assert_cmpint (gdk_pixbuf_get_width (reloaded->pixbuf), ==, 40);
    g_assert_cmpint (gdk_pixbuf_get_height (reloaded->pixbuf), ==, 80);
    uni_read_exiv2_map (path, count_description, &found);
    g_assert_cmpint (found, ==, 1);

    g_assert_cmpint (g_stat (path, &st), ==, 0);
    g_assert_cmpint (st.st_mode & 0777, ==, 0640);
    g_assert_true (g_file_test (link, G_FILE_TEST_IS_SYMLINK));

    g_object_unref (reloaded);
    g_object_unref (image);
    g_object_unref (source);
    g_free (link);
    g_free (path);
}

static void
save_webp (GdkPixbuf *pixbuf, const char *path)
{
    char *data;
    gsize length;

    /* As long as there is no file to go by, this is lossless */
    g_remove (path);
    g_assert_true (vnr_webp_save (pixbuf, path, 0, &data, &length, NULL));
    g_assert_true (g_file_set_contents (path, data, length, NULL));
    g_free (data);
}

static void
append_chunk (GByteArray *out, const char *name, const guchar *data, guint32 length)
{
    guint32 size = GUINT32_TO_LE (length);

    g_byte_array_append (out, (const guchar *) name, 4);
    g_byte_array_append (out, (const guchar *) &size, 4);
    g_byte_array_append (out, data, length);
    if (length & 1)
        g_byte_array_append (out, (const guchar *) "", 1);
}

/* The size at its start is all that is right about this colour profile */
static const guchar icc[132] = { 0, 0, 0, 132, 'k', 'e', 'e', 'p' };

/* Adds the same EXIF block as add_exif() and a colour profile to a simple WebP
 * file */
static void
add_webp_metadata (const char *path, int width, int height, int orientation, gboolean alpha)
{
    const guchar exif[] = {
        'M', 'M', 0, 42, 0, 0, 0, 8,
        0, 2,
        0x01, 0x0e, 0, 2, 0, 0, 0, 12, 0, 0, 0, 38,
        0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, orientation, 0, 0,
        0, 0, 0, 0,
        'k', 'e', 'e', 'p', ' ', 't', 'h', 'i', 's', '!', '!', 0
    };
    const guchar header[] = { 0x28 | (alpha ? 0x10 : 0), 0, 0, 0,
                              width - 1, 0, 0, height - 1, 0, 0 };
    GByteArray *out = g_byte_array_new ();
    guint32 size;
    char *data;
    gsize length;

    g_assert_true (g_file_get_contents (path, &data, &length, NULL));
    g_byte_array_append (out, (guchar *) data, 12);
    append_chunk (out, "VP8X", header, sizeof header);
    append_chunk (out, "ICCP", icc, sizeof icc);
    g_byte_array_append (out, (guchar *) data + 12, length - 12);
    append_chunk (out, "EXIF", exif, sizeof exif);
    size = GUINT32_TO_LE (out->len - 8);
    memcpy (out->data + 4, &size, 4);
    g_assert_true (g_file_set_contents (path, (char *) out->data, out->len, NULL));
    g_byte_array_unref (out);
    g_free (data);
}

/* A lossless file has to stay exactly the same, except for what was edited */
static void
test_webp_lossless (void)
{
    char *path = g_build_filename (dir, "lossless.webp", NULL);

    for (int alpha = 0; alpha < 2; alpha++)
        for (int orientation = 1; orientation <= 8; orientation++)
        {
            GdkPixbuf *source = make_pixbuf (alpha, 70, 45), *expected, *turned;
            char number[2] = { '0' + orientation, 0 };
            VnrImage *image, *reloaded;
            char *data;
            gsize length;
            int found = 0;

            save_webp (source, path);
            add_webp_metadata (path, 70, 45, orientation, alpha);
            gdk_pixbuf_set_option (source, "orientation", number);
            expected = gdk_pixbuf_apply_embedded_orientation (source);

            image = load (path);
            g_assert_no_error (image->error);
            assert_same_pixels (image->pixbuf, expected);
            g_assert_false (vnr_image_is_modified (image));

            g_assert_true (vnr_image_transform (image, VNR_ROTATE_CW));
            save (image);
            turned = gdk_pixbuf_rotate_simple (expected, GDK_PIXBUF_ROTATE_CLOCKWISE);
            reloaded = load (path);
            g_assert_no_error (reloaded->error);
            assert_same_pixels (reloaded->pixbuf, turned);
            uni_read_exiv2_map (path, count_description, &found);
            g_assert_cmpint (found, ==, 1);
            g_assert_true (g_file_get_contents (path, &data, &length, NULL));
            g_assert_cmpint (length, >, 38 + sizeof icc);
            g_assert_cmpmem (data + 38, sizeof icc, icc, sizeof icc);
            g_free (data);

            g_object_unref (reloaded);
            g_object_unref (image);
            g_object_unref (turned);
            g_object_unref (expected);
            g_object_unref (source);
        }
    g_free (path);
}

/* A lossy file has to stay one, instead of growing to many times its size. Its
 * name doesn't have to be right. */
static void
test_webp_lossy (void)
{
    /* 16 x 16 pixels, red */
    static const char base64[] =
        "UklGRkAAAABXRUJQVlA4IDQAAAAwAgCdASoQABAAAMASJaACdLoB+AH4AARoAAD++iGX/3easNN39a3/9aOfron+tHP/WVgA";
    char *path = g_build_filename (dir, "lossy.jpg", NULL), *format;
    VnrImage *image, *reloaded;
    WebPBitstreamFeatures features;
    const guchar *pixels;
    guchar *data;
    char *saved;
    gsize length;

    data = g_base64_decode (base64, &length);
    g_assert_true (g_file_set_contents (path, (char *) data, length, NULL));
    g_free (data);

    image = load (path);
    g_assert_no_error (image->error);
    format = vnr_image_get_writable_format (image);
    g_assert_cmpstr (format, ==, "webp");
    g_assert_true (vnr_image_crop (image, &(GdkRectangle) { 1, 2, 9, 7 }));
    save (image);

    g_assert_true (g_file_get_contents (path, &saved, &length, NULL));
    g_assert_cmpint (WebPGetFeatures ((guchar *) saved, length, &features), ==, VP8_STATUS_OK);
    g_assert_cmpint (features.format, ==, 1);
    reloaded = load (path);
    g_assert_cmpint (gdk_pixbuf_get_width (reloaded->pixbuf), ==, 9);
    g_assert_cmpint (gdk_pixbuf_get_height (reloaded->pixbuf), ==, 7);
    pixels = gdk_pixbuf_read_pixels (reloaded->pixbuf);
    g_assert_cmpint (pixels[0], >, 240);
    g_assert_cmpint (pixels[1], <, 15);

    g_object_unref (reloaded);
    g_object_unref (image);
    g_free (format);
    g_free (saved);
    g_free (path);
}

G_GNUC_BEGIN_IGNORE_DEPRECATIONS
static void
test_webp_animation (void)
{
    /* Red for 50 ms, green for 5 ms, blue for 70 ms, two times */
    static const char base64[] =
        "UklGRrQAAABXRUJQVlA4WAoAAAACAAAABQAAAwAAQU5JTQYAAAAAAAAAAgBBTk1GKAAAAAAAAAAA"
        "AAUAAAMAADIAAAJWUDhMDwAAAC8FwAAABxD9j/4HIqL/AQBBTk1GKAAAAAAAAAAAAAUAAAMAAAUA"
        "AABWUDhMDwAAAC8FwAAAB9D/iP4HIqL/AQBBTk1GKAAAAAAAAAAAAAUAAAMAAEYAAABWUDhMDwAA"
        "AC8FwAAABxDR//4HIqL/AQA=";
    const int delays[] = { 50, 100, 70 };
    char *path = g_build_filename (dir, "animation.webp", NULL);
    GTimeVal time = { 1000, 0 };
    GdkPixbufAnimationIter *iter;
    VnrImage *image;
    guchar *data;
    gsize length;

    data = g_base64_decode (base64, &length);
    g_assert_true (g_file_set_contents (path, (char *) data, length, NULL));
    image = load (path);
    g_assert_no_error (image->error);
    g_assert_null (image->pixbuf);
    g_assert_cmpint (gdk_pixbuf_animation_get_width (image->anim), ==, 6);
    g_assert_cmpint (gdk_pixbuf_animation_get_height (image->anim), ==, 4);

    iter = gdk_pixbuf_animation_get_iter (image->anim, &time);
    g_object_unref (image);     /* the iterator has to keep what it needs */
    for (int i = 0; i < 6; i++)
    {
        const guchar *pixels = gdk_pixbuf_read_pixels (gdk_pixbuf_animation_iter_get_pixbuf (iter));

        g_assert_cmpint (gdk_pixbuf_animation_iter_get_delay_time (iter), ==, delays[i % 3]);
        for (int c = 0; c < 4; c++)
            g_assert_cmpint (pixels[c], ==, c == i % 3 || c == 3 ? 255 : 0);

        g_time_val_add (&time, (delays[i % 3] - 1) * 1000);
        g_assert_false (gdk_pixbuf_animation_iter_advance (iter, &time));
        g_time_val_add (&time, 1000);
        g_assert_cmpint (gdk_pixbuf_animation_iter_advance (iter, &time), ==, i < 5);
    }
    g_assert_cmpint (gdk_pixbuf_animation_iter_get_delay_time (iter), ==, -1);
    g_object_unref (iter);

    /* No part of the file may be read that isn't there */
    for (gsize part = 0; part < length; part++)
    {
        g_assert_true (g_file_set_contents (path, (char *) data, part, NULL));
        image = load (path);
        g_assert_true (image->error || image->pixbuf || image->anim);
        g_object_unref (image);
    }
    g_free (data);
    g_free (path);
}
G_GNUC_END_IGNORE_DEPRECATIONS

static void
listed_cb (GObject *source, GAsyncResult *result, gpointer data)
{
    *(GPtrArray **) data = vnr_file_list_finish (result, NULL);
}

static void
test_listing (void)
{
    static const char * const names[] = {
        "img10.png", "img2.PNG", "img1.png", ".hidden.png", "notes.txt", "no-extension",
        "img3.webp",
    };
    char *folder = g_build_filename (dir, "list", NULL);
    GdkPixbuf *pixbuf = make_pixbuf (FALSE, 4, 4);

    g_mkdir (folder, 0700);
    for (guint i = 0; i < G_N_ELEMENTS (names); i++)
    {
        char *path = g_build_filename (folder, names[i], NULL);

        if (g_str_has_suffix (path, ".txt"))
            g_assert_true (g_file_set_contents (path, "text", -1, NULL));
        else
            g_assert_true (gdk_pixbuf_save (pixbuf, path, "png", NULL, NULL));
        g_free (path);
    }

    for (int hidden = 0; hidden < 2; hidden++)
    {
        GPtrArray *files = NULL;
        GString *found = g_string_new (NULL);

        vnr_file_list_async ((char *[]) { folder, NULL }, hidden, NULL, listed_cb, &files);
        while (!files)
            g_main_context_iteration (NULL, TRUE);
        for (guint i = 0; i < files->len; i++)
        {
            VnrFile *file = g_ptr_array_index (files, i);

            if (file->display_name[0] != '.')
                g_string_append_printf (found, "%s ", file->display_name);
        }
        g_assert_cmpstr (found->str, ==, "img1.png img2.PNG img3.webp img10.png no-extension ");
        g_assert_cmpint (files->len, ==, 5 + hidden);
        g_string_free (found, TRUE);
        g_ptr_array_unref (files);
    }
    g_object_unref (pixbuf);
    g_free (folder);
}

static void
test_errors (void)
{
    char *path = g_build_filename (dir, "broken.jpg", NULL);
    VnrImage *image = load (path);

    g_assert_nonnull (image->error);
    g_object_unref (image);

    g_assert_true (g_file_set_contents (path, "this is not a JPEG file", -1, NULL));
    image = load (path);
    g_assert_nonnull (image->error);
    g_assert_null (image->pixbuf);
    g_object_unref (image);

    g_assert_true (g_file_set_contents (path, "RIFF\x20\0\0\0WEBPVP8 broken", 22, NULL));
    image = load (path);
    g_assert_nonnull (image->error);
    g_assert_null (image->pixbuf);
    g_object_unref (image);
    g_free (path);
}

static void
remove_tree (const char *path)
{
    GDir *folder = g_file_test (path, G_FILE_TEST_IS_SYMLINK) ? NULL : g_dir_open (path, 0, NULL);
    const char *name;

    while (folder && (name = g_dir_read_name (folder)))
    {
        char *child = g_build_filename (path, name, NULL);

        remove_tree (child);
        g_free (child);
    }
    g_clear_pointer (&folder, g_dir_close);
    g_remove (path);
}

int
main (int argc, char *argv[])
{
    int status;

    g_test_init (&argc, &argv, NULL);
    dir = g_dir_make_tmp ("viewnior-test-XXXXXX", NULL);

    g_test_add_func ("/image/exif-orientation", test_exif_orientation);
    g_test_add_func ("/image/transforms", test_transforms);
    g_test_add_func ("/image/levels", test_levels);
    g_test_add_func ("/image/crop", test_crop);
    g_test_add_func ("/image/save-keeps-metadata", test_save_keeps_metadata);
    g_test_add_func ("/image/webp-lossless", test_webp_lossless);
    g_test_add_func ("/image/webp-lossy", test_webp_lossy);
    g_test_add_func ("/image/webp-animation", test_webp_animation);
    g_test_add_func ("/image/errors", test_errors);
    g_test_add_func ("/file/listing", test_listing);

    status = g_test_run ();
    remove_tree (dir);
    g_free (dir);
    return status;
}

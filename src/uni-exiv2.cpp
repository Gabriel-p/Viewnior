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
#include <cstring>
#include <exiv2/exiv2.hpp>
#include <glib/gi18n.h>
#include <string>

#include "uni-exiv2.hpp"

typedef Exiv2::ExifData::const_iterator (*ExifDataFinder)(const Exiv2::ExifData& ed);

static const struct {
    const char *key;
    const char *label;
    ExifDataFinder finder;
} exif_tags[] = {
    { "Exif.Image.UniqueCameraModel", N_("Camera make"), Exiv2::make },
    { "Exif.Image.LocalizedCameraModel", N_("Camera model"), Exiv2::model },
    { "Exif.Photo.DateTimeOriginal", N_("Date Taken"), NULL },
    { "Exif.Photo.ExposureTime", N_("Exposure time"), Exiv2::exposureTime },
    { "Exif.Photo.ExposureMode", N_("Exposure mode"), Exiv2::exposureMode },
    { "Exif.Photo.ApertureValue", N_("Aperture Value"), NULL },
    { "Exif.Photo.ISOSpeedRatings", N_("ISO speed"), Exiv2::isoSpeed },
    { "Exif.Photo.Flash", N_("Flash"), NULL },
    { "Exif.Photo.MeteringMode", N_("Metering mode"), Exiv2::meteringMode },
    { "Exif.Image.FocalLength", N_("Focal length"), Exiv2::focalLength },
    { "Exif.Image.Software", N_("Software"), NULL },
    { "Exif.Image.ImageDescription", N_("Image description"), NULL },
    { "Exif.Photo.UserComment", N_("User comment"), NULL }
};

static const struct {
    const char *key;
    const char *label;
} iptc_tags[] = {
    { "Iptc.Application2.Caption", N_("Description") },
    { "Iptc.Application2.Copyright", N_("Copyright") },
    { "Iptc.Application2.Byline", N_("Author") }
};

/* Exiv2 only reports problems through exceptions and its log. Neither may reach
 * the C code; an image without readable metadata is nothing unusual. */

void
uni_read_exiv2_map (const char *path, UniMetadataFunc callback, void *user_data)
{
    Exiv2::LogMsg::setLevel (Exiv2::LogMsg::mute);

    try {
        auto image = Exiv2::ImageFactory::open (std::string (path));
        image->readMetadata ();

        const Exiv2::ExifData &exif = image->exifData ();
        for (const auto &tag : exif_tags) {
            auto pos = tag.finder ? tag.finder (exif)
                                  : exif.findKey (Exiv2::ExifKey (tag.key));
            if (pos != exif.end ())
                callback (_(tag.label), pos->print (&exif).c_str (), user_data);
        }

        std::string comment = image->comment ();
        if (!comment.empty ())
            callback (_("Comment"), comment.c_str (), user_data);

        const Exiv2::IptcData &iptc = image->iptcData ();
        for (const auto &tag : iptc_tags) {
            auto pos = iptc.findKey (Exiv2::IptcKey (tag.key));
            if (pos != iptc.end ())
                callback (_(tag.label), pos->toString ().c_str (), user_data);
        }
    } catch (const std::exception &e) {
        g_debug ("Exiv2: %s", e.what ());
    }
}

int
uni_exiv2_get_orientation (const guint8 *data, gsize length)
{
    Exiv2::LogMsg::setLevel (Exiv2::LogMsg::mute);

    /* Some programs start the block like in a JPEG file */
    if (length > 6 && memcmp (data, "Exif\0\0", 6) == 0) {
        data += 6;
        length -= 6;
    }

    try {
        Exiv2::ExifData exif;

        Exiv2::ExifParser::decode (exif, data, length);
        auto pos = exif.findKey (Exiv2::ExifKey ("Exif.Image.Orientation"));
        if (pos != exif.end () && pos->count () > 0)
            return std::stoi (pos->toString ());
    } catch (const std::exception &e) {
        g_debug ("Exiv2: %s", e.what ());
    }
    return 1;
}

void
uni_exiv2_copy_metadata (const char *path, char **buffer, gsize *length)
{
    Exiv2::LogMsg::setLevel (Exiv2::LogMsg::mute);

    try {
        auto source = Exiv2::ImageFactory::open (std::string (path));
        source->readMetadata ();

        auto target = Exiv2::ImageFactory::open ((const Exiv2::byte *) *buffer, *length);
        target->readMetadata ();
        target->setMetadata (*source);

        /* The saved pixels are upright. Keeping the old tag would make every
         * program turn the image a second time. */
        Exiv2::ExifData &exif = target->exifData ();
        auto orientation = exif.findKey (Exiv2::ExifKey ("Exif.Image.Orientation"));
        if (orientation != exif.end ())
            *orientation = uint16_t (1);

        target->writeMetadata ();

        Exiv2::BasicIo &io = target->io ();
        gsize size = io.size ();
        io.seek (0, Exiv2::BasicIo::beg);
        Exiv2::byte *data = (Exiv2::byte *) g_malloc (size);
        if (size > 0 && (gsize) io.read (data, size) == size) {
            g_free (*buffer);
            *buffer = (char *) data;
            *length = size;
        } else
            g_free (data);
    } catch (const std::exception &e) {
        g_debug ("Exiv2: %s", e.what ());
    }
}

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

#ifndef __UNI_EXIV2__H_
#define __UNI_EXIV2__H_

#include <glib.h>

G_BEGIN_DECLS

typedef void (*UniMetadataFunc) (const char *label, const char *value, void *user_data);

/* Calls @callback for every known tag of the file */
void uni_read_exiv2_map      (const char *path, UniMetadataFunc callback, void *user_data);

/* The orientation tag of a block of EXIF data, or 1 */
int  uni_exiv2_get_orientation (const guint8 *data, gsize length);

/* Adds the metadata of the file at @path to the encoded image in @buffer, which
 * is replaced. It is left as it is if the format can't carry metadata. */
void uni_exiv2_copy_metadata (const char *path, char **buffer, gsize *length);

G_END_DECLS
#endif /* __UNI_EXIV2__H_ */

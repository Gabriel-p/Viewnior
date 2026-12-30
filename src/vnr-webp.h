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

#ifndef __VNR_WEBP_H__
#define __VNR_WEBP_H__

#include <gdk-pixbuf/gdk-pixbuf.h>

G_BEGIN_DECLS

gboolean vnr_webp_check (const char *path);

/* Sets either @pixbuf, already upright, or @anim */
gboolean vnr_webp_load  (const char *path, GdkPixbuf **pixbuf, GdkPixbufAnimation **anim,
                         GError **error);

/* Encodes @pixbuf the way the file at @path is: lossless, or with @quality, and
 * with the same colour profile */
gboolean vnr_webp_save  (GdkPixbuf *pixbuf, const char *path, int quality,
                         char **buffer, gsize *length, GError **error);

G_END_DECLS
#endif /* __VNR_WEBP_H__ */

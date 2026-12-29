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

#ifndef __VNR_FILE_H__
#define __VNR_FILE_H__

#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct {
    char *path;
    char *display_name;
    char *collate_key;
} VnrFile;

VnrFile   *vnr_file_new         (const char *path);
void       vnr_file_free        (VnrFile *file);
int        vnr_file_compare     (gconstpointer a, gconstpointer b);
GPtrArray *vnr_file_list_new    (void);

/* Lists the images among @paths; folders stand for the images inside them. */
void       vnr_file_list_async  (GStrv paths, gboolean include_hidden,
                                 GCancellable *cancellable,
                                 GAsyncReadyCallback callback, gpointer data);
GPtrArray *vnr_file_list_finish (GAsyncResult *result, GError **error);

G_END_DECLS
#endif /* __VNR_FILE_H__ */

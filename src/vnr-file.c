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
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <string.h>

#include "vnr-file.h"

static GHashTable *extensions;
static GHashTable *mime_types;

VnrFile *
vnr_file_new (const char *path)
{
    VnrFile *file = g_new (VnrFile, 1);

    file->path = g_strdup (path);
    file->display_name = g_filename_display_basename (path);
    file->collate_key = g_utf8_collate_key_for_filename (file->display_name, -1);
    return file;
}

void
vnr_file_free (VnrFile *file)
{
    g_free (file->path);
    g_free (file->display_name);
    g_free (file->collate_key);
    g_free (file);
}

int
vnr_file_compare (gconstpointer a, gconstpointer b)
{
    return strcmp ((*(VnrFile **) a)->collate_key, (*(VnrFile **) b)->collate_key);
}

GPtrArray *
vnr_file_list_new (void)
{
    return g_ptr_array_new_with_free_func ((GDestroyNotify) vnr_file_free);
}

static void
load_supported_types (void)
{
    static gsize loaded = 0;
    GSList *formats;

    if (!g_once_init_enter (&loaded))
        return;

    extensions = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    mime_types = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    g_hash_table_add (mime_types, g_strdup ("image/vnd.microsoft.icon"));

    g_hash_table_add (extensions, g_strdup ("webp"));
    g_hash_table_add (mime_types, g_strdup ("image/webp"));

    formats = gdk_pixbuf_get_formats ();
    for (GSList *it = formats; it; it = it->next)
    {
        char **list = gdk_pixbuf_format_get_extensions (it->data);

        for (int i = 0; list[i]; i++)
            g_hash_table_add (extensions, g_ascii_strdown (list[i], -1));
        g_strfreev (list);

        list = gdk_pixbuf_format_get_mime_types (it->data);
        for (int i = 0; list[i]; i++)
            g_hash_table_add (mime_types, g_strdup (list[i]));
        g_strfreev (list);
    }
    g_slist_free (formats);

    g_once_init_leave (&loaded, 1);
}

/* Goes by the file name when it is conclusive. Looking inside the files is what
 * makes listing a big folder slow, so that is kept for the unclear ones. */
static gboolean
is_supported_image (const char *path)
{
    const char *name = strrchr (path, G_DIR_SEPARATOR);
    const char *dot;
    char *type;
    gboolean uncertain, supported;

    name = name ? name + 1 : path;
    dot = strrchr (name, '.');

    if (dot && dot != name)
    {
        char *extension = g_ascii_strdown (dot + 1, -1);

        supported = g_hash_table_contains (extensions, extension);
        g_free (extension);
        if (supported)
            return TRUE;
    }

    type = g_content_type_guess (name, NULL, 0, &uncertain);
    if (uncertain)
    {
        GFile *file = g_file_new_for_path (path);
        GFileInfo *info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE,
                                             G_FILE_QUERY_INFO_NONE, NULL, NULL);

        g_free (type);
        type = info ? g_strdup (g_file_info_get_content_type (info)) : NULL;
        g_clear_object (&info);
        g_object_unref (file);
    }

    supported = type && g_hash_table_contains (mime_types, type);
    g_free (type);
    return supported;
}

static void
add_file (GPtrArray *list, const char *path, gboolean include_hidden)
{
    const char *name = strrchr (path, G_DIR_SEPARATOR);

    if (!include_hidden && name && name[1] == '.')
        return;
    if (is_supported_image (path))
        g_ptr_array_add (list, vnr_file_new (path));
}

static void
list_thread (GTask *task, gpointer source, gpointer paths, GCancellable *cancellable)
{
    gboolean include_hidden = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (task), "hidden"));
    GPtrArray *list = vnr_file_list_new ();

    load_supported_types ();

    for (char **path = paths; *path; path++)
    {
        GDir *dir = g_dir_open (*path, 0, NULL);
        const char *name;

        if (!dir)
        {
            add_file (list, *path, include_hidden);
            continue;
        }
        while ((name = g_dir_read_name (dir)) && !g_cancellable_is_cancelled (cancellable))
        {
            char *child = g_build_filename (*path, name, NULL);

            add_file (list, child, include_hidden);
            g_free (child);
        }
        g_dir_close (dir);
    }

    g_ptr_array_sort (list, vnr_file_compare);
    g_task_return_pointer (task, list, (GDestroyNotify) g_ptr_array_unref);
}

void
vnr_file_list_async (GStrv paths, gboolean include_hidden, GCancellable *cancellable,
                     GAsyncReadyCallback callback, gpointer data)
{
    GTask *task = g_task_new (NULL, cancellable, callback, data);

    g_object_set_data (G_OBJECT (task), "hidden", GINT_TO_POINTER (include_hidden));
    g_task_set_task_data (task, g_strdupv (paths), (GDestroyNotify) g_strfreev);
    g_task_run_in_thread (task, list_thread);
    g_object_unref (task);
}

GPtrArray *
vnr_file_list_finish (GAsyncResult *result, GError **error)
{
    return g_task_propagate_pointer (G_TASK (result), error);
}

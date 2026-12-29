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

#ifndef __VNR_WINDOW_H__
#define __VNR_WINDOW_H__

#include <gtk/gtk.h>
#include "vnr-image.h"

G_BEGIN_DECLS

#define VNR_TYPE_WINDOW (vnr_window_get_type ())
G_DECLARE_FINAL_TYPE (VnrWindow, vnr_window, VNR, WINDOW, GtkApplicationWindow)

GtkWidget *vnr_window_new (GtkApplication *app);

/* Opens files and folders and shows the window. @preloaded is an image that is
 * already being decoded, or NULL. */
void vnr_window_start (VnrWindow *window, GStrv paths, VnrImage *preloaded,
                       gboolean fullscreen, gboolean slideshow);

void vnr_window_apply_preferences_to_all (void);

/* Helper for the dialogs */
void vnr_close_on_escape (GtkWidget *window);

G_END_DECLS
#endif /* __VNR_WINDOW_H__ */

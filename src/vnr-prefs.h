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

#ifndef __VNR_PREFS_H__
#define __VNR_PREFS_H__

#include <gtk/gtk.h>

G_BEGIN_DECLS

/* The values are stored in the configuration file */
typedef enum {
    VNR_PREFS_ZOOM_SMART,
    VNR_PREFS_ZOOM_NORMAL,
    VNR_PREFS_ZOOM_FIT,
    VNR_PREFS_ZOOM_LAST_USED,
} VnrPrefsZoom;

typedef enum {
    VNR_PREFS_WHEEL_NAVIGATE,
    VNR_PREFS_WHEEL_ZOOM,
    VNR_PREFS_WHEEL_SCROLL,
} VnrPrefsWheel;

typedef enum {
    VNR_PREFS_CLICK_ZOOM,
    VNR_PREFS_CLICK_FULLSCREEN,
    VNR_PREFS_CLICK_NEXT,
} VnrPrefsClick;

typedef enum {
    VNR_PREFS_MODIFY_ASK,
    VNR_PREFS_MODIFY_SAVE,
    VNR_PREFS_MODIFY_IGNORE,
} VnrPrefsModify;

typedef struct {
    int zoom;
    int behavior_wheel;
    int zoom_step;              /* of the mouse wheel, in percent */
    int behavior_click;
    int behavior_modify;
    gboolean fit_on_fullscreen;
    gboolean show_hidden;
    gboolean smooth_images;
    gboolean smooth_zoom;
    gboolean confirm_delete;
    gboolean reload_on_save;
    gboolean show_menu_bar;
    gboolean show_toolbar;
    gboolean show_scrollbar;
    gboolean show_statusbar;
    gboolean start_maximized;
    gboolean auto_resize;
    gboolean dark_background;
    int slideshow_timeout;
    int jpeg_quality;
    int png_compression;
    const char *language;       /* code, or "" for the one of the system */
} VnrPrefs;

/* The preferences of the application, read from the disk on first use */
VnrPrefs *vnr_prefs_get                   (void);
void      vnr_prefs_save                  (void);
void      vnr_prefs_set_slideshow_timeout (int value);
void      vnr_prefs_show_dialog           (GtkWindow *parent);

G_END_DECLS
#endif /* __VNR_PREFS_H__ */

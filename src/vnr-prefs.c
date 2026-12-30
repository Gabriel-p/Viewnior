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

#include "vnr-prefs.h"
#include "vnr-window.h"

#define GROUP "prefs"

/* Every preference, once. Booleans have a maximum of 1. @widget is the object
 * in the preferences dialog that edits it, if there is one. */
static const struct {
    const char *key;
    const char *widget;
    gsize offset;
    int fallback;
    int min;
    int max;
    gboolean is_boolean;
} settings[] = {
#define NUMBER(key, widget, field, fallback, min, max) \
    { key, widget, G_STRUCT_OFFSET (VnrPrefs, field), fallback, min, max, FALSE }
#define BOOLEAN(key, widget, field, fallback) \
    { key, widget, G_STRUCT_OFFSET (VnrPrefs, field), fallback, 0, 1, TRUE }

    NUMBER  ("zoom-mode",         "zoom_mode",         zoom, VNR_PREFS_ZOOM_SMART, 0, VNR_PREFS_ZOOM_LAST_USED),
    BOOLEAN ("fit-on-fullscreen", "fit_on_fullscreen", fit_on_fullscreen, TRUE),
    BOOLEAN ("show-hidden",       "show_hidden",       show_hidden, FALSE),
    BOOLEAN ("dark-background",   "dark_background",   dark_background, FALSE),
    BOOLEAN ("smooth-images",     "smooth_images",     smooth_images, TRUE),
    BOOLEAN ("confirm-delete",    "confirm_delete",    confirm_delete, TRUE),
    BOOLEAN ("reload-on-save",    "reload",            reload_on_save, FALSE),
    BOOLEAN ("show-menu-bar",     NULL,                show_menu_bar, FALSE),
    BOOLEAN ("show-toolbar",      NULL,                show_toolbar, TRUE),
    BOOLEAN ("show-scrollbar",    NULL,                show_scrollbar, TRUE),
    BOOLEAN ("show-statusbar",    NULL,                show_statusbar, FALSE),
    BOOLEAN ("start-maximized",   NULL,                start_maximized, FALSE),
    NUMBER  ("slideshow-timeout", "slideshow_timeout", slideshow_timeout, 5, 1, 30),
    BOOLEAN ("auto-resize",       NULL,                auto_resize, FALSE),
    NUMBER  ("behavior-wheel",    "action_wheel",      behavior_wheel, VNR_PREFS_WHEEL_ZOOM, 0, VNR_PREFS_WHEEL_SCROLL),
    NUMBER  ("zoom-step",         "zoom_step",         zoom_step, 10, 1, 50),
    BOOLEAN ("smooth-zoom",       "smooth_zoom",       smooth_zoom, TRUE),
    NUMBER  ("behavior-click",    "action_click",      behavior_click, VNR_PREFS_CLICK_ZOOM, 0, VNR_PREFS_CLICK_NEXT),
    NUMBER  ("behavior-modify",   "action_modify",     behavior_modify, VNR_PREFS_MODIFY_ASK, 0, VNR_PREFS_MODIFY_IGNORE),
    NUMBER  ("jpeg-quality",      "jpeg_scale",        jpeg_quality, 90, 0, 100),
    NUMBER  ("png-compression",   "png_scale",         png_compression, 9, 0, 9),
};

static VnrPrefs *prefs;
static GtkWidget *dialog;
static GtkSpinButton *timeout_spin;

static int *
field (guint i)
{
    return G_STRUCT_MEMBER_P (prefs, settings[i].offset);
}

static char *
get_file_name (void)
{
    return g_build_filename (g_get_user_config_dir (), PACKAGE, "viewnior.conf", NULL);
}

VnrPrefs *
vnr_prefs_get (void)
{
    GKeyFile *conf;
    char *path;

    if (prefs)
        return prefs;

    prefs = g_new0 (VnrPrefs, 1);
    conf = g_key_file_new ();
    path = get_file_name ();
    g_key_file_load_from_file (conf, path, G_KEY_FILE_NONE, NULL);

    for (guint i = 0; i < G_N_ELEMENTS (settings); i++)
    {
        GError *error = NULL;
        int value = settings[i].is_boolean
                    ? g_key_file_get_boolean (conf, GROUP, settings[i].key, &error)
                    : g_key_file_get_integer (conf, GROUP, settings[i].key, &error);

        if (error || value < settings[i].min || value > settings[i].max)
            value = settings[i].fallback;
        g_clear_error (&error);
        *field (i) = value;
    }

    g_free (path);
    g_key_file_free (conf);
    return prefs;
}

void
vnr_prefs_save (void)
{
    GKeyFile *conf = g_key_file_new ();
    char *path = get_file_name ();
    char *dir = g_path_get_dirname (path);
    GError *error = NULL;

    for (guint i = 0; i < G_N_ELEMENTS (settings); i++)
    {
        if (settings[i].is_boolean)
            g_key_file_set_boolean (conf, GROUP, settings[i].key, *field (i));
        else
            g_key_file_set_integer (conf, GROUP, settings[i].key, *field (i));
    }

    g_mkdir_with_parents (dir, 0700);
    if (!g_key_file_save_to_file (conf, path, &error))
    {
        g_warning ("Saving the preferences failed: %s", error->message);
        g_error_free (error);
    }

    g_free (dir);
    g_free (path);
    g_key_file_free (conf);
}

void
vnr_prefs_set_slideshow_timeout (int value)
{
    if (prefs->slideshow_timeout == value)
        return;

    prefs->slideshow_timeout = value;
    vnr_prefs_save ();
    if (dialog)
        gtk_spin_button_set_value (timeout_spin, value);
    vnr_window_apply_preferences_to_all ();
}

/*************************************************************/
/***** Dialog ************************************************/
/*************************************************************/

static void
setting_changed (GObject *widget, guint i)
{
    int value;

    if (GTK_IS_CHECK_BUTTON (widget))
        value = gtk_check_button_get_active (GTK_CHECK_BUTTON (widget));
    else if (GTK_IS_DROP_DOWN (widget))
        value = gtk_drop_down_get_selected (GTK_DROP_DOWN (widget));
    else if (GTK_IS_SPIN_BUTTON (widget))
        value = gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (widget));
    else
        value = gtk_range_get_value (GTK_RANGE (widget));

    if (*field (i) == value)
        return;
    *field (i) = value;
    vnr_prefs_save ();
    vnr_window_apply_preferences_to_all ();
}

static void
value_changed_cb (GObject *widget, gpointer index)
{
    setting_changed (widget, GPOINTER_TO_UINT (index));
}

static void
notify_cb (GObject *widget, GParamSpec *pspec, gpointer index)
{
    setting_changed (widget, GPOINTER_TO_UINT (index));
}

static void
build_dialog (void)
{
    GtkBuilder *builder = gtk_builder_new_from_resource (RESOURCE_PATH "/preferences.ui");

    for (guint i = 0; i < G_N_ELEMENTS (settings); i++)
    {
        GObject *widget;
        gpointer index = GUINT_TO_POINTER (i);
        int value = *field (i);

        if (!settings[i].widget)
            continue;
        widget = gtk_builder_get_object (builder, settings[i].widget);

        if (GTK_IS_CHECK_BUTTON (widget))
        {
            gtk_check_button_set_active (GTK_CHECK_BUTTON (widget), value);
            g_signal_connect (widget, "notify::active", G_CALLBACK (notify_cb), index);
        }
        else if (GTK_IS_DROP_DOWN (widget))
        {
            gtk_drop_down_set_selected (GTK_DROP_DOWN (widget), value);
            g_signal_connect (widget, "notify::selected", G_CALLBACK (notify_cb), index);
        }
        else if (GTK_IS_SPIN_BUTTON (widget))
        {
            gtk_spin_button_set_value (GTK_SPIN_BUTTON (widget), value);
            g_signal_connect (widget, "value-changed", G_CALLBACK (value_changed_cb), index);
        }
        else
        {
            gtk_range_set_value (GTK_RANGE (widget), value);
            g_signal_connect (widget, "value-changed", G_CALLBACK (value_changed_cb), index);
        }
    }

    timeout_spin = GTK_SPIN_BUTTON (gtk_builder_get_object (builder, "slideshow_timeout"));
    dialog = GTK_WIDGET (gtk_builder_get_object (builder, "window"));
    g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
    vnr_close_on_escape (dialog);
    g_object_unref (builder);
}

void
vnr_prefs_show_dialog (GtkWindow *parent)
{
    if (!dialog)
        build_dialog ();
    gtk_window_set_transient_for (GTK_WINDOW (dialog), parent);
    gtk_window_present (GTK_WINDOW (dialog));
}

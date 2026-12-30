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
#include <math.h>

#include "vnr-window.h"
#include "vnr-crop.h"
#include "vnr-file.h"
#include "vnr-message-area.h"
#include "vnr-prefs.h"
#include "vnr-properties-dialog.h"
#include "uni-image-view.h"
#include "uni-nav.h"

/* Time without mouse movement that hides the toolbar in fullscreen mode */
#define FULLSCREEN_TIMEOUT 1000
/* How long to hold back a new window, so that it can open with the image in it
 * and at the right size, instead of empty */
#define PRESENT_TIMEOUT 1000
/* Loads that take longer than this show a busy cursor */
#define BUSY_TIMEOUT 200
/* The neighbours of images that take up more memory than this aren't preloaded */
#define PRELOAD_MAX_BYTES (200 * 1024 * 1024)
/* Touchpad scroll distance that counts as one step of a mouse wheel */
#define PIXELS_PER_WHEEL_STEP 40.0

typedef enum {
    MODE_NORMAL,
    MODE_FULLSCREEN,
    MODE_SLIDESHOW,             /* always fullscreen, too */
} VnrWindowMode;

struct _VnrWindow {
    GtkApplicationWindow parent;

    GtkWidget *layout;
    GtkWidget *menu_bar;        /* created when first shown */
    GtkWidget *toolbar;
    GtkWidget *menu_button;
    GtkWidget *message_area;
    GtkWidget *overlay;
    GtkWidget *scrolled;
    GtkWidget *view;
    GtkWidget *nav_button;
    GtkWidget *statusbar;
    GtkWidget *context_menu;    /* created when first shown */
    GtkWidget *properties;      /* created when first shown */

    GtkWidget *fs_controls;     /* created when first shown */
    GtkWidget *fs_filename;
    GtkWidget *fs_seconds;
    GtkWidget *fs_toggle;
    GtkWidget *fs_timeout;

    /* @index is the image the user asked for. Usually that is @image, but while
     * it is being decoded, it is @pending and @image is still the previous one. */
    GPtrArray *files;
    guint index;
    VnrImage *image;
    VnrImage *pending;
    GPtrArray *cache;           /* decoded or loading images next to this one */
    GCancellable *listing;

    char *format;               /* to save @image in, NULL if impossible */
    gboolean saving;
    gboolean presented;
    gboolean sized;             /* to fit the first image */
    gboolean start_slideshow;

    VnrWindowMode mode;
    gboolean toolbar_floating;
    double pointer_x;
    double pointer_y;
    double mouse_x;             /* in the view */
    double mouse_y;
    double wheel_steps;
    double pinch_zoom;

    guint present_source;
    guint busy_source;
    guint slideshow_source;
    guint autohide_source;
    guint update_source;
    guint next_source;
    guint preload_source;
};

G_DEFINE_FINAL_TYPE (VnrWindow, vnr_window, GTK_TYPE_APPLICATION_WINDOW)

static void show_file            (VnrWindow *window);
static void save_image           (VnrWindow *window);
static void set_mode             (VnrWindow *window, VnrWindowMode mode);
static void update_open_with     (VnrWindow *window);

/*************************************************************/
/***** Helpers ***********************************************/
/*************************************************************/

static UniImageView *
get_view (VnrWindow *window)
{
    return UNI_IMAGE_VIEW (window->view);
}

static VnrMessageArea *
get_message_area (VnrWindow *window)
{
    return VNR_MESSAGE_AREA (window->message_area);
}

static VnrFile *
get_file (VnrWindow *window)
{
    return window->files->len ? g_ptr_array_index (window->files, window->index) : NULL;
}

/* The image to work on, or NULL if there is none or a different one is coming */
static VnrImage *
get_current_image (VnrWindow *window)
{
    if (window->pending || window->saving || !window->image || window->image->error)
        return NULL;
    return window->image;
}

static void
set_action_enabled (VnrWindow *window, const char *name, gboolean enabled)
{
    GAction *action = g_action_map_lookup_action (G_ACTION_MAP (window), name);

    g_simple_action_set_enabled (G_SIMPLE_ACTION (action), enabled);
}

static void
set_action_state (VnrWindow *window, const char *name, gboolean state)
{
    GAction *action = g_action_map_lookup_action (G_ACTION_MAP (window), name);

    g_simple_action_set_state (G_SIMPLE_ACTION (action), g_variant_new_boolean (state));
}

static void
get_monitor_size (VnrWindow *window, int *width, int *height)
{
    GdkDisplay *display = gtk_widget_get_display (GTK_WIDGET (window));
    GdkSurface *surface = gtk_native_get_surface (GTK_NATIVE (window));
    GdkMonitor *monitor = surface ? gdk_display_get_monitor_at_surface (display, surface) : NULL;
    GdkRectangle area = { 0, 0, 1024, 768 };

    if (monitor)
        g_object_ref (monitor);
    else
        monitor = g_list_model_get_item (gdk_display_get_monitors (display), 0);
    if (monitor)
        gdk_monitor_get_geometry (monitor, &area);
    g_clear_object (&monitor);

    *width = area.width * 0.9 - 100;
    *height = area.height * 0.9 - 100;
}

static gboolean
escape_cb (GtkWidget *widget, GVariant *args, gpointer data)
{
    gtk_window_close (GTK_WINDOW (widget));
    return TRUE;
}

void
vnr_close_on_escape (GtkWidget *window)
{
    GtkEventController *controller = gtk_shortcut_controller_new ();

    gtk_shortcut_controller_add_shortcut (
        GTK_SHORTCUT_CONTROLLER (controller),
        gtk_shortcut_new (gtk_keyval_trigger_new (GDK_KEY_Escape, 0),
                          gtk_callback_action_new (escape_cb, NULL, NULL)));
    gtk_widget_add_controller (window, controller);
}

/*************************************************************/
/***** Keeping the interface up to date **********************/
/*************************************************************/

static void
update_actions (VnrWindow *window)
{
    static const char * const image_actions[] = {
        "delete", "properties", "reload", "zoom-in", "zoom-out", "zoom-normal", "zoom-fit",
    };
    static const char * const static_image_actions[] = {
        "rotate-cw", "rotate-ccw", "flip-vertical", "flip-horizontal", "crop",
    };
    static const char * const collection_actions[] = {
        "previous", "next", "first", "last", "slideshow",
    };
    gboolean has_image = window->image && !window->image->error;
    gboolean is_static = has_image && window->image->pixbuf;
    gboolean has_collection = window->files->len > 1;

    for (guint i = 0; i < G_N_ELEMENTS (image_actions); i++)
        set_action_enabled (window, image_actions[i], has_image);
    for (guint i = 0; i < G_N_ELEMENTS (static_image_actions); i++)
        set_action_enabled (window, static_image_actions[i], is_static && !window->saving);
    for (guint i = 0; i < G_N_ELEMENTS (collection_actions); i++)
        set_action_enabled (window, collection_actions[i], has_collection);
    set_action_enabled (window, "fullscreen", has_image || window->mode != MODE_NORMAL);
    set_action_enabled (window, "save", has_image && !window->saving && window->format
                                        && vnr_image_is_modified (window->image));
}

/* The number of the image on the screen. The index is already ahead of it while
 * the next image is loading. */
static guint
get_position (VnrWindow *window)
{
    for (guint i = window->index; i < window->files->len + window->index; i++)
    {
        VnrFile *file = g_ptr_array_index (window->files, i % window->files->len);

        if (g_str_equal (file->path, window->image->path))
            return i % window->files->len + 1;
    }
    return window->index + 1;
}

/* The title, the status bar and the navigator button. Runs shortly after a
 * change, because changes often happen during size allocation. */
static gboolean
update_view_info (gpointer data)
{
    VnrWindow *window = data;
    GdkTexture *texture = uni_image_view_get_texture (get_view (window));

    window->update_source = 0;

    if (window->image && texture)
    {
        guint number = get_position (window);
        char *name = g_filename_display_basename (window->image->path);
        char *text = g_strdup_printf ("%s%s - %i/%i - %ix%i - %i%%",
                                      vnr_image_is_modified (window->image) ? "*" : "",
                                      name, number, window->files->len,
                                      gdk_texture_get_width (texture),
                                      gdk_texture_get_height (texture),
                                      (int) (uni_image_view_get_zoom (get_view (window)) * 100));

        gtk_window_set_title (GTK_WINDOW (window), text);
        gtk_label_set_text (GTK_LABEL (window->statusbar), text);
        if (window->fs_filename)
        {
            char *position = g_strdup_printf ("%s - %i/%i", name, number,
                                              window->files->len);

            gtk_label_set_text (GTK_LABEL (window->fs_filename), position);
            g_free (position);
        }
        g_free (text);
        g_free (name);
    }
    else
    {
        gtk_window_set_title (GTK_WINDOW (window), "Viewnior");
        gtk_label_set_text (GTK_LABEL (window->statusbar), NULL);
        if (window->fs_filename)
            gtk_label_set_text (GTK_LABEL (window->fs_filename), NULL);
    }

    gtk_widget_set_visible (window->nav_button,
                            texture && vnr_prefs_get ()->show_scrollbar
                            && !uni_image_view_fits (get_view (window)));
    return G_SOURCE_REMOVE;
}

static void
queue_update (VnrWindow *window)
{
    if (!window->update_source)
        window->update_source = g_idle_add_full (GDK_PRIORITY_REDRAW - 5, update_view_info,
                                                 window, NULL);
}

static gboolean
is_cursor_hidden (VnrWindow *window)
{
    return window->mode != MODE_NORMAL && !window->autohide_source
           && !gtk_widget_get_visible (window->toolbar);
}

static gboolean
show_busy_cursor (gpointer data)
{
    VnrWindow *window = data;

    window->busy_source = 0;
    if (!is_cursor_hidden (window))
        gtk_widget_set_cursor_from_name (GTK_WIDGET (window), "progress");
    return G_SOURCE_REMOVE;
}

static void
set_busy (VnrWindow *window, gboolean busy)
{
    g_clear_handle_id (&window->busy_source, g_source_remove);
    if (busy)
        window->busy_source = g_timeout_add (BUSY_TIMEOUT, show_busy_cursor, window);
    else
        gtk_widget_set_cursor (GTK_WIDGET (window), NULL);
}

static void
update_background (VnrWindow *window)
{
    const GdkRGBA black = { 0, 0, 0, 1 }, dark = { 0.133, 0.133, 0.133, 1 };

    if (window->mode != MODE_NORMAL)
        uni_image_view_set_background (get_view (window), &black);
    else
        uni_image_view_set_background (get_view (window),
                                       vnr_prefs_get ()->dark_background ? &dark : NULL);
}

static void
update_properties (VnrWindow *window)
{
    if (window->properties && gtk_widget_get_visible (window->properties))
        vnr_properties_dialog_update (VNR_PROPERTIES_DIALOG (window->properties),
                                      window->image);
}

/* Shows and hides the bars, depending on the mode and the preferences */
static void
update_bars (VnrWindow *window)
{
    VnrPrefs *prefs = vnr_prefs_get ();
    gboolean normal = window->mode == MODE_NORMAL;
    gboolean menu_bar = normal && prefs->show_menu_bar;

    if (menu_bar && !window->menu_bar)
    {
        GtkBuilder *builder = gtk_builder_new_from_resource (RESOURCE_PATH "/menus.ui");
        GObject *model = gtk_builder_get_object (builder, "menu-bar");

        window->menu_bar = gtk_popover_menu_bar_new_from_model (G_MENU_MODEL (model));
        g_object_set_data (G_OBJECT (window->menu_bar), "open-with",
                           gtk_builder_get_object (builder, "open-with-1"));
        gtk_box_prepend (GTK_BOX (window->layout), window->menu_bar);
        g_object_unref (builder);
        update_open_with (window);
    }
    if (window->menu_bar)
        gtk_widget_set_visible (window->menu_bar, menu_bar);
    gtk_widget_set_visible (window->menu_button, !menu_bar);

    /* The fullscreen toolbar floats, so that the image doesn't move */
    if (window->toolbar_floating == normal)
    {
        g_object_ref (window->toolbar);
        if (normal)
        {
            gtk_overlay_remove_overlay (GTK_OVERLAY (window->overlay), window->toolbar);
            gtk_box_insert_child_after (GTK_BOX (window->layout), window->toolbar,
                                        window->menu_bar);
            gtk_widget_remove_css_class (window->toolbar, "floating");
        }
        else
        {
            gtk_box_remove (GTK_BOX (window->layout), window->toolbar);
            gtk_overlay_add_overlay (GTK_OVERLAY (window->overlay), window->toolbar);
            gtk_widget_add_css_class (window->toolbar, "floating");
        }
        g_object_unref (window->toolbar);
        window->toolbar_floating = !normal;
    }
    gtk_widget_set_visible (window->toolbar, normal && prefs->show_toolbar);
    gtk_widget_set_visible (window->statusbar, normal && prefs->show_statusbar);
    if (window->fs_controls)
        gtk_widget_set_visible (window->fs_controls, !normal);

    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (window->scrolled),
        prefs->show_scrollbar ? GTK_POLICY_AUTOMATIC : GTK_POLICY_EXTERNAL,
        prefs->show_scrollbar ? GTK_POLICY_AUTOMATIC : GTK_POLICY_EXTERNAL);
    queue_update (window);
}

static void
apply_preferences (VnrWindow *window)
{
    VnrPrefs *prefs = vnr_prefs_get ();

    set_action_state (window, "menu-bar", prefs->show_menu_bar);
    set_action_state (window, "toolbar", prefs->show_toolbar);
    set_action_state (window, "scrollbar", prefs->show_scrollbar);
    set_action_state (window, "statusbar", prefs->show_statusbar);
    set_action_state (window, "auto-resize", prefs->auto_resize);

    uni_image_view_set_smooth (get_view (window), prefs->smooth_images);
    update_background (window);
    if (window->fs_timeout)
        gtk_spin_button_set_value (GTK_SPIN_BUTTON (window->fs_timeout),
                                   prefs->slideshow_timeout);
}

void
vnr_window_apply_preferences_to_all (void)
{
    GtkApplication *app = GTK_APPLICATION (g_application_get_default ());

    for (GList *it = gtk_application_get_windows (app); it; it = it->next)
        if (VNR_IS_WINDOW (it->data))
            apply_preferences (it->data);
}

/*************************************************************/
/***** Loading and showing images ****************************/
/*************************************************************/

static VnrImage *
find_cached (VnrWindow *window, const char *path)
{
    for (guint i = 0; i < window->cache->len; i++)
    {
        VnrImage *image = g_ptr_array_index (window->cache, i);

        if (g_str_equal (image->path, path) && vnr_image_is_fresh (image))
            return image;
    }
    return NULL;
}

/* Decodes the next and the previous image, so that going there is instant, and
 * forgets all others */
static gboolean
preload_neighbours (gpointer data)
{
    VnrWindow *window = data;
    GPtrArray *cache;
    guint n = window->files->len;
    guint neighbours[2];

    window->preload_source = 0;
    if (window->pending)
        return G_SOURCE_REMOVE;

    cache = g_ptr_array_new_with_free_func (g_object_unref);
    if (n > 1 && !(window->image && window->image->pixbuf
                   && gdk_pixbuf_get_byte_length (window->image->pixbuf) > PRELOAD_MAX_BYTES))
    {
        neighbours[0] = (window->index + 1) % n;
        neighbours[1] = (window->index + n - 1) % n;

        for (guint i = 0; i < (n > 2 ? 2 : 1); i++)
        {
            VnrFile *file = g_ptr_array_index (window->files, neighbours[i]);
            VnrImage *image = find_cached (window, file->path);

            g_ptr_array_add (cache, image ? g_object_ref (image)
                                          : vnr_image_load (file->path));
        }
    }
    g_ptr_array_unref (window->cache);
    window->cache = cache;

    if (window->menu_bar && gtk_widget_get_visible (window->menu_bar))
        update_open_with (window);
    return G_SOURCE_REMOVE;
}

static void
queue_preload (VnrWindow *window)
{
    if (!window->preload_source)
        window->preload_source = g_idle_add_full (G_PRIORITY_LOW, preload_neighbours,
                                                  window, NULL);
}

static void
present (VnrWindow *window)
{
    g_clear_handle_id (&window->present_source, g_source_remove);
    if (window->presented)
        return;

    window->presented = TRUE;
    gtk_window_present (GTK_WINDOW (window));
    gtk_widget_grab_focus (window->view);
}

static gboolean
present_timeout_cb (gpointer data)
{
    VnrWindow *window = data;

    window->present_source = 0;
    present (window);
    return G_SOURCE_REMOVE;
}

/* Makes the window as big as the image, if that fits on the screen */
static void
resize_to_image (VnrWindow *window)
{
    int width, height;

    /* Before the window is shown, this sets the size to go back to. */
    if (window->presented && (window->mode != MODE_NORMAL
                              || gtk_window_is_maximized (GTK_WINDOW (window))))
        return;

    get_monitor_size (window, &width, &height);
    uni_image_view_request_size (get_view (window), width, height);
    gtk_window_set_default_size (GTK_WINDOW (window), -1, -1);
    window->sized = TRUE;
}

static gboolean
slideshow_timeout_cb (gpointer data)
{
    VnrWindow *window = data;

    window->slideshow_source = 0;
    g_action_group_activate_action (G_ACTION_GROUP (window), "next", NULL);
    return G_SOURCE_REMOVE;
}

/* The time starts when an image is on the screen, however long it took to load. */
static void
restart_slideshow_timeout (VnrWindow *window)
{
    g_clear_handle_id (&window->slideshow_source, g_source_remove);
    if (window->mode == MODE_SLIDESHOW)
        window->slideshow_source = g_timeout_add_seconds (vnr_prefs_get ()->slideshow_timeout,
                                                          slideshow_timeout_cb, window);
}

static void
set_image (VnrWindow *window, VnrImage *image)
{
    /* Going back to the last image is common */
    if (window->image && window->image != image && vnr_image_is_fresh (window->image))
        g_ptr_array_add (window->cache, g_object_ref (window->image));

    g_set_object (&window->image, image);
    g_clear_pointer (&window->format, g_free);
}

static void
show_no_images_error (VnrWindow *window)
{
    vnr_message_area_show_error (get_message_area (window),
                                 _("The given locations contain no images."));
}

static void
show_image (VnrWindow *window, VnrImage *image)
{
    VnrPrefs *prefs = vnr_prefs_get ();
    UniImageView *view = get_view (window);

    set_image (window, image);

    if (image->error)
    {
        uni_image_view_set_texture (view, NULL);
        vnr_message_area_show_error (get_message_area (window), image->error->message);
    }
    else
    {
        vnr_message_area_hide (get_message_area (window));

        if (window->mode != MODE_NORMAL && prefs->fit_on_fullscreen)
            uni_image_view_set_fitting (view, UNI_FITTING_FULL);
        else if (prefs->zoom == VNR_PREFS_ZOOM_SMART)
            uni_image_view_set_fitting (view, UNI_FITTING_NORMAL);
        else if (prefs->zoom == VNR_PREFS_ZOOM_FIT)
            uni_image_view_set_fitting (view, UNI_FITTING_FULL);

        if (image->anim)
            uni_image_view_set_animation (view, image->anim);
        else
            uni_image_view_set_texture (view, vnr_image_get_texture (image));

        if (prefs->zoom == VNR_PREFS_ZOOM_NORMAL
            && !(window->mode != MODE_NORMAL && prefs->fit_on_fullscreen))
            uni_image_view_set_zoom (view, 1.0);

        if (!window->sized || prefs->auto_resize)
            resize_to_image (window);
    }

    update_actions (window);
    update_properties (window);
    queue_update (window);
    queue_preload (window);
    restart_slideshow_timeout (window);
    present (window);
}

static gboolean
show_file_cb (gpointer data)
{
    VnrWindow *window = data;

    window->next_source = 0;
    show_file (window);
    return G_SOURCE_REMOVE;
}

static void
image_loaded_cb (VnrImage *image, VnrWindow *window)
{
    VnrFile *file = get_file (window);

    if (window->pending != image)
        return;

    g_signal_handlers_disconnect_by_func (image, image_loaded_cb, window);
    window->pending = NULL;
    set_busy (window, FALSE);
    show_image (window, image);

    /* The user has moved on in the meantime. The image is drawn first anyway, so
     * that holding down a key flips through the images. */
    if (file && !g_str_equal (file->path, image->path) && !window->next_source)
        window->next_source = g_idle_add (show_file_cb, window);
    g_object_unref (image);
}

/* Takes ownership of @image */
static void
wait_for_image (VnrWindow *window, VnrImage *image)
{
    window->pending = image;
    g_signal_connect_object (image, "loaded", G_CALLBACK (image_loaded_cb), window, 0);
    set_busy (window, TRUE);
}

/* Shows the file at the current index */
static void
show_file (VnrWindow *window)
{
    VnrFile *file = get_file (window);
    VnrImage *image;

    /* One at a time. image_loaded_cb() continues with the latest index. */
    if (!file || window->pending)
        return;

    image = find_cached (window, file->path);
    if (!image)
        wait_for_image (window, vnr_image_load (file->path));
    else if (!image->ready)
        wait_for_image (window, g_object_ref (image));
    else
    {
        g_object_ref (image);
        show_image (window, image);
        g_object_unref (image);
    }
}

static void
cancel_loading (VnrWindow *window)
{
    if (window->pending)
        g_signal_handlers_disconnect_by_func (window->pending, image_loaded_cb, window);
    g_clear_object (&window->pending);
    g_clear_handle_id (&window->next_source, g_source_remove);
    set_busy (window, FALSE);
}

static void
close_image (VnrWindow *window)
{
    cancel_loading (window);
    set_image (window, NULL);
    uni_image_view_set_texture (get_view (window), NULL);
    vnr_message_area_hide (get_message_area (window));
    update_actions (window);
    update_properties (window);
    queue_update (window);
}

static void
reload_image (VnrWindow *window)
{
    if (!window->image || window->pending)
        return;
    g_ptr_array_set_size (window->cache, 0);
    wait_for_image (window, vnr_image_load (window->image->path));
}

static void
listed_cb (GObject *source, GAsyncResult *result, gpointer data)
{
    VnrWindow *window = data;
    GPtrArray *files = vnr_file_list_finish (result, NULL);
    VnrFile *current;
    guint index;

    if (!files)                 /* cancelled, the window may be gone */
        return;
    g_clear_object (&window->listing);

    current = get_file (window);
    if (current)
    {
        for (index = 0; index < files->len; index++)
            if (g_str_equal (((VnrFile *) g_ptr_array_index (files, index))->path,
                             current->path))
                break;

        /* A file with an unknown type that was opened explicitly */
        if (index == files->len)
        {
            VnrFile *file = vnr_file_new (current->path);

            for (index = 0; index < files->len; index++)
                if (vnr_file_compare (&g_ptr_array_index (files, index), &file) > 0)
                    break;
            g_ptr_array_insert (files, index, file);
        }
    }
    else
        index = 0;

    g_ptr_array_unref (window->files);
    window->files = files;
    window->index = index;

    if (files->len == 0)
    {
        close_image (window);
        show_no_images_error (window);
        present (window);
        return;
    }

    if (!current)
        show_file (window);
    update_actions (window);
    queue_update (window);
    queue_preload (window);

    if (window->start_slideshow)
    {
        window->start_slideshow = FALSE;
        if (files->len > 1)
            set_mode (window, MODE_SLIDESHOW);
    }
}

static void
open_paths (VnrWindow *window, GStrv paths)
{
    gboolean single = !paths[1] && !g_file_test (paths[0], G_FILE_TEST_IS_DIR);

    if (window->listing)
        g_cancellable_cancel (window->listing);
    g_clear_object (&window->listing);

    cancel_loading (window);
    g_ptr_array_set_size (window->files, 0);
    window->index = 0;

    /* A single file is shown at once. The others in its folder are looked up
     * at the same time. */
    window->listing = g_cancellable_new ();
    if (single)
    {
        char *folder = g_path_get_dirname (paths[0]);

        g_ptr_array_add (window->files, vnr_file_new (paths[0]));
        show_file (window);
        vnr_file_list_async ((char *[]) { folder, NULL }, vnr_prefs_get ()->show_hidden,
                             window->listing, listed_cb, window);
        g_free (folder);
    }
    else
        vnr_file_list_async (paths, vnr_prefs_get ()->show_hidden,
                             window->listing, listed_cb, window);
}

static void
open_files (VnrWindow *window, GSList *files)
{
    GStrvBuilder *builder = g_strv_builder_new ();
    GStrv paths;

    for (GSList *it = files; it; it = it->next)
    {
        char *path = g_file_get_path (it->data);

        if (path)
            g_strv_builder_add (builder, path);
        g_free (path);
    }
    paths = g_strv_builder_end (builder);
    g_strv_builder_unref (builder);

    if (paths[0])
        open_paths (window, paths);
    else
        show_no_images_error (window);
    g_strfreev (paths);
}

static void
go_to (VnrWindow *window, guint index)
{
    if (window->files->len < 2)
        return;
    window->index = index;
    show_file (window);
}

static void
go_next (VnrWindow *window)
{
    if (window->files->len)
        go_to (window, (window->index + 1) % window->files->len);
}

static void
go_previous (VnrWindow *window)
{
    if (window->files->len)
        go_to (window, (window->index + window->files->len - 1) % window->files->len);
}

/*************************************************************/
/***** Fullscreen and slideshow ******************************/
/*************************************************************/

static gboolean
autohide_cb (gpointer data)
{
    VnrWindow *window = data;

    /* Not while its menu is open */
    if (gtk_menu_button_get_active (GTK_MENU_BUTTON (window->menu_button)))
        return G_SOURCE_CONTINUE;

    window->autohide_source = 0;
    gtk_widget_set_visible (window->toolbar, FALSE);
    gtk_widget_set_cursor_from_name (GTK_WIDGET (window), "none");
    gtk_widget_grab_focus (window->view);
    return G_SOURCE_REMOVE;
}

static void
restart_autohide (VnrWindow *window)
{
    g_clear_handle_id (&window->autohide_source, g_source_remove);
    window->autohide_source = g_timeout_add (FULLSCREEN_TIMEOUT, autohide_cb, window);
}

static void
motion_cb (GtkEventControllerMotion *controller, double x, double y, VnrWindow *window)
{
    /* GTK also reports motion when only the widgets have moved */
    if (window->mode == MODE_NORMAL
        || (fabs (x - window->pointer_x) < 1 && fabs (y - window->pointer_y) < 1))
        return;
    window->pointer_x = x;
    window->pointer_y = y;

    if (y < 20)
        gtk_widget_set_visible (window->toolbar, TRUE);
    gtk_widget_set_cursor (GTK_WIDGET (window), NULL);
    restart_autohide (window);

    /* Stays while the mouse is over it */
    if (gtk_widget_get_visible (window->toolbar)
        && y < gtk_widget_get_height (window->toolbar))
        g_clear_handle_id (&window->autohide_source, g_source_remove);
}

static void
fs_toggle_cb (GtkCheckButton *button, GParamSpec *pspec, VnrWindow *window)
{
    if (window->mode != MODE_NORMAL)
        set_mode (window, gtk_check_button_get_active (button) ? MODE_SLIDESHOW
                                                               : MODE_FULLSCREEN);
}

static void
fs_timeout_cb (GtkSpinButton *spin, VnrWindow *window)
{
    int seconds = gtk_spin_button_get_value_as_int (spin);

    gtk_label_set_text (GTK_LABEL (window->fs_seconds),
                        ngettext (" second", " seconds", seconds));
    vnr_prefs_set_slideshow_timeout (seconds);
    restart_slideshow_timeout (window);
}

static void
build_fullscreen_controls (VnrWindow *window)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *leave = gtk_button_new_from_icon_name ("view-restore-symbolic");

    window->fs_controls = box;
    gtk_widget_set_hexpand (box, TRUE);

    window->fs_toggle = gtk_check_button_new_with_label (_("Show next image after: "));
    gtk_widget_set_focus_on_click (window->fs_toggle, FALSE);
    g_signal_connect (window->fs_toggle, "notify::active", G_CALLBACK (fs_toggle_cb), window);
    gtk_box_append (GTK_BOX (box), window->fs_toggle);

    window->fs_seconds = gtk_label_new (NULL);
    window->fs_timeout = gtk_spin_button_new_with_range (1, 30, 1);
    g_signal_connect (window->fs_timeout, "value-changed", G_CALLBACK (fs_timeout_cb), window);
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (window->fs_timeout),
                               vnr_prefs_get ()->slideshow_timeout);
    gtk_label_set_text (GTK_LABEL (window->fs_seconds),
                        ngettext (" second", " seconds", vnr_prefs_get ()->slideshow_timeout));
    gtk_box_append (GTK_BOX (box), window->fs_timeout);
    gtk_box_append (GTK_BOX (box), window->fs_seconds);

    window->fs_filename = gtk_label_new (NULL);
    gtk_label_set_ellipsize (GTK_LABEL (window->fs_filename), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand (window->fs_filename, TRUE);
    gtk_box_append (GTK_BOX (box), window->fs_filename);

    gtk_button_set_has_frame (GTK_BUTTON (leave), FALSE);
    gtk_widget_set_focus_on_click (leave, FALSE);
    gtk_actionable_set_action_name (GTK_ACTIONABLE (leave), "win.fullscreen");
    gtk_box_append (GTK_BOX (box), leave);

    gtk_box_insert_child_after (GTK_BOX (window->toolbar), box,
                                gtk_widget_get_prev_sibling (window->menu_button));
}

static void
set_mode (VnrWindow *window, VnrWindowMode mode)
{
    VnrPrefs *prefs = vnr_prefs_get ();
    gboolean was_normal = window->mode == MODE_NORMAL;
    gboolean normal = mode == MODE_NORMAL;

    if (window->mode == mode)
        return;
    window->mode = mode;

    if (was_normal && !window->fs_controls)
        build_fullscreen_controls (window);

    if (was_normal != normal)
    {
        update_bars (window);
        update_background (window);

        if (normal)
        {
            gtk_window_unfullscreen (GTK_WINDOW (window));
            g_clear_handle_id (&window->autohide_source, g_source_remove);
            gtk_widget_set_cursor (GTK_WIDGET (window), NULL);
        }
        else
        {
            gtk_window_fullscreen (GTK_WINDOW (window));
            restart_autohide (window);
        }

        if (prefs->fit_on_fullscreen)
        {
            if (!normal || prefs->zoom == VNR_PREFS_ZOOM_FIT)
                uni_image_view_set_fitting (get_view (window), UNI_FITTING_FULL);
            else if (prefs->zoom == VNR_PREFS_ZOOM_SMART)
                uni_image_view_set_fitting (get_view (window), UNI_FITTING_NORMAL);
            else if (prefs->zoom == VNR_PREFS_ZOOM_NORMAL)
                uni_image_view_set_zoom (get_view (window), 1.0);
        }
    }

    gtk_check_button_set_active (GTK_CHECK_BUTTON (window->fs_toggle), mode == MODE_SLIDESHOW);
    set_action_state (window, "fullscreen", !normal);
    set_action_state (window, "slideshow", mode == MODE_SLIDESHOW);
    restart_slideshow_timeout (window);
    update_actions (window);
    queue_update (window);
}

static void
toggle_fullscreen (VnrWindow *window)
{
    set_mode (window, window->mode == MODE_NORMAL ? MODE_FULLSCREEN : MODE_NORMAL);
}

/* The desktop can end fullscreen mode, too */
static void
fullscreened_cb (VnrWindow *window)
{
    if (window->presented && !gtk_window_is_fullscreen (GTK_WINDOW (window)))
        set_mode (window, MODE_NORMAL);
}

static void
maximized_cb (VnrWindow *window)
{
    gboolean maximized = gtk_window_is_maximized (GTK_WINDOW (window));

    if (window->presented && maximized != vnr_prefs_get ()->start_maximized)
    {
        vnr_prefs_get ()->start_maximized = maximized;
        vnr_prefs_save ();
    }
}

/*************************************************************/
/***** Editing and saving ************************************/
/*************************************************************/

static void
image_modified (VnrWindow *window)
{
    VnrPrefs *prefs = vnr_prefs_get ();

    /* The format is only looked up now, as most images are never edited */
    if (!window->format)
        window->format = vnr_image_get_writable_format (window->image);

    uni_image_view_set_texture (get_view (window), vnr_image_get_texture (window->image));
    update_actions (window);
    update_properties (window);
    queue_update (window);

    if (!vnr_image_is_modified (window->image))
        vnr_message_area_hide (get_message_area (window));
    else if (!window->format)
        vnr_message_area_show_error (get_message_area (window),
            _("Image modifications cannot be saved.\nWriting in this format is not supported."));
    else if (prefs->behavior_modify == VNR_PREFS_MODIFY_SAVE)
        save_image (window);
    else if (prefs->behavior_modify == VNR_PREFS_MODIFY_ASK)
        vnr_message_area_ask_save (get_message_area (window));
}

static void
transform_image (VnrWindow *window, VnrTransform transform)
{
    VnrImage *image = get_current_image (window);

    if (!image || !image->pixbuf)
        return;

    if (window->mode == MODE_SLIDESHOW)
        set_mode (window, MODE_FULLSCREEN);

    if (vnr_image_transform (image, transform))
        image_modified (window);
    else
        vnr_message_area_show_error (get_message_area (window), _("Not enough virtual memory."));
}

static void
crop_cb (const GdkRectangle *area, gpointer data)
{
    VnrWindow *window = data;
    VnrImage *image = get_current_image (window);

    if (!image)
        return;
    if (vnr_image_crop (image, area))
        image_modified (window);
    else
        vnr_message_area_show_error (get_message_area (window), _("Not enough virtual memory."));
}

static void
crop_image (VnrWindow *window)
{
    VnrImage *image = get_current_image (window);
    int width, height;

    if (!image || !image->pixbuf)
        return;
    if (window->mode == MODE_SLIDESHOW)
        set_mode (window, MODE_FULLSCREEN);

    /* The dialog is modal, so the image can't change behind it. */
    get_monitor_size (window, &width, &height);
    vnr_crop_show_dialog (GTK_WINDOW (window), vnr_image_get_texture (image),
                          width, height - 100, crop_cb, window);
}

static void
saved_cb (GObject *source, GAsyncResult *result, gpointer data)
{
    VnrWindow *window = data;
    VnrImage *image = VNR_IMAGE (source);
    GError *error = NULL;
    gboolean saved = vnr_image_save_finish (image, result, &error);

    window->saving = FALSE;
    set_busy (window, FALSE);

    if (!saved)
        vnr_message_area_show_error (get_message_area (window), error->message);
    else if (image == window->image)
    {
        if (vnr_prefs_get ()->reload_on_save)
            reload_image (window);
        update_properties (window);
    }
    g_clear_error (&error);

    update_actions (window);
    queue_update (window);
    g_application_release (g_application_get_default ());
    g_object_unref (window);
}

static void
save_image (VnrWindow *window)
{
    VnrPrefs *prefs = vnr_prefs_get ();
    VnrImage *image = get_current_image (window);

    if (!image || !window->format || !vnr_image_is_modified (image))
        return;

    vnr_message_area_hide (get_message_area (window));
    window->saving = TRUE;
    update_actions (window);
    set_busy (window, TRUE);

    /* Closing the window must not interrupt it */
    g_application_hold (g_application_get_default ());
    vnr_image_save_async (image, window->format, prefs->jpeg_quality, prefs->png_compression,
                          saved_cb, g_object_ref (window));
}

static void
delete_image (VnrWindow *window, VnrImage *image)
{
    GFile *file = g_file_new_for_path (image->path);
    GError *error = NULL;

    if (!g_file_delete (file, NULL, &error))
    {
        vnr_message_area_show_error (get_message_area (window), error->message);
        g_error_free (error);
        g_object_unref (file);
        return;
    }
    g_object_unref (file);

    for (guint i = 0; i < window->files->len; i++)
    {
        if (!g_str_equal (((VnrFile *) g_ptr_array_index (window->files, i))->path, image->path))
            continue;
        g_ptr_array_remove_index (window->files, i);
        if (window->index > i)
            window->index--;
        break;
    }
    if (window->index >= window->files->len)
        window->index = 0;

    close_image (window);
    if (window->files->len)
        show_file (window);
    else if (!window->listing)
    {
        set_mode (window, MODE_NORMAL);
        show_no_images_error (window);
    }
}

typedef struct {
    VnrWindow *window;
    VnrImage *image;
} DeleteQuestion;

static void
delete_response_cb (GObject *dialog, GAsyncResult *result, gpointer data)
{
    DeleteQuestion *question = data;

    /* Exactly the image that was asked about, even if another one is shown now */
    if (gtk_alert_dialog_choose_finish (GTK_ALERT_DIALOG (dialog), result, NULL) == 1)
        delete_image (question->window, question->image);
    restart_slideshow_timeout (question->window);

    g_object_unref (question->window);
    g_object_unref (question->image);
    g_free (question);
}

static void
ask_delete (VnrWindow *window)
{
    VnrImage *image = get_current_image (window);
    DeleteQuestion *question;
    GtkAlertDialog *dialog;
    char *name;

    if (!image)
        return;
    if (!vnr_prefs_get ()->confirm_delete)
    {
        g_object_ref (image);
        delete_image (window, image);
        g_object_unref (image);
        return;
    }

    g_clear_handle_id (&window->slideshow_source, g_source_remove);

    question = g_new (DeleteQuestion, 1);
    question->window = g_object_ref (window);
    question->image = g_object_ref (image);

    name = g_filename_display_basename (image->path);
    /* I18N: The '%s' is replaced with the name of the file to be deleted. */
    dialog = gtk_alert_dialog_new (_("Are you sure you want to\n"
                                     "permanently delete \"%s\"?"), name);
    gtk_alert_dialog_set_detail (dialog, _("If you delete an item, it will be permanently lost."));
    gtk_alert_dialog_set_buttons (dialog, (const char *[]) {
                                      g_dgettext ("gtk40", "_Cancel"), _("_Delete"), NULL });
    gtk_alert_dialog_set_cancel_button (dialog, 0);
    gtk_alert_dialog_set_default_button (dialog, 1);
    gtk_alert_dialog_choose (dialog, GTK_WINDOW (window), NULL, delete_response_cb, question);
    g_object_unref (dialog);
    g_free (name);
}

/*************************************************************/
/***** Menus and dialogs *************************************/
/*************************************************************/

/* Lists the applications for the current image in a menu that is about to open */
static void
fill_open_with (VnrWindow *window, GMenu *menu)
{
    GList *apps = NULL;

    g_menu_remove_all (menu);

    if (window->image)
    {
        GFile *file = g_file_new_for_path (window->image->path);
        GFileInfo *info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE,
                                             G_FILE_QUERY_INFO_NONE, NULL, NULL);

        if (info && g_file_info_get_content_type (info))
            apps = g_app_info_get_all_for_type (g_file_info_get_content_type (info));
        g_clear_object (&info);
        g_object_unref (file);
    }

    for (GList *it = apps; it; it = it->next)
    {
        const char *id = g_app_info_get_id (it->data);
        GMenuItem *item;

        /* Not this application itself */
        if (!id || g_str_equal (id, APP_ID ".desktop") || g_str_equal (id, "viewnior.desktop"))
            continue;

        item = g_menu_item_new (g_app_info_get_name (it->data), NULL);
        g_menu_item_set_action_and_target (item, "win.open-with", "s", id);
        if (g_app_info_get_icon (it->data))
            g_menu_item_set_icon (item, g_app_info_get_icon (it->data));
        g_menu_append_item (menu, item);
        g_object_unref (item);
    }
    g_list_free_full (apps, g_object_unref);
}

static void
update_open_with (VnrWindow *window)
{
    if (window->menu_bar)
        fill_open_with (window, g_object_get_data (G_OBJECT (window->menu_bar), "open-with"));
}

static GtkWidget *
create_menu (const char *name, const char *open_with)
{
    GtkBuilder *builder = gtk_builder_new_from_resource (RESOURCE_PATH "/menus.ui");
    GtkWidget *menu = gtk_popover_menu_new_from_model_full (
        G_MENU_MODEL (gtk_builder_get_object (builder, name)), GTK_POPOVER_MENU_NESTED);

    /* Kept alive by the menu it is in */
    g_object_set_data (G_OBJECT (menu), "open-with",
                       gtk_builder_get_object (builder, open_with));
    g_object_unref (builder);
    return menu;
}

/* Called every time before the menu button opens its menu */
static void
menu_button_cb (GtkMenuButton *button, gpointer data)
{
    GtkPopover *menu = gtk_menu_button_get_popover (button);

    if (!menu)
    {
        menu = GTK_POPOVER (create_menu ("button-menu", "open-with-2"));
        gtk_menu_button_set_popover (button, GTK_WIDGET (menu));
    }
    fill_open_with (data, g_object_get_data (G_OBJECT (menu), "open-with"));
}

static void
show_context_menu (VnrWindow *window, double x, double y)
{
    if (!window->context_menu)
    {
        window->context_menu = create_menu ("context-menu", "open-with-3");
        gtk_popover_set_has_arrow (GTK_POPOVER (window->context_menu), FALSE);
        gtk_widget_set_halign (window->context_menu, GTK_ALIGN_START);
        /* Not in the view, as that has no layout manager to place it */
        gtk_widget_set_parent (window->context_menu, window->overlay);
    }
    fill_open_with (window, g_object_get_data (G_OBJECT (window->context_menu), "open-with"));
    gtk_popover_set_pointing_to (GTK_POPOVER (window->context_menu),
                                 &(GdkRectangle) { x, y, 1, 1 });
    gtk_popover_popup (GTK_POPOVER (window->context_menu));
}

static void
navigator_button_cb (GtkMenuButton *button, gpointer data)
{
    VnrWindow *window = data;
    GtkWidget *popover;

    if (gtk_menu_button_get_popover (button))
        return;
    popover = gtk_popover_new ();
    gtk_popover_set_child (GTK_POPOVER (popover), uni_nav_new (get_view (window), 150, TRUE));
    gtk_menu_button_set_popover (button, popover);
}

static void
files_chosen_cb (GObject *dialog, GAsyncResult *result, gpointer data)
{
    VnrWindow *window = data;
    gboolean folders = GPOINTER_TO_INT (g_object_get_data (dialog, "folders"));
    GListModel *model = folders
        ? gtk_file_dialog_select_multiple_folders_finish (GTK_FILE_DIALOG (dialog), result, NULL)
        : gtk_file_dialog_open_multiple_finish (GTK_FILE_DIALOG (dialog), result, NULL);

    if (model)
    {
        GSList *files = NULL;

        for (guint i = 0; i < g_list_model_get_n_items (model); i++)
            files = g_slist_prepend (files, g_list_model_get_item (model, i));
        open_files (window, files);
        g_slist_free_full (files, g_object_unref);
        g_object_unref (model);
    }
    g_object_unref (window);
}

static void
choose_files (VnrWindow *window, gboolean folders)
{
    GtkFileDialog *dialog = gtk_file_dialog_new ();
    VnrFile *current = get_file (window);

    gtk_file_dialog_set_modal (dialog, FALSE);
    gtk_file_dialog_set_title (dialog, folders ? _("Open Folder") : _("Open Image"));
    g_object_set_data (G_OBJECT (dialog), "folders", GINT_TO_POINTER (folders));

    if (current)
    {
        char *dirname = g_path_get_dirname (current->path);
        GFile *folder = g_file_new_for_path (dirname);

        gtk_file_dialog_set_initial_folder (dialog, folder);
        g_object_unref (folder);
        g_free (dirname);
    }

    if (folders)
        gtk_file_dialog_select_multiple_folders (dialog, GTK_WINDOW (window), NULL,
                                                 files_chosen_cb, g_object_ref (window));
    else
    {
        GListStore *filters = g_list_store_new (GTK_TYPE_FILE_FILTER);
        GtkFileFilter *images = gtk_file_filter_new ();
        GtkFileFilter *all = gtk_file_filter_new ();

        gtk_file_filter_set_name (images, _("All Images"));
        gtk_file_filter_add_pixbuf_formats (images);
        gtk_file_filter_add_mime_type (images, "image/vnd.microsoft.icon");
        gtk_file_filter_set_name (all, _("All Files"));
        gtk_file_filter_add_pattern (all, "*");
        g_list_store_append (filters, images);
        g_list_store_append (filters, all);
        gtk_file_dialog_set_filters (dialog, G_LIST_MODEL (filters));
        g_object_unref (images);
        g_object_unref (all);
        g_object_unref (filters);

        gtk_file_dialog_open_multiple (dialog, GTK_WINDOW (window), NULL,
                                       files_chosen_cb, g_object_ref (window));
    }
    g_object_unref (dialog);
}

static void
show_about (VnrWindow *window)
{
    const char *authors[] = {
        "Siyan Panayotov (initial developer) <contact@siyanpanayotov.com>",
        "Björn Lindqvist (GtkImageView)",
        NULL
    };
    const char *artists[] = { "Siyan Panayotov", NULL };
    const char *porters[] = { "Gabriel-p https://github.com/Gabriel-p", NULL };
    char *comments = g_strdup_printf ("%s\n%s", _("Elegant Image Viewer"),
                                      _("Unofficial GTK 4 port, 2026"));
    GtkWidget *dialog = g_object_new (GTK_TYPE_ABOUT_DIALOG,
                                      "transient-for", window,
                                      "modal", TRUE,
                                      "program-name", "Viewnior",
                                      "version", VERSION,
                                      "copyright", "Copyright © 2009-2018 Siyan Panayotov",
                                      "comments", comments,
                                      "authors", authors,
                                      "artists", artists,
                                      "logo-icon-name", "viewnior",
                                      "license-type", GTK_LICENSE_GPL_3_0,
                                      "website", "https://github.com/Gabriel-p/Viewnior",
                                      "translator-credits", _("translator-credits"),
                                      NULL);

    gtk_about_dialog_add_credit_section (GTK_ABOUT_DIALOG (dialog), _("GTK 4 port by"), porters);
    gtk_window_present (GTK_WINDOW (dialog));
    g_free (comments);
}

/*************************************************************/
/***** Actions ***********************************************/
/*************************************************************/

#define ACTION(name, code) \
static void \
name ## _action (GSimpleAction *action, GVariant *parameter, gpointer data) \
{ \
    VnrWindow *window = data; \
    code; \
}

ACTION (open, choose_files (window, FALSE))
ACTION (open_dir, choose_files (window, TRUE))
ACTION (save, save_image (window))
ACTION (reload, reload_image (window))
ACTION (close, gtk_window_close (GTK_WINDOW (window)))
ACTION (delete, ask_delete (window))
ACTION (preferences, vnr_prefs_show_dialog (GTK_WINDOW (window)))
ACTION (about, show_about (window))
ACTION (zoom_in, uni_image_view_set_zoom (get_view (window),
            uni_image_view_get_zoom (get_view (window)) * UNI_ZOOM_STEP))
ACTION (zoom_out, uni_image_view_set_zoom (get_view (window),
            uni_image_view_get_zoom (get_view (window)) / UNI_ZOOM_STEP))
ACTION (zoom_normal, uni_image_view_set_zoom (get_view (window), 1.0))
ACTION (zoom_fit, uni_image_view_set_fitting (get_view (window), UNI_FITTING_FULL))
ACTION (rotate_cw, transform_image (window, VNR_ROTATE_CW))
ACTION (rotate_ccw, transform_image (window, VNR_ROTATE_CCW))
ACTION (flip_vertical, transform_image (window, VNR_FLIP_VERTICAL))
ACTION (flip_horizontal, transform_image (window, VNR_FLIP_HORIZONTAL))
ACTION (crop, crop_image (window))
ACTION (next, go_next (window))
ACTION (previous, go_previous (window))
ACTION (first, go_to (window, 0))
ACTION (last, go_to (window, window->files->len - 1))
ACTION (fullscreen, toggle_fullscreen (window))
ACTION (slideshow, set_mode (window, window->mode == MODE_SLIDESHOW ? MODE_NORMAL
                                                                    : MODE_SLIDESHOW))

static void
properties_action (GSimpleAction *action, GVariant *parameter, gpointer data)
{
    VnrWindow *window = data;

    if (!window->properties)
        window->properties = vnr_properties_dialog_new (GTK_WINDOW (window), get_view (window));
    vnr_properties_dialog_update (VNR_PROPERTIES_DIALOG (window->properties), window->image);
    gtk_window_present (GTK_WINDOW (window->properties));
}

static void
open_with_action (GSimpleAction *action, GVariant *parameter, gpointer data)
{
    VnrWindow *window = data;
    const char *id = g_variant_get_string (parameter, NULL);
    GList *apps = g_app_info_get_all ();

    for (GList *it = apps; it && window->image; it = it->next)
    {
        if (g_strcmp0 (g_app_info_get_id (it->data), id) == 0)
        {
            GFile *file = g_file_new_for_path (window->image->path);
            GList files = { file, NULL, NULL };
            GdkAppLaunchContext *context =
                gdk_display_get_app_launch_context (gtk_widget_get_display (GTK_WIDGET (window)));
            const char *renderer = g_object_get_data (G_OBJECT (g_application_get_default ()),
                                                      "system-renderer");
            GError *error = NULL;

            if (renderer)
                g_app_launch_context_setenv (G_APP_LAUNCH_CONTEXT (context),
                                             "GSK_RENDERER", renderer);
            else
                g_app_launch_context_unsetenv (G_APP_LAUNCH_CONTEXT (context), "GSK_RENDERER");

            if (!g_app_info_launch (it->data, &files, G_APP_LAUNCH_CONTEXT (context), &error))
            {
                vnr_message_area_show_error (get_message_area (window), error->message);
                g_error_free (error);
            }
            g_object_unref (context);
            g_object_unref (file);
            break;
        }
    }
    g_list_free_full (apps, g_object_unref);
}

/* Actions that switch a preference */
static void
toggle_action (GSimpleAction *action, GVariant *parameter, gpointer data)
{
    VnrWindow *window = data;
    VnrPrefs *prefs = vnr_prefs_get ();
    const char *name = g_action_get_name (G_ACTION (action));
    gboolean *value = g_str_equal (name, "menu-bar") ? &prefs->show_menu_bar
                    : g_str_equal (name, "toolbar") ? &prefs->show_toolbar
                    : g_str_equal (name, "scrollbar") ? &prefs->show_scrollbar
                    : g_str_equal (name, "statusbar") ? &prefs->show_statusbar
                    : &prefs->auto_resize;

    *value = !*value;
    vnr_prefs_save ();
    vnr_window_apply_preferences_to_all ();
    if (value != &prefs->auto_resize)
        update_bars (window);
    else if (*value)
        resize_to_image (window);
}

static const GActionEntry actions[] = {
    { "open", open_action },
    { "open-dir", open_dir_action },
    { "open-with", open_with_action, "s" },
    { "save", save_action },
    { "reload", reload_action },
    { "properties", properties_action },
    { "close", close_action },
    { "delete", delete_action },
    { "preferences", preferences_action },
    { "menu-bar", toggle_action, NULL, "false" },
    { "toolbar", toggle_action, NULL, "false" },
    { "scrollbar", toggle_action, NULL, "false" },
    { "statusbar", toggle_action, NULL, "false" },
    { "auto-resize", toggle_action, NULL, "false" },
    { "zoom-in", zoom_in_action },
    { "zoom-out", zoom_out_action },
    { "zoom-normal", zoom_normal_action },
    { "zoom-fit", zoom_fit_action },
    { "fullscreen", fullscreen_action, NULL, "false" },
    { "slideshow", slideshow_action, NULL, "false" },
    { "flip-vertical", flip_vertical_action },
    { "flip-horizontal", flip_horizontal_action },
    { "rotate-cw", rotate_cw_action },
    { "rotate-ccw", rotate_ccw_action },
    { "crop", crop_action },
    { "next", next_action },
    { "previous", previous_action },
    { "first", first_action },
    { "last", last_action },
    { "about", about_action },
};

/*************************************************************/
/***** Mouse and keyboard ************************************/
/*************************************************************/

static gboolean
scroll_with_key (VnrWindow *window, guint keyval, gboolean page)
{
    int width = gtk_widget_get_width (window->view);
    int height = gtk_widget_get_height (window->view);
    double x = page ? width / 2 : 20, y = page ? height / 2 : 20;

    switch (keyval)
    {
        case GDK_KEY_Left:  x = -x; y = 0; break;
        case GDK_KEY_Right:         y = 0; break;
        case GDK_KEY_Up:    y = -y; x = 0; break;
        case GDK_KEY_Down:          x = 0; break;
    }
    uni_image_view_scroll_by (get_view (window), x, y);
    return TRUE;
}

/* Handles keys in the view first, and then those no other widget has used */
static gboolean
key_pressed_cb (GtkEventControllerKey *controller, guint keyval, guint keycode,
                GdkModifierType state, VnrWindow *window)
{
    gboolean in_view = gtk_widget_has_focus (window->view);
    const char *action = NULL;

    if (state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK))
        return GDK_EVENT_PROPAGATE;

    switch (keyval)
    {
        case GDK_KEY_Left:
        case GDK_KEY_Up:
        case GDK_KEY_Right:
        case GDK_KEY_Down:
            if (!in_view)
                return GDK_EVENT_PROPAGATE;
            if (!uni_image_view_fits (get_view (window)))
                return scroll_with_key (window, keyval, state & GDK_SHIFT_MASK);
            action = keyval == GDK_KEY_Left || keyval == GDK_KEY_Up ? "previous" : "next";
            break;
        case GDK_KEY_space:
            if (!in_view)
                return GDK_EVENT_PROPAGATE;
            action = "next";
            break;
        case GDK_KEY_Page_Down:   action = "next"; break;
        case GDK_KEY_Page_Up:
        case GDK_KEY_BackSpace:   action = "previous"; break;
        case GDK_KEY_Home:        action = "first"; break;
        case GDK_KEY_End:         action = "last"; break;
        case GDK_KEY_Delete:
        case GDK_KEY_KP_Delete:   action = "delete"; break;
        case GDK_KEY_h:           action = "flip-horizontal"; break;
        case GDK_KEY_v:           action = "flip-vertical"; break;
        case GDK_KEY_c:           action = "crop"; break;
        case GDK_KEY_plus:
        case GDK_KEY_equal:
        case GDK_KEY_KP_Add:      action = "zoom-in"; break;
        case GDK_KEY_minus:
        case GDK_KEY_KP_Subtract: action = "zoom-out"; break;
        case GDK_KEY_f:
        case GDK_KEY_0:
        case GDK_KEY_KP_0:        action = "zoom-fit"; break;
        case GDK_KEY_1:
        case GDK_KEY_KP_1:        action = "zoom-normal"; break;
        case GDK_KEY_2:
        case GDK_KEY_KP_2:
            uni_image_view_set_zoom (get_view (window), 2.0);
            return GDK_EVENT_STOP;
        case GDK_KEY_3:
        case GDK_KEY_KP_3:
            uni_image_view_set_zoom (get_view (window), 3.0);
            return GDK_EVENT_STOP;
        case GDK_KEY_p:
            uni_image_view_toggle_running (get_view (window));
            return GDK_EVENT_STOP;
        case GDK_KEY_j:
            uni_image_view_step (get_view (window));
            return GDK_EVENT_STOP;
        case GDK_KEY_Escape:
        case GDK_KEY_q:
            if (window->mode != MODE_NORMAL)
                set_mode (window, MODE_NORMAL);
            else
                gtk_window_close (GTK_WINDOW (window));
            return GDK_EVENT_STOP;
        default:
            return GDK_EVENT_PROPAGATE;
    }

    g_action_group_activate_action (G_ACTION_GROUP (window), action, NULL);
    return GDK_EVENT_STOP;
}

static void
click_cb (GtkGestureClick *gesture, int n_press, double x, double y, VnrWindow *window)
{
    UniImageView *view = get_view (window);
    UniFittingMode fitting = uni_image_view_get_fitting (view);
    graphene_point_t point;

    gtk_widget_grab_focus (window->view);

    switch (gtk_gesture_single_get_current_button (GTK_GESTURE_SINGLE (gesture)))
    {
        case GDK_BUTTON_PRIMARY:
            if (n_press != 2)
                return;
            switch (vnr_prefs_get ()->behavior_click)
            {
                case VNR_PREFS_CLICK_FULLSCREEN:
                    toggle_fullscreen (window);
                    break;
                case VNR_PREFS_CLICK_NEXT:
                    if (x < gtk_widget_get_width (window->view) / 2.0)
                        go_previous (window);
                    else
                        go_next (window);
                    break;
                default:
                    if (fitting == UNI_FITTING_FULL
                        || (fitting == UNI_FITTING_NORMAL && uni_image_view_get_zoom (view) != 1.0))
                        uni_image_view_set_zoom_at (view, 1.0, x, y);
                    else
                        uni_image_view_set_fitting (view, UNI_FITTING_FULL);
            }
            break;
        case GDK_BUTTON_SECONDARY:
            if (gtk_widget_compute_point (window->view, window->overlay,
                                          &GRAPHENE_POINT_INIT (x, y), &point))
                show_context_menu (window, point.x, point.y);
            break;
        case 8:
            go_previous (window);
            break;
        case 9:
            go_next (window);
            break;
    }
}

/* Scroll events don't say where the mouse is, so that is kept track of */
static void
view_motion_cb (GtkEventControllerMotion *controller, double x, double y, VnrWindow *window)
{
    window->mouse_x = x;
    window->mouse_y = y;
}

static gboolean
scroll_cb (GtkEventControllerScroll *controller, double dx, double dy, VnrWindow *window)
{
    GtkEventController *base = GTK_EVENT_CONTROLLER (controller);
    GdkModifierType state = gtk_event_controller_get_current_event_state (base);
    int wheel = vnr_prefs_get ()->behavior_wheel;
    gboolean sideways = fabs (dx) > fabs (dy);
    gboolean is_touchpad, zoom;
    double steps = sideways ? dx : dy;

    if (state & GDK_CONTROL_MASK)
        wheel = VNR_PREFS_WHEEL_ZOOM;
    if (wheel == VNR_PREFS_WHEEL_SCROLL)
        return GDK_EVENT_PROPAGATE;     /* to the scrolled window */

    is_touchpad = gtk_event_controller_scroll_get_unit (controller) == GDK_SCROLL_UNIT_SURFACE;
    if (is_touchpad)
        steps /= PIXELS_PER_WHEEL_STEP;

    /* The other direction, and Shift, do the respective other thing */
    zoom = wheel == VNR_PREFS_WHEEL_ZOOM;
    if (sideways || (state & GDK_SHIFT_MASK))
        zoom = !zoom;

    if (zoom)
    {
        VnrPrefs *prefs = vnr_prefs_get ();
        double factor = pow (1 + prefs->zoom_step / 100.0, -steps);
        /* Touchpads are smooth by themselves */
        if (prefs->smooth_zoom && !is_touchpad)
            uni_image_view_zoom_smoothly (get_view (window), factor,
                                          window->mouse_x, window->mouse_y);
        else
            uni_image_view_set_zoom_at (get_view (window),
                                        uni_image_view_get_zoom (get_view (window)) * factor,
                                        window->mouse_x, window->mouse_y);
        return GDK_EVENT_STOP;
    }

    /* Touchpads send many small movements */
    window->wheel_steps += steps;
    if (window->wheel_steps >= 1)
        go_next (window);
    else if (window->wheel_steps <= -1)
        go_previous (window);
    if (fabs (window->wheel_steps) >= 1)
        window->wheel_steps = 0;
    return GDK_EVENT_STOP;
}

static void
pinch_begin_cb (GtkGesture *gesture, GdkEventSequence *sequence, VnrWindow *window)
{
    window->pinch_zoom = uni_image_view_get_zoom (get_view (window));
}

static void
pinch_cb (GtkGestureZoom *gesture, double factor, VnrWindow *window)
{
    double x, y;

    if (gtk_gesture_get_bounding_box_center (GTK_GESTURE (gesture), &x, &y))
        uni_image_view_set_zoom_at (get_view (window), window->pinch_zoom * factor, x, y);
}

/* Dragging an image that is fully visible drags its file */
static GdkContentProvider *
drag_prepare_cb (GtkDragSource *source, double x, double y, VnrWindow *window)
{
    GdkContentProvider *provider;
    GdkFileList *list;
    GFile *file;

    if (!window->image || window->image->error || !uni_image_view_fits (get_view (window)))
        return NULL;

    file = g_file_new_for_path (window->image->path);
    list = gdk_file_list_new_from_array (&file, 1);
    provider = gdk_content_provider_new_typed (GDK_TYPE_FILE_LIST, list);
    g_boxed_free (GDK_TYPE_FILE_LIST, list);
    g_object_unref (file);
    return provider;
}

static gboolean
drop_accept_cb (GtkDropTarget *target, GdkDrop *drop, gpointer data)
{
    /* Nothing that was dragged from here */
    return !gdk_drop_get_drag (drop)
           && gdk_content_formats_contain_gtype (gdk_drop_get_formats (drop),
                                                 GDK_TYPE_FILE_LIST);
}

static gboolean
drop_cb (GtkDropTarget *target, const GValue *value, double x, double y, VnrWindow *window)
{
    GSList *files = g_value_get_boxed (value);  /* this is what a GdkFileList is */

    if (!files)
        return FALSE;
    open_files (window, files);
    return TRUE;
}

/*************************************************************/
/***** Stuff that deals with the type ************************/
/*************************************************************/

static void
vnr_window_dispose (GObject *object)
{
    VnrWindow *window = VNR_WINDOW (object);

    if (window->listing)
        g_cancellable_cancel (window->listing);
    g_clear_object (&window->listing);

    if (window->pending)
        g_signal_handlers_disconnect_by_func (window->pending, image_loaded_cb, window);
    g_clear_object (&window->pending);

    g_clear_handle_id (&window->present_source, g_source_remove);
    g_clear_handle_id (&window->busy_source, g_source_remove);
    g_clear_handle_id (&window->slideshow_source, g_source_remove);
    g_clear_handle_id (&window->autohide_source, g_source_remove);
    g_clear_handle_id (&window->update_source, g_source_remove);
    g_clear_handle_id (&window->next_source, g_source_remove);
    g_clear_handle_id (&window->preload_source, g_source_remove);
    if (window->view)
        g_signal_handlers_disconnect_by_data (window->view, window);
    window->view = NULL;
    g_clear_pointer (&window->context_menu, gtk_widget_unparent);

    G_OBJECT_CLASS (vnr_window_parent_class)->dispose (object);
}

static void
vnr_window_finalize (GObject *object)
{
    VnrWindow *window = VNR_WINDOW (object);

    g_clear_object (&window->image);
    g_ptr_array_unref (window->cache);
    g_ptr_array_unref (window->files);
    g_free (window->format);
    G_OBJECT_CLASS (vnr_window_parent_class)->finalize (object);
}

static void
vnr_window_class_init (VnrWindowClass *klass)
{
    G_OBJECT_CLASS (klass)->dispose = vnr_window_dispose;
    G_OBJECT_CLASS (klass)->finalize = vnr_window_finalize;
}

static void
add_tool (VnrWindow *window, const char *icon, const char *tooltip, const char *action)
{
    GtkWidget *button;

    if (!icon)
    {
        gtk_box_append (GTK_BOX (window->toolbar),
                        gtk_separator_new (GTK_ORIENTATION_VERTICAL));
        return;
    }
    button = gtk_button_new_from_icon_name (icon);
    gtk_button_set_has_frame (GTK_BUTTON (button), FALSE);
    gtk_widget_set_tooltip_text (button, tooltip);
    gtk_widget_set_focus_on_click (button, FALSE);
    gtk_actionable_set_action_name (GTK_ACTIONABLE (button), action);
    gtk_box_append (GTK_BOX (window->toolbar), button);
}

static void
build_toolbar (VnrWindow *window)
{
    GtkWidget *spacer = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);

    window->toolbar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class (window->toolbar, "viewer-toolbar");
    gtk_widget_set_valign (window->toolbar, GTK_ALIGN_START);

    add_tool (window, "go-previous-symbolic",
              _("Go to the previous image of the collection"), "win.previous");
    add_tool (window, "go-next-symbolic",
              _("Go to the next image of the collection"), "win.next");
    add_tool (window, NULL, NULL, NULL);
    add_tool (window, "zoom-in-symbolic", _("Enlarge the image"), "win.zoom-in");
    add_tool (window, "zoom-out-symbolic", _("Shrink the image"), "win.zoom-out");
    add_tool (window, "zoom-original-symbolic",
              _("Show the image at its normal size"), "win.zoom-normal");
    add_tool (window, "zoom-fit-best-symbolic", _("Fit the image to the window"), "win.zoom-fit");
    add_tool (window, NULL, NULL, NULL);
    add_tool (window, "object-rotate-left-symbolic",
              _("Rotate image anti-clockwise"), "win.rotate-ccw");
    add_tool (window, "object-rotate-right-symbolic",
              _("Rotate image clockwise"), "win.rotate-cw");

    gtk_widget_set_hexpand (spacer, TRUE);
    gtk_box_append (GTK_BOX (window->toolbar), spacer);

    window->menu_button = gtk_menu_button_new ();
    gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (window->menu_button), "open-menu-symbolic");
    gtk_menu_button_set_has_frame (GTK_MENU_BUTTON (window->menu_button), FALSE);
    gtk_menu_button_set_create_popup_func (GTK_MENU_BUTTON (window->menu_button),
                                           menu_button_cb, window, NULL);
    gtk_widget_set_focus_on_click (window->menu_button, FALSE);
    gtk_box_append (GTK_BOX (window->toolbar), window->menu_button);
}

static void
add_controllers (VnrWindow *window)
{
    GtkEventController *controller;
    GtkGesture *gesture;
    GtkWidget *key_widgets[] = { window->view, GTK_WIDGET (window) };

    for (guint i = 0; i < G_N_ELEMENTS (key_widgets); i++)
    {
        controller = gtk_event_controller_key_new ();
        g_signal_connect (controller, "key-pressed", G_CALLBACK (key_pressed_cb), window);
        gtk_widget_add_controller (key_widgets[i], controller);
    }

    gesture = gtk_gesture_click_new ();
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (gesture), 0);
    g_signal_connect (gesture, "pressed", G_CALLBACK (click_cb), window);
    gtk_widget_add_controller (window->view, GTK_EVENT_CONTROLLER (gesture));

    controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    g_signal_connect (controller, "scroll", G_CALLBACK (scroll_cb), window);
    gtk_widget_add_controller (window->view, controller);

    gesture = gtk_gesture_zoom_new ();
    g_signal_connect (gesture, "begin", G_CALLBACK (pinch_begin_cb), window);
    g_signal_connect (gesture, "scale-changed", G_CALLBACK (pinch_cb), window);
    gtk_widget_add_controller (window->view, GTK_EVENT_CONTROLLER (gesture));

    controller = GTK_EVENT_CONTROLLER (gtk_drag_source_new ());
    g_signal_connect (controller, "prepare", G_CALLBACK (drag_prepare_cb), window);
    gtk_widget_add_controller (window->view, controller);

    controller = GTK_EVENT_CONTROLLER (gtk_drop_target_new (GDK_TYPE_FILE_LIST, GDK_ACTION_COPY));
    g_signal_connect (controller, "accept", G_CALLBACK (drop_accept_cb), NULL);
    g_signal_connect (controller, "drop", G_CALLBACK (drop_cb), window);
    gtk_widget_add_controller (GTK_WIDGET (window), controller);

    controller = gtk_event_controller_motion_new ();
    g_signal_connect (controller, "motion", G_CALLBACK (motion_cb), window);
    gtk_widget_add_controller (window->overlay, controller);

    controller = gtk_event_controller_motion_new ();
    g_signal_connect (controller, "enter", G_CALLBACK (view_motion_cb), window);
    g_signal_connect (controller, "motion", G_CALLBACK (view_motion_cb), window);
    gtk_widget_add_controller (window->view, controller);
}

static void
vnr_window_init (VnrWindow *window)
{
    window->files = vnr_file_list_new ();
    window->cache = g_ptr_array_new_with_free_func (g_object_unref);

    g_action_map_add_action_entries (G_ACTION_MAP (window), actions,
                                     G_N_ELEMENTS (actions), window);

    gtk_window_set_title (GTK_WINDOW (window), "Viewnior");
    gtk_window_set_icon_name (GTK_WINDOW (window), "viewnior");
    gtk_window_set_default_size (GTK_WINDOW (window), 480, 300);

    window->layout = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child (GTK_WINDOW (window), window->layout);

    build_toolbar (window);
    gtk_box_append (GTK_BOX (window->layout), window->toolbar);

    window->message_area = vnr_message_area_new ();
    gtk_box_append (GTK_BOX (window->layout), window->message_area);

    window->view = uni_image_view_new ();
    window->scrolled = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (window->scrolled), window->view);
    gtk_scrolled_window_set_propagate_natural_width (GTK_SCROLLED_WINDOW (window->scrolled), TRUE);
    gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (window->scrolled), TRUE);
    g_signal_connect_swapped (window->view, "view-changed", G_CALLBACK (queue_update), window);

    window->overlay = gtk_overlay_new ();
    gtk_widget_set_vexpand (window->overlay, TRUE);
    gtk_overlay_set_child (GTK_OVERLAY (window->overlay), window->scrolled);
    gtk_box_append (GTK_BOX (window->layout), window->overlay);

    window->nav_button = gtk_menu_button_new ();
    gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (window->nav_button), "view-restore-symbolic");
    gtk_menu_button_set_direction (GTK_MENU_BUTTON (window->nav_button), GTK_ARROW_UP);
    gtk_menu_button_set_create_popup_func (GTK_MENU_BUTTON (window->nav_button),
                                           navigator_button_cb, window, NULL);
    gtk_widget_add_css_class (window->nav_button, "osd");
    gtk_widget_add_css_class (window->nav_button, "navigator-button");
    gtk_widget_set_halign (window->nav_button, GTK_ALIGN_END);
    gtk_widget_set_valign (window->nav_button, GTK_ALIGN_END);
    gtk_widget_set_focus_on_click (window->nav_button, FALSE);
    gtk_widget_set_visible (window->nav_button, FALSE);
    gtk_overlay_add_overlay (GTK_OVERLAY (window->overlay), window->nav_button);

    window->statusbar = gtk_label_new (NULL);
    gtk_label_set_xalign (GTK_LABEL (window->statusbar), 0);
    gtk_label_set_ellipsize (GTK_LABEL (window->statusbar), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class (window->statusbar, "viewer-statusbar");
    gtk_box_append (GTK_BOX (window->layout), window->statusbar);

    add_controllers (window);
    apply_preferences (window);
    update_bars (window);
    update_actions (window);

    g_signal_connect (window, "notify::fullscreened", G_CALLBACK (fullscreened_cb), NULL);
    g_signal_connect (window, "notify::maximized", G_CALLBACK (maximized_cb), NULL);
}

GtkWidget *
vnr_window_new (GtkApplication *app)
{
    return g_object_new (VNR_TYPE_WINDOW, "application", app, NULL);
}

void
vnr_window_start (VnrWindow *window, GStrv paths, VnrImage *preloaded,
                  gboolean fullscreen, gboolean slideshow)
{
    if (vnr_prefs_get ()->start_maximized)
        gtk_window_maximize (GTK_WINDOW (window));

    if (!paths || !paths[0])
    {
        present (window);
        return;
    }

    if (preloaded)
        g_ptr_array_add (window->cache, g_object_ref (preloaded));

    window->present_source = g_timeout_add (PRESENT_TIMEOUT, present_timeout_cb, window);
    window->start_slideshow = slideshow;
    if (fullscreen || slideshow)
        set_mode (window, MODE_FULLSCREEN);
    open_paths (window, paths);
}

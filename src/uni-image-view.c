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
#include <math.h>

#include "uni-image-view.h"
#include "uni-texture.h"

/* Shows a texture, zoomed and scrolled. The scroll offset is kept in the
 * adjustments, in widget coordinates. The zoom factor counts device pixels per
 * image pixel, so that 100% is sharp on scaled displays too. */

#define SCROLL_STEP 20.0
/* After this many microseconds, an animated zoom has done 63% of its way */
#define ZOOM_TIME 50000.0

G_GNUC_BEGIN_IGNORE_DEPRECATIONS    /* GdkPixbufAnimationIter needs GTimeVal */

struct _UniImageView {
    GtkWidget parent;

    GtkAdjustment *hadj;
    GtkAdjustment *vadj;

    GdkTexture *texture;
    double zoom;
    UniFittingMode fitting;
    gboolean smooth;
    GdkRGBA background;         /* transparent means the theme's own */
    int request_width;
    int request_height;

    /* A running zoom animation. The point at the given fractions of the image
     * stays at @anchor_x, @anchor_y in the widget. */
    guint zoom_tick;
    gint64 zoom_time;
    double zoom_target;
    double anchor_x;
    double anchor_y;
    double fraction_x;
    double fraction_y;

    double drag_x;
    double drag_y;

    GdkPixbufAnimation *anim;
    GdkPixbufAnimationIter *iter;
    GTimeVal anim_time;
    guint anim_source;
};

G_GNUC_END_IGNORE_DEPRECATIONS

enum { PROP_0, PROP_HADJUSTMENT, PROP_VADJUSTMENT, PROP_HSCROLL_POLICY, PROP_VSCROLL_POLICY };
enum { VIEW_CHANGED, LAST_SIGNAL };
static guint signals[LAST_SIGNAL];

G_DEFINE_FINAL_TYPE_WITH_CODE (UniImageView, uni_image_view, GTK_TYPE_WIDGET,
                               G_IMPLEMENT_INTERFACE (GTK_TYPE_SCROLLABLE, NULL))

/*************************************************************/
/***** Geometry **********************************************/
/*************************************************************/

/* Device pixels per widget coordinate */
double
uni_image_view_get_scale (UniImageView *view)
{
    GtkNative *native = gtk_widget_get_native (GTK_WIDGET (view));
    GdkSurface *surface = native ? gtk_native_get_surface (native) : NULL;

    return surface ? gdk_surface_get_scale (surface)
                   : gtk_widget_get_scale_factor (GTK_WIDGET (view));
}

static void
get_zoomed_size (UniImageView *view, double zoom, double *width, double *height)
{
    double scale = uni_image_view_get_scale (view);

    if (!view->texture)
    {
        *width = *height = 0;
        return;
    }
    *width = MAX (round (gdk_texture_get_width (view->texture) * zoom), 1) / scale;
    *height = MAX (round (gdk_texture_get_height (view->texture) * zoom), 1) / scale;
}

static void
stop_zooming (UniImageView *view)
{
    if (view->zoom_tick)
        gtk_widget_remove_tick_callback (GTK_WIDGET (view), view->zoom_tick);
    view->zoom_tick = 0;
}

/* A size that is over by less than a device pixel only comes from rounding. */
static gboolean
is_bigger (UniImageView *view, double size, double available)
{
    return size - available >= 1.0 / uni_image_view_get_scale (view);
}

/* The area of the widget that the whole image takes, visible or not */
static void
get_image_rect (UniImageView *view, graphene_rect_t *rect)
{
    double scale = uni_image_view_get_scale (view);
    double available_w = gtk_widget_get_width (GTK_WIDGET (view));
    double available_h = gtk_widget_get_height (GTK_WIDGET (view));
    double width, height, x, y;

    get_zoomed_size (view, view->zoom, &width, &height);

    x = is_bigger (view, width, available_w)
        ? -gtk_adjustment_get_value (view->hadj) : (available_w - width) / 2;
    y = is_bigger (view, height, available_h)
        ? -gtk_adjustment_get_value (view->vadj) : (available_h - height) / 2;

    /* On whole device pixels, or the image would be blurred. That can't be seen
     * during an animation, but jumping from pixel to pixel can. */
    if (view->zoom_tick)
    {
        graphene_rect_init (rect, x, y, width, height);
        return;
    }
    graphene_rect_init (rect, floor (x * scale + 0.5) / scale,
                        floor (y * scale + 0.5) / scale, width, height);
}

static void
configure_adjustments (UniImageView *view, double x, double y)
{
    double available_w = gtk_widget_get_width (GTK_WIDGET (view));
    double available_h = gtk_widget_get_height (GTK_WIDGET (view));
    double width, height;

    get_zoomed_size (view, view->zoom, &width, &height);
    if (!is_bigger (view, width, available_w))
        width = available_w;
    if (!is_bigger (view, height, available_h))
        height = available_h;

    gtk_adjustment_configure (view->hadj, CLAMP (x, 0, width - available_w), 0, width,
                              SCROLL_STEP, available_w / 2, available_w);
    gtk_adjustment_configure (view->vadj, CLAMP (y, 0, height - available_h), 0, height,
                              SCROLL_STEP, available_h / 2, available_h);

    gtk_widget_queue_draw (GTK_WIDGET (view));
    g_signal_emit (view, signals[VIEW_CHANGED], 0);
}

/* Recalculates everything that depends on the size of the widget or the image */
static void
update_layout (UniImageView *view)
{
    int width = gtk_widget_get_width (GTK_WIDGET (view));
    int height = gtk_widget_get_height (GTK_WIDGET (view));

    if (width <= 0 || height <= 0)
        return;

    if (view->texture && view->fitting != UNI_FITTING_NONE)
    {
        double scale = uni_image_view_get_scale (view);
        double zoom = MIN (width * scale / gdk_texture_get_width (view->texture),
                           height * scale / gdk_texture_get_height (view->texture));

        view->zoom = CLAMP (zoom, UNI_ZOOM_MIN,
                            view->fitting == UNI_FITTING_NORMAL ? 1.0 : UNI_ZOOM_MAX);
    }

    configure_adjustments (view, gtk_adjustment_get_value (view->hadj),
                           gtk_adjustment_get_value (view->vadj));
}

/*************************************************************/
/***** Drawing ***********************************************/
/*************************************************************/

static void
uni_image_view_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
    UniImageView *view = UNI_IMAGE_VIEW (widget);
    graphene_rect_t area = GRAPHENE_RECT_INIT (0, 0, gtk_widget_get_width (widget),
                                               gtk_widget_get_height (widget));
    graphene_rect_t image;

    if (view->texture)
        get_image_rect (view, &image);
    if (view->background.alpha > 0
        && !(view->texture && graphene_rect_contains_rect (&image, &area)))
        gtk_snapshot_append_color (snapshot, &view->background, &area);

    if (!view->texture)
        return;

    uni_texture_snapshot (view->texture, widget, snapshot, &image, view->smooth);
}

static void
uni_image_view_measure (GtkWidget *widget, GtkOrientation orientation, int for_size,
                        int *minimum, int *natural, int *minimum_baseline,
                        int *natural_baseline)
{
    UniImageView *view = UNI_IMAGE_VIEW (widget);

    *minimum = 0;
    *natural = orientation == GTK_ORIENTATION_HORIZONTAL ? view->request_width
                                                         : view->request_height;
}

static void
uni_image_view_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
    update_layout (UNI_IMAGE_VIEW (widget));
}

static void
uni_image_view_realize (GtkWidget *widget)
{
    GTK_WIDGET_CLASS (uni_image_view_parent_class)->realize (widget);
    g_signal_connect_object (gtk_native_get_surface (gtk_widget_get_native (widget)),
                             "notify::scale", G_CALLBACK (gtk_widget_queue_allocate),
                             widget, G_CONNECT_SWAPPED);
}

static void
uni_image_view_unrealize (GtkWidget *widget)
{
    g_signal_handlers_disconnect_by_func (gtk_native_get_surface (gtk_widget_get_native (widget)),
                                          gtk_widget_queue_allocate, widget);
    GTK_WIDGET_CLASS (uni_image_view_parent_class)->unrealize (widget);
}

/*************************************************************/
/***** Animation *********************************************/
/*************************************************************/
G_GNUC_BEGIN_IGNORE_DEPRECATIONS

static void
show_frame (UniImageView *view)
{
    GdkPixbuf *frame = gdk_pixbuf_animation_iter_get_pixbuf (view->iter);
    GdkPixbuf *copy = gdk_pixbuf_copy (frame);  /* loaders reuse the frame's memory */

    if (!copy)
        return;

    uni_pixbuf_add_levels (copy);
    g_clear_object (&view->texture);
    view->texture = uni_texture_new (copy);
    g_object_unref (copy);
    gtk_widget_queue_draw (GTK_WIDGET (view));
}

static gboolean advance_frame (gpointer data);

static void
schedule_frame (UniImageView *view)
{
    int delay = gdk_pixbuf_animation_iter_get_delay_time (view->iter);

    /* Negative after the last frame of an animation that doesn't loop */
    if (delay >= 0)
        view->anim_source = g_timeout_add (MAX (delay, 10), advance_frame, view);
}

/* The animation has its own clock, which stands still while it is paused. */
static gboolean
advance_clock (UniImageView *view)
{
    int delay = gdk_pixbuf_animation_iter_get_delay_time (view->iter);

    if (delay < 0)
        return FALSE;
    g_time_val_add (&view->anim_time, MAX (delay, 10) * 1000);
    return gdk_pixbuf_animation_iter_advance (view->iter, &view->anim_time);
}

static gboolean
advance_frame (gpointer data)
{
    UniImageView *view = data;

    view->anim_source = 0;
    if (advance_clock (view))
        show_frame (view);
    schedule_frame (view);
    return G_SOURCE_REMOVE;
}

void
uni_image_view_toggle_running (UniImageView *view)
{
    if (view->anim_source)
        g_clear_handle_id (&view->anim_source, g_source_remove);
    else if (view->iter)
        schedule_frame (view);
}

void
uni_image_view_step (UniImageView *view)
{
    g_clear_handle_id (&view->anim_source, g_source_remove);
    if (view->iter && advance_clock (view))
        show_frame (view);
}

static void
clear_image (UniImageView *view)
{
    stop_zooming (view);
    g_clear_handle_id (&view->anim_source, g_source_remove);
    g_clear_object (&view->iter);
    g_clear_object (&view->anim);
    g_clear_object (&view->texture);
}

/* Both setters keep the fitting mode and zoom. */
void
uni_image_view_set_animation (UniImageView *view, GdkPixbufAnimation *anim)
{
    clear_image (view);
    view->anim = g_object_ref (anim);
    g_get_current_time (&view->anim_time);
    view->iter = gdk_pixbuf_animation_get_iter (anim, &view->anim_time);
    show_frame (view);
    schedule_frame (view);
    update_layout (view);
}

G_GNUC_END_IGNORE_DEPRECATIONS

void
uni_image_view_set_texture (UniImageView *view, GdkTexture *texture)
{
    clear_image (view);
    if (texture)
        view->texture = g_object_ref (texture);
    gtk_widget_queue_draw (GTK_WIDGET (view));
    update_layout (view);
}

GdkTexture *
uni_image_view_get_texture (UniImageView *view)
{
    return view->texture;
}

/*************************************************************/
/***** Zooming and scrolling *********************************/
/*************************************************************/

double
uni_image_view_get_zoom (UniImageView *view)
{
    return view->zoom;
}

static void
set_anchor (UniImageView *view, double x, double y)
{
    graphene_rect_t image;

    get_image_rect (view, &image);
    view->anchor_x = x;
    view->anchor_y = y;
    view->fraction_x = CLAMP ((x - image.origin.x) / image.size.width, 0, 1);
    view->fraction_y = CLAMP ((y - image.origin.y) / image.size.height, 0, 1);
}

static void
zoom_around_anchor (UniImageView *view, double zoom)
{
    double width, height;

    view->zoom = zoom;
    get_zoomed_size (view, zoom, &width, &height);
    configure_adjustments (view, view->fraction_x * width - view->anchor_x,
                           view->fraction_y * height - view->anchor_y);
}

/* Zooms while keeping the point of the image at @x, @y in place */
void
uni_image_view_set_zoom_at (UniImageView *view, double zoom, double x, double y)
{
    zoom = CLAMP (zoom, UNI_ZOOM_MIN, UNI_ZOOM_MAX);
    stop_zooming (view);
    view->fitting = UNI_FITTING_NONE;

    if (!view->texture || gtk_widget_get_width (GTK_WIDGET (view)) <= 0)
    {
        view->zoom = zoom;
        return;
    }
    set_anchor (view, x, y);
    zoom_around_anchor (view, zoom);
}

/* Covers a fixed part of the remaining way per time, so that it starts at once,
 * ends softly, and further steps of the wheel blend in */
static gboolean
zoom_tick_cb (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    UniImageView *view = UNI_IMAGE_VIEW (widget);
    gint64 now = gdk_frame_clock_get_frame_time (clock);
    double elapsed = view->zoom_time ? now - view->zoom_time : G_USEC_PER_SEC / 60;
    double rest = log (view->zoom_target / view->zoom) * exp (-elapsed / ZOOM_TIME);

    view->zoom_time = now;
    if (fabs (rest) < 0.002)
    {
        view->zoom_tick = 0;
        zoom_around_anchor (view, view->zoom_target);
        return G_SOURCE_REMOVE;
    }
    zoom_around_anchor (view, view->zoom_target / exp (rest));
    return G_SOURCE_CONTINUE;
}

/* Like uni_image_view_set_zoom_at(), but animated and relative to the zoom that a
 * running animation leads to */
void
uni_image_view_zoom_smoothly (UniImageView *view, double factor, double x, double y)
{
    double from = view->zoom_tick ? view->zoom_target : view->zoom;

    if (!view->texture || !gtk_widget_get_mapped (GTK_WIDGET (view)))
        return;

    view->fitting = UNI_FITTING_NONE;
    view->zoom_target = CLAMP (from * factor, UNI_ZOOM_MIN, UNI_ZOOM_MAX);
    set_anchor (view, x, y);
    if (!view->zoom_tick)
    {
        view->zoom_time = 0;
        view->zoom_tick = gtk_widget_add_tick_callback (GTK_WIDGET (view), zoom_tick_cb,
                                                        NULL, NULL);
    }
}

void
uni_image_view_set_zoom (UniImageView *view, double zoom)
{
    uni_image_view_set_zoom_at (view, zoom,
                                gtk_widget_get_width (GTK_WIDGET (view)) / 2.0,
                                gtk_widget_get_height (GTK_WIDGET (view)) / 2.0);
}

UniFittingMode
uni_image_view_get_fitting (UniImageView *view)
{
    return view->fitting;
}

void
uni_image_view_set_fitting (UniImageView *view, UniFittingMode fitting)
{
    stop_zooming (view);
    view->fitting = fitting;
    update_layout (view);
}

/* Whether all of the image is visible */
gboolean
uni_image_view_fits (UniImageView *view)
{
    double width, height;

    get_zoomed_size (view, view->zoom, &width, &height);
    return !is_bigger (view, width, gtk_widget_get_width (GTK_WIDGET (view)))
           && !is_bigger (view, height, gtk_widget_get_height (GTK_WIDGET (view)));
}

void
uni_image_view_scroll_by (UniImageView *view, double dx, double dy)
{
    stop_zooming (view);
    gtk_adjustment_set_value (view->hadj, gtk_adjustment_get_value (view->hadj) + dx);
    gtk_adjustment_set_value (view->vadj, gtk_adjustment_get_value (view->vadj) + dy);
}

/* The visible part of the image, as fractions of its size */
void
uni_image_view_get_viewport (UniImageView *view, graphene_rect_t *part)
{
    double width, height;
    double available_w = gtk_widget_get_width (GTK_WIDGET (view));
    double available_h = gtk_widget_get_height (GTK_WIDGET (view));

    get_zoomed_size (view, view->zoom, &width, &height);
    if (width <= 0 || height <= 0)
    {
        graphene_rect_init (part, 0, 0, 1, 1);
        return;
    }
    graphene_rect_init (part,
                        gtk_adjustment_get_value (view->hadj) / width,
                        gtk_adjustment_get_value (view->vadj) / height,
                        MIN (available_w / width, 1), MIN (available_h / height, 1));
}

/* Scrolls a point, given as fractions of the image size, to the middle */
void
uni_image_view_center_on (UniImageView *view, double x, double y)
{
    double width, height;

    stop_zooming (view);
    get_zoomed_size (view, view->zoom, &width, &height);
    gtk_adjustment_set_value (view->hadj,
                              x * width - gtk_widget_get_width (GTK_WIDGET (view)) / 2.0);
    gtk_adjustment_set_value (view->vadj,
                              y * height - gtk_widget_get_height (GTK_WIDGET (view)) / 2.0);
}

static void
drag_begin_cb (GtkGestureDrag *gesture, double x, double y, UniImageView *view)
{
    stop_zooming (view);
    view->drag_x = gtk_adjustment_get_value (view->hadj);
    view->drag_y = gtk_adjustment_get_value (view->vadj);
}

static void
drag_update_cb (GtkGestureDrag *gesture, double dx, double dy, UniImageView *view)
{
    /* Dragging an image that can't be scrolled drags the file instead */
    if (uni_image_view_fits (view)
        || (fabs (dx) < 1 && fabs (dy) < 1))
        return;

    if (gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (gesture))
        & GDK_BUTTON1_MASK)
        gtk_widget_set_cursor_from_name (GTK_WIDGET (view), "grabbing");
    gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    gtk_adjustment_set_value (view->hadj, view->drag_x - dx);
    gtk_adjustment_set_value (view->vadj, view->drag_y - dy);
}

static void
drag_end_cb (GtkGestureDrag *gesture, double dx, double dy, UniImageView *view)
{
    if (dx != 0 || dy != 0)
        gtk_widget_set_cursor (GTK_WIDGET (view), NULL);
}

/*************************************************************/
/***** Appearance ********************************************/
/*************************************************************/

void
uni_image_view_set_smooth (UniImageView *view, gboolean smooth)
{
    view->smooth = smooth;
    gtk_widget_queue_draw (GTK_WIDGET (view));
}

/* NULL restores the background of the theme */
void
uni_image_view_set_background (UniImageView *view, const GdkRGBA *color)
{
    view->background = color ? *color : (GdkRGBA) { 0, 0, 0, 0 };
    gtk_widget_queue_draw (GTK_WIDGET (view));
}

/* Asks for enough space to show the image at 100%, up to a maximum */
void
uni_image_view_request_size (UniImageView *view, int max_width, int max_height)
{
    double width, height, shrink;

    get_zoomed_size (view, 1.0, &width, &height);
    if (width <= 0 || height <= 0)
        return;

    shrink = MIN (1.0, MIN (max_width / width, max_height / height));
    view->request_width = MAX (ceil (width * shrink), 1);
    view->request_height = MAX (ceil (height * shrink), 1);
    gtk_widget_queue_resize (GTK_WIDGET (view));
}

/*************************************************************/
/***** Stuff that deals with the type ************************/
/*************************************************************/

static void
set_adjustment (UniImageView *view, GtkAdjustment **target, GtkAdjustment *adjustment)
{
    if (adjustment && *target == adjustment)
        return;
    if (*target)
    {
        g_signal_handlers_disconnect_by_func (*target, gtk_widget_queue_draw, view);
        g_object_unref (*target);
    }
    if (!adjustment)
        adjustment = gtk_adjustment_new (0, 0, 0, 0, 0, 0);
    *target = g_object_ref_sink (adjustment);
    g_signal_connect_swapped (adjustment, "value-changed",
                              G_CALLBACK (gtk_widget_queue_draw), view);
}

static void
uni_image_view_set_property (GObject *object, guint id, const GValue *value, GParamSpec *pspec)
{
    UniImageView *view = UNI_IMAGE_VIEW (object);

    switch (id)
    {
        case PROP_HADJUSTMENT:
            set_adjustment (view, &view->hadj, g_value_get_object (value));
            break;
        case PROP_VADJUSTMENT:
            set_adjustment (view, &view->vadj, g_value_get_object (value));
            break;
        case PROP_HSCROLL_POLICY:
        case PROP_VSCROLL_POLICY:
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
    }
}

static void
uni_image_view_get_property (GObject *object, guint id, GValue *value, GParamSpec *pspec)
{
    UniImageView *view = UNI_IMAGE_VIEW (object);

    switch (id)
    {
        case PROP_HADJUSTMENT:
            g_value_set_object (value, view->hadj);
            break;
        case PROP_VADJUSTMENT:
            g_value_set_object (value, view->vadj);
            break;
        case PROP_HSCROLL_POLICY:
        case PROP_VSCROLL_POLICY:
            g_value_set_enum (value, GTK_SCROLL_NATURAL);
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
    }
}

static void
uni_image_view_dispose (GObject *object)
{
    UniImageView *view = UNI_IMAGE_VIEW (object);

    clear_image (view);
    if (view->hadj)
        g_signal_handlers_disconnect_by_data (view->hadj, view);
    if (view->vadj)
        g_signal_handlers_disconnect_by_data (view->vadj, view);
    g_clear_object (&view->hadj);
    g_clear_object (&view->vadj);
    G_OBJECT_CLASS (uni_image_view_parent_class)->dispose (object);
}

static void
uni_image_view_class_init (UniImageViewClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    object_class->set_property = uni_image_view_set_property;
    object_class->get_property = uni_image_view_get_property;
    object_class->dispose = uni_image_view_dispose;

    widget_class->snapshot = uni_image_view_snapshot;
    widget_class->measure = uni_image_view_measure;
    widget_class->size_allocate = uni_image_view_size_allocate;
    widget_class->realize = uni_image_view_realize;
    widget_class->unrealize = uni_image_view_unrealize;

    g_object_class_override_property (object_class, PROP_HADJUSTMENT, "hadjustment");
    g_object_class_override_property (object_class, PROP_VADJUSTMENT, "vadjustment");
    g_object_class_override_property (object_class, PROP_HSCROLL_POLICY, "hscroll-policy");
    g_object_class_override_property (object_class, PROP_VSCROLL_POLICY, "vscroll-policy");

    /* The zoom or the visible area may be different now. This can be emitted
     * during size allocation, so handlers must not touch other widgets. */
    signals[VIEW_CHANGED] = g_signal_new ("view-changed", G_TYPE_FROM_CLASS (klass),
                                          G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                          G_TYPE_NONE, 0);

    gtk_widget_class_set_css_name (widget_class, "imageview");
    gtk_widget_class_set_accessible_role (widget_class, GTK_ACCESSIBLE_ROLE_IMG);
}

static void
uni_image_view_init (UniImageView *view)
{
    GtkGesture *drag = gtk_gesture_drag_new ();

    view->zoom = 1.0;
    view->fitting = UNI_FITTING_NORMAL;
    view->smooth = TRUE;
    set_adjustment (view, &view->hadj, NULL);
    set_adjustment (view, &view->vadj, NULL);

    gtk_widget_set_focusable (GTK_WIDGET (view), TRUE);
    gtk_widget_set_overflow (GTK_WIDGET (view), GTK_OVERFLOW_HIDDEN);

    g_signal_connect (drag, "drag-begin", G_CALLBACK (drag_begin_cb), view);
    g_signal_connect (drag, "drag-update", G_CALLBACK (drag_update_cb), view);
    g_signal_connect (drag, "drag-end", G_CALLBACK (drag_end_cb), view);
    gtk_widget_add_controller (GTK_WIDGET (view), GTK_EVENT_CONTROLLER (drag));
}

GtkWidget *
uni_image_view_new (void)
{
    return g_object_new (UNI_TYPE_IMAGE_VIEW, NULL);
}

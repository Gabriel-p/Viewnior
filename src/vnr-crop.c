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

#include "vnr-crop.h"
#include "vnr-window.h"
#include "uni-texture.h"

/*************************************************************/
/***** The image with the selection **************************/
/*************************************************************/

#define VNR_TYPE_CROP_AREA (vnr_crop_area_get_type ())
G_DECLARE_FINAL_TYPE (VnrCropArea, vnr_crop_area, VNR, CROP_AREA, GtkWidget)

struct _VnrCropArea {
    GtkWidget parent;

    GdkTexture *texture;
    int image_width;
    int image_height;
    int width;                  /* size on the screen */
    int height;
    GdkRectangle selection;     /* in image pixels */
    double start_x;
    double start_y;

    GtkSpinButton *spin_x, *spin_y, *spin_width, *spin_height;
    gboolean updating;
    VnrCropFunc callback;
    gpointer data;
};

G_DEFINE_FINAL_TYPE (VnrCropArea, vnr_crop_area, GTK_TYPE_WIDGET)

static void
vnr_crop_area_measure (GtkWidget *widget, GtkOrientation orientation, int for_size,
                       int *minimum, int *natural, int *minimum_baseline,
                       int *natural_baseline)
{
    VnrCropArea *area = VNR_CROP_AREA (widget);

    *minimum = *natural = orientation == GTK_ORIENTATION_HORIZONTAL ? area->width
                                                                    : area->height;
}

static void
vnr_crop_area_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
    VnrCropArea *area = VNR_CROP_AREA (widget);
    const GdkRGBA shade = { 0, 0, 0, 0.55 }, black = { 0, 0, 0, 1 }, white = { 1, 1, 1, 1 };
    float w = area->width, h = area->height;
    float x1 = area->selection.x * w / area->image_width;
    float y1 = area->selection.y * h / area->image_height;
    float x2 = (area->selection.x + area->selection.width) * w / area->image_width;
    float y2 = (area->selection.y + area->selection.height) * h / area->image_height;
    GskRoundedRect frame;

    uni_texture_snapshot (area->texture, widget, snapshot,
                          &GRAPHENE_RECT_INIT (0, 0, w, h), TRUE);

    gtk_snapshot_append_color (snapshot, &shade, &GRAPHENE_RECT_INIT (0, 0, w, y1));
    gtk_snapshot_append_color (snapshot, &shade, &GRAPHENE_RECT_INIT (0, y2, w, h - y2));
    gtk_snapshot_append_color (snapshot, &shade, &GRAPHENE_RECT_INIT (0, y1, x1, y2 - y1));
    gtk_snapshot_append_color (snapshot, &shade, &GRAPHENE_RECT_INIT (x2, y1, w - x2, y2 - y1));

    gsk_rounded_rect_init_from_rect (&frame, &GRAPHENE_RECT_INIT (x1, y1, x2 - x1, y2 - y1), 0);
    gtk_snapshot_append_border (snapshot, &frame, (float[4]) { 1, 1, 1, 1 },
                                (GdkRGBA[4]) { white, white, white, white });
    gsk_rounded_rect_init_from_rect (&frame, &GRAPHENE_RECT_INIT (x1 - 1, y1 - 1,
                                                                  x2 - x1 + 2, y2 - y1 + 2), 0);
    gtk_snapshot_append_border (snapshot, &frame, (float[4]) { 1, 1, 1, 1 },
                                (GdkRGBA[4]) { black, black, black, black });
}

/* Puts the selection in the spin buttons, with limits that keep it in the image */
static void
update_spin_buttons (VnrCropArea *area)
{
    const GdkRectangle *s = &area->selection;

    area->updating = TRUE;
    gtk_spin_button_set_range (area->spin_width, 1, area->image_width - s->x);
    gtk_spin_button_set_range (area->spin_height, 1, area->image_height - s->y);
    gtk_spin_button_set_value (area->spin_x, s->x);
    gtk_spin_button_set_value (area->spin_y, s->y);
    gtk_spin_button_set_value (area->spin_width, s->width);
    gtk_spin_button_set_value (area->spin_height, s->height);
    area->updating = FALSE;
}

static void
spin_changed_cb (GtkSpinButton *spin, VnrCropArea *area)
{
    GdkRectangle *s = &area->selection;

    if (area->updating)
        return;

    s->x = gtk_spin_button_get_value_as_int (area->spin_x);
    s->y = gtk_spin_button_get_value_as_int (area->spin_y);
    s->width = MIN (gtk_spin_button_get_value_as_int (area->spin_width),
                    area->image_width - s->x);
    s->height = MIN (gtk_spin_button_get_value_as_int (area->spin_height),
                     area->image_height - s->y);
    update_spin_buttons (area);
    gtk_widget_queue_draw (GTK_WIDGET (area));
}

static void
select_range (double from, double to, int screen_size, int image_size, int *start, int *length)
{
    double low = CLAMP (MIN (from, to), 0, screen_size) * image_size / screen_size;
    double high = CLAMP (MAX (from, to), 0, screen_size) * image_size / screen_size;

    *start = MIN (round (low), image_size - 1);
    *length = MAX (round (high) - *start, 1);
}

static void
drag_begin_cb (GtkGestureDrag *gesture, double x, double y, VnrCropArea *area)
{
    area->start_x = x;
    area->start_y = y;
}

static void
drag_update_cb (GtkGestureDrag *gesture, double dx, double dy, VnrCropArea *area)
{
    select_range (area->start_x, area->start_x + dx, area->width, area->image_width,
                  &area->selection.x, &area->selection.width);
    select_range (area->start_y, area->start_y + dy, area->height, area->image_height,
                  &area->selection.y, &area->selection.height);
    update_spin_buttons (area);
    gtk_widget_queue_draw (GTK_WIDGET (area));
}

static void
vnr_crop_area_finalize (GObject *object)
{
    g_clear_object (&VNR_CROP_AREA (object)->texture);
    G_OBJECT_CLASS (vnr_crop_area_parent_class)->finalize (object);
}

static void
vnr_crop_area_class_init (VnrCropAreaClass *klass)
{
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    G_OBJECT_CLASS (klass)->finalize = vnr_crop_area_finalize;
    widget_class->measure = vnr_crop_area_measure;
    widget_class->snapshot = vnr_crop_area_snapshot;
}

static void
vnr_crop_area_init (VnrCropArea *area)
{
    GtkGesture *drag = gtk_gesture_drag_new ();

    g_signal_connect (drag, "drag-begin", G_CALLBACK (drag_begin_cb), area);
    g_signal_connect (drag, "drag-update", G_CALLBACK (drag_update_cb), area);
    gtk_widget_add_controller (GTK_WIDGET (area), GTK_EVENT_CONTROLLER (drag));
    gtk_widget_set_cursor_from_name (GTK_WIDGET (area), "crosshair");
    gtk_widget_set_halign (GTK_WIDGET (area), GTK_ALIGN_CENTER);
}

/*************************************************************/
/***** Dialog ************************************************/
/*************************************************************/

static GtkSpinButton *
add_spin (VnrCropArea *area, GtkWidget *grid, const char *label, int column, int row,
          int min, int max, int value)
{
    GtkWidget *name = gtk_label_new (label);
    GtkWidget *spin = gtk_spin_button_new_with_range (min, MAX (max, min), 1);

    gtk_label_set_xalign (GTK_LABEL (name), 0);
    gtk_spin_button_set_increments (GTK_SPIN_BUTTON (spin), 1, 10);
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (spin), value);
    gtk_editable_set_width_chars (GTK_EDITABLE (spin), 6);
    gtk_grid_attach (GTK_GRID (grid), name, column, row, 1, 1);
    gtk_grid_attach (GTK_GRID (grid), spin, column + 1, row, 1, 1);
    g_signal_connect (spin, "value-changed", G_CALLBACK (spin_changed_cb), area);
    return GTK_SPIN_BUTTON (spin);
}

static void
crop_clicked_cb (GtkWidget *button, VnrCropArea *area)
{
    GtkWidget *dialog = GTK_WIDGET (gtk_widget_get_root (button));
    GdkRectangle selection;

    /* Takes over a number that was typed without pressing Enter */
    gtk_spin_button_update (area->spin_x);
    gtk_spin_button_update (area->spin_y);
    gtk_spin_button_update (area->spin_width);
    gtk_spin_button_update (area->spin_height);

    selection = area->selection;
    if (selection.width != area->image_width || selection.height != area->image_height)
        area->callback (&selection, area->data);
    gtk_window_destroy (GTK_WINDOW (dialog));
}

void
vnr_crop_show_dialog (GtkWindow *parent, GdkTexture *texture, int max_width, int max_height,
                      VnrCropFunc callback, gpointer data)
{
    VnrCropArea *area = g_object_new (VNR_TYPE_CROP_AREA, NULL);
    GtkWidget *dialog = gtk_window_new ();
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *grid = gtk_grid_new ();
    GtkWidget *buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *button;
    double shrink;

    area->texture = g_object_ref (texture);
    area->image_width = gdk_texture_get_width (texture);
    area->image_height = gdk_texture_get_height (texture);
    area->selection = (GdkRectangle) { 0, 0, area->image_width, area->image_height };
    area->callback = callback;
    area->data = data;

    shrink = MIN (1.0, MIN ((double) max_width / area->image_width,
                            (double) max_height / area->image_height));
    area->width = MAX (area->image_width * shrink, 1);
    area->height = MAX (area->image_height * shrink, 1);

    gtk_window_set_title (GTK_WINDOW (dialog), _("Crop Image"));
    gtk_window_set_transient_for (GTK_WINDOW (dialog), parent);
    gtk_window_set_modal (GTK_WINDOW (dialog), TRUE);
    gtk_window_set_resizable (GTK_WINDOW (dialog), FALSE);
    vnr_close_on_escape (dialog);

    gtk_widget_add_css_class (box, "dialog-content");
    gtk_window_set_child (GTK_WINDOW (dialog), box);
    gtk_box_append (GTK_BOX (box), GTK_WIDGET (area));

    gtk_grid_set_column_spacing (GTK_GRID (grid), 6);
    gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
    gtk_widget_set_halign (grid, GTK_ALIGN_CENTER);
    gtk_box_append (GTK_BOX (box), grid);
    area->updating = TRUE;
    area->spin_x = add_spin (area, grid, _("X: "), 0, 0, 0, area->image_width - 1, 0);
    area->spin_y = add_spin (area, grid, _("Y: "), 0, 1, 0, area->image_height - 1, 0);
    area->spin_width = add_spin (area, grid, _("Width: "), 2, 0, 1,
                                 area->image_width, area->image_width);
    area->spin_height = add_spin (area, grid, _("Height: "), 2, 1, 1,
                                  area->image_height, area->image_height);
    area->updating = FALSE;

    gtk_widget_set_halign (buttons, GTK_ALIGN_END);
    gtk_box_append (GTK_BOX (box), buttons);
    button = gtk_button_new_with_mnemonic (g_dgettext ("gtk40", "_Cancel"));
    g_signal_connect_swapped (button, "clicked", G_CALLBACK (gtk_window_destroy), dialog);
    gtk_box_append (GTK_BOX (buttons), button);
    button = gtk_button_new_with_label (_("Crop"));
    gtk_widget_add_css_class (button, "suggested-action");
    g_signal_connect (button, "clicked", G_CALLBACK (crop_clicked_cb), area);
    gtk_box_append (GTK_BOX (buttons), button);
    gtk_window_set_default_widget (GTK_WINDOW (dialog), button);

    gtk_window_present (GTK_WINDOW (dialog));
}

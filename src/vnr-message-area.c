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

#include "vnr-message-area.h"

/* The bar over the image that shows errors and offers to save changes */

struct _VnrMessageArea {
    GtkBox parent;

    GtkWidget *image;
    GtkWidget *message;
    GtkWidget *buttons;
};

G_DEFINE_FINAL_TYPE (VnrMessageArea, vnr_message_area, GTK_TYPE_BOX)

static void
show (VnrMessageArea *area, const char *icon, const char *message, gboolean buttons)
{
    gtk_image_set_from_icon_name (GTK_IMAGE (area->image), icon);
    gtk_label_set_text (GTK_LABEL (area->message), message);
    gtk_widget_set_visible (area->buttons, buttons);
    gtk_widget_set_visible (GTK_WIDGET (area), TRUE);
}

void
vnr_message_area_show_error (VnrMessageArea *area, const char *message)
{
    show (area, "dialog-error", message, FALSE);
}

void
vnr_message_area_ask_save (VnrMessageArea *area)
{
    show (area, "dialog-information",
          _("Save modifications?\nThis will overwrite the image and may reduce its quality!"),
          TRUE);
}

void
vnr_message_area_hide (VnrMessageArea *area)
{
    gtk_widget_set_visible (GTK_WIDGET (area), FALSE);
}

static void
vnr_message_area_class_init (VnrMessageAreaClass *klass)
{
}

/* GtkBox miscalculates its height when it aligns the baselines of children as
 * different as an icon, a long text and buttons. A vertical box has none. */
static GtkWidget *
add_without_baseline (VnrMessageArea *area, GtkWidget *child)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

    gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
    gtk_box_append (GTK_BOX (box), child);
    gtk_box_append (GTK_BOX (area), box);
    return box;
}

static void
vnr_message_area_init (VnrMessageArea *area)
{
    GtkWidget *row, *button;

    gtk_widget_add_css_class (GTK_WIDGET (area), "message-area");
    gtk_box_set_spacing (GTK_BOX (area), 8);
    gtk_widget_set_visible (GTK_WIDGET (area), FALSE);

    area->image = gtk_image_new ();
    gtk_image_set_icon_size (GTK_IMAGE (area->image), GTK_ICON_SIZE_LARGE);
    add_without_baseline (area, area->image);

    area->message = gtk_label_new (NULL);
    gtk_label_set_wrap (GTK_LABEL (area->message), TRUE);
    gtk_label_set_wrap_mode (GTK_LABEL (area->message), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign (GTK_LABEL (area->message), 0);
    gtk_widget_set_hexpand (area->message, TRUE);
    gtk_box_append (GTK_BOX (area), area->message);

    row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    area->buttons = add_without_baseline (area, row);

    button = gtk_button_new_with_mnemonic (g_dgettext ("gtk40", "_Cancel"));
    g_signal_connect_swapped (button, "clicked", G_CALLBACK (vnr_message_area_hide), area);
    gtk_box_append (GTK_BOX (row), button);

    button = gtk_button_new_with_mnemonic (_("_Save"));
    gtk_widget_add_css_class (button, "suggested-action");
    gtk_actionable_set_action_name (GTK_ACTIONABLE (button), "win.save");
    gtk_box_append (GTK_BOX (row), button);
}

GtkWidget *
vnr_message_area_new (void)
{
    return g_object_new (VNR_TYPE_MESSAGE_AREA, NULL);
}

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

#include "vnr-properties-dialog.h"
#include "vnr-window.h"
#include "uni-nav.h"
#include "uni-exiv2.hpp"

enum { NAME, TYPE, SIZE, WIDTH, HEIGHT, MODIFIED, N_ROWS };

struct _VnrPropertiesDialog {
    GtkWindow parent;

    GtkWidget *location;
    GtkWidget *values[N_ROWS];
    GtkWidget *metadata;
    int metadata_rows;
};

G_DEFINE_FINAL_TYPE (VnrPropertiesDialog, vnr_properties_dialog, GTK_TYPE_WINDOW)

static GtkWidget *
new_name_label (const char *markup)
{
    GtkWidget *label = gtk_label_new (NULL);

    gtk_label_set_markup (GTK_LABEL (label), markup);
    gtk_label_set_xalign (GTK_LABEL (label), 0);
    gtk_widget_set_valign (label, GTK_ALIGN_START);
    return label;
}

static GtkWidget *
new_value_label (const char *text)
{
    GtkWidget *label = gtk_label_new (text);

    gtk_label_set_selectable (GTK_LABEL (label), TRUE);
    gtk_widget_set_focusable (label, FALSE);
    gtk_label_set_xalign (GTK_LABEL (label), 0);
    gtk_label_set_wrap (GTK_LABEL (label), TRUE);
    gtk_label_set_wrap_mode (GTK_LABEL (label), PANGO_WRAP_WORD_CHAR);
    /* Fixed, or the window would be as high as if the text was wrapped a lot */
    gtk_label_set_width_chars (GTK_LABEL (label), 40);
    gtk_label_set_max_width_chars (GTK_LABEL (label), 40);
    return label;
}

static void
add_metadata_cb (const char *name, const char *value, void *data)
{
    VnrPropertiesDialog *dialog = data;
    char *markup = g_markup_printf_escaped ("<b>%s:</b>", name);
    char *text = g_utf8_make_valid (value, -1);

    gtk_grid_attach (GTK_GRID (dialog->metadata), new_name_label (markup),
                     0, dialog->metadata_rows, 1, 1);
    gtk_grid_attach (GTK_GRID (dialog->metadata), new_value_label (g_strstrip (text)),
                     1, dialog->metadata_rows++, 1, 1);
    g_free (markup);
    g_free (text);
}

static void
set_value (GtkWidget *label, char *text)
{
    gtk_label_set_text (GTK_LABEL (label), text ? text : _("None"));
    g_free (text);
}

void
vnr_properties_dialog_update (VnrPropertiesDialog *dialog, VnrImage *image)
{
    GFile *file = image ? g_file_new_for_path (image->path) : NULL;
    GFileInfo *info = NULL;
    GdkTexture *texture = NULL;
    GDateTime *modified = NULL;

    if (file)
    {
        info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE ","
                                        G_FILE_ATTRIBUTE_STANDARD_SIZE ","
                                        G_FILE_ATTRIBUTE_TIME_MODIFIED,
                                  G_FILE_QUERY_INFO_NONE, NULL, NULL);
        texture = vnr_image_get_texture (image);
    }
    if (info)
        modified = g_file_info_get_modification_date_time (info);
    if (modified)
    {
        GDateTime *local = g_date_time_to_local (modified);

        g_date_time_unref (modified);
        modified = local;
    }

    set_value (dialog->location, file ? g_filename_display_name (image->path) : NULL);
    set_value (dialog->values[NAME], file ? g_filename_display_basename (image->path) : NULL);
    set_value (dialog->values[TYPE], info
               ? g_content_type_get_description (g_file_info_get_content_type (info)) : NULL);
    set_value (dialog->values[SIZE], info ? g_format_size (g_file_info_get_size (info)) : NULL);
    set_value (dialog->values[MODIFIED], modified ? g_date_time_format (modified, "%c") : NULL);

    if (texture)
    {
        set_value (dialog->values[WIDTH],
                   g_strdup_printf ("%i px", gdk_texture_get_width (texture)));
        set_value (dialog->values[HEIGHT],
                   g_strdup_printf ("%i px", gdk_texture_get_height (texture)));
    }
    else if (image && image->anim)
    {
        set_value (dialog->values[WIDTH],
                   g_strdup_printf ("%i px", gdk_pixbuf_animation_get_width (image->anim)));
        set_value (dialog->values[HEIGHT],
                   g_strdup_printf ("%i px", gdk_pixbuf_animation_get_height (image->anim)));
    }
    else
    {
        set_value (dialog->values[WIDTH], NULL);
        set_value (dialog->values[HEIGHT], NULL);
    }

    while (dialog->metadata_rows > 0)
        gtk_grid_remove_row (GTK_GRID (dialog->metadata), --dialog->metadata_rows);
    if (info)
        uni_read_exiv2_map (image->path, add_metadata_cb, dialog);

    g_clear_pointer (&modified, g_date_time_unref);
    g_clear_object (&info);
    g_clear_object (&file);
}

static void
vnr_properties_dialog_class_init (VnrPropertiesDialogClass *klass)
{
}

static void
vnr_properties_dialog_init (VnrPropertiesDialog *dialog)
{
}

static GtkWidget *
add_button (GtkWidget *box, const char *icon, const char *label, const char *action)
{
    GtkWidget *button = gtk_button_new ();
    GtkWidget *content = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

    gtk_box_append (GTK_BOX (content), gtk_image_new_from_icon_name (icon));
    gtk_box_append (GTK_BOX (content), gtk_label_new_with_mnemonic (label));
    gtk_button_set_child (GTK_BUTTON (button), content);
    gtk_actionable_set_action_name (GTK_ACTIONABLE (button), action);
    gtk_box_append (GTK_BOX (box), button);
    return button;
}

GtkWidget *
vnr_properties_dialog_new (GtkWindow *parent, UniImageView *view)
{
    const char *names[N_ROWS] = {
        _("<b>Name:</b>"), _("<b>Type:</b>"), _("<b>Size:</b>"),
        _("<b>Width:</b>"), _("<b>Height:</b>"), _("<b>Modified:</b>"),
    };
    VnrPropertiesDialog *dialog = g_object_new (VNR_TYPE_PROPERTIES_DIALOG,
                                                "title", _("Image Properties"),
                                                "transient-for", parent,
                                                "destroy-with-parent", TRUE,
                                                "hide-on-close", TRUE,
                                                NULL);
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *columns = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 16);
    GtkWidget *grid = gtk_grid_new ();
    GtkWidget *scroll = gtk_scrolled_window_new ();
    GtkWidget *buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *thumbnail = uni_nav_new (view, 100, FALSE);
    GtkWidget *close;

    /* The buttons use the actions of the main window */
    gtk_widget_insert_action_group (GTK_WIDGET (dialog), "win", G_ACTION_GROUP (parent));
    vnr_close_on_escape (GTK_WIDGET (dialog));

    gtk_widget_add_css_class (box, "dialog-content");
    gtk_window_set_child (GTK_WINDOW (dialog), box);

    gtk_box_append (GTK_BOX (box), new_name_label (_("<b>Location:</b>")));
    dialog->location = new_value_label (NULL);
    gtk_box_append (GTK_BOX (box), dialog->location);

    gtk_box_append (GTK_BOX (box), columns);
    gtk_widget_set_valign (thumbnail, GTK_ALIGN_START);
    gtk_box_append (GTK_BOX (columns), thumbnail);
    gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
    gtk_grid_set_row_spacing (GTK_GRID (grid), 2);
    gtk_box_append (GTK_BOX (columns), grid);
    for (int i = 0; i < N_ROWS; i++)
    {
        dialog->values[i] = new_value_label (NULL);
        gtk_grid_attach (GTK_GRID (grid), new_name_label (names[i]), 0, i, 1, 1);
        gtk_grid_attach (GTK_GRID (grid), dialog->values[i], 1, i, 1, 1);
    }

    dialog->metadata = gtk_grid_new ();
    gtk_grid_set_column_spacing (GTK_GRID (dialog->metadata), 12);
    gtk_grid_set_row_spacing (GTK_GRID (dialog->metadata), 2);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), dialog->metadata);
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll),
                                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (scroll), TRUE);
    gtk_scrolled_window_set_max_content_height (GTK_SCROLLED_WINDOW (scroll), 300);
    gtk_widget_set_vexpand (scroll, TRUE);
    gtk_box_append (GTK_BOX (box), scroll);

    gtk_widget_set_halign (buttons, GTK_ALIGN_END);
    gtk_box_append (GTK_BOX (box), buttons);
    add_button (buttons, "go-previous-symbolic", _("_Previous"), "win.previous");
    add_button (buttons, "go-next-symbolic", _("_Next"), "win.next");
    close = gtk_button_new_with_mnemonic (_("_Close"));
    g_signal_connect_swapped (close, "clicked", G_CALLBACK (gtk_window_close), dialog);
    gtk_box_append (GTK_BOX (buttons), close);
    gtk_window_set_focus (GTK_WINDOW (dialog), close);

    return GTK_WIDGET (dialog);
}

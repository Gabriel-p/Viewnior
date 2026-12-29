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

#ifndef __VNR_MESSAGE_AREA_H__
#define __VNR_MESSAGE_AREA_H__

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define VNR_TYPE_MESSAGE_AREA (vnr_message_area_get_type ())
G_DECLARE_FINAL_TYPE (VnrMessageArea, vnr_message_area, VNR, MESSAGE_AREA, GtkBox)

GtkWidget *vnr_message_area_new        (void);
void       vnr_message_area_show_error (VnrMessageArea *area, const char *message);
void       vnr_message_area_ask_save   (VnrMessageArea *area);
void       vnr_message_area_hide       (VnrMessageArea *area);

G_END_DECLS
#endif /* __VNR_MESSAGE_AREA_H__ */

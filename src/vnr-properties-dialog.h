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

#ifndef __VNR_PROPERTIES_DIALOG_H__
#define __VNR_PROPERTIES_DIALOG_H__

#include "vnr-image.h"
#include "uni-image-view.h"

G_BEGIN_DECLS

#define VNR_TYPE_PROPERTIES_DIALOG (vnr_properties_dialog_get_type ())
G_DECLARE_FINAL_TYPE (VnrPropertiesDialog, vnr_properties_dialog, VNR, PROPERTIES_DIALOG, GtkWindow)

GtkWidget *vnr_properties_dialog_new    (GtkWindow *parent, UniImageView *view);
/* @image may be NULL */
void       vnr_properties_dialog_update (VnrPropertiesDialog *dialog, VnrImage *image);

G_END_DECLS
#endif /* __VNR_PROPERTIES_DIALOG_H__ */

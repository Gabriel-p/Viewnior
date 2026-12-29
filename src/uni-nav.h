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

#ifndef __UNI_NAV_H__
#define __UNI_NAV_H__

#include "uni-image-view.h"

G_BEGIN_DECLS

#define UNI_TYPE_NAV (uni_nav_get_type ())
G_DECLARE_FINAL_TYPE (UniNav, uni_nav, UNI, NAV, GtkWidget)

/* A small copy of what @view shows. If @interactive, it marks the visible part
 * and scrolls the view when clicked or dragged. */
GtkWidget *uni_nav_new (UniImageView *view, int size, gboolean interactive);

G_END_DECLS
#endif /* __UNI_NAV_H__ */

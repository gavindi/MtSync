/*
 * Mt. Sync — GTK4 frontend to rclone
 * Copyright (C) 2026  Mt. Sync contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <gtkmm/image.h>
#include <string>

namespace mtsync {

// Shows the icon for an rclone remote type on img: the bundled brand logo
// (dark variant in dark mode) when there is one, otherwise a symbolic icon.
//
// type is the rclone config "type" value, which is also the provider Name
// from `rclone config providers` (e.g. "drive", "google photos"). The
// provider Prefix ("gphotos") is accepted too. Size is left to the caller.
void set_provider_icon(Gtk::Image* img, const std::string& type);

} // namespace mtsync

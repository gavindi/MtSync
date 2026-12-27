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

#include "settings.hpp"
#include <adwaita.h>

namespace mtsync {

// Sets the light or dark appearance of every window of the app.
// Needs libadwaita to be initialised.
inline void apply_theme(Theme theme) {
    AdwColorScheme scheme = ADW_COLOR_SCHEME_DEFAULT;  // follow the desktop
    if (theme == Theme::Light) scheme = ADW_COLOR_SCHEME_FORCE_LIGHT;
    if (theme == Theme::Dark)  scheme = ADW_COLOR_SCHEME_FORCE_DARK;
    adw_style_manager_set_color_scheme(adw_style_manager_get_default(), scheme);
}

} // namespace mtsync

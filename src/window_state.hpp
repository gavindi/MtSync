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
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <glib.h>

namespace mtsync {

// Main window geometry, restored on the next launch (#28). Kept apart from
// settings.json so that closing the window never rewrites the user's settings.
struct WindowState {
    int  width     = 1250;  // size when not maximized
    int  height    = 900;
    bool maximized = false;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WindowState, width, height, maximized)

inline std::filesystem::path window_state_file_path() {
    return std::filesystem::path(g_get_user_state_dir()) / "mtsync" / "window.json";
}

inline WindowState load_window_state() {
    try {
        std::ifstream f(window_state_file_path());
        if (!f) return {};
        auto state = nlohmann::json::parse(f).get<WindowState>();
        if (state.width <= 0 || state.height <= 0) {
            state.width  = WindowState{}.width;
            state.height = WindowState{}.height;
        }
        return state;
    } catch (...) { return {}; }
}

inline void save_window_state(const WindowState& state) {
    write_json_file(window_state_file_path(), nlohmann::json(state));
}

} // namespace mtsync

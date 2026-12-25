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

#include "rclone/rclone_manager.hpp"
#include <gtkmm.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace mtsync {

class BrowserPane;

// Modal dialog for choosing a folder (and optionally files in it) on the local
// filesystem or any configured remote.
class LocationPickerDialog : public Gtk::Window {
public:
    struct Options {
        std::string title;
        std::string start_path;          // opened first; empty = Local home
        bool        allow_files = false; // else only a folder can be chosen
        bool        local_only  = false; // hide the remotes
    };
    struct Location {
        std::string              path;      // folder: "/dir" or "remote:dir"
        std::vector<std::string> includes;  // filters for picked items; empty = whole folder
    };
    using SelectCallback = std::function<void(Location)>;

    LocationPickerDialog(rclone::RcloneManager& manager, const Options& options,
                         SelectCallback on_select);

private:
    SelectCallback m_on_select;
    bool           m_allow_files;
    BrowserPane*   m_pane       = nullptr;
    Gtk::Label*    m_preview    = nullptr;
    Gtk::Button*   m_select_btn = nullptr;

    // What Select would return now, or nullopt if nothing valid is selected
    std::optional<Location> current_location() const;
    void update_state();
    void on_select();
};

} // namespace mtsync

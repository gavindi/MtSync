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

#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <glib.h>

namespace mtsync {

// activity_log_retention_days value that turns the activity log off.
inline constexpr int kActivityLogOff = -1;

enum class Theme { System, Light, Dark };

// The first entry is also used for values that aren't recognised.
NLOHMANN_JSON_SERIALIZE_ENUM(Theme, {
    {Theme::System, "system"},
    {Theme::Light,  "light"},
    {Theme::Dark,   "dark"},
})

struct Settings {
    // General
    bool        start_daemon_on_login = false;
    bool        start_minimized       = false;
    bool        shutdown_daemon_on_close = false;
    // Appearance
    Theme       theme                 = Theme::System;
    bool        show_tooltips         = true;
    // Transfers
    std::string default_bandwidth     = "";
    bool        verify_checksums      = false;
    int         parallel_transfers    = 4;
    int         retries               = 0;
    int         watch_debounce_ms     = 2000;  // quiet period after last FS event before syncing
    int         watch_max_wait_ms     = 30000; // hard cap: force a run even under continuous storms
    // rclone
    std::string rclone_path           = "";
    std::string global_rclone_flags   = "";
    // Notifications
    bool        notify_on_start       = false;
    bool        notify_on_completion  = false;
    bool        notify_on_errors      = true;
    // Activity log
    int         activity_log_retention_days = 30;  // 0 = keep forever, kActivityLogOff = log nothing
    // Onboarding
    bool        show_welcome_on_startup = true;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings,
    start_daemon_on_login, start_minimized, shutdown_daemon_on_close,
    theme, show_tooltips,
    default_bandwidth, verify_checksums, parallel_transfers, retries,
    watch_debounce_ms, watch_max_wait_ms,
    rclone_path, global_rclone_flags,
    notify_on_start, notify_on_completion, notify_on_errors,
    activity_log_retention_days,
    show_welcome_on_startup)

inline std::filesystem::path settings_file_path() {
    return std::filesystem::path(g_get_user_config_dir()) / "mtsync" / "settings.json";
}

inline Settings load_settings() {
    auto path = settings_file_path();
    try {
        std::ifstream f(path);
        if (!f) return {};
        return nlohmann::json::parse(f).get<Settings>();
    } catch (...) { return {}; }
}

// Writes to a temporary file first, so a failed write leaves the old file intact.
// Never throws on filesystem errors: callers include GTK signal handlers.
inline void write_json_file(const std::filesystem::path& path, const nlohmann::json& data) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto tmp = path.parent_path() / (path.filename().string() + ".tmp");
    {
        std::ofstream f(tmp);
        if (!f) return;
        f << data.dump(2);
        f.close();
        if (!f) { std::filesystem::remove(tmp, ec); return; }
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) std::filesystem::remove(tmp, ec);
}

inline void save_settings(const Settings& s) {
    write_json_file(settings_file_path(), nlohmann::json(s));
}

} // namespace mtsync

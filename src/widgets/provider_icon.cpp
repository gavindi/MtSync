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

#include "widgets/provider_icon.hpp"
#include <adwaita.h>
#include <glib.h>
#include <unordered_map>

namespace mtsync {

namespace {

constexpr const char* kResourceBase = "/io/github/mtsync/provider-icons/";

// Resource files are named after the rclone type. These are the types whose
// name differs from their file (types with spaces, or a renamed backend).
const std::string& resource_name_for_type(const std::string& type) {
    static const std::unordered_map<std::string, std::string> aliases = {
        {"google photos",        "gphotos"},
        {"googlephotos",         "gphotos"},
        {"google cloud storage", "gcs"},
        {"premiumizeme",         "premiumize"},
    };
    auto it = aliases.find(type);
    return it != aliases.end() ? it->second : type;
}

bool resource_exists(const std::string& path) {
    GBytes* b = g_resources_lookup_data(path.c_str(),
                    G_RESOURCE_LOOKUP_FLAGS_NONE, nullptr);
    if (b) { g_bytes_unref(b); return true; }
    return false;
}

const char* symbolic_for_type(const std::string& type) {
    static const std::unordered_map<std::string, const char*> icons = {
        {"local",    "drive-harddisk-symbolic"},
        {"crypt",    "channel-secure-symbolic"},
        {"hasher",   "channel-secure-symbolic"},
        {"sftp",     "utilities-terminal-symbolic"},
        {"ftp",      "utilities-terminal-symbolic"},
        {"ftps",     "utilities-terminal-symbolic"},
        {"smb",      "folder-remote-symbolic"},
        {"webdav",   "folder-remote-symbolic"},
        {"http",     "web-browser-symbolic"},
        {"alias",    "folder-symbolic"},
        {"union",    "folder-symbolic"},
        {"combine",  "folder-symbolic"},
        {"cache",    "folder-symbolic"},
        {"chunker",  "folder-symbolic"},
        {"compress", "package-x-generic-symbolic"},
    };
    auto it = icons.find(type);
    return it != icons.end() ? it->second : "network-server-symbolic";
}

} // namespace

void set_provider_icon(Gtk::Image* img, const std::string& type) {
    if (!img) return;

    std::string lower = type;
    for (auto& c : lower) c = static_cast<char>(g_ascii_tolower(static_cast<guchar>(c)));

    const std::string base = kResourceBase + resource_name_for_type(lower);
    const bool dark = adw_style_manager_get_dark(adw_style_manager_get_default());

    if (dark && resource_exists(base + "-dark.svg")) {
        img->set_from_resource(base + "-dark.svg");
    } else if (resource_exists(base + ".svg")) {
        img->set_from_resource(base + ".svg");
    } else {
        img->set_from_icon_name(symbolic_for_type(lower));
    }
}

} // namespace mtsync

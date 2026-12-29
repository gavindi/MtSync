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

#include "sandbox.hpp"

#include <libintl.h>
#include <clocale>
#include <cstdlib>
#include <filesystem>
#include <string>

#ifndef GETTEXT_PACKAGE
#define GETTEXT_PACKAGE "mtsync"
#endif

#ifndef LOCALEDIR
#define LOCALEDIR "/usr/share/locale"
#endif

namespace mtsync {

// Folder with the translations. LOCALEDIR is an absolute path fixed at build
// time, but an AppImage or Snap is mounted somewhere else.
inline std::string locale_dir() {
    const char* root = sandbox::in_appimage() ? std::getenv("APPDIR")
                     : sandbox::in_snap()     ? std::getenv("SNAP")
                                              : nullptr;
    if (root) {
        auto bundled = std::filesystem::path(root) / "usr/share/locale";
        std::error_code ec;
        if (std::filesystem::exists(bundled, ec)) return bundled.string();
    }
    return LOCALEDIR;
}

inline void init_i18n() {
    setlocale(LC_ALL, "");
    bindtextdomain(GETTEXT_PACKAGE, locale_dir().c_str());
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);
}

} // namespace mtsync
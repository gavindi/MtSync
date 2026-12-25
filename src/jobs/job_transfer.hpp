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

// Job import/export: the file format and its validation. No GTK here.
//
// An export file looks like:
//   { "format": "mtsync-jobs", "version": 1, "app_version": "0.9.38",
//     "exported_at": "2026-12-17T10:00:00+00:00", "jobs": [ <Job>, ... ] }
// A raw jobs.json ({"jobs": [...]}, no "format") is accepted on import too.

#include "rclone/rclone_types.hpp"
#include <nlohmann/json.hpp>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace mtsync::jobs {

inline constexpr const char* kExportFormat  = "mtsync-jobs";
inline constexpr int         kExportVersion = 1;

// Random version-4 UUID used as a job ID.
std::string generate_uuid();

// Build an export document from the given jobs. Runtime state (running,
// active, last run times and status) is left out.
nlohmann::json export_jobs(const std::vector<rclone::Job>& jobs,
                           const std::string& app_version,
                           const std::string& exported_at);

struct ImportResult {
    std::vector<rclone::Job> jobs; // valid jobs, ready to add
    int invalid = 0;               // entries that were not valid jobs and were left out
};

// Parse and validate the text of an export file (or a raw jobs.json).
// Returns a translated error message when the file as a whole can't be used.
// Every returned job has a non-empty ID, unique within the result, no runtime
// state, and schedule, watch mode and mount at start-up turned off.
std::expected<ImportResult, std::string> parse_import(std::string_view text);

// Names of the rclone remotes a job's source and destination refer to
// ("gdrive" for "gdrive:Photos"). Local paths and on-the-fly remotes
// (":local:/x") give nothing.
std::vector<std::string> remotes_used(const rclone::Job& job);

} // namespace mtsync::jobs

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

#include "jobs/job_transfer.hpp"
#include <glibmm/i18n.h>
#include <algorithm>
#include <cstdio>
#include <random>
#include <set>

namespace mtsync::jobs {

using json = nlohmann::json;

namespace {

// Clear everything that describes a run rather than the job itself.
void clear_runtime_state(rclone::Job& job) {
    job.active      = false;
    job.running     = false;
    job.last_start.clear();
    job.last_run.clear();
    job.last_status.clear();
}

bool is_known_type(const json& type) {
    if (!type.is_string()) return false;
    const auto& s = type.get_ref<const std::string&>();
    return s == "sync" || s == "copy" || s == "move" || s == "mount";
}

bool is_nonempty_string(const json& obj, const char* key) {
    auto it = obj.find(key);
    return it != obj.end() && it->is_string() && !it->get_ref<const std::string&>().empty();
}

} // namespace

std::string generate_uuid() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::uniform_int_distribution<uint32_t> dis;

    auto r = [&]() { return dis(gen); };
    char buf[37];
    std::snprintf(buf, sizeof(buf), "%08x-%04x-%04x-%04x-%04x%08x",
        r(), r() & 0xFFFF, (r() & 0x0FFF) | 0x4000,
        (r() & 0x3FFF) | 0x8000, r() & 0xFFFF, r());
    return buf;
}

json export_jobs(const std::vector<rclone::Job>& jobs,
                 const std::string& app_version,
                 const std::string& exported_at) {
    json doc;
    doc["format"]      = kExportFormat;
    doc["version"]     = kExportVersion;
    doc["app_version"] = app_version;
    doc["exported_at"] = exported_at;
    doc["jobs"]        = json::array();
    for (auto job : jobs) {
        clear_runtime_state(job);
        json j = job;
        for (auto* key : {"active", "running", "last_start", "last_run", "last_status"})
            j.erase(key);
        doc["jobs"].push_back(std::move(j));
    }
    return doc;
}

std::expected<ImportResult, std::string> parse_import(std::string_view text) {
    json doc = json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded())
        return std::unexpected(std::string(_("The file is not valid JSON.")));
    if (!doc.is_object())
        return std::unexpected(std::string(_("The file is not a Mt. Sync jobs file.")));

    if (auto it = doc.find("format"); it != doc.end()) {
        if (!it->is_string() || it->get_ref<const std::string&>() != kExportFormat)
            return std::unexpected(std::string(_("The file is not a Mt. Sync jobs file.")));
        auto ver = doc.find("version");
        if (ver == doc.end() || !ver->is_number_integer() || ver->get<int>() < 1)
            return std::unexpected(std::string(_("The file is not a Mt. Sync jobs file.")));
        if (ver->get<int>() > kExportVersion)
            return std::unexpected(std::string(
                _("The file was made by a newer version of Mt. Sync. Update Mt. Sync to import it.")));
    }

    auto jobs_it = doc.find("jobs");
    if (jobs_it == doc.end() || !jobs_it->is_array())
        return std::unexpected(std::string(_("The file is not a Mt. Sync jobs file.")));

    ImportResult result;
    std::set<std::string> seen_ids;
    for (const auto& entry : *jobs_it) {
        // Check the type before converting: the enum conversion maps any
        // unknown value to Sync, which deletes files at the destination.
        if (!entry.is_object()
            || !is_known_type(entry.value("type", json{}))
            || !is_nonempty_string(entry, "source")
            || !is_nonempty_string(entry, "destination")) {
            ++result.invalid;
            continue;
        }

        rclone::Job job;
        try {
            job = entry.get<rclone::Job>();
        } catch (const json::exception&) {
            ++result.invalid; // a field has the wrong type
            continue;
        }

        clear_runtime_state(job);
        job.schedule_enabled = false;
        job.watch_enabled    = false;
        job.mount_at_startup = false;

        if (job.id.empty() || seen_ids.contains(job.id))
            job.id = generate_uuid();
        seen_ids.insert(job.id);

        result.jobs.push_back(std::move(job));
    }

    if (result.jobs.empty() && result.invalid == 0)
        return std::unexpected(std::string(_("The file contains no jobs.")));
    if (result.jobs.empty())
        return std::unexpected(std::string(_("The file contains no valid jobs.")));
    return result;
}

std::vector<std::string> remotes_used(const rclone::Job& job) {
    std::vector<std::string> names;
    for (const auto* path : {&job.source, &job.destination}) {
        // A remote path is "name:rest" with no '/' before the colon.
        // Leading ':' is an on-the-fly backend, not a configured remote.
        auto colon = path->find(':');
        if (colon == std::string::npos || colon == 0) continue;
        auto slash = path->find('/');
        if (slash != std::string::npos && slash < colon) continue;
        auto name = path->substr(0, colon);
        if (std::find(names.begin(), names.end(), name) == names.end())
            names.push_back(std::move(name));
    }
    return names;
}

} // namespace mtsync::jobs

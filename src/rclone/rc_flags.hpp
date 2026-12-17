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
#include <string>
#include <unordered_map>
#include <vector>

namespace mtsync::rclone {

// One rclone global option, as rclone's options/info RC call describes it.
struct RcOption {
    std::string block;  // "main" goes in _config, "filter" in _filter; others can't be set per job
    std::string field;  // Go struct field, e.g. "UseListR" for --fast-list
    std::string type;   // options/info type: bool, int, Duration, stringArray, ...
};

// Maps rclone command-line flags to the RC request fields that carry them.
//
// Jobs run over rclone's RC API, which takes options as JSON objects
// (_config, _filter) keyed by Go field name, not as command-line flags. Field
// names don't always follow the flag (--fast-list is UseListR, --include is
// IncludeRule in _filter), and rclone ignores unknown keys without an error,
// so a guessed name silently does nothing.
class RcFlagTable {
public:
    // Built from rclone's reply to options/info. Empty if the reply has no
    // main block.
    static RcFlagTable from_options_info(const nlohmann::json& info);

    // Built-in copy of rclone 1.69's table, for rclone versions without
    // options/info (added in 1.69) and for jobs that run before it loads.
    static const RcFlagTable& fallback();

    bool empty() const { return m_options.empty(); }

    // name as typed on the command line, without the dashes: "fast-list"
    const RcOption* find(const std::string& name) const;

    // Long name for a one-letter flag: 'c' gives "checksum". Empty if none.
    std::string long_name(char short_flag) const;

private:
    void add(std::string name, RcOption option, char short_flag);

    std::unordered_map<std::string, RcOption> m_options;  // keyed by name with dashes
    std::unordered_map<char, std::string> m_short;
};

// Adds the rclone flags in `flags` (whitespace-separated, as typed in the
// job's or Settings' extra-flags field) to an RC request body: main options
// go in opts["_config"], filter options in opts["_filter"].
//
// A single-value option that is already in `opts` when the call starts is
// kept, so callers apply the highest-priority source first. Within one call
// the last occurrence wins, as on rclone's command line. List options
// (--include, --exclude, ...) are appended.
//
// A value that can't be converted to the option's type is passed as text, so
// rclone rejects it and the job fails instead of running without it.
//
// Returns one message per flag that couldn't be applied.
std::vector<std::string> apply_rc_flags(const RcFlagTable& table,
                                        const std::string& flags,
                                        nlohmann::json& opts);

} // namespace mtsync::rclone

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

#include "rc_flags.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <optional>
#include <set>
#include <sstream>

namespace mtsync::rclone {

using json = nlohmann::json;

namespace {

struct FallbackRow {
    const char* name;
    const char* block;
    const char* field;
    const char* type;
    char short_flag;
};

constexpr FallbackRow kFallback[] = {
#include "rc_flags_fallback.inc"
};

// Blocks whose options are read from options/info. Only main and filter can
// be set per job; the others are known so their flags get a clear warning.
constexpr const char* kBlocks[] = {"main", "filter", "log", "rc", "mount", "vfs"};

bool applies_to_jobs(const RcOption& o) {
    return o.block == "main" || o.block == "filter";
}

// rclone accepts --fast_list as well as --fast-list.
std::string with_dashes(std::string s) {
    std::ranges::replace(s, '_', '-');
    return s;
}

std::string string_field(const json& o, const char* key) {
    auto it = o.find(key);
    return it != o.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

// Go's strconv.ParseBool, which rclone's flag parser uses.
std::optional<bool> parse_bool(const std::string& v) {
    if (v == "1" || v == "t" || v == "T" || v == "true" || v == "TRUE" || v == "True")
        return true;
    if (v == "0" || v == "f" || v == "F" || v == "false" || v == "FALSE" || v == "False")
        return false;
    return std::nullopt;
}

std::optional<int64_t> parse_int(const std::string& v) {
    int64_t n = 0;
    auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), n);
    if (ec != std::errc{} || end != v.data() + v.size()) return std::nullopt;
    return n;
}

std::optional<double> parse_float(const std::string& v) {
    if (v.empty() || std::isspace(static_cast<unsigned char>(v.front()))) return std::nullopt;
    char* end = nullptr;
    double d = std::strtod(v.c_str(), &end);
    if (end != v.c_str() + v.size() || !std::isfinite(d)) return std::nullopt;
    return d;
}

// rclone's duration syntax, in nanoseconds. Go durations ("1h30m", "1.5s",
// "300ms"), or a single number followed by rclone's extra units d, w, M (30
// days) or y (365 days), or a bare number of seconds.
std::optional<int64_t> parse_duration_ns(const std::string& v) {
    if (v.empty()) return std::nullopt;
    if (auto secs = parse_float(v)) return std::llround(*secs * 1e9);

    static constexpr std::pair<std::string_view, double> kExtra[] = {
        {"d", 86400e9}, {"w", 7 * 86400e9}, {"M", 30 * 86400e9}, {"y", 365 * 86400e9}};
    for (auto [unit, mult] : kExtra) {
        if (v.size() > unit.size() && v.ends_with(unit)) {
            if (auto n = parse_float(v.substr(0, v.size() - unit.size())))
                return std::llround(*n * mult);
        }
    }

    // Longer units first, so "ms" isn't read as "m".
    static constexpr std::pair<std::string_view, double> kGo[] = {
        {"ns", 1}, {"us", 1e3}, {"µs", 1e3}, {"ms", 1e6}, {"s", 1e9}, {"m", 60e9}, {"h", 3600e9}};
    double total = 0;
    size_t i = 0;
    while (i < v.size()) {
        size_t start = i;
        while (i < v.size() && (std::isdigit(static_cast<unsigned char>(v[i])) || v[i] == '.')) ++i;
        auto n = parse_float(v.substr(start, i - start));
        if (!n) return std::nullopt;
        bool matched = false;
        for (auto [unit, mult] : kGo) {
            if (std::string_view(v).substr(i).starts_with(unit)) {
                total += *n * mult;
                i += unit.size();
                matched = true;
                break;
            }
        }
        if (!matched) return std::nullopt;
    }
    return std::llround(total);
}

// Converts a flag's text to the JSON rclone expects for the option's type.
// Text that doesn't convert is returned as is, for rclone to reject.
json convert(const RcOption& o, const std::string& value) {
    const auto& t = o.type;
    if (t == "bool") {
        if (auto b = parse_bool(value)) return *b;
    } else if (t == "int" || t == "int64") {
        if (auto n = parse_int(value)) return *n;
    } else if (t == "float64") {
        if (auto d = parse_float(value)) return *d;
    } else if (t == "Duration") {
        // _config's time.Duration fields reject "15s"; nanoseconds work for
        // those and for _filter's ages alike.
        if (auto ns = parse_duration_ns(value)) return *ns;
    } else if (t == "SpaceSepList") {
        return json::array({value});
    }
    return value;
}

// rclone's DeleteMode values: off, before, during, after.
int delete_mode(const std::string& name) {
    if (name == "delete-before") return 1;
    if (name == "delete-during") return 2;
    if (name == "delete-after")  return 3;
    return 0;
}

} // namespace

void RcFlagTable::add(std::string name, RcOption option, char short_flag) {
    name = with_dashes(std::move(name));
    if (short_flag) m_short.emplace(short_flag, name);
    // Blocks are added main and filter first, so they keep a shared name.
    m_options.emplace(std::move(name), std::move(option));
}

RcFlagTable RcFlagTable::from_options_info(const json& info) {
    RcFlagTable table;
    if (!info.is_object() || !info.contains("main")) return table;
    for (const char* block : kBlocks) {
        auto it = info.find(block);
        if (it == info.end() || !it->is_array()) continue;
        bool settable = std::string_view(block) == "main" || std::string_view(block) == "filter";
        for (const auto& o : *it) {
            if (!o.is_object()) continue;
            std::string name = string_field(o, "Name");
            if (name.empty()) continue;
            std::string short_opt = string_field(o, "ShortOpt");
            RcOption option{block,
                            settable ? string_field(o, "FieldName") : std::string{},
                            settable ? string_field(o, "Type") : std::string{}};
            table.add(std::move(name), std::move(option),
                      short_opt.size() == 1 ? short_opt[0] : '\0');
        }
    }
    return table;
}

const RcFlagTable& RcFlagTable::fallback() {
    static const RcFlagTable table = [] {
        RcFlagTable t;
        for (const auto& row : kFallback)
            t.add(row.name, RcOption{row.block, row.field, row.type}, row.short_flag);
        return t;
    }();
    return table;
}

const RcOption* RcFlagTable::find(const std::string& name) const {
    auto it = m_options.find(with_dashes(name));
    return it == m_options.end() ? nullptr : &it->second;
}

std::string RcFlagTable::long_name(char short_flag) const {
    auto it = m_short.find(short_flag);
    return it == m_short.end() ? std::string{} : it->second;
}

std::vector<std::string> apply_rc_flags(const RcFlagTable& table,
                                        const std::string& flags,
                                        json& opts) {
    std::vector<std::string> warnings;

    std::vector<std::string> tokens;
    {
        std::istringstream iss(flags);
        std::string tok;
        while (iss >> tok) tokens.push_back(std::move(tok));
    }

    // Single-value options set by this call. Those may be overwritten by a
    // later flag in the same call; anything else already in opts came from a
    // higher-priority source and is kept.
    std::set<std::string> set_here;

    auto set_option = [&](const std::string& name, const RcOption& o, const json& value) {
        json& block = opts[o.block == "main" ? "_config" : "_filter"];
        // --metadata-include etc. use the same field names as the file rules,
        // inside _filter's MetaRules.
        bool meta = o.block == "filter" && name.starts_with("metadata-");
        json& target = meta ? block["MetaRules"] : block;
        if (o.type == "stringArray") {
            json& list = target[o.field];
            if (!list.is_array()) list = json::array();
            list.push_back(value);
            return;
        }
        std::string key = o.block + (meta ? ".MetaRules." : ".") + o.field;
        if (target.contains(o.field) && !set_here.contains(key)) return;
        target[o.field] = value;
        set_here.insert(key);
    };

    auto next_value = [&](size_t& i) -> std::optional<std::string> {
        if (i + 1 < tokens.size()) return tokens[++i];
        return std::nullopt;
    };

    // Skips the value after a flag that isn't applied, so it isn't reported
    // as a stray word as well.
    auto skip_value = [&](size_t& i, const RcOption* o, bool has_inline_value) {
        if (has_inline_value || (o && o->type == "bool")) return;
        if (i + 1 < tokens.size() && !tokens[i + 1].starts_with('-')) ++i;
    };

    for (size_t i = 0; i < tokens.size(); ++i) {
        const std::string& tok = tokens[i];

        if (tok.size() > 2 && tok.starts_with("--")) {
            std::string name = tok.substr(2);
            std::optional<std::string> value;
            if (auto eq = name.find('='); eq != std::string::npos) {
                value = name.substr(eq + 1);
                name.resize(eq);
            }
            name = with_dashes(std::move(name));

            if (int mode = delete_mode(name)) {
                auto on = value ? parse_bool(*value) : std::optional<bool>(true);
                if (!on) {
                    warnings.push_back(std::format(
                        "--{} not applied: its value must be true or false", name));
                } else if (*on) {
                    static const RcOption kDeleteMode{"main", "DeleteMode", "int"};
                    set_option(name, kDeleteMode, mode);
                }
                continue;
            }

            const RcOption* o = table.find(name);
            if (!o) {
                warnings.push_back(std::format(
                    "--{} not applied: rclone has no global option by that name. "
                    "Set backend options (such as --drive-...) on the remote instead", name));
                skip_value(i, nullptr, value.has_value());
                continue;
            }
            if (!applies_to_jobs(*o)) {
                warnings.push_back(std::format(
                    "--{} not applied: it is a {} option and has no effect on Sync, Copy or Move jobs",
                    name, o->block));
                skip_value(i, o, value.has_value());
                continue;
            }
            if (!value && o->type != "bool") {
                value = next_value(i);
                if (!value) {
                    warnings.push_back(std::format("--{} not applied: it needs a value", name));
                    continue;
                }
            }
            set_option(name, *o, value ? convert(*o, *value) : json(true));

        } else if (tok.size() > 1 && tok[0] == '-' && tok[1] != '-') {
            // One or more one-letter flags: -c, -cu, -f "+ *.txt"
            for (size_t k = 1; k < tok.size(); ++k) {
                char c = tok[k];
                std::string name = table.long_name(c);
                const RcOption* o = name.empty() ? nullptr : table.find(name);
                if (!o) {
                    warnings.push_back(std::format(
                        "-{} not applied: rclone has no one-letter option -{} that a job can use", c, c));
                    continue;
                }
                if (!applies_to_jobs(*o)) {
                    warnings.push_back(std::format(
                        "-{} (--{}) not applied: it is a {} option and has no effect on Sync, Copy or Move jobs",
                        c, name, o->block));
                    if (o->type != "bool") break;
                    continue;
                }
                if (o->type == "bool") {
                    set_option(name, *o, true);
                    continue;
                }
                // A one-letter option that takes a value uses the rest of the
                // word (-fVALUE, -f=VALUE) or the next word.
                std::string rest = tok.substr(k + 1);
                if (rest.starts_with('=')) rest.erase(0, 1);
                std::optional<std::string> value = rest.empty() ? next_value(i) : rest;
                if (!value)
                    warnings.push_back(std::format("-{} not applied: it needs a value", c));
                else
                    set_option(name, *o, convert(*o, *value));
                break;
            }

        } else {
            warnings.push_back(std::format("\"{}\" not applied: it is not a flag", tok));
        }
    }

    return warnings;
}

} // namespace mtsync::rclone

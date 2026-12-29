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

#include <sstream>
#include <string>
#include <vector>

// Splits rclone's option help into the pieces that are translated. Used by the
// remote editor and by po/extract-rclone-help.cpp, which lists those pieces for
// translators, so both always agree on the text to look up. No GTK or GLib here.
namespace mtsync::option_help {

inline bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
inline bool is_alnum(char c) {
    return is_upper(c) || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

// Joins wrapped lines and collapses runs of whitespace
inline std::string collapse_whitespace(const std::string& text) {
    std::istringstream in(text);
    std::string out, word;
    while (in >> word) {
        if (!out.empty()) out += ' ';
        out += word;
    }
    return out;
}

// Whether a line is a heading rather than the start of a wrapped sentence, as in
// "Client Id\nSetting your own is recommended."
inline bool is_heading(const std::string& line, const std::string& next) {
    constexpr size_t wrapped_line_length = 60;  // shorter lines weren't cut by wrapping
    return !line.empty() && line.size() < wrapped_line_length && is_alnum(line.back()) &&
           is_upper(next.front());
}

// The first paragraph of rclone's help for an option, or only its first
// sentence if the paragraph is long. Untranslated.
inline std::string short_description(const std::string& help) {
    constexpr size_t max_length = 160;

    std::istringstream in(help);
    std::string text, line, previous;
    while (std::getline(in, line)) {
        line = collapse_whitespace(line);
        if (line.empty()) {
            if (text.empty()) continue;
            break;
        }
        if (!text.empty()) {
            if (is_heading(previous, line)) break;
            text += ' ';
        }
        text += line;
        previous = line;
    }
    if (text.size() <= max_length) return text;

    for (auto pos = text.find(". "); pos != std::string::npos; pos = text.find(". ", pos + 1)) {
        // A capital letter must follow, so "e.g. this" doesn't end a sentence
        if (is_upper(text[pos + 2])) return text.substr(0, pos + 1);
    }
    return text;
}

// The paragraphs of rclone's help, with a heading as a paragraph of its own.
// Wrapped lines are joined, but line breaks are kept in a paragraph that has a
// list or indented lines.
inline std::vector<std::string> paragraphs(const std::string& help) {
    std::vector<std::string> out;
    std::string current;
    bool keep_lines = false;
    auto finish = [&] {
        if (!current.empty()) out.push_back(keep_lines ? current : collapse_whitespace(current));
        current.clear();
        keep_lines = false;
    };

    std::istringstream in(help);
    std::string line;
    while (std::getline(in, line)) {
        auto end = line.find_last_not_of(" \t\r");
        if (end == std::string::npos) {
            finish();
            continue;
        }
        line.resize(end + 1);
        if (out.empty() && is_heading(current, line)) finish();
        if (line[0] == ' ' || line[0] == '\t' || line.starts_with("- ")) keep_lines = true;
        if (!current.empty()) current += '\n';
        current += line;
    }
    finish();
    return out;
}

// Whether every line is indented: a command or sample, which isn't translated
inline bool is_code(const std::string& paragraph) {
    std::istringstream in(paragraph);
    std::string line;
    while (std::getline(in, line))
        if (line[0] != ' ' && line[0] != '\t') return false;
    return true;
}

} // namespace mtsync::option_help

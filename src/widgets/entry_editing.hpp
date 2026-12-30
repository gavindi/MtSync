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

#include <adwaita.h>
#include <charconv>
#include <gtkmm/widget.h>
#include <optional>
#include <string>

// Shared behaviour for forms made of AdwEntryRows: Enter, or a click outside
// the text rows, ends editing by dropping keyboard focus. What happens then
// (saving, validating) is up to the form, on focus-leave.

namespace mtsync {

inline std::string trimmed(const std::string& s) {
    const char* ws = " \t\n\r\f\v";
    auto first = s.find_first_not_of(ws);
    if (first == std::string::npos) return {};
    auto last = s.find_last_not_of(ws);
    return s.substr(first, last - first + 1);
}

// Whole-string integer parse: "12abc", "", "1.5" and overflow are rejected.
inline std::optional<int> parse_int(const std::string& s) {
    int v = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

// Enter in the row drops its focus. Works for password rows too.
inline void end_editing_on_enter(Gtk::Widget* row) {
    g_signal_connect(row->gobj(), "entry-activated",
        G_CALLBACK(+[](AdwEntryRow* r, gpointer) {
            if (auto* root = gtk_widget_get_root(GTK_WIDGET(r)))
                gtk_root_set_focus(root, nullptr);
        }), nullptr);
}

// Clicking anywhere on the page that isn't a text row ends editing. GTK
// doesn't move focus on clicks on blank space, labels or group titles, so
// without this the focus outline stays on the last edited row. The gesture
// runs in the capture phase and never claims the click, so switches and
// other widgets still receive it.
inline void end_editing_on_click_away(GtkWidget* page) {
    auto* click = gtk_gesture_click_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(click), GTK_PHASE_CAPTURE);
    g_signal_connect(click, "pressed",
        G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, gpointer) {
            auto* page = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
            auto* picked = gtk_widget_pick(page, x, y, GTK_PICK_DEFAULT);
            if (picked && gtk_widget_get_ancestor(picked, ADW_TYPE_ENTRY_ROW))
                return;  // clicked into a text row: normal focus handling
            auto* root = gtk_widget_get_root(page);
            auto* focus = root ? gtk_root_get_focus(root) : nullptr;
            if (focus && gtk_widget_get_ancestor(focus, ADW_TYPE_ENTRY_ROW)
                      && gtk_widget_is_ancestor(focus, page))
                gtk_root_set_focus(root, nullptr);
        }), nullptr);
    gtk_widget_add_controller(page, GTK_EVENT_CONTROLLER(click));
}

} // namespace mtsync

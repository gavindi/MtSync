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

#include <gtkmm.h>

namespace mtsync {

// Shows or hides tooltips in every window of the app. GTK4 has no setting for
// this, so they are hidden with CSS. The tooltip text stays set on the widgets,
// where screen readers use it to describe icon-only buttons.
// Needs an open display.
inline void set_tooltips_visible(bool visible) {
    static Glib::RefPtr<Gtk::CssProvider> hide_css;
    auto display = Gdk::Display::get_default();
    if (!display || visible == !hide_css) return;

    if (visible) {
        Gtk::StyleContext::remove_provider_for_display(display, hide_css);
        hide_css.reset();
    } else {
        hide_css = Gtk::CssProvider::create();
        hide_css->load_from_data("tooltip { opacity: 0; }");
        Gtk::StyleContext::add_provider_for_display(
            display, hide_css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
}

} // namespace mtsync

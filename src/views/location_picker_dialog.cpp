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

#include "views/location_picker_dialog.hpp"
#include "widgets/adw_wrapper.hpp"
#include "widgets/browser_pane.hpp"
#include <format>
#include <glibmm/i18n.h>

namespace mtsync {

// Filter matching one item of the chosen folder. Anchored so "a.txt" doesn't
// also match "sub/a.txt". The job dialog's filter field is split on whitespace,
// so whitespace in a name becomes "?" (any one character).
static std::string include_pattern(const std::string& name, bool is_dir) {
    auto pattern = "/" + BrowserPane::escape_glob(name);
    for (char& c : pattern)
        if (std::string_view(" \t\n\v\f\r").contains(c)) c = '?';
    return is_dir ? pattern + "/**" : pattern;
}

LocationPickerDialog::LocationPickerDialog(rclone::RcloneManager& manager,
                                           const Options& options,
                                           SelectCallback on_select)
    : m_on_select(std::move(on_select)), m_allow_files(options.allow_files) {
    set_title(options.title);
    set_default_size(760, 560);
    set_modal(true);
    set_destroy_with_parent(true);

    auto* outer = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 0);
    adw::window_set_content(*this, adw::header_bar(), outer);

    m_pane = Gtk::make_managed<BrowserPane>(manager);
    m_pane->set_start_location(options.start_path);
    if (options.local_only) m_pane->set_local_only();
    outer->append(*m_pane);

    auto* bar = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 12);
    bar->set_margin(12);
    outer->append(*bar);

    m_preview = Gtk::make_managed<Gtk::Label>();
    m_preview->set_xalign(0.0f);
    m_preview->set_hexpand(true);
    m_preview->set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    bar->append(*m_preview);

    auto* cancel_btn = Gtk::make_managed<Gtk::Button>(_("Cancel"));
    cancel_btn->signal_clicked().connect([this]() { close(); });
    bar->append(*cancel_btn);

    m_select_btn = Gtk::make_managed<Gtk::Button>(_("Select"));
    m_select_btn->add_css_class("suggested-action");
    m_select_btn->signal_clicked().connect(
        sigc::mem_fun(*this, &LocationPickerDialog::on_select));
    bar->append(*m_select_btn);

    m_pane->signal_state_changed.connect(
        sigc::mem_fun(*this, &LocationPickerDialog::update_state));
    update_state();
}

std::optional<LocationPickerDialog::Location> LocationPickerDialog::current_location() const {
    if (!m_pane->is_ready()) return std::nullopt;
    Location loc{m_pane->get_current_rclone_path(), {}};
    auto selected = m_pane->get_selected_files();
    if (selected.empty()) return loc;
    if (selected.size() == 1 && selected[0]->property_is_dir.get_value()) {
        loc.path = BrowserPane::join_rclone_path(
            loc.path, std::string(selected[0]->property_name.get_value()));
        return loc;
    }
    if (!m_allow_files) return std::nullopt;
    for (auto& f : selected)
        loc.includes.push_back(include_pattern(
            std::string(f->property_name.get_value()), f->property_is_dir.get_value()));
    return loc;
}

void LocationPickerDialog::update_state() {
    auto loc = current_location();
    m_select_btn->set_sensitive(loc.has_value());
    if (!loc) {
        m_preview->set_text(m_pane->is_ready() ? _("Select a single folder") : "");
    } else if (loc->includes.empty()) {
        m_preview->set_text(loc->path);
    } else {
        int n = static_cast<int>(loc->includes.size());
        m_preview->set_text(std::vformat(
            ngettext("{} selected item in {}", "{} selected items in {}", n),
            std::make_format_args(n, loc->path)));
    }
    m_preview->set_tooltip_text(m_preview->get_text());
}

void LocationPickerDialog::on_select() {
    auto loc = current_location();
    if (!loc) return;
    if (m_on_select) m_on_select(std::move(*loc));
    close();
}

} // namespace mtsync

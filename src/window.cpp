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

#include "window.hpp"
#include "window_state.hpp"
#include "widgets/adw_wrapper.hpp"
#include <glibmm/i18n.h>

namespace mtsync {

MtSyncWindow::MtSyncWindow(rclone::RcloneManager& manager, DaemonProxy* daemon_proxy,
                           Settings& settings)
    : m_settings(settings)
    , m_daemon_proxy(daemon_proxy)
    , m_remotes_view(manager)
    , m_job_view(manager, daemon_proxy)
    , m_browser_view(manager)
    , m_settings_view(m_settings)
    , m_about_view(manager, daemon_proxy, m_settings) {
    set_title("Mt. Sync");
    const auto state = load_window_state();
    set_default_size(state.width, state.height);
    if (state.maximized) maximize();
    set_icon_name("com.mtsync.MtSync");

    // Bundled fallbacks for icons the user's icon theme lacks (#3)
    Gtk::IconTheme::get_for_display(Gdk::Display::get_default())
        ->add_resource_path("/io/github/mtsync/symbolic-icons");

    // CSS for view switcher tab styling. The background is fixed, so the text
    // colour must be too: the light theme's dark text is unreadable on it (#3).
    auto css = Gtk::CssProvider::create();
    // The colour libadwaita uses for its own focus outlines. Since 1.6 that is a
    // CSS variable, which can be a different shade from @accent_color.
    const std::string focus_color = adw_get_minor_version() >= 6
        ? "color-mix(in srgb, var(--accent-color) 50%, transparent)"
        : "alpha(@accent_color, 0.5)";
    css->load_from_data(
        "viewswitcher button:checked {\n"
        "    background-color: #1a5276;\n"
        "    color: white;\n"
        "}\n"
        "viewswitcher button:checked:hover {\n"
        "    background-color: #216694;\n"
        "}\n"
        // libadwaita's rule for rows nested in an expander overrides the focus
        // outline of entry rows, so restore it (#31).
        "row.expander list.nested > row.entry.focused {\n"
        "    outline: 2px solid " + focus_color + ";\n"
        "    outline-offset: -1px;\n"
        "}\n"
        // GTK centres a placeholder in the whole entry row, over the title. Move
        // it down to the text line, by half the height of the title and the gap
        // below it. A margin would make the row taller (#31).
        "row.entry text > placeholder {\n"
        "    transform: translateY(calc(0.57em + 1.5px));\n"
        "}\n"
    );
    Gtk::StyleContext::add_provider_for_display(
        Gdk::Display::get_default(), css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    m_view_stack = adw::view_stack_new();

    auto* page1 = adw::view_stack_add_titled(
        m_view_stack, &m_browser_view, "browser", _("Browse"));
    adw_view_stack_page_set_icon_name(page1, "folder-symbolic");

    auto* page2 = adw::view_stack_add_titled(
        m_view_stack, &m_job_view, "jobs", _("Jobs"));
    adw_view_stack_page_set_icon_name(page2, "emblem-synchronizing-symbolic");

    auto* page3 = adw::view_stack_add_titled(
        m_view_stack, &m_remotes_view, "backends", _("Remotes"));
    adw_view_stack_page_set_icon_name(page3, "network-server-symbolic");

    auto* page4 = adw::view_stack_add_titled(
        m_view_stack, &m_settings_view, "settings", _("Settings"));
    adw_view_stack_page_set_icon_name(page4, "preferences-other-symbolic");

    auto* page5 = adw::view_stack_add_titled(
        m_view_stack, &m_about_view, "about", _("About"));
    adw_view_stack_page_set_icon_name(page5, "help-about-symbolic");

    auto* switcher = adw::view_switcher(m_view_stack);
    // The header bar carries the window buttons and is the window's only
    // title bar. An invisible titlebar widget stops GTK drawing its default
    // one above it (the same thing AdwApplicationWindow does internally).
    auto* header = adw::header_bar();
    adw::header_bar_set_title_widget(header, switcher);

    // Small app logo at the start of the header bar.
    auto* logo = Gtk::make_managed<Gtk::Image>();
    logo->set_from_resource("/io/github/mtsync/icons/application.png");
    logo->set_pixel_size(24);
    logo->set_margin_start(6);
    logo->set_tooltip_text("Mt. Sync");
    adw::header_bar_pack_start(header, logo);

    auto* no_titlebar = Gtk::make_managed<Gtk::Box>();
    no_titlebar->set_visible(false);
    set_titlebar(*no_titlebar);

    // Toast overlay wraps the view stack
    m_toast_overlay = adw::toast_overlay();
    adw::toast_overlay_set_child(m_toast_overlay, adw::view_stack_widget(m_view_stack));

    auto* toolbar = adw::toolbar_view();
    adw::toolbar_view_add_top_bar(toolbar, header);
    adw::toolbar_view_set_content(toolbar, m_toast_overlay);

    set_child(*toolbar);

    m_browser_view.signal_job_created.connect(
        sigc::mem_fun(m_job_view, &JobView::add_job));
    m_browser_view.signal_job_saved.connect(
        sigc::mem_fun(m_job_view, &JobView::add_job_no_run));
    m_job_view.signal_open_log_settings.connect([this]() {
        adw_view_stack_set_visible_child_name(m_view_stack, "settings");
        m_settings_view.focus_log_retention();
    });

    signal_close_request().connect([this]() -> bool {
        // The default size follows manual resizes, and keeps the un-maximized
        // size while the window is maximized.
        WindowState state;
        get_default_size(state.width, state.height);
        state.maximized = is_maximized();
        save_window_state(state);

        if (m_settings.shutdown_daemon_on_close && m_daemon_proxy)
            m_daemon_proxy->quit();
        return false;
    }, false);
}

} // namespace mtsync

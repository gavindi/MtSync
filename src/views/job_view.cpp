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

#include "views/job_view.hpp"
#include "views/job_edit_view.hpp"
#include "views/log_view_dialog.hpp"
#include "log/activity_log.hpp"
#include "rclone/cron_utils.hpp"
#include "rclone/rclone_manager.hpp"
#include "widgets/adw_wrapper.hpp"
#include <glibmm/i18n.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <deque>
#include <algorithm>
#include <format>
#include <regex>
#include <string_view>

namespace mtsync {

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

std::string last_path_component(const std::string& rclone_path) {
    auto colon = rclone_path.find(':');
    std::string path_part = (colon != std::string::npos)
        ? rclone_path.substr(colon + 1)
        : rclone_path;

    // Strip trailing slashes
    while (path_part.size() > 1 && path_part.back() == '/')
        path_part.pop_back();

    if (path_part.empty())
        return (colon != std::string::npos) ? rclone_path.substr(0, colon) : "/";

    return fs::path(path_part).filename().string();
}

std::string job_display_name(const rclone::Job& job) {
    return last_path_component(job.source) + " → " + last_path_component(job.destination);
}

// Translate a job's stored (English) last_status code at display time.
const char* translate_status(const std::string& status) {
    if (status == "success") return _("success");
    if (status == "error")   return _("error");
    if (status == "stopped") return _("stopped");
    if (status == "running") return _("running");
    return status.c_str();
}

const char* type_icon(rclone::JobType t) {
    switch (t) {
        case rclone::JobType::Sync:  return "emblem-synchronizing-symbolic";
        case rclone::JobType::Copy:  return "edit-copy-symbolic";
        case rclone::JobType::Move:  return "document-send-symbolic";
        case rclone::JobType::Mount: return "drive-harddisk-symbolic";
    }
    return "dialog-question-symbolic";
}

// Whether a log line starts an entry ("[YYYY-MM-DD HH:MM:SS] STATE   ID [TYPE] …")
// rather than continuing the text of the one before it.
bool is_log_entry_start(std::string_view line) {
    return line.size() > 21 && line[0] == '[' && line[20] == ']';
}

// Cheaper than the full regex, as a filtered refresh checks the whole log file.
bool log_entry_is_for_job(std::string_view line, std::string_view job_id) {
    auto pos = line.find_first_not_of(' ', 21);           // state
    if (pos == std::string_view::npos) return false;
    pos = line.find(' ', pos);
    if (pos == std::string_view::npos) return false;
    pos = line.find_first_not_of(' ', pos);               // job id
    if (pos == std::string_view::npos) return false;
    return line.substr(pos, line.find(' ', pos) - pos) == job_id;
}

} // namespace

JobView::JobView(rclone::RcloneManager& manager, DaemonProxy* daemon_proxy)
    : Gtk::Box(Gtk::Orientation::VERTICAL)
    , m_manager(manager)
    , m_daemon_proxy(daemon_proxy)
    , m_paned(Gtk::Orientation::VERTICAL) {

    auto config_dir = fs::path(g_get_user_config_dir()) / "mtsync";
    fs::create_directories(config_dir);
    m_config_path = (config_dir / "jobs.json").string();

    m_scroll.set_vexpand(true);
    m_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroll.set_size_request(-1, 150);

    auto* clamp = Glib::wrap(GTK_WIDGET(adw_clamp_new()));
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp->gobj()), 600);
    clamp->set_margin_top(24);
    clamp->set_margin_bottom(24);
    clamp->set_margin_start(12);
    clamp->set_margin_end(12);
    m_scroll.set_child(*clamp);

    auto* groups_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 12);

    auto* header_group = adw::preferences_group();
    adw::preferences_group_set_title(header_group, _("Jobs"));
    auto* add_btn = Gtk::make_managed<Gtk::Button>();
    add_btn->set_icon_name("list-add-symbolic");
    add_btn->add_css_class("flat");
    add_btn->add_css_class("circular");
    add_btn->set_tooltip_text(_("Add a new sync, copy, move, or mount job"));
    add_btn->signal_clicked().connect(sigc::mem_fun(*this, &JobView::show_add_form));

    m_job_actions = Gio::SimpleActionGroup::create();
    m_job_actions->add_action("import", sigc::mem_fun(*this, &JobView::on_import_jobs));
    m_job_actions->add_action("export", sigc::mem_fun(*this, &JobView::on_export_jobs));
    insert_action_group("jobs", m_job_actions);

    auto menu = Gio::Menu::create();
    menu->append(_("Import Jobs…"), "jobs.import");
    menu->append(_("Export Jobs…"), "jobs.export");
    auto* menu_btn = Gtk::make_managed<Gtk::MenuButton>();
    menu_btn->set_icon_name("view-more-symbolic");
    menu_btn->add_css_class("flat");
    menu_btn->add_css_class("circular");
    menu_btn->set_valign(Gtk::Align::CENTER);
    menu_btn->set_tooltip_text(_("Import jobs from a file, or export jobs to one"));
    menu_btn->set_menu_model(menu);

    add_btn->set_valign(Gtk::Align::CENTER);
    auto* header_btns = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    header_btns->append(*add_btn);
    header_btns->append(*menu_btn);
    adw::preferences_group_set_header_suffix(header_group, header_btns);
    groups_box->append(*header_group);

    m_group_sync  = adw::preferences_group();
    adw::preferences_group_set_title(m_group_sync,  _("Sync"));
    m_group_copy  = adw::preferences_group();
    adw::preferences_group_set_title(m_group_copy,  _("Copy"));
    m_group_move  = adw::preferences_group();
    adw::preferences_group_set_title(m_group_move,  _("Move"));
    m_group_mount = adw::preferences_group();
    adw::preferences_group_set_title(m_group_mount, _("Mount"));
    groups_box->append(*m_group_sync);
    groups_box->append(*m_group_copy);
    groups_box->append(*m_group_move);
    groups_box->append(*m_group_mount);

    adw_clamp_set_child(ADW_CLAMP(clamp->gobj()), GTK_WIDGET(groups_box->gobj()));

    if (m_daemon_proxy) {
        m_daemon_proxy->signal_message().connect(
            sigc::mem_fun(*this, &JobView::on_daemon_message));
        // Request initial job list from daemon; subsequent updates arrive via broadcast messages
        m_daemon_proxy->get_jobs([this](auto) {});
    }

    // Log section
    m_log_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 0);

    auto* log_header_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    log_header_row->set_margin_start(12);
    log_header_row->set_margin_end(6);
    log_header_row->set_margin_top(6);
    log_header_row->set_margin_bottom(4);

    auto* log_header = Gtk::make_managed<Gtk::Label>(_("Activity log (Double click for details)"));
    log_header->set_halign(Gtk::Align::START);
    log_header->set_hexpand(true);
    log_header->add_css_class("caption");
    log_header->add_css_class("dim-label");
    log_header_row->append(*log_header);

    m_log_clear_filter_btn = Gtk::make_managed<Gtk::Button>();
    m_log_clear_filter_btn->set_icon_name("edit-clear-symbolic");
    m_log_clear_filter_btn->set_valign(Gtk::Align::CENTER);
    m_log_clear_filter_btn->add_css_class("flat");
    m_log_clear_filter_btn->set_sensitive(false);
    m_log_clear_filter_btn->set_tooltip_text(_("Show activity log entries for all jobs"));
    m_log_clear_filter_btn->signal_clicked().connect([this]() { set_log_filter(""); });
    log_header_row->append(*m_log_clear_filter_btn);

    m_log_delete_btn = Gtk::make_managed<Gtk::Button>();
    m_log_delete_btn->set_icon_name("user-trash-symbolic");
    m_log_delete_btn->set_valign(Gtk::Align::CENTER);
    m_log_delete_btn->add_css_class("flat");
    m_log_delete_btn->add_css_class("destructive-action");
    m_log_delete_btn->set_sensitive(false);
    m_log_delete_btn->set_tooltip_text(_("Delete the selected activity log entries"));
    m_log_delete_btn->signal_clicked().connect(
        sigc::mem_fun(*this, &JobView::on_delete_log_entries));
    log_header_row->append(*m_log_delete_btn);

    m_log_box->append(*log_header_row);

    m_log_store = Gio::ListStore<LogEntry>::create();
    m_log_selection = Gtk::MultiSelection::create(m_log_store);
    m_log_selection->signal_selection_changed().connect(
        [this](guint, guint) { update_log_delete_button(); });

    m_log_column_view = Gtk::make_managed<Gtk::ColumnView>(m_log_selection);
    m_log_column_view->add_css_class("data-table");
    m_log_column_view->add_css_class("job-log");
    m_log_column_view->set_show_row_separators(true);

    // --- Time column ---
    auto time_factory = Gtk::SignalListItemFactory::create();
    time_factory->signal_setup().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* lbl = Gtk::make_managed<Gtk::Label>();
        lbl->set_xalign(0.0f);
        item->set_child(*lbl);
    });
    time_factory->signal_bind().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto obj = std::dynamic_pointer_cast<LogEntry>(item->get_item());
        if (!obj) return;
        dynamic_cast<Gtk::Label*>(item->get_child())->set_text(obj->property_time.get_value());
    });
    auto time_col = Gtk::ColumnViewColumn::create(_("Time"), time_factory);
    time_col->set_fixed_width(175);
    m_log_column_view->append_column(time_col);

    // --- State column ---
    auto state_factory = Gtk::SignalListItemFactory::create();
    state_factory->signal_setup().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* lbl = Gtk::make_managed<Gtk::Label>();
        lbl->set_xalign(0.0f);
        item->set_child(*lbl);
    });
    state_factory->signal_bind().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto obj = std::dynamic_pointer_cast<LogEntry>(item->get_item());
        if (!obj) return;
        auto* lbl = dynamic_cast<Gtk::Label*>(item->get_child());
        auto state = std::string(obj->property_state.get_value());
        lbl->set_text(state);
        for (auto cls : {"log-started","log-completed","log-failed","log-skipped","log-retrying","log-stopped"})
            lbl->remove_css_class(cls);
        if      (state == "STARTED")   lbl->add_css_class("log-started");
        else if (state == "COMPLETED") lbl->add_css_class("log-completed");
        else if (state == "FAILED")    lbl->add_css_class("log-failed");
        else if (state == "SKIPPED")   lbl->add_css_class("log-skipped");
        else if (state == "RETRYING")  lbl->add_css_class("log-retrying");
        else if (state == "DEFERRED")  lbl->add_css_class("log-retrying");
        else if (state == "WARNING")   lbl->add_css_class("log-retrying");
        else if (state == "STOPPED")   lbl->add_css_class("log-stopped");
    });
    auto state_col = Gtk::ColumnViewColumn::create(_("State"), state_factory);
    state_col->set_fixed_width(110);
    m_log_column_view->append_column(state_col);

    // --- Job ID column ---
    auto id_factory = Gtk::SignalListItemFactory::create();
    id_factory->signal_setup().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* lbl = Gtk::make_managed<Gtk::Label>();
        lbl->set_xalign(0.0f);
        lbl->add_css_class("monospace");
        lbl->set_ellipsize(Pango::EllipsizeMode::END);
        item->set_child(*lbl);
    });
    id_factory->signal_bind().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto obj = std::dynamic_pointer_cast<LogEntry>(item->get_item());
        if (!obj) return;
        dynamic_cast<Gtk::Label*>(item->get_child())->set_text(obj->property_job_id.get_value());
    });
    auto id_col = Gtk::ColumnViewColumn::create(_("Job ID"), id_factory);
    id_col->set_fixed_width(290);
    m_log_column_view->append_column(id_col);

    // --- Type column ---
    auto type_factory = Gtk::SignalListItemFactory::create();
    type_factory->signal_setup().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* lbl = Gtk::make_managed<Gtk::Label>();
        lbl->set_xalign(0.0f);
        item->set_child(*lbl);
    });
    type_factory->signal_bind().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto obj = std::dynamic_pointer_cast<LogEntry>(item->get_item());
        if (!obj) return;
        dynamic_cast<Gtk::Label*>(item->get_child())->set_text(obj->property_job_type.get_value());
    });
    auto type_col = Gtk::ColumnViewColumn::create(_("Type"), type_factory);
    type_col->set_fixed_width(75);
    m_log_column_view->append_column(type_col);

    // --- Contents column (expands) ---
    auto contents_factory = Gtk::SignalListItemFactory::create();
    contents_factory->signal_setup().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 4);
        box->set_hexpand(true);

        auto* lbl = Gtk::make_managed<Gtk::Label>();
        lbl->set_xalign(0.0f);
        lbl->set_hexpand(true);
        lbl->set_ellipsize(Pango::EllipsizeMode::END);
        box->append(*lbl);

        auto* btn = Gtk::make_managed<Gtk::Button>();
        btn->set_icon_name("document-open-symbolic");
        btn->set_valign(Gtk::Align::CENTER);
        btn->set_margin_end(4);
        btn->set_visible(false);
        btn->set_tooltip_text(_("Open the activity log file for this job in the default application"));
        // Single permanent handler; path stored as GObject data to survive cell recycling
        btn->signal_clicked().connect([btn]() {
            const char* p = static_cast<const char*>(
                g_object_get_data(G_OBJECT(btn->gobj()), "log-path"));
            if (p && *p)
                Gio::AppInfo::launch_default_for_uri(Glib::filename_to_uri(p));
        });
        box->append(*btn);
        item->set_child(*box);
    });
    contents_factory->signal_bind().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto obj = std::dynamic_pointer_cast<LogEntry>(item->get_item());
        if (!obj) return;
        auto* box = dynamic_cast<Gtk::Box*>(item->get_child());
        auto* lbl = dynamic_cast<Gtk::Label*>(box->get_first_child());
        auto* btn = dynamic_cast<Gtk::Button*>(lbl->get_next_sibling());
        lbl->set_text(obj->property_contents.get_value());
        std::string log_path = obj->property_log_path.get_value();
        g_object_set_data_full(G_OBJECT(btn->gobj()), "log-path",
            g_strdup(log_path.c_str()), g_free);
        btn->set_visible(!log_path.empty());
    });
    auto contents_col = Gtk::ColumnViewColumn::create(_("Activity"), contents_factory);
    contents_col->set_expand(true);
    m_log_column_view->append_column(contents_col);

    // Double-clicking a row shows its details (error log file contents when
    // the entry references one)
    m_log_column_view->signal_activate().connect(
        sigc::mem_fun(*this, &JobView::on_log_row_activated));

    static bool log_css_installed = false;
    if (!log_css_installed) {
        log_css_installed = true;
        auto css = Gtk::CssProvider::create();
        css->load_from_data(
            "columnview.job-log label { font-family: monospace; font-size: 0.8em; }\n"
            "columnview.job-log label.monospace { font-size: 0.8em; }\n"
            ".log-started   { color: @blue_3;   }\n"
            ".log-completed { color: @green_4;  }\n"
            ".log-failed    { color: @red_3;    }\n"
            ".log-skipped   { color: @orange_3; }\n"
            ".log-retrying  { color: @orange_3; }\n"
            ".log-stopped   { color: @purple_3; }\n"
        );
        Gtk::StyleContext::add_provider_for_display(
            Gdk::Display::get_default(), css,
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }

    m_log_scroll.set_child(*m_log_column_view);
    m_log_scroll.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
    m_log_scroll.set_size_request(-1, 80);
    m_log_scroll.set_vexpand(true);
    m_log_box->append(m_log_scroll);

    m_paned.set_vexpand(true);
    m_paned.set_wide_handle(true);
    m_paned.set_start_child(m_scroll);
    m_paned.set_end_child(*m_log_box);
    m_paned.set_shrink_start_child(false);
    m_paned.set_shrink_end_child(false);
    m_paned.set_resize_start_child(false);
    m_paned.set_resize_end_child(true);
    append(m_paned);

    // Outside the paned: with its end child hidden, the paned hides its handle
    // and gives the job list all of the space.
    m_log_off_bar = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 0);
    m_log_off_bar->append(*Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL));
    auto* log_off_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    log_off_row->set_margin_start(12);
    log_off_row->set_margin_end(6);
    log_off_row->set_margin_top(4);
    log_off_row->set_margin_bottom(4);
    auto* log_off_label = Gtk::make_managed<Gtk::Label>(_("Activity log is off"));
    log_off_label->set_xalign(0.0f);
    log_off_label->set_hexpand(true);
    log_off_label->set_ellipsize(Pango::EllipsizeMode::END);
    log_off_label->add_css_class("caption");
    log_off_label->add_css_class("dim-label");
    log_off_row->append(*log_off_label);
    auto* log_settings_btn = Gtk::make_managed<Gtk::Button>(_("Settings"));
    log_settings_btn->add_css_class("flat");
    log_settings_btn->set_tooltip_text(_("Open the activity log setting"));
    log_settings_btn->signal_clicked().connect([this]() { signal_open_log_settings.emit(); });
    log_off_row->append(*log_settings_btn);
    m_log_off_bar->append(*log_off_row);
    m_log_off_bar->set_visible(false);
    append(*m_log_off_bar);

    signal_map().connect([this]() {
        load_jobs();
        rebuild_ui();
        update_log_visibility();
        Glib::signal_idle().connect_once([this]() {
            // Not earlier: when coming from the Settings page, that page saves
            // a retention value being edited only after this one is mapped.
            refresh_log();
        });
        // The height isn't known until the page has been laid out, which
        // hasn't happened yet the first time it is shown.
        add_tick_callback([this](const Glib::RefPtr<Gdk::FrameClock>&) -> bool {
            if (!get_mapped()) return false;  // the user switched to another page
            int height = m_paned.get_height();
            if (height <= 0) return true;
            m_paned.set_position(height - 200);
            return false;
        });
    });
}

JobView::~JobView() {
    for (auto& ui : m_ui_rows) {
        ui.poll_timer.disconnect();
    }
}

void JobView::load_jobs() {
    m_jobs.clear();
    try {
        std::ifstream f(m_config_path);
        if (f) {
            auto j = json::parse(f);
            if (j.contains("jobs")) {
                for (auto& p : j["jobs"])
                    m_jobs.push_back(p.get<rclone::Job>());
            }
        }
    } catch (const std::exception& e) {
        g_warning("Failed to load jobs: %s", e.what());
    }
}

void JobView::save_jobs() {
    json j;
    j["jobs"] = json::array();
    for (auto& job : m_jobs)
        j["jobs"].push_back(job);

    auto target = fs::path(m_config_path);
    fs::create_directories(target.parent_path());
    auto tmp = target.parent_path() / (target.filename().string() + ".tmp");
    {
        std::ofstream f(tmp);
        if (!f) { g_warning("save_jobs: cannot write to %s", tmp.c_str()); return; }
        f << j.dump(2);
        if (!f.good()) { g_warning("save_jobs: write error on %s", tmp.c_str()); fs::remove(tmp); return; }
    }
    try { fs::rename(tmp, target); }
    catch (const fs::filesystem_error& e) {
        g_warning("save_jobs: rename failed: %s", e.what());
        fs::remove(tmp);
    }
}

Gtk::Widget* JobView::group_for_type(rclone::JobType t) {
    switch (t) {
        case rclone::JobType::Copy:  return m_group_copy;
        case rclone::JobType::Move:  return m_group_move;
        case rclone::JobType::Mount: return m_group_mount;
        default:                     return m_group_sync;
    }
}

void JobView::update_group_visibility() {
    int counts[4] = {};
    for (auto& job : m_jobs) {
        switch (job.type) {
            case rclone::JobType::Sync:  counts[0]++; break;
            case rclone::JobType::Copy:  counts[1]++; break;
            case rclone::JobType::Move:  counts[2]++; break;
            case rclone::JobType::Mount: counts[3]++; break;
        }
    }
    m_group_sync ->set_visible(counts[0] > 0);
    m_group_copy ->set_visible(counts[1] > 0);
    m_group_move ->set_visible(counts[2] > 0);
    m_group_mount->set_visible(counts[3] > 0);
}

void JobView::rebuild_ui() {
    for (auto& ui : m_ui_rows) {
        ui.poll_timer.disconnect();
        if (ui.group)
            adw_preferences_group_remove(
                ADW_PREFERENCES_GROUP(ui.group->gobj()),
                ui.row->gobj());
    }
    m_ui_rows.clear();

    for (size_t i = 0; i < m_jobs.size(); ++i)
        append_job_row(i);
    update_group_visibility();

    // Don't keep filtering by a job that has been deleted
    if (!m_log_filter_id.empty() &&
        std::ranges::find(m_jobs, m_log_filter_id, &rclone::Job::id) == m_jobs.end())
        set_log_filter("");
}

void JobView::remove_job_row(size_t index) {
    if (index >= m_ui_rows.size()) return;
    auto& ui = m_ui_rows[index];
    ui.poll_timer.disconnect();
    if (ui.group)
        adw_preferences_group_remove(
            ADW_PREFERENCES_GROUP(ui.group->gobj()),
            ui.row->gobj());
}

void JobView::append_job_row(size_t index) {
    if (index >= m_jobs.size()) return;
    auto& job = m_jobs[index];
    const size_t i = index;

    auto* row = adw::preferences_row_new();
    adw::preferences_row_set_title(row, job_display_name(job).c_str());

    // Outer vertical container
    auto* outer = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    outer->set_margin_top(10);
    outer->set_margin_bottom(10);
    outer->set_margin_start(12);
    outer->set_margin_end(12);

    // Header row: type badge | job id (expands) | buttons
    auto* header = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);

    auto* type_img = Gtk::make_managed<Gtk::Image>();
    type_img->set_from_icon_name(type_icon(job.type));
    type_img->set_icon_size(Gtk::IconSize::NORMAL);
    type_img->set_valign(Gtk::Align::CENTER);
    header->append(*type_img);

    auto* id_label = Gtk::make_managed<Gtk::Label>(job_display_name(job));
    id_label->add_css_class("heading");
    id_label->set_halign(Gtk::Align::START);
    id_label->set_hexpand(true);
    header->append(*id_label);

    auto* btn_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 0);

    JobUI ui;
    ui.row = row;

    ui.run_btn = std::make_unique<Gtk::Button>();
    ui.run_btn->set_icon_name("media-playback-start-symbolic");
    ui.run_btn->set_valign(Gtk::Align::CENTER);
    ui.run_btn->add_css_class("flat");
    ui.run_btn->add_css_class("success");
    ui.run_btn->set_tooltip_text(_("Run this job immediately"));
    ui.run_btn->signal_clicked().connect([this, i]() { on_run_job(i); });

    ui.stop_btn = std::make_unique<Gtk::Button>();
    ui.stop_btn->set_icon_name("media-playback-stop-symbolic");
    ui.stop_btn->set_valign(Gtk::Align::CENTER);
    ui.stop_btn->add_css_class("flat");
    ui.stop_btn->add_css_class("destructive-action");
    ui.stop_btn->set_visible(false);
    ui.stop_btn->set_tooltip_text(_("Stop this job while it is running"));
    ui.stop_btn->signal_clicked().connect([this, i]() { on_stop_job(i); });

    ui.filter_btn = std::make_unique<Gtk::ToggleButton>();
    ui.filter_btn->set_icon_name("mtsync-filter-symbolic");
    ui.filter_btn->set_valign(Gtk::Align::CENTER);
    ui.filter_btn->add_css_class("flat");
    ui.filter_btn->set_tooltip_text(_("Show only this job's entries in the activity log"));
    ui.filter_btn->set_visible(m_log_box->get_visible());
    ui.filter_btn->set_active(job.id == m_log_filter_id);
    ui.filter_btn->signal_toggled().connect([this, btn = ui.filter_btn.get(), id = job.id]() {
        if (btn->get_active())
            set_log_filter(id);
        else if (m_log_filter_id == id)  // not when another job's filter replaced this one
            set_log_filter("");
    });

    ui.edit_btn = std::make_unique<Gtk::Button>();
    ui.edit_btn->set_icon_name("document-edit-symbolic");
    ui.edit_btn->set_valign(Gtk::Align::CENTER);
    ui.edit_btn->add_css_class("flat");
    ui.edit_btn->set_tooltip_text(_("Edit this job's configuration, schedule, and advanced settings"));
    ui.edit_btn->signal_clicked().connect([this, i]() { show_edit_form(i); });

    ui.del_btn = std::make_unique<Gtk::Button>();
    ui.del_btn->set_icon_name("user-trash-symbolic");
    ui.del_btn->set_valign(Gtk::Align::CENTER);
    ui.del_btn->add_css_class("flat");
    ui.del_btn->add_css_class("destructive-action");
    ui.del_btn->set_tooltip_text(_("Permanently delete this job from the list"));
    ui.del_btn->signal_clicked().connect([this, i]() { on_delete_job(i); });

    // Disclosure toggle button (chevron), placed after delete button
    auto* expand_btn = Gtk::make_managed<Gtk::ToggleButton>();
    expand_btn->set_icon_name("pan-end-symbolic");
    expand_btn->set_valign(Gtk::Align::CENTER);
    expand_btn->add_css_class("flat");
    expand_btn->set_tooltip_text(_("Show or hide this job's details, including source path, destination path, and UUID"));

    btn_box->append(*ui.run_btn);
    btn_box->append(*ui.stop_btn);
    btn_box->append(*ui.filter_btn);
    btn_box->append(*ui.edit_btn);
    btn_box->append(*ui.del_btn);
    btn_box->append(*expand_btn);
    header->append(*btn_box);
    outer->append(*header);

    // Collapsible detail section: UUID + full paths
    auto* revealer = Gtk::make_managed<Gtk::Revealer>();
    revealer->set_transition_type(Gtk::RevealerTransitionType::SLIDE_DOWN);
    revealer->set_reveal_child(false);

    auto* detail_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 4);
    detail_box->set_margin_top(4);

    auto* uuid_label = Gtk::make_managed<Gtk::Label>(job.id);
    uuid_label->set_halign(Gtk::Align::START);
    uuid_label->set_hexpand(true);
    uuid_label->add_css_class("caption");
    uuid_label->add_css_class("dim-label");
    detail_box->append(*uuid_label);

    auto* path_label = Gtk::make_managed<Gtk::Label>(job.source + " → " + job.destination);
    path_label->set_halign(Gtk::Align::START);
    path_label->add_css_class("caption");
    path_label->add_css_class("dim-label");
    detail_box->append(*path_label);

    revealer->set_child(*detail_box);
    outer->append(*revealer);

    expand_btn->signal_toggled().connect([expand_btn, revealer]() {
        bool open = expand_btn->get_active();
        revealer->set_reveal_child(open);
        expand_btn->set_icon_name(open ? "pan-down-symbolic" : "pan-end-symbolic");
    });

    // Progress bar — only visible while a non-mount job is running
    ui.progress = std::make_unique<Gtk::ProgressBar>();
    ui.progress->set_fraction(0.0);
    ui.progress->set_hexpand(true);
    ui.progress->set_visible(false);
    outer->append(*ui.progress);

    // Footer row: status (left) | stats (right)
    auto* footer = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 0);

    ui.status_label = std::make_unique<Gtk::Label>();
    ui.status_label->set_halign(Gtk::Align::START);
    ui.status_label->add_css_class("caption");
    ui.status_label->add_css_class("dim-label");
    if (!job.last_status.empty()) {
        ui.status_label->set_text(std::string(_("Last run: ")) + translate_status(job.last_status));
        ui.status_label->set_visible(true);
    } else {
        ui.status_label->set_visible(false);
    }
    footer->append(*ui.status_label);

    auto* spacer = Gtk::make_managed<Gtk::Label>();
    spacer->set_hexpand(true);
    footer->append(*spacer);

    ui.stats_label = std::make_unique<Gtk::Label>();
    ui.stats_label->set_halign(Gtk::Align::END);
    ui.stats_label->add_css_class("caption");
    ui.stats_label->add_css_class("dim-label");
    ui.stats_label->set_visible(false);
    footer->append(*ui.stats_label);

    outer->append(*footer);

    // Restore UI state for running or mounted jobs
    if (job.type == rclone::JobType::Mount && job.running) {
        ui.run_btn->set_visible(false);
        ui.stop_btn->set_visible(true);
        ui.progress->set_visible(false);
        ui.status_label->set_text(_("Mounted"));
        ui.status_label->set_visible(true);
    } else if (job.running) {
        ui.run_btn->set_visible(false);
        ui.stop_btn->set_visible(true);
        ui.progress->set_visible(true);
        ui.status_label->set_text(_("Running..."));
        ui.status_label->set_visible(true);
    } else if (job.type == rclone::JobType::Mount && job.active) {
        ui.run_btn->set_visible(false);
        ui.stop_btn->set_visible(true);
        ui.status_label->set_text(_("Mounted"));
        ui.status_label->set_visible(true);
    }

    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row->gobj()), GTK_WIDGET(outer->gobj()));

    auto* grp = group_for_type(job.type);
    ui.group = grp;
    adw::preferences_group_add(grp, row);
    if (index < m_ui_rows.size()) {
        m_ui_rows[index] = std::move(ui);
    } else {
        m_ui_rows.push_back(std::move(ui));
    }
    update_group_visibility();
}

void JobView::show_add_form() {
    auto* form = Gtk::make_managed<JobEditView>(m_manager,
        [this](rclone::Job job) { add_job(std::move(job)); });
    form->set_save_callback([this](rclone::Job job) { add_job_no_run(std::move(job)); });
    form->present_over(*this);
}

void JobView::show_edit_form(size_t index) {
    if (index >= m_jobs.size()) return;
    auto* form = Gtk::make_managed<JobEditView>(m_manager, m_jobs[index],
        [this](rclone::Job job) { update_job(std::move(job), true); });
    form->set_save_callback([this](rclone::Job job) { update_job(std::move(job), false); });
    form->present_over(*this);
}

void JobView::update_job(rclone::Job job, bool run) {
    // By id: the list may have changed while the form was open
    auto it = std::ranges::find(m_jobs, job.id, &rclone::Job::id);
    if (it == m_jobs.end()) {
        show_toast(_("The job no longer exists, so your changes were not saved"));
        return;
    }
    size_t index = static_cast<size_t>(it - m_jobs.begin());
    *it = std::move(job);
    save_jobs();
    rebuild_ui();
    if (m_daemon_proxy && m_daemon_proxy->is_connected()) {
        m_daemon_proxy->update_job(index, m_jobs[index], [](auto) {});
        if (run && !m_jobs[index].schedule_enabled)
            on_run_job(index);
    }
}

void JobView::add_job(rclone::Job job) {
    m_jobs.push_back(std::move(job));
    save_jobs();
    size_t index = m_jobs.size() - 1;
    append_job_row(index);

    if (m_daemon_proxy && m_daemon_proxy->is_connected()) {
        m_daemon_proxy->add_job(m_jobs[index], [this, index](auto result) {
            if (!result.has_value()) {
                g_warning("Failed to add job to daemon: %s", result.error().c_str());
                return;
            }
            if (!m_jobs[index].schedule_enabled)
                on_run_job(index);
        });
    } else if (!m_jobs[index].schedule_enabled) {
        on_run_job(index);
    }
}

void JobView::add_job_no_run(rclone::Job job) {
    m_jobs.push_back(std::move(job));
    save_jobs();
    size_t index = m_jobs.size() - 1;
    append_job_row(index);

    if (m_daemon_proxy && m_daemon_proxy->is_connected()) {
        m_daemon_proxy->add_job(m_jobs[index], [](auto) {});
    }
}

void JobView::on_run_job(size_t index) {
    if (index >= m_jobs.size() || index >= m_ui_rows.size()) return;
    auto& ui = m_ui_rows[index];
    auto type = m_jobs[index].type;

    ui.run_btn->set_visible(false);
    ui.stop_btn->set_visible(true);
    // Mount jobs never show progress bar
    if (type != rclone::JobType::Mount) {
        ui.progress->set_fraction(0.0);
        ui.progress->set_visible(true);
    }
    ui.status_label->set_visible(true);
    ui.status_label->set_text(_("Starting..."));

    // Capture job data by value so the async callback is safe if m_jobs is modified
    auto src      = m_jobs[index].source;
    auto dst      = m_jobs[index].destination;
    auto dry_run  = m_jobs[index].dry_run;
    auto bisync   = m_jobs[index].bisync;
    auto bw       = m_jobs[index].bandwidth;
    auto includes = m_jobs[index].includes;

    if (!m_daemon_proxy || !m_daemon_proxy->is_connected()) {
        if (index < m_ui_rows.size()) {
            m_ui_rows[index].status_label->set_text(_("Error: not connected to daemon"));
            m_ui_rows[index].run_btn->set_visible(true);
            m_ui_rows[index].stop_btn->set_visible(false);
        }
        return;
    }

    m_daemon_proxy->run_job(index, [this, index, type](auto result) {
        if (!result.has_value()) {
            if (index < m_ui_rows.size()) {
                m_ui_rows[index].status_label->set_text(std::string(_("Error: ")) + result.error());
                m_ui_rows[index].run_btn->set_visible(true);
                m_ui_rows[index].stop_btn->set_visible(false);
            }
            return;
        }
        if (index < m_ui_rows.size()) {
            m_ui_rows[index].status_label->set_text(type == rclone::JobType::Mount ? _("Mounted") : _("Running..."));
        }
    });
}

void JobView::on_stop_job(size_t index) {
    if (index >= m_ui_rows.size()) return;

    if (!m_daemon_proxy || !m_daemon_proxy->is_connected()) {
        if (index < m_ui_rows.size()) {
            m_ui_rows[index].status_label->set_text(_("Error: not connected to daemon"));
        }
        return;
    }

    m_daemon_proxy->stop_job(index, [this, index](auto result) {
        if (index >= m_ui_rows.size()) return;
        m_ui_rows[index].poll_timer.disconnect();
        if (!result.has_value()) {
            m_ui_rows[index].status_label->set_text(std::string(_("Error: ")) + result.error());
        } else {
            m_ui_rows[index].status_label->set_text(_("Stopped"));
        }
        m_ui_rows[index].run_btn->set_visible(true);
        m_ui_rows[index].stop_btn->set_visible(false);
        m_ui_rows[index].progress->set_fraction(0.0);
        m_ui_rows[index].progress->set_visible(false);
    });
}

void JobView::on_delete_job(size_t index) {
    if (index >= m_jobs.size()) return;
    if (index < m_ui_rows.size()) {
        m_ui_rows[index].poll_timer.disconnect();
    }

    if (m_daemon_proxy && m_daemon_proxy->is_connected()) {
        m_daemon_proxy->delete_job(index, [this](auto) {});
    } else {
        m_jobs.erase(m_jobs.begin() + static_cast<ptrdiff_t>(index));
        save_jobs();
        rebuild_ui();
    }
}

std::string JobView::format_speed(double bytes_per_sec) {
    if (bytes_per_sec < 1024)
        return std::format("{:.0f} B/s", bytes_per_sec);
    if (bytes_per_sec < 1024 * 1024)
        return std::format("{:.1f} KB/s", bytes_per_sec / 1024);
    if (bytes_per_sec < 1024 * 1024 * 1024)
        return std::format("{:.1f} MB/s", bytes_per_sec / (1024 * 1024));
    return std::format("{:.1f} GB/s", bytes_per_sec / (1024.0 * 1024 * 1024));
}

void JobView::update_log_visibility() {
    const bool on = activity_log::enabled();
    m_log_box->set_visible(on);
    m_log_off_bar->set_visible(!on);
    for (auto& ui : m_ui_rows)
        if (ui.filter_btn) ui.filter_btn->set_visible(on);
}

void JobView::set_log_filter(const std::string& job_id) {
    if (job_id == m_log_filter_id) return;
    m_log_filter_id = job_id;
    m_log_clear_filter_btn->set_sensitive(!m_log_filter_id.empty());
    for (size_t i = 0; i < m_ui_rows.size() && i < m_jobs.size(); ++i)
        if (m_ui_rows[i].filter_btn)
            m_ui_rows[i].filter_btn->set_active(m_jobs[i].id == m_log_filter_id);
    refresh_log();
}

void JobView::refresh_log() {
    update_log_visibility();

    auto path = fs::path(g_get_user_state_dir()) / "mtsync" / "mtsync.log";
    std::ifstream f(path);
    m_log_store->remove_all();
    if (!f) return;

    // Only keep the last 100 lines to avoid blocking the UI thread on large logs.
    // With a filter, that is the last 100 lines of the chosen job.
    constexpr size_t MAX_LINES = 100;
    std::deque<std::string> lines;
    std::string line;
    bool wanted = m_log_filter_id.empty();
    while (std::getline(f, line)) {
        if (!m_log_filter_id.empty() && is_log_entry_start(line))
            wanted = log_entry_is_for_job(line, m_log_filter_id);
        if (!wanted) continue;
        lines.push_back(std::move(line));
        if (lines.size() > MAX_LINES) lines.pop_front();
    }

    // Pattern: [YYYY-MM-DD HH:MM:SS] STATE   UUID [TYPE] contents
    static const std::regex re(
        R"(\[(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2})\] (\w+)\s+(\S+) \[(\w+)\] (.*))");

    // Newest first: iterate in reverse
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        std::smatch m;
        if (std::regex_match(*it, m, re)) {
            std::string raw_contents = m[5].str();
            std::string log_path;
            auto sep = raw_contents.find(" | log:");
            if (sep != std::string::npos) {
                log_path     = raw_contents.substr(sep + 7);
                raw_contents = raw_contents.substr(0, sep);
            }
            m_log_store->append(LogEntry::create(
                m[1].str(), m[2].str(), m[3].str(), m[4].str(), raw_contents, log_path, *it));
        } else if (!it->empty()) {
            m_log_store->append(LogEntry::create("", "", "", "", *it, "", *it));
        }
    }

    update_log_delete_button();

    // Scroll to top (newest entry)
    auto vadj = m_log_scroll.get_vadjustment();
    if (vadj) vadj->set_value(0.0);
}

void JobView::on_log_row_activated(guint position) {
    if (position >= m_log_store->get_n_items()) return;
    auto entry = std::dynamic_pointer_cast<LogEntry>(m_log_store->get_object(position));
    if (!entry) return;

    auto* toplevel = dynamic_cast<Gtk::Window*>(get_root());
    m_log_dialog = std::make_unique<LogViewDialog>(entry);
    if (toplevel) m_log_dialog->set_transient_for(*toplevel);
    m_log_dialog->present();
}

void JobView::update_log_delete_button() {
    if (!m_log_delete_btn || !m_log_selection) return;
    auto selection = m_log_selection->get_selection();
    guint64 count = selection ? selection->get_size() : 0;
    m_log_delete_btn->set_sensitive(count > 0);

    if (count == 0) {
        m_log_delete_btn->set_tooltip_text(_("Delete the selected activity log entries"));
        return;
    }
    auto* text = g_strdup_printf(
        ngettext("Delete %u selected activity log entry",
                 "Delete %u selected activity log entries",
                 static_cast<unsigned long>(count)),
        static_cast<unsigned>(count));
    m_log_delete_btn->set_tooltip_text(text);
    g_free(text);
}

void JobView::on_delete_log_entries() {
    if (!m_log_selection) return;
    auto selection = m_log_selection->get_selection();
    if (!selection || selection->is_empty()) return;

    unsigned count = 0;
    for (guint position : *selection) {
        if (position < m_log_store->get_n_items())
            ++count;
    }
    if (count == 0) return;

    auto* body = g_strdup_printf(
        ngettext("The selected log entry will be permanently removed from the activity log. Any linked error log file is deleted too.",
                 "%u selected log entries will be permanently removed from the activity log. Any linked error log files are deleted too.",
                 count),
        count);

    auto* dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(
        _("Delete Log Entries?"), body));
    g_free(body);
    adw_alert_dialog_add_response(dlg, "cancel", _("Cancel"));
    adw_alert_dialog_add_response(dlg, "delete", _("Delete"));
    adw_alert_dialog_set_response_appearance(dlg, "delete", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_default_response(dlg, "cancel");
    adw_alert_dialog_set_close_response(dlg, "cancel");

    g_signal_connect(dlg, "response",
        G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
            if (std::string_view(response) == "delete")
                static_cast<JobView*>(data)->delete_selected_log_entries();
        }), this);

    if (auto* root = get_root())
        adw_dialog_present(ADW_DIALOG(dlg), GTK_WIDGET(root->gobj()));
}

void JobView::delete_selected_log_entries() {
    if (!m_log_selection) return;
    auto selection = m_log_selection->get_selection();
    if (!selection || selection->is_empty()) return;

    std::vector<activity_log::EntryToDelete> entries;
    for (guint position : *selection) {
        if (position >= m_log_store->get_n_items()) continue;
        auto obj = std::dynamic_pointer_cast<LogEntry>(m_log_store->get_object(position));
        if (!obj) continue;
        entries.push_back({
            std::string(obj->property_raw_line.get_value()),
            std::string(obj->property_log_path.get_value()),
        });
    }
    if (entries.empty()) return;

    if (!activity_log::delete_entries(entries)) {
        auto* dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(
            _("Could Not Update the Activity Log"),
            _("The activity log file could not be rewritten, so the selected entries were not deleted.")));
        adw_alert_dialog_add_response(dlg, "close", _("Close"));
        adw_alert_dialog_set_default_response(dlg, "close");
        adw_alert_dialog_set_close_response(dlg, "close");
        if (auto* root = get_root())
            adw_dialog_present(ADW_DIALOG(dlg), GTK_WIDGET(root->gobj()));
    }

    refresh_log();
}

void JobView::on_daemon_message(const nlohmann::json& msg) {
    auto type = msg.value("type", "");
    auto payload = msg.value("payload", json{});

    if (type == "jobs_list") {
        m_jobs.clear();
        if (payload.contains("jobs")) {
            for (auto& j : payload["jobs"]) {
                m_jobs.push_back(j.get<rclone::Job>());
            }
        }
        rebuild_ui();
    } else if (type == "job_added") {
        auto new_index = payload.value("index", static_cast<size_t>(0));
        if (payload.contains("job")) {
            auto job = payload["job"].get<rclone::Job>();
            if (new_index >= m_jobs.size()) {
                m_jobs.push_back(std::move(job));
            } else {
                m_jobs[new_index] = std::move(job);
            }
        }
        if (m_ui_rows.size() < m_jobs.size())
            append_job_row(m_ui_rows.size());
    } else if (type == "job_updated") {
        auto index = payload.value("index", static_cast<size_t>(0));
        if (index < m_jobs.size() && payload.contains("job")) {
            m_jobs[index] = payload["job"].get<rclone::Job>();
            // Remove old row, rebuild just this one — avoids O(n) full teardown.
            // The updated row re-appends to the end of its type group.
            remove_job_row(index);
            m_ui_rows[index] = JobUI{};
            append_job_row(index);
        }
    } else if (type == "job_deleted") {
        auto index = payload.value("index", static_cast<size_t>(0));
        if (index < m_jobs.size()) {
            if (index < m_ui_rows.size())
                m_ui_rows[index].poll_timer.disconnect();
            m_jobs.erase(m_jobs.begin() + static_cast<ptrdiff_t>(index));
            rebuild_ui();
        }
    } else if (type == "job_started") {
        auto index = payload.value("index", static_cast<size_t>(0));
        if (index < m_ui_rows.size()) {
            m_ui_rows[index].run_btn->set_visible(false);
            m_ui_rows[index].stop_btn->set_visible(true);
            // Mount jobs never show progress bar
            if (index < m_jobs.size() && m_jobs[index].type != rclone::JobType::Mount) {
                m_ui_rows[index].progress->set_fraction(0.0);
                m_ui_rows[index].progress->set_visible(true);
            }
            m_ui_rows[index].status_label->set_visible(true);
            m_ui_rows[index].status_label->set_text(_("Starting..."));
        }
    } else if (type == "job_progress") {
        auto index = payload.value("index", static_cast<size_t>(0));
        if (index >= m_ui_rows.size()) return;
        auto& ui = m_ui_rows[index];

        auto bytes = payload.value("bytes", int64_t{0});
        auto total_bytes = payload.value("total_bytes", int64_t{1});
        auto transfers = payload.value("transfers", 0);
        auto total_transfers = payload.value("total_transfers", 0);
        auto speed = payload.value("speed", 0.0);

        double frac = (total_bytes > 0) ? static_cast<double>(bytes) / total_bytes : 0.0;
        ui.progress->set_fraction(frac);

        std::string text = std::format("{}/{} {} | {}",
            transfers, total_transfers, ngettext("file", "files", total_transfers), format_speed(speed));
        if (payload.contains("eta")) {
            auto eta = payload["eta"].get<double>();
            int secs = static_cast<int>(eta);
            text += std::format(" | {} {}:{:02d}", _("ETA"), secs / 60, secs % 60);
        }
        ui.status_label->set_text(text);
    } else if (type == "job_completed") {
        auto index = payload.value("index", static_cast<size_t>(0));
        if (index < m_ui_rows.size()) {
            auto& ui = m_ui_rows[index];
            ui.poll_timer.disconnect();
            ui.progress->set_fraction(0.0);
            ui.progress->set_visible(false);

            auto now = Glib::DateTime::create_now_local().format_iso8601();
            auto success = payload.value("success", false);
            auto stats_text = payload.value("stats_text", "");

            bool is_mount = (index < m_jobs.size() && m_jobs[index].type == rclone::JobType::Mount);

            if (success) {
                ui.status_label->set_text(_("Last run: success"));
                if (index < m_jobs.size()) {
                    m_jobs[index].last_status = "success";
                    m_jobs[index].last_run = now;
                }
                if (is_mount) {
                    ui.run_btn->set_visible(false);
                    ui.stop_btn->set_visible(true);
                } else {
                    ui.run_btn->set_visible(true);
                    ui.stop_btn->set_visible(false);
                }
            } else {
                ui.status_label->set_text(_("Last run: error"));
                if (index < m_jobs.size()) {
                    m_jobs[index].last_status = "error";
                    m_jobs[index].last_run = now;
                }
                ui.run_btn->set_visible(true);
                ui.stop_btn->set_visible(false);
            }
            ui.status_label->set_visible(true);

            // Show stats on the right
            if (!stats_text.empty()) {
                ui.stats_label->set_text(stats_text);
                ui.stats_label->set_visible(true);
            } else {
                ui.stats_label->set_visible(false);
            }

            save_jobs();
            refresh_log();
        }
    } else if (type == "job_stopped") {
        auto index = payload.value("index", static_cast<size_t>(0));
        if (index < m_ui_rows.size()) {
            auto& ui = m_ui_rows[index];
            ui.poll_timer.disconnect();
            ui.progress->set_fraction(0.0);
            ui.progress->set_visible(false);

            bool is_mount = (index < m_jobs.size() && m_jobs[index].type == rclone::JobType::Mount);
            ui.status_label->set_text(is_mount ? _("Unmounted") : _("Stopped"));
            ui.run_btn->set_visible(true);
            ui.stop_btn->set_visible(false);
            ui.stats_label->set_visible(false);

            // Update job state
            if (index < m_jobs.size()) {
                m_jobs[index].running = false;
                m_jobs[index].last_status = "stopped";
            }
            save_jobs();
            refresh_log();
        }
    }
}

// ── Import and export ──────────────────────────────────────────────────────

namespace {

// Fill the "%d" in a message already chosen with ngettext().
std::string format_count(const char* format, int n) {
    auto* text = g_strdup_printf(format, n);
    std::string out = text;
    g_free(text);
    return out;
}

const char* type_name(rclone::JobType t) {
    switch (t) {
        case rclone::JobType::Sync:  return _("Sync");
        case rclone::JobType::Copy:  return _("Copy");
        case rclone::JobType::Move:  return _("Move");
        case rclone::JobType::Mount: return _("Mount");
    }
    return "";
}

Glib::RefPtr<Gio::ListStore<Gtk::FileFilter>> json_filters() {
    auto json_filter = Gtk::FileFilter::create();
    json_filter->set_name(_("Mt. Sync jobs (JSON)"));
    json_filter->add_suffix("json");
    json_filter->add_mime_type("application/json");
    auto all_filter = Gtk::FileFilter::create();
    all_filter->set_name(_("All files"));
    all_filter->add_pattern("*");
    auto filters = Gio::ListStore<Gtk::FileFilter>::create();
    filters->append(json_filter);
    filters->append(all_filter);
    return filters;
}

// Largest import file accepted; a jobs file is a few kilobytes.
constexpr gsize kMaxImportBytes = 16 * 1024 * 1024;

} // namespace

void JobView::show_toast(const std::string& message) {
    auto* overlay = gtk_widget_get_ancestor(GTK_WIDGET(gobj()), ADW_TYPE_TOAST_OVERLAY);
    if (!overlay) return;
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(overlay), adw_toast_new(message.c_str()));
}

void JobView::show_alert(const std::string& heading, const std::string& body) {
    auto* dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(heading.c_str(), body.c_str()));
    adw_alert_dialog_add_response(dlg, "close", _("Close"));
    adw_alert_dialog_set_default_response(dlg, "close");
    adw_alert_dialog_set_close_response(dlg, "close");
    if (auto* root = get_root())
        adw_dialog_present(ADW_DIALOG(dlg), GTK_WIDGET(root->gobj()));
}

void JobView::on_export_jobs() {
    if (m_jobs.empty()) {
        show_toast(_("There are no jobs to export"));
        return;
    }

    // The dialog works on a snapshot, so jobs changing while it is open
    // can't shift which job a checkbox stands for.
    struct ExportPick {
        JobView* view;
        std::vector<rclone::Job> jobs;
        std::vector<GtkCheckButton*> checks;
    };
    auto* pick = new ExportPick{this, m_jobs, {}};

    auto* dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(
        _("Export Jobs"),
        _("Choose the jobs to save to a file. The file holds each job's settings and the names of the remotes it uses, not the remotes' passwords or tokens.")));
    adw_alert_dialog_add_response(dlg, "cancel", _("Cancel"));
    adw_alert_dialog_add_response(dlg, "export", _("Export…"));
    adw_alert_dialog_set_response_appearance(dlg, "export", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(dlg, "export");
    adw_alert_dialog_set_close_response(dlg, "cancel");

    auto* list = Gtk::make_managed<Gtk::ListBox>();
    list->set_selection_mode(Gtk::SelectionMode::NONE);
    list->add_css_class("boxed-list");

    auto update_enabled = [pick, dlg]() {
        bool any = false;
        for (auto* c : pick->checks)
            any = any || gtk_check_button_get_active(c);
        adw_alert_dialog_set_response_enabled(dlg, "export", any);
    };

    for (const auto& job : pick->jobs) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), job_display_name(job).c_str());
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        auto subtitle = std::string(type_name(job.type)) + " · " + job.source + " → " + job.destination;
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle.c_str());
        adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(row), 1);

        auto* check = gtk_check_button_new();
        gtk_check_button_set_active(GTK_CHECK_BUTTON(check), TRUE);
        gtk_widget_set_valign(check, GTK_ALIGN_CENTER);
        adw_action_row_add_prefix(ADW_ACTION_ROW(row), check);
        adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), check);
        pick->checks.push_back(GTK_CHECK_BUTTON(check));

        auto* cb = new std::function<void()>(update_enabled);
        g_signal_connect_data(check, "toggled",
            G_CALLBACK(+[](GtkCheckButton*, gpointer data) {
                (*static_cast<std::function<void()>*>(data))();
            }),
            cb,
            +[](gpointer data, GClosure*) { delete static_cast<std::function<void()>*>(data); },
            GConnectFlags(0));

        gtk_list_box_append(GTK_LIST_BOX(list->gobj()), row);
    }

    auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_propagate_natural_height(true);
    scroll->set_max_content_height(360);
    scroll->set_child(*list);
    adw_alert_dialog_set_extra_child(dlg, GTK_WIDGET(scroll->gobj()));

    g_signal_connect_data(dlg, "response",
        G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
            auto* pick = static_cast<ExportPick*>(data);
            if (std::string_view(response) != "export") return;
            std::vector<rclone::Job> chosen;
            for (size_t i = 0; i < pick->checks.size() && i < pick->jobs.size(); ++i)
                if (gtk_check_button_get_active(pick->checks[i]))
                    chosen.push_back(pick->jobs[i]);
            if (!chosen.empty())
                pick->view->write_export(std::move(chosen));
        }),
        pick,
        +[](gpointer data, GClosure*) { delete static_cast<ExportPick*>(data); },
        GConnectFlags(0));

    if (auto* root = get_root())
        adw_dialog_present(ADW_DIALOG(dlg), GTK_WIDGET(root->gobj()));
}

void JobView::write_export(std::vector<rclone::Job> jobs) {
    auto file_dialog = Gtk::FileDialog::create();
    file_dialog->set_title(_("Export Jobs"));
    file_dialog->set_initial_name("mtsync-jobs.json");
    file_dialog->set_filters(json_filters());
    file_dialog->set_modal(true);

    auto* parent = dynamic_cast<Gtk::Window*>(get_root());
    auto on_chosen = [this, file_dialog, chosen = std::move(jobs)](
            const Glib::RefPtr<Gio::AsyncResult>& result) {
        Glib::RefPtr<Gio::File> file;
        try {
            file = file_dialog->save_finish(result);
        } catch (const Gtk::DialogError&) {
            return; // cancelled
        } catch (const Glib::Error& e) {
            show_alert(_("Could Not Export Jobs"), e.what());
            return;
        }
        if (!file) return;

        auto now = Glib::DateTime::create_now_local().format_iso8601();
        auto text = jobs::export_jobs(chosen, MTSYNC_VERSION, now).dump(2) + "\n";
        try {
            std::string new_etag;
            file->replace_contents(text, "", new_etag);
        } catch (const Glib::Error& e) {
            show_alert(_("Could Not Export Jobs"), e.what());
            return;
        }
        int n = static_cast<int>(chosen.size());
        show_toast(format_count(ngettext("Exported %d job", "Exported %d jobs", static_cast<unsigned long>(n)), n));
    };
    if (parent)
        file_dialog->save(*parent, on_chosen);
    else
        file_dialog->save(on_chosen);
}

void JobView::on_import_jobs() {
    auto file_dialog = Gtk::FileDialog::create();
    file_dialog->set_title(_("Import Jobs"));
    file_dialog->set_filters(json_filters());
    file_dialog->set_modal(true);

    auto* parent = dynamic_cast<Gtk::Window*>(get_root());
    auto on_chosen = [this, file_dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
        Glib::RefPtr<Gio::File> file;
        try {
            file = file_dialog->open_finish(result);
        } catch (const Gtk::DialogError&) {
            return; // cancelled
        } catch (const Glib::Error& e) {
            show_alert(_("Could Not Import Jobs"), e.what());
            return;
        }
        if (!file) return;

        file->load_contents_async([this, file](const Glib::RefPtr<Gio::AsyncResult>& res) {
            char* contents = nullptr;
            gsize length = 0;
            try {
                file->load_contents_finish(res, contents, length);
            } catch (const Glib::Error& e) {
                show_alert(_("Could Not Import Jobs"), e.what());
                return;
            }
            std::string text;
            if (contents && length <= kMaxImportBytes)
                text.assign(contents, length);
            g_free(contents);
            if (length > kMaxImportBytes) {
                show_alert(_("Could Not Import Jobs"),
                           _("The file is too large to be a Mt. Sync jobs file."));
                return;
            }

            auto parsed = jobs::parse_import(text);
            if (!parsed) {
                show_alert(_("Could Not Import Jobs"), parsed.error());
                return;
            }
            apply_import(std::move(parsed.value()));
        });
    };
    if (parent)
        file_dialog->open(*parent, on_chosen);
    else
        file_dialog->open(on_chosen);
}

void JobView::apply_import(jobs::ImportResult result) {
    std::vector<rclone::Job> fresh, conflicts;
    for (auto& job : result.jobs) {
        bool exists = std::any_of(m_jobs.begin(), m_jobs.end(),
            [&](const rclone::Job& j) { return j.id == job.id; });
        (exists ? conflicts : fresh).push_back(std::move(job));
    }

    if (conflicts.empty()) {
        finish_import(std::move(fresh), {}, ConflictChoice::Skip, result.invalid);
        return;
    }

    std::string names;
    for (const auto& job : conflicts)
        names += "\n• " + job_display_name(job);

    int n = static_cast<int>(conflicts.size());
    auto heading = format_count(ngettext("%d Job Already Exists", "%d Jobs Already Exist", static_cast<unsigned long>(n)), n);
    auto body = std::string(ngettext(
        "This job in the file is already in your job list:",
        "These jobs in the file are already in your job list:",
        static_cast<unsigned long>(n))) + names;
    body += "\n\n";
    body += _("Skip keeps your jobs as they are. Import as Copies adds the file's versions as new jobs. Replace overwrites your jobs with the file's versions.");

    auto* dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(heading.c_str(), body.c_str()));
    adw_alert_dialog_add_response(dlg, "cancel",  _("Cancel"));
    adw_alert_dialog_add_response(dlg, "skip",    _("Skip"));
    adw_alert_dialog_add_response(dlg, "copies",  _("Import as Copies"));
    adw_alert_dialog_add_response(dlg, "replace", _("Replace"));
    adw_alert_dialog_set_response_appearance(dlg, "replace", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_default_response(dlg, "skip");
    adw_alert_dialog_set_close_response(dlg, "cancel");

    struct Pending {
        JobView* view;
        std::vector<rclone::Job> fresh;
        std::vector<rclone::Job> conflicts;
        int invalid;
    };
    auto* pending = new Pending{this, std::move(fresh), std::move(conflicts), result.invalid};

    g_signal_connect_data(dlg, "response",
        G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
            auto* p = static_cast<Pending*>(data);
            std::string_view r(response);
            ConflictChoice choice;
            if      (r == "skip")    choice = ConflictChoice::Skip;
            else if (r == "copies")  choice = ConflictChoice::Copies;
            else if (r == "replace") choice = ConflictChoice::Replace;
            else return; // cancelled: import nothing
            p->view->finish_import(std::move(p->fresh), std::move(p->conflicts), choice, p->invalid);
        }),
        pending,
        +[](gpointer data, GClosure*) { delete static_cast<Pending*>(data); },
        GConnectFlags(0));

    if (auto* root = get_root())
        adw_dialog_present(ADW_DIALOG(dlg), GTK_WIDGET(root->gobj()));
}

void JobView::finish_import(std::vector<rclone::Job> fresh, std::vector<rclone::Job> conflicts,
                            ConflictChoice choice, int invalid) {
    int skipped = 0, replaced = 0;
    std::vector<rclone::Job> imported; // every job that ends up in the list, for the remote check

    if (choice == ConflictChoice::Skip) {
        skipped = static_cast<int>(conflicts.size());
    } else if (choice == ConflictChoice::Copies) {
        for (auto& job : conflicts) {
            job.id = jobs::generate_uuid();
            fresh.push_back(std::move(job));
        }
    } else {
        for (auto& job : conflicts) {
            // Look the job up again: the list may have changed while the dialog was open.
            auto it = std::find_if(m_jobs.begin(), m_jobs.end(),
                [&](const rclone::Job& j) { return j.id == job.id; });
            if (it == m_jobs.end()) {
                fresh.push_back(std::move(job));
                continue;
            }
            // Keep this computer's run state for the job (a mount stays shown as mounted).
            job.active      = it->active;
            job.running     = it->running;
            job.last_start  = it->last_start;
            job.last_run    = it->last_run;
            job.last_status = it->last_status;
            auto index = static_cast<size_t>(it - m_jobs.begin());
            *it = job;
            imported.push_back(job);
            ++replaced;
            if (m_daemon_proxy && m_daemon_proxy->is_connected())
                m_daemon_proxy->update_job(index, m_jobs[index], [](auto) {});
        }
        if (replaced > 0) {
            save_jobs();
            rebuild_ui();
        }
    }

    int added = static_cast<int>(fresh.size());
    for (auto& job : fresh) {
        imported.push_back(job);
        add_job_no_run(std::move(job)); // never runs it: imported jobs wait for review
    }

    if (added == 0 && replaced == 0) {
        show_import_summary(added, replaced, skipped, invalid, {});
        return;
    }

    std::vector<std::string> used;
    for (const auto& job : imported)
        for (auto& name : jobs::remotes_used(job))
            if (std::find(used.begin(), used.end(), name) == used.end())
                used.push_back(std::move(name));

    if (used.empty()) {
        show_import_summary(added, replaced, skipped, invalid, {});
        return;
    }

    m_manager.cli().list_remotes(
        [this, added, replaced, skipped, invalid, used = std::move(used)](auto remotes) {
            std::vector<std::string> missing;
            if (remotes.has_value()) {
                for (const auto& name : used) {
                    bool found = std::any_of(remotes->begin(), remotes->end(),
                        [&](const rclone::RemoteInfo& r) { return r.name == name; });
                    if (!found) missing.push_back(name);
                }
            }
            show_import_summary(added, replaced, skipped, invalid, std::move(missing));
        });
}

void JobView::show_import_summary(int added, int replaced, int skipped, int invalid,
                                  std::vector<std::string> missing_remotes) {
    std::string body;
    auto add_line = [&body](const std::string& line) {
        if (!body.empty()) body += "\n";
        body += line;
    };

    if (added > 0)
        add_line(format_count(ngettext("%d job was added.", "%d jobs were added.", static_cast<unsigned long>(added)), added));
    if (replaced > 0)
        add_line(format_count(ngettext("%d job was replaced.", "%d jobs were replaced.", static_cast<unsigned long>(replaced)), replaced));
    if (skipped > 0)
        add_line(format_count(ngettext("%d job that already exists was skipped.", "%d jobs that already exist were skipped.", static_cast<unsigned long>(skipped)), skipped));
    if (invalid > 0)
        add_line(format_count(ngettext("%d entry in the file was not a valid job and was left out.", "%d entries in the file were not valid jobs and were left out.", static_cast<unsigned long>(invalid)), invalid));

    if (added + replaced > 0) {
        body += "\n\n";
        body += _("Schedules, watch mode and mount at start-up are turned off on imported jobs, so nothing runs until you check them. Edit a job to turn them back on.");
    }

    if (!missing_remotes.empty()) {
        std::string names;
        for (const auto& name : missing_remotes) {
            if (!names.empty()) names += ", ";
            names += name;
        }
        body += "\n\n";
        auto* text = g_strdup_printf(
            ngettext("This remote is not set up on this computer: %s. Add it in the Remotes tab before running the jobs that use it.",
                     "These remotes are not set up on this computer: %s. Add them in the Remotes tab before running the jobs that use them.",
                     static_cast<unsigned long>(missing_remotes.size())),
            names.c_str());
        body += text;
        g_free(text);
    }

    show_alert(added + replaced > 0 ? _("Jobs Imported") : _("No Jobs Imported"), body);
}

} // namespace mtsync

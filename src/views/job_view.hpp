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

#include "daemon_proxy.hpp"
#include "jobs/job_transfer.hpp"
#include "rclone/rclone_types.hpp"
#include "widgets/file_row.hpp"
#include <adwaita.h>
#include <giomm.h>
#include <gtkmm.h>
#include <memory>
#include <vector>

namespace mtsync {

namespace rclone { class RcloneManager; }
class LogViewDialog;

class JobView : public Gtk::Box {
public:
    JobView(rclone::RcloneManager& manager, DaemonProxy* daemon_proxy);
    ~JobView() override;

    void add_job(rclone::Job job);
    void add_job_no_run(rclone::Job job);

    // Emitted by the button shown in place of the activity log when it is off.
    sigc::signal<void()> signal_open_log_settings;

private:
    rclone::RcloneManager& m_manager;
    DaemonProxy* m_daemon_proxy = nullptr;

    Gtk::ScrolledWindow m_scroll;
    Gtk::Widget* m_group_sync  = nullptr;
    Gtk::Widget* m_group_copy  = nullptr;
    Gtk::Widget* m_group_move  = nullptr;
    Gtk::Widget* m_group_mount = nullptr;

    Gtk::Paned                                 m_paned;
    Gtk::Box*                                  m_log_box = nullptr;
    Gtk::Box*                                  m_log_off_bar = nullptr;  // shown instead when the log is off
    Gtk::ScrolledWindow                        m_log_scroll;
    Gtk::ColumnView*                           m_log_column_view = nullptr;
    Glib::RefPtr<Gio::ListStore<LogEntry>>     m_log_store;
    Glib::RefPtr<Gtk::MultiSelection>          m_log_selection;
    Gtk::Button*                               m_log_delete_btn = nullptr;
    Gtk::Button*                               m_log_clear_filter_btn = nullptr;
    std::string                                m_log_filter_id;  // job whose entries are shown; empty = all

    std::vector<rclone::Job> m_jobs;
    std::string              m_config_path;

    struct JobUI {
        Gtk::Widget*                      row          = nullptr;
        Gtk::Widget*                      group        = nullptr;
        std::unique_ptr<Gtk::Button>      run_btn;
        std::unique_ptr<Gtk::Button>      stop_btn;
        std::unique_ptr<Gtk::ToggleButton> filter_btn;
        std::unique_ptr<Gtk::Button>      edit_btn;
        std::unique_ptr<Gtk::Button>      del_btn;
        std::unique_ptr<Gtk::ProgressBar> progress;
        std::unique_ptr<Gtk::Label>       status_label;
        std::unique_ptr<Gtk::Label>       stats_label;
        int64_t                           jobid        = -1;
        sigc::connection                  poll_timer;
    };
    std::vector<JobUI> m_ui_rows;

    std::unique_ptr<LogViewDialog> m_log_dialog;

    Gtk::Widget* group_for_type(rclone::JobType t);
    void update_group_visibility();
    void load_jobs();
    void save_jobs();
    void rebuild_ui();
    void append_job_row(size_t index);
    void remove_job_row(size_t index);
    void show_add_form();
    void show_edit_form(size_t index);
    void update_job(rclone::Job job, bool run);
    void on_run_job(size_t index);
    void on_stop_job(size_t index);
    void on_delete_job(size_t index);
    void refresh_log();
    void update_log_visibility();
    void set_log_filter(const std::string& job_id);
    void on_log_row_activated(guint position);
    void on_delete_log_entries();
    void delete_selected_log_entries();
    void update_log_delete_button();
    std::string format_speed(double bytes_per_sec);
    void on_daemon_message(const nlohmann::json& msg);

    // Import and export (Jobs header menu)
    Glib::RefPtr<Gio::SimpleActionGroup> m_job_actions;
    void on_export_jobs();
    void write_export(std::vector<rclone::Job> jobs);
    void on_import_jobs();
    void apply_import(jobs::ImportResult result);
    enum class ConflictChoice { Skip, Copies, Replace };
    void finish_import(std::vector<rclone::Job> jobs, std::vector<rclone::Job> conflicts,
                       ConflictChoice choice, int invalid);
    void show_import_summary(int added, int replaced, int skipped, int invalid,
                             std::vector<std::string> missing_remotes);
    void show_alert(const std::string& heading, const std::string& body);
    void show_toast(const std::string& message);
};

} // namespace mtsync

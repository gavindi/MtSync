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

#include "rclone/rclone_manager.hpp"
#include "rclone/rc_flags.hpp"
#include "tray.hpp"
#include "notification.hpp"
#include "ipc/server.hpp"
#include "ipc/protocol.hpp"
#include "watch/directory_watcher.hpp"
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <nlohmann/json.hpp>
#include <sigc++/sigc++.h>
#include <giomm/networkmonitor.h>

namespace fs = std::filesystem;
namespace rclone = mtsync::rclone;

namespace mtsync {

class MtSyncDaemon {
public:
    MtSyncDaemon();
    ~MtSyncDaemon();

    void run();
    void stop();

private:
    void load_jobs();
    void save_jobs();
    void schedule_all_jobs();
    void schedule_job(size_t index);
    void on_run_job(size_t index, const std::string& trigger = "");

    // Mount jobs: probe the remote, then mount. An unreachable remote never gets
    // a FUSE mount, since a mount rclone can't serve blocks every stat() on it
    // (GNOME's file monitors included) for minutes. With defer_on_unreachable,
    // a failed probe schedules a background retry instead of failing the job.
    void start_mount(size_t index, bool defer_on_unreachable);
    void defer_mount(size_t index, const std::string& reason);
    void schedule_mount_retry(size_t index, unsigned int delay_ms);
    void clear_mount_deferral(size_t index);
    // The rclone process that runs this job: its own if it has a bandwidth
    // limit, otherwise the shared one.
    rclone::RcloneRc& rc_for(size_t index);
    void release_limited_rc(size_t index);
    void on_mount_failed(size_t index, const std::string& error);
    void on_network_changed(bool available);
    void on_job_completed(size_t index, bool success, const std::string& error_msg = "",
                           const std::string& output_log = "");

    void setup_all_watches();
    void setup_watch(size_t index);
    void teardown_watch(size_t index);
    void on_watch_changed(size_t index);
    void fire_watch_triggered_run(size_t index);

    struct JobState {
        sigc::connection  poll_timer;
        sigc::connection  sched_timer;
        sigc::connection  retry_timer;
        int64_t           job_id         = -1;
        uint8_t           submitting     = 0; // on_run_job called but RC hasn't returned ID yet
        uint8_t           poll_in_flight = 0; // poll HTTP request pending, skip next tick
        int               poll_failures  = 0; // consecutive failed status polls; job may still be alive on rcd
        int               retry_count    = 0; // transfer retries; for mounts, deferred startup attempts
        unsigned          mount_gen      = 0; // bumped to abandon an in-flight mount probe
        bool              bisync_force_resync   = false; // consumed once by on_run_job to add resync:true
        bool              bisync_resync_retried = false; // single-shot guard against retry loops
        rclone::SyncStats last_stats;
        // rclone's bandwidth limit covers a whole process, so a job with a limit
        // runs in an rclone of its own. Null for jobs without one.
        std::shared_ptr<rclone::RcloneRc> limited_rc;

        // Watch mode (inotify/Gio::FileMonitor-triggered runs)
        std::unique_ptr<watch::DirectoryWatcher> watcher; // null if watch inactive for this job
        sigc::connection watch_debounce_timer;
        int64_t          watch_burst_start_ms = 0; // monotonic ms when the current pending burst began
        bool             watch_pending        = false;
    };

    rclone::RcloneManager m_manager;
    std::vector<rclone::Job>   m_jobs;
    std::vector<JobState>      m_job_state;
    std::string m_config_path;

    // Maps extra rclone flags to RC options. Loaded from the running rclone
    // once it starts; empty until then, when the built-in fallback is used.
    rclone::RcFlagTable m_flag_table;
    // Flag warnings already written to the activity log this session (job id
    // + message), so a job scheduled every minute doesn't repeat them each run.
    std::set<std::string> m_flag_warnings_logged;

    std::unique_ptr<TrayIcon> m_tray;
    std::unique_ptr<ipc::IpcServer> m_ipc_server;

    int m_running_job_count = 0;

    sigc::connection m_mount_health_timer;
    sigc::connection m_log_prune_timer;

    Glib::RefPtr<Gio::NetworkMonitor> m_net_monitor;
    sigc::connection m_net_changed_conn;

    void update_tray_animation();

    bool m_running      = true;
    bool m_quit_pending = false;
};

} // namespace mtsync

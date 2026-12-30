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

#include "daemon.hpp"
#include "log/activity_log.hpp"
#include "rclone/cron_utils.hpp"
#include "rclone/error_hints.hpp"
#include "ipc/protocol.hpp"
#include "settings.hpp"
#include "sandbox.hpp"
#include <glibmm/i18n.h>
#include <algorithm>
#include <format>
#include <iostream>
#include <unordered_set>
#include <sstream>
#include <glibmm.h>
#include <glib-unix.h>

using json = nlohmann::json;

namespace {

json make_response(mtsync::ipc::ResponseType type, const json& payload,
                   const json& request = json{}) {
    json resp = {
        {"type", type},
        {"payload", payload}
    };
    if (request.contains("request_id")) {
        resp["request_id"] = request["request_id"];
    }
    return resp;
}

const char* type_str(rclone::JobType t) {
    switch (t) {
        case rclone::JobType::Sync:  return "SYNC";
        case rclone::JobType::Copy:  return "COPY";
        case rclone::JobType::Move:  return "MOVE";
        case rclone::JobType::Mount: return "MOUNT";
    }
    return "?";
}

std::string format_bytes(int64_t bytes) {
    if (bytes < 1024) return std::format("{} B", bytes);
    if (bytes < 1024 * 1024) return std::format("{:.1f} KB", bytes / 1024.0);
    if (bytes < 1024LL * 1024 * 1024) return std::format("{:.1f} MB", bytes / (1024.0 * 1024));
    return std::format("{:.2f} GB", bytes / (1024.0 * 1024 * 1024));
}

std::string format_speed(double bps) {
    if (bps < 1024) return std::format("{:.0f} B/s", bps);
    if (bps < 1024 * 1024) return std::format("{:.1f} KB/s", bps / 1024);
    if (bps < 1024 * 1024 * 1024) return std::format("{:.1f} MB/s", bps / (1024.0 * 1024));
    return std::format("{:.1f} GB/s", bps / (1024.0 * 1024 * 1024));
}

std::string format_duration(double seconds) {
    if (seconds > 0 && seconds < 1) return "<1s";
    auto total_secs = static_cast<int64_t>(seconds);
    if (total_secs < 60) return std::format("{}s", total_secs);
    auto mins = total_secs / 60;
    auto secs = total_secs % 60;
    if (mins < 60) return std::format("{}m {}s", mins, secs);
    auto hrs = mins / 60;
    auto rem_mins = mins % 60;
    return std::format("{}h {}m {}s", hrs, rem_mins, secs);
}

// rclone's stderr can run to many lines; the activity log holds one line per
// entry, so keep only the last non-empty line (where rclone puts the reason).
std::string last_line(const std::string& s) {
    auto end = s.find_last_not_of(" \t\r\n");
    if (end == std::string::npos) return "";
    auto start = s.find_last_of('\n', end);
    start = (start == std::string::npos) ? 0 : start + 1;
    return s.substr(start, end - start + 1);
}

static std::string sanitize_filename(const std::string& s) {
    std::string out;
    for (unsigned char c : s)
        out += (std::isalnum(c) || c == '-' || c == '_' || c == '.') ? (char)c : '_';
    return out.empty() ? "job" : out;
}

static std::string write_error_log(const rclone::Job& job, const std::string& error_msg) {
    if (!mtsync::activity_log::enabled()) return "";

    auto dir = fs::path(g_get_user_state_dir()) / "mtsync" / "errors";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return "";

    auto ts  = Glib::DateTime::create_now_local().format("%Y-%m-%d-%H-%M-%S");
    auto pos = job.source.rfind('/');
    auto src = (pos != std::string::npos) ? job.source.substr(pos + 1) : job.source;
    auto fname = sanitize_filename(src) + "-" + std::string(ts.raw()) + ".log";
    auto path  = dir / fname;

    std::ofstream f(path);
    if (!f) return "";

    auto human_ts = Glib::DateTime::create_now_local().format("%Y-%m-%d %H:%M:%S");
    f << "MtSync Error Log\n================\n"
      << "Timestamp:   " << human_ts.raw()     << "\n"
      << "Job ID:      " << job.id             << "\n"
      << "Type:        " << type_str(job.type) << "\n"
      << "Source:      " << job.source         << "\n"
      << "Destination: " << job.destination    << "\n"
      << "\nError:\n"    << error_msg          << "\n";
    if (auto hint = rclone::error_hint(error_msg); !hint.empty())
        f << "\nHint:\n" << hint << "\n";

    return f.good() ? path.string() : "";
}

} // namespace

namespace mtsync {

MtSyncDaemon::MtSyncDaemon() {
    auto config_dir = fs::path(g_get_user_config_dir()) / "mtsync";
    fs::create_directories(config_dir);
    m_config_path = (config_dir / "jobs.json").string();

    load_jobs();

    // Apply the activity log retention setting once at startup, then daily.
    activity_log::prune(load_settings().activity_log_retention_days);
    m_log_prune_timer = Glib::signal_timeout().connect([this]() -> bool {
        if (!m_running) return false;
        activity_log::prune(load_settings().activity_log_retention_days);
        return true;
    }, 24 * 60 * 60 * 1000);

    m_tray = std::make_unique<TrayIcon>();
    m_tray->set_tooltip(_("Mt. Sync - rclone GUI"));
    m_tray->signal_show_window().connect([this]() {
        if (m_ipc_server->client_count() > 0) {
            m_ipc_server->send_to_all(make_response(ipc::ResponseType::ShowWindow, {}));
        } else {
            // No GUI connected — launch one; --show overrides start_minimized.
            std::string exe = sandbox::self_exe();
            if (exe.empty()) return;
            try {
                Glib::spawn_async({}, {exe, "--show"});
            } catch (const Glib::Error& e) {
                g_warning("Failed to launch GUI: %s", e.what());
            }
        }
    });
    m_tray->signal_quit().connect([this]() {
        stop();
    });

    m_ipc_server = std::make_unique<ipc::IpcServer>();
    m_ipc_server->signal_message().connect([this](const json& msg) {
        auto msg_type = msg.value("type", "");
        auto payload = msg.value("payload", json{});

        try {
            if (msg_type == "get_jobs") {
                json response_payload = {{"jobs", m_jobs}};
                m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobsList, response_payload, msg));

            } else if (msg_type == "add_job") {
                m_jobs.push_back(payload.get<rclone::Job>());
                m_job_state.resize(m_jobs.size());
                save_jobs();
                schedule_all_jobs();
                setup_all_watches();
                json response_payload = {{"index", m_jobs.size() - 1}, {"job", m_jobs.back()}};
                m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobAdded, response_payload, msg));

            } else if (msg_type == "update_job") {
                auto index = payload.value("index", static_cast<size_t>(-1));
                if (index < m_jobs.size()) {
                    bool was_deferred = index < m_job_state.size()
                        && m_job_state[index].retry_count > 0
                        && m_jobs[index].type == rclone::JobType::Mount;
                    clear_mount_deferral(index);
                    m_jobs[index] = payload.value("job", rclone::Job{});
                    // A deferred startup mount keeps waiting for its remote after an
                    // edit, unless the edit turned mount-at-startup off.
                    if (was_deferred && m_jobs[index].type == rclone::JobType::Mount
                        && m_jobs[index].mount_at_startup && !m_jobs[index].active)
                        schedule_mount_retry(index, 1000);
                    save_jobs();
                    schedule_all_jobs();
                    setup_all_watches();
                    json response_payload = {{"index", index}, {"job", m_jobs[index]}};
                    m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobUpdated, response_payload, msg));
                }

            } else if (msg_type == "delete_job") {
                auto index = payload.value("index", static_cast<size_t>(-1));
                if (index < m_jobs.size()) {
                    // If a non-mount job is actively running, its in-flight HTTP callbacks
                    // will be ignored (UUID mismatch after erasure), so adjust the counter now.
                    if (m_jobs[index].type != rclone::JobType::Mount
                        && index < m_job_state.size() && m_job_state[index].job_id >= 0) {
                        m_running_job_count--;
                        if (m_running_job_count < 0) m_running_job_count = 0;
                        update_tray_animation();
                    }
                    // Disconnect timers, then erase both vectors in one step each.
                    if (index < m_job_state.size()) {
                        m_job_state[index].sched_timer.disconnect();
                        m_job_state[index].poll_timer.disconnect();
                        m_job_state[index].retry_timer.disconnect();
                        m_job_state[index].watch_debounce_timer.disconnect();
                        m_job_state[index].watcher.reset();
                        m_job_state.erase(m_job_state.begin() + index);
                    }
                    m_jobs.erase(m_jobs.begin() + index);
                    save_jobs();
                    setup_all_watches();
                    json response_payload = {{"index", index}};
                    m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobDeleted, response_payload, msg));
                }

            } else if (msg_type == "run_job") {
                auto index = payload.value("index", static_cast<size_t>(-1));
                if (index < m_jobs.size()) {
                    on_run_job(index);
                    json response_payload = {{"index", index}};
                    m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobStarted, response_payload, msg));
                }

            } else if (msg_type == "stop_job") {
                auto index = payload.value("index", static_cast<size_t>(-1));
                if (index < m_jobs.size() && m_jobs[index].type == rclone::JobType::Mount) {
                    clear_mount_deferral(index);
                    std::string job_uuid = m_jobs[index].id;
                    m_manager.rc().unmount_async(m_jobs[index].destination, [this, index, job_uuid](auto) {
                        if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
                        m_jobs[index].active = false;
                        activity_log::append_line(std::format("STOPPED   {} [{}] user stopped",
                            m_jobs[index].id, type_str(m_jobs[index].type)));
                        json response_payload = {{"index", index}, {"success", true}};
                        m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobCompleted, response_payload));
                    });
                } else if (index < m_job_state.size() && m_job_state[index].job_id >= 0) {
                    m_job_state[index].retry_timer.disconnect();
                    std::string job_uuid = m_jobs[index].id;
                    rc_for(index).job_stop(m_job_state[index].job_id, [this, index, msg, job_uuid](auto) {
                        if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
                        if (index >= m_job_state.size() || m_job_state[index].job_id < 0) return;
                        m_job_state[index].poll_timer.disconnect();
                        m_job_state[index].job_id = -1;
                        m_job_state[index].poll_in_flight = false;
                        release_limited_rc(index);
                        m_jobs[index].running = false;
                        save_jobs();
                        activity_log::append_line(std::format("STOPPED   {} [{}] user stopped",
                            m_jobs[index].id, type_str(m_jobs[index].type)));
                        m_running_job_count--;
                        if (m_running_job_count < 0) m_running_job_count = 0;
                        update_tray_animation();
                        json response_payload = {{"index", index}};
                        m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobStopped, response_payload, msg));
                    });
                }

            } else if (msg_type == "get_remotes") {
                m_manager.cli().list_remotes([this, msg](std::expected<std::vector<rclone::RemoteInfo>, std::string> result) {
                    json response_payload;
                    if (result.has_value()) {
                        response_payload = {{"remotes", json::array()}};
                        for (auto& remote : result.value()) {
                            response_payload["remotes"].push_back({
                                {"name", remote.name},
                                {"type", remote.type}
                            });
                        }
                    } else {
                        response_payload = {{"error", result.error()}};
                    }
                    m_ipc_server->send_to_all(make_response(ipc::ResponseType::RemotesList, response_payload, msg));
                });

            } else if (msg_type == "quit") {
                if (!m_quit_pending) {
                    m_quit_pending = true;
                    // Defer stop() to the next event-loop tick so we don't destroy
                    // the IpcServer (and its m_clients map) while still inside
                    // IpcServer::read_from_client() — which would be use-after-free.
                    Glib::signal_idle().connect_once([this]() { stop(); });
                }

            } else {
                json response_payload = {{"error", "Unknown request type: " + msg_type}};
                m_ipc_server->send_to_all(make_response(ipc::ResponseType::Error, response_payload, msg));
            }
        } catch (const std::exception& e) {
            json response_payload = {{"error", std::string(e.what())}};
            m_ipc_server->send_to_all(make_response(ipc::ResponseType::Error, response_payload, msg));
        }
    });

    m_manager.rc().ensure_daemon([this](auto result) {
        if (!m_running) return;
        if (!result.has_value()) return;

        // Learn how this rclone's flags map to RC options. rclone before 1.69
        // has no options/info; jobs then keep using the built-in table.
        m_manager.rc().options_info([this](auto info) {
            if (!m_running) return;
            if (!info.has_value()) {
                g_message("rclone options/info unavailable (%s); using built-in flag table",
                          info.error().c_str());
                return;
            }
            auto table = rclone::RcFlagTable::from_options_info(info.value());
            if (!table.empty()) m_flag_table = std::move(table);
        });

        // First, check which mount points are already active (e.g. from a previous session)
        m_manager.rc().list_mounts([this](auto result) {
            if (!m_running) return;
            std::set<std::string> active_mounts;
            if (result.has_value()) {
                active_mounts = std::set<std::string>(result.value().begin(), result.value().end());
            }

            // For each mount job, verify if it's actually mounted or needs auto-start
            for (size_t i = 0; i < m_jobs.size(); ++i) {
                if (m_jobs[i].type != rclone::JobType::Mount) continue;

                // Extract the mount point (destination) from the job
                std::string mount_point = m_jobs[i].destination;

                if (active_mounts.count(mount_point)) {
                    // Mount already exists — mark as running/active
                    m_jobs[i].running = true;
                    m_jobs[i].active = true;
                } else if (m_jobs[i].mount_at_startup) {
                    // Not mounted but flagged for auto-mount — start it once the
                    // remote is reachable (see start_mount)
                    on_run_job(i, "startup");
                }
            }

            save_jobs();

            // Broadcast updated job list so any connected GUI sees the correct state
            json response_payload = {{"jobs", m_jobs}};
            m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobsList, response_payload));
        });
    });

    schedule_all_jobs();
    setup_all_watches();

    // Deferred startup mounts retry as soon as the network comes (back) up,
    // instead of waiting out their backoff timer.
    m_net_monitor = Gio::NetworkMonitor::get_default();
    if (m_net_monitor) {
        m_net_changed_conn = m_net_monitor->signal_network_changed().connect(
            sigc::mem_fun(*this, &MtSyncDaemon::on_network_changed));
    }

    // Periodically verify mount liveness via rclone RC (every 60s).
    // Detects mounts that silently died (network loss, rclone crash)
    // so users/file managers don't access dead FUSE mount points.
    m_mount_health_timer = Glib::signal_timeout().connect([this]() -> bool {
        if (!m_running) return false;
        bool has_active_mount = false;
        for (auto& j : m_jobs)
            if (j.type == rclone::JobType::Mount && j.active) { has_active_mount = true; break; }
        if (!has_active_mount) return true;
        m_manager.rc().list_mounts([this](auto result) {
            if (!m_running) return;
            std::unordered_set<std::string> live_mounts;
            if (result.has_value()) {
                live_mounts = std::unordered_set<std::string>(
                    result.value().begin(), result.value().end());
            }
            bool changed = false;
            for (size_t i = 0; i < m_jobs.size(); ++i) {
                if (m_jobs[i].type != rclone::JobType::Mount) continue;
                if (!m_jobs[i].active) continue;
                if (!live_mounts.count(m_jobs[i].destination)) {
                    m_jobs[i].active = false;
                    m_jobs[i].running = false;
                    changed = true;
                    activity_log::append_line(std::format("STALE     {} [MOUNT] {} no longer mounted",
                        m_jobs[i].id, m_jobs[i].destination));
                    json rp = {{"index", i}, {"success", false}};
                    m_ipc_server->send_to_all(
                        make_response(ipc::ResponseType::JobCompleted, rp));
                }
            }
            if (changed) save_jobs();
        });
        return true;
    }, 60000);
}

MtSyncDaemon::~MtSyncDaemon() {
    stop();
}

void MtSyncDaemon::stop() {
    m_running = false;

    for (auto& s : m_job_state) {
        s.poll_timer.disconnect();
        s.sched_timer.disconnect();
        s.retry_timer.disconnect();
        s.watch_debounce_timer.disconnect();
        s.watcher.reset();
    }
    m_mount_health_timer.disconnect();
    m_log_prune_timer.disconnect();
    m_net_changed_conn.disconnect();
    m_job_state.clear();

    m_ipc_server.reset();
    m_tray.reset();

    m_manager.rc().stop_daemon();
}

void MtSyncDaemon::run() {
    if (!m_ipc_server->start()) {
        g_error("Failed to start IPC server");
        return;
    }

    // Handle SIGTERM/SIGINT via GLib's signal sources so the callback is delivered
    // on the main loop rather than interrupting a syscall. std::signal() + SA_RESTART
    // (the Linux default) would silently restart g_main_context_iteration, making the
    // daemon unresponsive to kill signals.
    guint sigterm_src = g_unix_signal_add(SIGTERM, [](gpointer data) -> gboolean {
        static_cast<MtSyncDaemon*>(data)->stop();
        return G_SOURCE_REMOVE;
    }, this);
    guint sigint_src = g_unix_signal_add(SIGINT, [](gpointer data) -> gboolean {
        static_cast<MtSyncDaemon*>(data)->stop();
        return G_SOURCE_REMOVE;
    }, this);

    g_message("Mt. Sync daemon started");

    while (m_running) {
        g_main_context_iteration(nullptr, true);
    }

    g_message("Mt. Sync daemon stopped");

    g_source_remove(sigterm_src);
    g_source_remove(sigint_src);
}

void MtSyncDaemon::load_jobs() {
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
    // In-flight state is not valid across daemon restarts — reset unconditionally.
    for (auto& job : m_jobs) {
        if (job.type == rclone::JobType::Mount)
            job.active = false;
        job.running = false;
    }
    m_job_state.resize(m_jobs.size());
}

void MtSyncDaemon::save_jobs() {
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

void MtSyncDaemon::schedule_all_jobs() {
    for (size_t i = 0; i < m_jobs.size(); ++i) {
        if (m_jobs[i].schedule_enabled) {
            schedule_job(i);
        }
    }
}

void MtSyncDaemon::schedule_job(size_t index) {
    if (index >= m_jobs.size()) return;
    auto& job = m_jobs[index];
    if (!job.schedule_enabled) return;

    GDateTime* now = g_date_time_new_now_local();
    GDateTime* next = cron::next_occurrence(job, now);
    g_date_time_unref(now);

    if (!next) return;

    GDateTime* now2 = g_date_time_new_now_local();
    gint64 diff_us = g_date_time_difference(next, now2);
    g_date_time_unref(now2);
    g_date_time_unref(next);

    if (diff_us <= 0) {
        on_run_job(index);
        return;
    }

    constexpr gint64 MAX_DELAY_MS = 24LL * 3600 * 1000;
    auto delay_ms = static_cast<unsigned int>(std::min(diff_us / 1000, MAX_DELAY_MS));

    if (index >= m_job_state.size()) m_job_state.resize(index + 1);

    m_job_state[index].sched_timer.disconnect();
    std::string sched_uuid = job.id;
    m_job_state[index].sched_timer = Glib::signal_timeout().connect(
        [this, index, sched_uuid]() -> bool {
            if (index >= m_jobs.size() || m_jobs[index].id != sched_uuid)
                return false;
            on_run_job(index);
            return false;
        }, delay_ms);
}

rclone::RcloneRc& MtSyncDaemon::rc_for(size_t index) {
    if (index < m_job_state.size() && m_job_state[index].limited_rc)
        return *m_job_state[index].limited_rc;
    return m_manager.rc();
}

void MtSyncDaemon::release_limited_rc(size_t index) {
    if (index >= m_job_state.size() || !m_job_state[index].limited_rc) return;
    // Callers run inside one of its HTTP callbacks, so let that return before
    // the last reference goes and the process is stopped.
    Glib::signal_idle().connect_once([rc = std::move(m_job_state[index].limited_rc)]() {});
    m_job_state[index].limited_rc.reset();
}

void MtSyncDaemon::on_run_job(size_t index, const std::string& trigger) {
    if (index >= m_jobs.size()) return;
    auto& job = m_jobs[index];

    // Skip if a previous instance is still running or we're still waiting
    // for rclone to acknowledge a start request (prevents duplicate increments
    // to m_running_job_count from rapid scheduler / IPC calls)
    bool already_running = job.type == rclone::JobType::Mount
        ? (job.active || (index < m_job_state.size() && m_job_state[index].submitting))
        : ((index < m_job_state.size() && m_job_state[index].job_id >= 0)
           || (index < m_job_state.size() && m_job_state[index].submitting));
    if (already_running) {
        activity_log::append_line(std::format("SKIPPED   {} [{}] previous instance still running",
            job.id, type_str(job.type)));
        return;
    }

    if (index >= m_job_state.size()) m_job_state.resize(index + 1);
    m_job_state[index].submitting = true;
    m_job_state[index].last_stats = {};
    // Capture the job's stable ID so async callbacks can detect if the job was
    // deleted and a different job shifted into this index slot.
    std::string job_uuid = job.id;

    auto start_time = Glib::DateTime::create_now_local().format("%Y-%m-%d %H:%M:%S");
    if (index < m_jobs.size()) {
        m_jobs[index].last_start = start_time;
        m_jobs[index].running = true;
    }
    save_jobs();

    activity_log::append_line(std::format("STARTED   {} [{}] {} -> {}{}",
        job.id, type_str(job.type), job.source, job.destination,
        trigger == "watch" ? " (triggered by file watch)" : ""));

    auto settings = load_settings();
    if (settings.notify_on_start)
        send_notification(_("Job Started"), job.source + " → " + job.destination);

    m_tray->set_attention(false);

    if (job.type == rclone::JobType::Mount) {
        // Mount jobs are persistent state, not active transfers — don't count them.
        // A manual run replaces any pending deferred startup attempt.
        clear_mount_deferral(index);
        m_jobs[index].active = true;
        json response_payload = {{"index", index}};
        m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobStarted, response_payload));
        start_mount(index, trigger == "startup");
        return;
    }

    // Sync/Copy/Move jobs are active transfers — track them for tray animation
    m_running_job_count++;
    update_tray_animation();

    json response_payload = {{"index", index}};
    m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobStarted, response_payload));

    nlohmann::json opts;
    if (job.dry_run) opts["_config"] = {{"DryRun", true}};
    // Moved out of _config below; set here so that it takes part in the
    // priority order: job field, job flags, Settings default, global flags.
    if (!job.bandwidth.empty()) opts["_config"]["BwLimit"] = job.bandwidth;
    if (job.ignore_checksum) opts["_config"]["IgnoreChecksum"] = true;
    {
        int pt = job.parallel_transfers > 0
                 ? job.parallel_transfers
                 : settings.parallel_transfers;
        if (pt > 0) opts["_config"]["Transfers"] = pt;
    }
    if (job.type == rclone::JobType::Sync) {
        opts["createEmptySrcDirs"] = true;
        // bisync refuses to run without an established baseline ("path1 and path2
        // are out of sync, run --resync to recover"). Rather than guessing whether
        // one exists, let a normal run fail first and reactively retry once with
        // resync — see on_job_completed. Forcing resync proactively on every run
        // (the previous approach) re-establishes the baseline from scratch each
        // time, which can undo since-propagated deletes and misfire the bisync
        // "too many deletes" safety check.
        if (index < m_job_state.size() && m_job_state[index].bisync_force_resync) {
            opts["resync"] = true;
            m_job_state[index].bisync_force_resync = false;
        }
        // rclone's sync/bisync RC handler doesn't apply the CLI --max-delete
        // default (50%) when the param is omitted — it behaves as 0%, so any
        // deletion at all trips the safety abort. maxDelete itself is also
        // ignored over RC regardless of value, so the only way to allow
        // deletions through is the job's explicit opt-in "force" flag.
        if (job.bisync && job.bisync_force_deletes) opts["force"] = true;
    }
    // Filters go in _filter. rclone ignores unknown _config keys without an
    // error, so filters put anywhere else are silently not applied.
    if (!job.includes.empty())
        opts["_filter"]["IncludeRule"] = job.includes;

    // Per-job extra flags first, then global flags: a single-value option
    // already set is kept, so job settings beat job flags beat global flags.
    const auto& flag_table = m_flag_table.empty() ? rclone::RcFlagTable::fallback()
                                                  : m_flag_table;
    for (const auto* flags : {&job.extra_flags, &settings.global_rclone_flags}) {
        if (flags == &settings.global_rclone_flags && !settings.default_bandwidth.empty()
            && !(opts.contains("_config") && opts["_config"].contains("BwLimit")))
            opts["_config"]["BwLimit"] = settings.default_bandwidth;
        for (const auto& warning : rclone::apply_rc_flags(flag_table, *flags, opts)) {
            if (!m_flag_warnings_logged.insert(job.id + '\n' + warning).second) continue;
            activity_log::append_line(std::format("WARNING   {} [{}] {}",
                job.id, type_str(job.type), warning));
        }
    }

    // rclone ignores BwLimit in _config: the limit belongs to the process.
    std::string bw_limit;
    if (opts.contains("_config") && opts["_config"].contains("BwLimit")) {
        const auto& value = opts["_config"]["BwLimit"];
        bw_limit = value.is_string() ? value.get<std::string>() : value.dump();
        opts["_config"].erase("BwLimit");
        if (bw_limit == "off" || bw_limit == "0") bw_limit.clear();
    }

    auto done_cb = [this, index, job_uuid](std::expected<int64_t, std::string> result) {
        if (!m_running) return;
        if (index < m_job_state.size()) m_job_state[index].submitting = false;
        if (!result.has_value()) {
            // Job never received an RC job ID — on_job_completed() would return early
            // on its m_job_state guard, leaking job.running and m_running_job_count.
            // Clean up directly instead.
            g_warning("Job %zu failed to submit: %s", index, result.error().c_str());
            std::string log_path;
            if (index < m_jobs.size() && m_jobs[index].id == job_uuid) {
                release_limited_rc(index);
                log_path = write_error_log(m_jobs[index], result.error());
                m_jobs[index].running = false;
                m_jobs[index].last_status = "error";
                save_jobs();
                std::string log_suffix = log_path.empty() ? "" : " | log:" + log_path;
                activity_log::append_line(std::format("FAILED    {} [{}] {}{}",
                    m_jobs[index].id, type_str(m_jobs[index].type),
                    result.error(), log_suffix));
            }
            m_running_job_count--;
            if (m_running_job_count < 0) m_running_job_count = 0;
            update_tray_animation();
            json response_payload = {{"index", index}, {"success", false}, {"log_path", log_path}};
            m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobCompleted, response_payload));
            return;
        }

        if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) {
            // Job was deleted while the submission was in-flight.
            m_running_job_count--;
            if (m_running_job_count < 0) m_running_job_count = 0;
            update_tray_animation();
            return;
        }

        if (index >= m_job_state.size()) m_job_state.resize(index + 1);
        m_job_state[index].job_id = result.value();

        m_job_state[index].poll_timer = Glib::signal_timeout().connect(
            [this, index, job_uuid]() -> bool {
                if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return false;
                if (index >= m_job_state.size() || m_job_state[index].job_id < 0) return false;

                if (m_job_state[index].poll_in_flight) return true; // previous request still pending
                m_job_state[index].poll_in_flight = true;

                int64_t current_job_id = m_job_state[index].job_id;
                // Check job status; if still running, fetch stats in the same callback
                rc_for(index).job_status(current_job_id, [this, index, job_uuid, current_job_id](auto status) {
                    // Guard against stale index (job deleted) or duplicate completion before
                    // clearing the in-flight flag — avoids clearing the flag for a different
                    // job that shifted into this index after a deletion.
                    if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
                    if (index >= m_job_state.size() || m_job_state[index].job_id < 0) return;
                    m_job_state[index].poll_in_flight = false;
                    if (!status.has_value()) {
                        // A single missed poll doesn't mean the job died — rcd can be slow to
                        // answer while it's CPU/IO-busy (e.g. hashing files for a checksummed
                        // bisync). Only give up after several consecutive failures; otherwise
                        // the daemon resubmits a brand-new job while the original is still
                        // running, which for bisync collides on its workdir lock.
                        if (++m_job_state[index].poll_failures < 6) {
                            g_warning("Job %zu status poll failed (%d/6): %s",
                                index, m_job_state[index].poll_failures, status.error().c_str());
                            return;
                        }
                        on_job_completed(index, false, "rclone rcd unreachable");
                        return;
                    }
                    m_job_state[index].poll_failures = 0;
                    if (status->finished && !status->success) {
                        on_job_completed(index, false, status->error, status->output_log);
                        return;
                    }
                    if (status->finished) {
                        // The last poll can be up to 500 ms old, or missing for a short
                        // job, so get the final figures for the summary. Holding
                        // poll_in_flight stops the timer from polling meanwhile.
                        m_job_state[index].poll_in_flight = true;
                        rc_for(index).get_stats(current_job_id,
                            [this, index, job_uuid, current_job_id, duration = status->duration](auto result) {
                                if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
                                if (index >= m_job_state.size()
                                    || m_job_state[index].job_id != current_job_id) return;
                                auto& stats = m_job_state[index].last_stats;
                                if (result.has_value()) stats = result.value();
                                // rclone's speed is a moving average and its elapsed time
                                // keeps counting after the job ends.
                                if (duration > 0) {
                                    stats.elapsed_time = duration;
                                    stats.speed = stats.bytes / duration;
                                }
                                on_job_completed(index, true);
                            });
                        return;
                    }
                    // Job still running — fetch stats for progress display
                    rc_for(index).get_stats(current_job_id, [this, index, job_uuid](auto result) {
                        if (!result.has_value()) return;
                        if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
                        auto& stats = result.value();
                        if (index < m_job_state.size()) m_job_state[index].last_stats = stats;
                        if (stats.bytes == 0 && stats.total_bytes == 0 && stats.transfers == 0) return;
                        json response_payload = {
                            {"index", index},
                            {"bytes", stats.bytes},
                            {"total_bytes", stats.total_bytes},
                            {"transfers", stats.transfers},
                            {"total_transfers", stats.total_transfers},
                            {"speed", stats.speed}
                        };
                        if (stats.eta) response_payload["eta"] = *stats.eta;
                        m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobProgress, response_payload));
                    });
                });
                return true;
            }, 500);
    };

    auto submit = [type = job.type, bisync = job.bisync, src = job.source,
                   dst = job.destination, opts, done_cb](rclone::RcloneRc& rc) {
        switch (type) {
            case rclone::JobType::Sync:
                if (bisync) rc.bisync_async(src, dst, opts, done_cb);
                else        rc.sync_async(src, dst, opts, done_cb);
                break;
            case rclone::JobType::Copy:
                rc.copy_async(src, dst, opts, done_cb);
                break;
            case rclone::JobType::Move:
                rc.move_async(src, dst, opts, done_cb);
                break;
            case rclone::JobType::Mount:
                break; // handled by early-return above
        }
    };

    if (bw_limit.empty()) {
        submit(m_manager.rc());
        return;
    }

    int port = rclone::RcloneRc::find_free_port();
    if (port == 0) {
        done_cb(std::unexpected("no free local port for the bandwidth-limited rclone process"));
        return;
    }
    auto rc = std::make_shared<rclone::RcloneRc>("localhost", port,
        std::vector<std::string>{"--bwlimit=" + bw_limit});
    rc->set_die_with_parent(true);
    m_job_state[index].limited_rc = rc;
    // The callback keeps rc alive, so done_cb still runs if the job is deleted
    // while its process is starting.
    rc->ensure_daemon([this, index, job_uuid, rc, submit, done_cb, bw_limit](auto result) {
        if (!m_running) return;
        if (!result.has_value()) {
            done_cb(std::unexpected(std::format(
                "Could not start rclone with bandwidth limit \"{}\" ({}). Check that the limit is valid, e.g. 10M",
                bw_limit, result.error())));
            return;
        }
        if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) {
            done_cb(std::unexpected("job was deleted while starting"));
            return;
        }
        submit(*rc);
    });
}

void MtSyncDaemon::start_mount(size_t index, bool defer_on_unreachable) {
    if (index >= m_jobs.size()) return;
    if (index >= m_job_state.size()) m_job_state.resize(index + 1);
    m_job_state[index].submitting = true;
    std::string job_uuid = m_jobs[index].id;
    unsigned gen = m_job_state[index].mount_gen;

    // Probe in a separate rclone process with short timeouts (RcloneCli::lsjson)
    // so a dead remote fails in seconds and the rcd's Fs cache isn't touched.
    m_manager.cli().lsjson(m_jobs[index].source,
        [this, index, job_uuid, gen, defer_on_unreachable](auto probe) {
            if (!m_running) return;
            if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
            if (index >= m_job_state.size()) return;
            if (m_job_state[index].mount_gen != gen) {
                // Stopped, edited, or re-run while the probe was in flight.
                m_job_state[index].submitting = false;
                return;
            }
            if (!probe.has_value()) {
                m_job_state[index].submitting = false;
                auto reason = last_line(probe.error());
                if (defer_on_unreachable) defer_mount(index, reason);
                else on_mount_failed(index, "remote unreachable: " + reason);
                return;
            }

            auto& job = m_jobs[index];
            std::string mount_point = job.destination;
            m_manager.rc().mount_async(job.source, job.destination, job.vfs_cache_mode,
                [this, index, job_uuid, mount_point](auto result) {
                    if (!m_running) return;
                    if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
                    if (index < m_job_state.size()) m_job_state[index].submitting = false;
                    if (!result.has_value()) {
                        // A transport error (e.g. the 20s request timeout) doesn't mean
                        // rclone gave up: it may still finish the mount. Ask it to
                        // unmount so no FUSE mount is left behind that nothing tracks.
                        if (result.error().starts_with("HTTP error:"))
                            m_manager.rc().unmount_async(mount_point, [](auto) {});
                        on_mount_failed(index, result.error());
                        return;
                    }
                    clear_mount_deferral(index);
                    m_jobs[index].active = true;
                    m_jobs[index].running = true;
                    save_jobs();
                    json response_payload = {{"index", index}, {"success", true}};
                    m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobCompleted, response_payload));
                    activity_log::append_line(std::format("COMPLETED {} [MOUNT] SUCCESS", m_jobs[index].id));
                });
        });
}

void MtSyncDaemon::on_mount_failed(size_t index, const std::string& error) {
    if (index >= m_jobs.size()) return;
    clear_mount_deferral(index);
    m_jobs[index].active = false;
    m_jobs[index].running = false;
    save_jobs();
    json response_payload = {{"index", index}, {"success", false}};
    m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobCompleted, response_payload));
    activity_log::append_line(std::format("FAILED    {} [MOUNT] {}", m_jobs[index].id, error));
    g_warning("Mount %zu failed: %s", index, error.c_str());
}

void MtSyncDaemon::defer_mount(size_t index, const std::string& reason) {
    if (index >= m_jobs.size() || index >= m_job_state.size()) return;
    auto& state = m_job_state[index];
    auto& job = m_jobs[index];
    if (state.retry_count == 0) {
        // Report once; later attempts retry quietly until the mount succeeds.
        activity_log::append_line(std::format("DEFERRED  {} [MOUNT] {} unreachable, will retry: {}",
            job.id, job.source, reason));
        job.active = false;
        job.running = false;
        save_jobs();
        json response_payload = {{"index", index}, {"success", false}};
        m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobCompleted, response_payload));
    }
    // 30s, 60s, 120s, 240s, then every 5 minutes. A network-changed signal
    // retries sooner (on_network_changed).
    int shift = std::min(state.retry_count, 4);
    unsigned int delay_ms = std::min(30000u << shift, 300000u);
    state.retry_count++;
    schedule_mount_retry(index, delay_ms);
}

void MtSyncDaemon::schedule_mount_retry(size_t index, unsigned int delay_ms) {
    if (index >= m_jobs.size()) return;
    if (index >= m_job_state.size()) m_job_state.resize(index + 1);
    std::string job_uuid = m_jobs[index].id;
    m_job_state[index].retry_timer.disconnect();
    m_job_state[index].retry_timer = Glib::signal_timeout().connect(
        [this, index, job_uuid]() -> bool {
            if (!m_running) return false;
            if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return false;
            auto& job = m_jobs[index];
            if (job.type != rclone::JobType::Mount || !job.mount_at_startup || job.active)
                return false;
            // An abandoned probe may still be finishing (e.g. after an edit):
            // check again at this timer's interval rather than drop the retry.
            if (index < m_job_state.size() && m_job_state[index].submitting) return true;
            start_mount(index, true);
            return false;
        }, delay_ms);
}

void MtSyncDaemon::clear_mount_deferral(size_t index) {
    if (index >= m_jobs.size() || index >= m_job_state.size()) return;
    if (m_jobs[index].type != rclone::JobType::Mount) return;
    m_job_state[index].retry_timer.disconnect();
    m_job_state[index].retry_count = 0;
    m_job_state[index].mount_gen++;
}

void MtSyncDaemon::on_network_changed(bool available) {
    if (!m_running || !available) return;
    for (size_t i = 0; i < m_jobs.size() && i < m_job_state.size(); ++i) {
        if (m_jobs[i].type != rclone::JobType::Mount) continue;
        if (m_job_state[i].retry_count == 0 || m_jobs[i].active || m_job_state[i].submitting)
            continue;
        // Short delay: network-changed fires in bursts while links, DHCP and
        // DNS settle; each call pushes the retry back, which debounces them.
        schedule_mount_retry(i, 2000);
    }
}

void MtSyncDaemon::on_job_completed(size_t index, bool success, const std::string& error_msg,
                                     const std::string& output_log) {
    // Atomically claim ownership: if the job_id is already cleared, another
    // completion path beat us here (duplicate from overlapping poll cycles).
    if (index >= m_job_state.size() || m_job_state[index].job_id < 0) return;
    if (index >= m_jobs.size()) return;
    std::string job_uuid = m_jobs[index].id;
    // Clear the job_id FIRST so subsequent callbacks see it as done
    m_job_state[index].job_id = -1;
    m_job_state[index].poll_in_flight = false;
    m_job_state[index].poll_timer.disconnect();
    release_limited_rc(index);

    auto settings = load_settings();
    // bisync's top-level error is a generic "bisync aborted" shared by several
    // distinct causes (missing baseline, empty-directory abort, too-many-deletes
    // safety abort), so the specific reason has to come from the captured log
    // text instead. Only the "no prior listings" phrasing is safe to
    // auto-recover from — other aborts (too many deletes, empty directory) are
    // deliberate safety checks that resyncing could silently defeat (e.g. by
    // resurrecting files the user just deleted), so they're surfaced as-is.
    if (!success && index < m_jobs.size() && m_jobs[index].bisync
        && !m_job_state[index].bisync_resync_retried
        && output_log.find("cannot find prior Path1 or Path2 listings") != std::string::npos) {
        // bisync has no established baseline for this pair yet (fresh pair, or an
        // interrupted prior run). Retry once immediately with resync — outside the
        // normal retry/backoff path so it doesn't consume the job's configured
        // retry budget and isn't delayed by exponential backoff.
        m_job_state[index].bisync_resync_retried = true;
        m_job_state[index].bisync_force_resync = true;
        activity_log::append_line(std::format("RETRYING  {} [{}] with --resync (no established bisync baseline)",
            m_jobs[index].id, type_str(m_jobs[index].type)));
        std::string retry_uuid = m_jobs[index].id;
        Glib::signal_idle().connect_once([this, index, retry_uuid]() {
            if (index >= m_jobs.size() || m_jobs[index].id != retry_uuid) return;
            on_run_job(index);
        });
        // Balance the increment from on_run_job; the retry re-increments when it starts.
        m_running_job_count--;
        if (m_running_job_count < 0) m_running_job_count = 0;
        update_tray_animation();
        return;
    }
    if (!success && index < m_jobs.size()) {
        int max_retries = (m_jobs[index].retries >= 0)
            ? m_jobs[index].retries
            : settings.retries;
        if (m_job_state[index].retry_count < max_retries) {
            m_job_state[index].retry_count++;
            int shift = std::min(m_job_state[index].retry_count - 1, 4);
            unsigned int delay_ms = std::min(2000u << shift, 60000u);
            activity_log::append_line(std::format("RETRYING  {} [{}] attempt {}/{} in {}s",
                m_jobs[index].id, type_str(m_jobs[index].type),
                m_job_state[index].retry_count, max_retries, delay_ms / 1000));
            std::string retry_uuid = m_jobs[index].id;
            m_job_state[index].retry_timer.disconnect();
            m_job_state[index].retry_timer = Glib::signal_timeout().connect(
                [this, index, retry_uuid]() -> bool {
                    if (index >= m_jobs.size() || m_jobs[index].id != retry_uuid)
                        return false;
                    on_run_job(index);
                    return false;
                }, delay_ms);
            // Balance the increment from on_run_job; the retry re-increments when it starts.
            m_running_job_count--;
            if (m_running_job_count < 0) m_running_job_count = 0;
            update_tray_animation();
            return;
        }
        m_job_state[index].retry_count = 0;
    }

    auto now = Glib::DateTime::create_now_local().format_iso8601();
    if (index < m_jobs.size()) {
        auto& job = m_jobs[index];
        m_job_state[index].retry_count = 0;
        job.active = false;
        job.running = false;
        job.last_status = success ? "success" : "error";
        job.last_run = now;
        save_jobs();

        std::string log_path;
        if (!success && !error_msg.empty())
            log_path = write_error_log(job, error_msg);
        std::string log_suffix = log_path.empty() ? "" : " | log:" + log_path;

        json response_payload = {{"index", index}, {"success", success}};
        if (!log_path.empty()) response_payload["log_path"] = log_path;

        // Include stats text for GUI display
        {
            auto& s = m_job_state[index].last_stats;
            if (success) {
                response_payload["stats_text"] = std::format("{} files, {}, {}",
                    s.transfers, format_bytes(s.bytes), format_speed(s.speed));
            }
        }

        m_ipc_server->send_to_all(make_response(ipc::ResponseType::JobCompleted, response_payload));

        // Always write a log entry regardless of stats availability
        std::string state  = success ? "COMPLETED" : "FAILED   ";
        auto& s = m_job_state[index].last_stats;
        std::string detail = success
            ? std::format("SUCCESS -- {} files, {}, {}, ran for {}",
                s.transfers, format_bytes(s.bytes), format_speed(s.speed),
                format_duration(s.elapsed_time))
            : std::format("{}{}", error_msg.empty() ? "see log" : error_msg, log_suffix);
        activity_log::append_line(std::format("{} {} [{}] {}", state, job.id, type_str(job.type), detail));

        if (success) {
            if (settings.notify_on_completion)
                send_notification(_("Sync Complete"), job.source + " → " + job.destination);
        } else {
            if (settings.notify_on_errors)
                send_notification(_("Sync Failed"), job.source + " → " + job.destination);
        }

        if (job.schedule_enabled) {
            schedule_job(index);
        }
        // A watch-triggered run may have been skipped (on_run_job's in-flight
        // guard) while this run was still going, or new changes may have
        // arrived during the run — re-check now that the job is free again.
        if (m_job_state[index].watch_pending) {
            on_watch_changed(index);
        }
    }

    m_running_job_count--;
    if (m_running_job_count < 0) m_running_job_count = 0;
    update_tray_animation();

    // Only update attention state when all jobs are truly done. NeedsAttention
    // flags a failure; a successful run leaves the tray in its normal state.
    // (Hosts draw the attention icon while NeedsAttention is set — see
    // AttentionIconPixmap in tray.cpp.)
    if (m_running_job_count == 0)
        m_tray->set_attention(!success);
}

void MtSyncDaemon::update_tray_animation() {
    if (m_running_job_count > 0)
        m_tray->start_animation();
    else
        m_tray->stop_animation();
}

void MtSyncDaemon::setup_all_watches() {
    for (size_t i = 0; i < m_job_state.size(); ++i) teardown_watch(i);
    for (size_t i = 0; i < m_jobs.size(); ++i) {
        if (m_jobs[i].watch_enabled) setup_watch(i);
    }
}

void MtSyncDaemon::teardown_watch(size_t index) {
    if (index >= m_job_state.size()) return;
    m_job_state[index].watch_debounce_timer.disconnect();
    m_job_state[index].watcher.reset();
    m_job_state[index].watch_pending = false;
}

void MtSyncDaemon::setup_watch(size_t index) {
    if (index >= m_jobs.size()) return;
    if (index >= m_job_state.size()) m_job_state.resize(index + 1);
    auto& job = m_jobs[index];
    if (job.type == rclone::JobType::Mount) return;      // no "sync" semantics
    if (!watch::is_local_path(job.source)) return;        // nothing local to watch

    std::string job_uuid = job.id;
    m_job_state[index].watcher = std::make_unique<watch::DirectoryWatcher>(
        job.source,
        [this, index, job_uuid]() {
            if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
            on_watch_changed(index);
        },
        [this, index, job_uuid](const std::string& msg) {
            if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return;
            activity_log::append_line(std::format("FAILED    {} [{}] watch setup: {}",
                m_jobs[index].id, type_str(m_jobs[index].type), msg));
            auto settings = load_settings();
            if (settings.notify_on_errors)
                send_notification(_("Watch Setup Failed"), m_jobs[index].source + ": " + msg);
        });
}

void MtSyncDaemon::on_watch_changed(size_t index) {
    if (index >= m_jobs.size() || index >= m_job_state.size()) return;
    auto& job = m_jobs[index];
    auto& st  = m_job_state[index];
    auto settings = load_settings();

    int64_t now = g_get_monotonic_time() / 1000;
    if (!st.watch_pending) {
        st.watch_pending = true;
        st.watch_burst_start_ms = now;
    }

    int debounce_ms = job.watch_debounce_ms > 0 ? job.watch_debounce_ms : settings.watch_debounce_ms;
    int max_wait_ms  = job.watch_max_wait_ms  > 0 ? job.watch_max_wait_ms  : settings.watch_max_wait_ms;

    int64_t elapsed   = now - st.watch_burst_start_ms;
    int64_t remaining = static_cast<int64_t>(max_wait_ms) - elapsed;
    int64_t fire_in_ms = std::clamp<int64_t>(std::min<int64_t>(debounce_ms, remaining), 0, debounce_ms);

    std::string job_uuid = job.id;
    st.watch_debounce_timer.disconnect();
    st.watch_debounce_timer = Glib::signal_timeout().connect(
        [this, index, job_uuid]() -> bool {
            if (index >= m_jobs.size() || m_jobs[index].id != job_uuid) return false;
            fire_watch_triggered_run(index);
            return false; // one-shot
        }, static_cast<unsigned int>(fire_in_ms));
}

void MtSyncDaemon::fire_watch_triggered_run(size_t index) {
    if (index >= m_jobs.size() || index >= m_job_state.size()) return;
    m_job_state[index].watch_pending = false;
    m_job_state[index].watch_debounce_timer.disconnect();
    on_run_job(index, "watch");
}

} // namespace mtsync

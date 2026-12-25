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

#include "rclone_types.hpp"
#include <libsoup/soup.h>
#include <nlohmann/json.hpp>
#include <giomm.h>
#include <memory>
#include <string>
#include <vector>

namespace mtsync::rclone {

class RcloneRc {
public:
    // extra_args are added to the rclone rcd command line if this object has to
    // start the process.
    RcloneRc(std::string addr = "localhost", int port = 5571,
             std::vector<std::string> extra_args = {});
    ~RcloneRc();

    // A TCP port on localhost that is free right now, or 0 if none was found.
    static int find_free_port();

    // Daemon lifecycle
    void ensure_daemon(AsyncCallback<std::monostate> callback);
    void stop_daemon();
    // Have the kernel end the rclone process if Mt. Sync dies without stopping it.
    void set_die_with_parent(bool on) { m_die_with_parent = on; }
    bool is_daemon_running() const { return m_daemon_pid != 0; }

    // Async RC API calls
    void list_mounts  (AsyncCallback<std::vector<std::string>> callback);
    void mount_async  (const std::string& src, const std::string& mountpoint,
                       AsyncCallback<std::monostate> callback);
    void mount_async  (const std::string& src, const std::string& mountpoint,
                       const std::string& vfs_cache_mode,
                       AsyncCallback<std::monostate> callback);
    void unmount_async(const std::string& mountpoint,
                       AsyncCallback<std::monostate> callback);

    void sync_async(const std::string& src_fs, const std::string& dst_fs,
                    const nlohmann::json& opts,
                    AsyncCallback<int64_t> callback);
    void copy_async(const std::string& src_fs, const std::string& dst_fs,
                    const nlohmann::json& opts,
                    AsyncCallback<int64_t> callback);
    void move_async(const std::string& src_fs, const std::string& dst_fs,
                    const nlohmann::json& opts,
                    AsyncCallback<int64_t> callback);
    void bisync_async(const std::string& path1, const std::string& path2,
                      const nlohmann::json& opts,
                      AsyncCallback<int64_t> callback);

    void get_stats(AsyncCallback<SyncStats> callback);
    void get_stats(int64_t jobid, AsyncCallback<SyncStats> callback);
    void get_about(const std::string& remote, AsyncCallback<AboutInfo> callback);
    void job_status(int64_t jobid, AsyncCallback<JobStatus> callback);
    void job_stop(int64_t jobid, AsyncCallback<std::monostate> callback);

    // rclone's description of its global options (options/info, rclone 1.69+)
    void options_info(AsyncCallback<nlohmann::json> callback);

private:
    std::string m_rc_addr;  // host:port
    std::string m_base_url;
    std::vector<std::string> m_extra_args;
    std::string m_config_path;
    bool m_die_with_parent = false;
    SoupSession* m_session = nullptr;
    GPid m_daemon_pid = 0;
    guint m_child_watch_id = 0;
    guint m_verify_timer_id = 0;
    std::shared_ptr<bool> m_verify_cancelled;
    std::shared_ptr<bool> m_ensure_cancelled;

    void rc_post(const std::string& endpoint,
                 const nlohmann::json& body,
                 AsyncCallback<nlohmann::json> callback);

    void spawn_daemon(AsyncCallback<std::monostate> callback);
};

} // namespace mtsync::rclone

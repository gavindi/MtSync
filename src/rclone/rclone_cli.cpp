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

#include "rclone_cli.hpp"
#include <glibmm.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <sstream>

namespace mtsync::rclone {

using json = nlohmann::json;

RcloneCli::RcloneCli(std::string rclone_path) {
    auto resolved = Glib::find_program_in_path(rclone_path);
    m_rclone_path = resolved.empty() ? std::move(rclone_path) : std::move(resolved);

    // Explicitly pass --config on every invocation so rclone uses the real user config
    // regardless of $XDG_CONFIG_HOME (which Flatpak redirects to ~/.var/app/…/config).
    const char* env_cfg = g_getenv("RCLONE_CONFIG");
    m_config_path = (env_cfg && *env_cfg) ? env_cfg
                  : std::string(g_get_home_dir()) + "/.config/rclone/rclone.conf";
}

Glib::RefPtr<Gio::Subprocess> RcloneCli::run_command(std::vector<std::string> args,
                                                       CompletionHandler on_complete) {
    std::vector<std::string> full_args;
    full_args.push_back(m_rclone_path);
    full_args.push_back("--config");
    full_args.push_back(m_config_path);
    for (auto& a : args)
        full_args.push_back(std::move(a));

    try {
        auto proc = Gio::Subprocess::create(
            full_args,
            Gio::Subprocess::Flags::STDOUT_PIPE | Gio::Subprocess::Flags::STDERR_PIPE);

        // communicate_utf8_async dispatches on the GLib main loop
        proc->communicate_utf8_async("",
            [proc, on_complete = std::move(on_complete)](Glib::RefPtr<Gio::AsyncResult>& result) {
                try {
                    auto [stdout_data, stderr_data] = proc->communicate_utf8_finish(result);
                    int exit_code = proc->get_exit_status();
                    on_complete(std::string(stdout_data), std::string(stderr_data), exit_code);
                } catch (const Glib::Error& e) {
                    on_complete("", e.what(), -1);
                }
            });
        return proc;
    } catch (const Glib::Error& e) {
        on_complete("", std::string("Failed to spawn rclone: ") + e.what(), -1);
        return {};
    }
}

void RcloneCli::get_version(AsyncCallback<std::string> callback) {
    run_command({"version"}, [callback = std::move(callback)](
        const std::string& out, const std::string& /*err*/, int code) {
        if (code != 0) { callback(std::unexpected("rclone version failed")); return; }
        // First line is "rclone vX.Y.Z[-suffix]" — strip the "rclone " prefix
        auto newline = out.find('\n');
        auto first_line = newline != std::string::npos ? out.substr(0, newline) : out;
        if (first_line.starts_with("rclone "))
            first_line = first_line.substr(7);
        callback(first_line.empty() ? std::string("unknown") : first_line);
    });
}

void RcloneCli::list_remotes(AsyncCallback<std::vector<RemoteInfo>> callback) {
    run_command({"config", "dump"}, [callback = std::move(callback)](
        const std::string& out, const std::string& err, int code) {
        if (code != 0) {
            callback(std::unexpected("rclone config dump failed: " + err));
            return;
        }
        try {
            auto j = json::parse(out);
            std::vector<RemoteInfo> remotes;
            for (auto& [name, config] : j.items()) {
                RemoteInfo info;
                info.name = name;
                info.type = config.value("type", "unknown");
                info.params = config;
                remotes.push_back(std::move(info));
            }
            callback(std::move(remotes));
        } catch (const json::exception& e) {
            callback(std::unexpected(std::string("JSON parse error: ") + e.what()));
        }
    });
}

void RcloneCli::get_providers(AsyncCallback<std::vector<ProviderInfo>> callback) {
    run_command({"config", "providers"}, [callback = std::move(callback)](
        const std::string& out, const std::string& err, int code) {
        if (code != 0) {
            callback(std::unexpected("rclone config providers failed: " + err));
            return;
        }
        try {
            auto j = json::parse(out);
            std::vector<ProviderInfo> providers;
            // rclone config providers outputs a bare JSON array
            auto& arr = j.is_array() ? j : j["providers"];
            for (auto& prov : arr) {
                ProviderInfo info;
                info.name = prov.value("Name", "");
                info.description = prov.value("Description", "");
                info.prefix = prov.value("Prefix", info.name);

                if (prov.contains("Options") && prov["Options"].is_array()) {
                    for (auto& opt : prov["Options"]) {
                        ProviderOption po;
                        po.name = opt.value("Name", "");
                        po.help = opt.value("Help", "");
                        po.default_value = opt.value("DefaultStr", "");
                        po.type = opt.value("Type", "string");
                        po.required = opt.value("Required", false);
                        po.is_password = opt.value("IsPassword", false);
                        po.advanced = opt.value("Advanced", false);
                        po.exclusive = opt.value("Exclusive", false);

                        if (opt.contains("Examples") && opt["Examples"].is_array()) {
                            for (auto& ex : opt["Examples"]) {
                                ProviderOption::Example e;
                                e.value = ex.value("Value", "");
                                e.help = ex.value("Help", "");
                                po.examples.push_back(std::move(e));
                            }
                        }
                        info.options.push_back(std::move(po));
                    }
                }
                providers.push_back(std::move(info));
            }
            callback(std::move(providers));
        } catch (const json::exception& e) {
            callback(std::unexpected(std::string("JSON parse error: ") + e.what()));
        }
    });
}

void RcloneCli::config_create(const std::string& name, const std::string& type,
                               const std::vector<std::pair<std::string, std::string>>& params,
                               AsyncCallback<std::monostate> callback) {
    std::vector<std::string> args = {"config", "create", name, type};
    for (auto& [k, v] : params)
        args.push_back(k + "=" + v);
    args.push_back("--non-interactive");

    run_command(std::move(args), [this, name, callback = std::move(callback)](
        const std::string& out, const std::string& err, int code) mutable {
        if (code != 0)
            callback(std::unexpected("config create failed: " + err));
        else
            continue_config(name, out, kMaxConfigSteps, std::move(callback));
    });
}

void RcloneCli::config_update(const std::string& name,
                               const std::vector<std::pair<std::string, std::string>>& params,
                               AsyncCallback<std::monostate> callback) {
    std::vector<std::string> args = {"config", "update", name};
    for (auto& [k, v] : params)
        args.push_back(k + "=" + v);
    args.push_back("--non-interactive");

    run_command(std::move(args), [this, name, callback = std::move(callback)](
        const std::string& out, const std::string& err, int code) mutable {
        if (code != 0)
            callback(std::unexpected("config update failed: " + err));
        else
            continue_config(name, out, kMaxConfigSteps, std::move(callback));
    });
}

void RcloneCli::continue_config(const std::string& name, const std::string& out,
                                 int steps_left, AsyncCallback<std::monostate> callback) {
    // With --non-interactive, rclone stops at the backend's first config question
    // (e.g. OneDrive's drive type and drive selection, which set drive_id/drive_type)
    // and prints it as JSON: {"State": "...", "Option": {...}, "Error": "..."}.
    // An empty State means the config is complete.
    auto j = json::parse(out, nullptr, false);
    auto str = [](const json& obj, const char* key) -> std::string {
        auto it = obj.find(key);
        return it != obj.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    if (j.is_discarded() || !j.is_object() || str(j, "State").empty()) {
        callback(std::monostate{});
        return;
    }
    if (auto e = str(j, "Error"); !e.empty()) {
        callback(std::unexpected("config failed: " + e));
        return;
    }
    if (steps_left <= 0) {
        callback(std::unexpected(std::string("config did not finish")));
        return;
    }

    json opt = j.contains("Option") && j["Option"].is_object() ? j["Option"] : json::object();
    auto opt_name = str(opt, "Name");

    std::string answer;
    if (opt_name == "config_refresh_token") {
        // Keep the token we were given (or the one already stored)
        answer = "false";
    } else if (opt_name == "config_is_local") {
        // No token: rclone wants to run its own browser OAuth flow
        callback(std::unexpected(std::string("this remote needs authorization — click Authorize first")));
        return;
    } else {
        // Take rclone's default, as `rclone config create` does without --non-interactive
        if (opt.contains("Default")) {
            const auto& d = opt["Default"];
            if (d.is_string()) answer = d.get<std::string>();
            else if (d.is_boolean()) answer = d.get<bool>() ? "true" : "false";
            else if (!d.is_null()) answer = d.dump();
        }
        if (answer.empty() && opt.contains("Examples") && opt["Examples"].is_array()
            && !opt["Examples"].empty() && opt["Examples"][0].is_object())
            answer = str(opt["Examples"][0], "Value");
    }

    run_command({"config", "update", name, "--continue",
                 "--state", str(j, "State"),
                 "--result", answer, "--non-interactive"},
        [this, name, steps_left, callback = std::move(callback)](
            const std::string& out, const std::string& err, int code) mutable {
            if (code != 0)
                callback(std::unexpected("config update failed: " + err));
            else
                continue_config(name, out, steps_left - 1, std::move(callback));
        });
}

void RcloneCli::config_delete(const std::string& name, AsyncCallback<std::monostate> callback) {
    run_command({"config", "delete", name}, [callback = std::move(callback)](
        const std::string&, const std::string& err, int code) {
        if (code != 0)
            callback(std::unexpected("config delete failed: " + err));
        else
            callback(std::monostate{});
    });
}

void RcloneCli::authorize(const std::string& backend,
                           const std::string& client_id,
                           const std::string& client_secret,
                           AsyncCallback<std::string> callback) {
    std::vector<std::string> args = {"authorize", backend};
    if (!client_id.empty()) {
        args.push_back(client_id);
        if (!client_secret.empty())
            args.push_back(client_secret);
    }

    run_command(std::move(args), [callback = std::move(callback)](
        const std::string& out, const std::string& err, int code) {
        if (code != 0) {
            callback(std::unexpected("authorize failed: " + err));
            return;
        }
        // rclone prints the token in the log output (stderr) between markers:
        //   Paste the following into your remote machine --->
        //   {"access_token":"...","token_type":"...","refresh_token":"...","expiry":"..."}
        //   <---End paste
        // It may also appear in stdout. Search both.
        auto extract_token = [](const std::string& text) -> std::string {
            auto start = text.find("--->");
            auto end = text.find("<---");
            if (start != std::string::npos && end != std::string::npos) {
                start += 4; // skip "--->"
                if (start > end) return {};  // malformed — markers reversed or adjacent
                auto token = text.substr(start, end - start);
                // Trim whitespace
                auto first = token.find_first_not_of(" \t\n\r");
                auto last = token.find_last_not_of(" \t\n\r");
                if (first != std::string::npos)
                    return token.substr(first, last - first + 1);
            }
            return {};
        };

        auto token = extract_token(err);
        if (token.empty())
            token = extract_token(out);

        if (token.empty())
            callback(std::unexpected("Could not extract token from rclone authorize output"));
        else
            callback(std::move(token));
    });
}

void RcloneCli::lsjson(const std::string& remote_path,
                        AsyncCallback<std::vector<FileEntry>> callback) {
    // Bound how long a browse-tab listing can hang on an unreachable remote —
    // rclone's own defaults (60s contimeout x 10 low-level-retries) can otherwise
    // leave the UI stuck on "loading" for several minutes before failing.
    run_command({"lsjson", remote_path,
                 "--contimeout", "10s", "--timeout", "15s", "--low-level-retries", "1"},
                [callback = std::move(callback)](
        const std::string& out, const std::string& err, int code) {
        if (code != 0) {
            callback(std::unexpected("lsjson failed: " + err));
            return;
        }
        try {
            auto j = json::parse(out);
            std::vector<FileEntry> entries;
            for (auto& item : j) {
                FileEntry fe;
                fe.name = item.value("Name", "");
                fe.path = item.value("Path", "");
                fe.size = item.value("Size", int64_t{0});
                fe.mod_time = item.value("ModTime", "");
                fe.mime_type = item.value("MimeType", "");
                fe.is_dir = item.value("IsDir", false);
                entries.push_back(std::move(fe));
            }
            callback(std::move(entries));
        } catch (const json::exception& e) {
            callback(std::unexpected(std::string("JSON parse error: ") + e.what()));
        }
    });
}

void RcloneCli::delete_files(const std::string& dir,
                               const std::vector<std::string>& includes,
                               AsyncCallback<std::monostate> callback) {
    if (includes.empty()) {
        callback(std::unexpected("No files specified for deletion"));
        return;
    }
    std::vector<std::string> args = {"delete", dir};
    for (auto& inc : includes) {
        args.push_back("--include");
        args.push_back(inc);
    }
    run_command(std::move(args), [callback = std::move(callback)](
        const std::string&, const std::string& err, int code) {
        if (code != 0)
            callback(std::unexpected("delete failed: " + err));
        else
            callback(std::monostate{});
    });
}

void RcloneCli::copy_files(const std::string& src, const std::string& dst,
                            const std::vector<std::string>& includes,
                            AsyncCallback<std::monostate> callback) {
    if (includes.empty()) {
        callback(std::unexpected("No files specified for copy"));
        return;
    }
    std::vector<std::string> args = {"copy", src, dst};
    for (auto& inc : includes) {
        args.push_back("--include");
        args.push_back(inc);
    }
    run_command(std::move(args), [callback = std::move(callback)](
        const std::string&, const std::string& err, int code) {
        if (code != 0)
            callback(std::unexpected("copy failed: " + err));
        else
            callback(std::monostate{});
    });
}

void RcloneCli::move_files(const std::string& src, const std::string& dst,
                           const std::vector<std::string>& includes,
                           AsyncCallback<std::monostate> callback) {
    if (includes.empty()) {
        callback(std::unexpected("No files specified for move"));
        return;
    }
    std::vector<std::string> args = {"move", src, dst, "--delete-empty-src-dirs"};
    for (auto& inc : includes) {
        args.push_back("--include");
        args.push_back(inc);
    }
    run_command(std::move(args), [callback = std::move(callback)](
        const std::string&, const std::string& err, int code) {
        if (code != 0)
            callback(std::unexpected("move failed: " + err));
        else
            callback(std::monostate{});
    });
}

void RcloneCli::mkdir(const std::string& path, AsyncCallback<std::monostate> callback) {
    run_command({"mkdir", path}, [callback = std::move(callback)](
        const std::string&, const std::string& err, int code) {
        if (code != 0)
            callback(std::unexpected("mkdir failed: " + err));
        else
            callback(std::monostate{});
    });
}

Glib::RefPtr<Gio::Subprocess> RcloneCli::lsjson_r(const std::string& remote_path,
                                                    AsyncCallback<std::vector<FileEntry>> callback) {
    return run_command({"lsjson", "-R", remote_path}, [callback = std::move(callback)](
        const std::string& out, const std::string& err, int code) {
        if (code != 0) {
            callback(std::unexpected("lsjson -R failed: " + err));
            return;
        }
        try {
            auto j = json::parse(out);
            std::vector<FileEntry> entries;
            for (auto& item : j) {
                FileEntry fe;
                fe.name = item.value("Name", "");
                fe.path = item.value("Path", "");
                fe.size = item.value("Size", int64_t{0});
                fe.mod_time = item.value("ModTime", "");
                fe.mime_type = item.value("MimeType", "");
                fe.is_dir = item.value("IsDir", false);
                entries.push_back(std::move(fe));
            }
            callback(std::move(entries));
        } catch (const json::exception& e) {
            callback(std::unexpected(std::string("JSON parse error: ") + e.what()));
        }
    });
}

Glib::RefPtr<Gio::Subprocess> RcloneCli::check(const std::string& src, const std::string& dst,
                                                 AsyncCallback<std::vector<CheckEntry>> callback) {
    // Exit code is intentionally ignored: non-zero means differences exist, not an error.
    return run_command({"check", src, dst, "--combined", "-"},
        [callback = std::move(callback)](const std::string& out, const std::string&, int) {
            std::vector<CheckEntry> entries;
            std::istringstream ss(out);
            std::string line;
            while (std::getline(ss, line)) {
                if (line.size() < 3) continue;
                CheckEntry e;
                e.status = line[0];   // line[1] is always a space
                e.path   = line.substr(2);
                entries.push_back(std::move(e));
            }
            callback(std::move(entries));
        });
}

Glib::RefPtr<Gio::Subprocess> RcloneCli::dry_run(const Job& job, int default_transfers,
                                                   const std::string& global_flags,
                                                   AsyncCallback<std::vector<DryRunAction>> callback) {
    std::vector<std::string> args;
    switch (job.type) {
        case JobType::Sync:  args.push_back("sync"); break;
        case JobType::Copy:  args.push_back("copy"); break;
        case JobType::Move:  args.push_back("move"); break;
        case JobType::Mount:
            callback(std::unexpected("Mount jobs cannot be dry-run"));
            return {};
    }
    args.push_back(job.source);
    args.push_back(job.destination);
    args.push_back("--dry-run");
    args.push_back("--use-json-log");
    // A preview should fail fast rather than repeat a failing run three times
    args.push_back("--retries");
    args.push_back("1");
    // Without this a Move whose remote supports it is simulated as one whole
    // directory move, with no per-file detail to preview.
    if (job.type == JobType::Move) {
        args.push_back("--disable");
        args.push_back("DirMove");
    }
    if (job.ignore_checksum) args.push_back("--ignore-checksum");
    int transfers = job.parallel_transfers > 0 ? job.parallel_transfers : default_transfers;
    if (transfers > 0) {
        args.push_back("--transfers");
        args.push_back(std::to_string(transfers));
    }
    if (job.type == JobType::Sync) args.push_back("--create-empty-src-dirs");
    for (auto& inc : job.includes) {
        args.push_back("--include");
        args.push_back(inc);
    }
    // Global flags first, then the job's own: rclone takes the last value of a
    // repeated flag, so per-job flags keep the priority they have in the daemon.
    for (const auto* flags : {&global_flags, &job.extra_flags}) {
        std::istringstream iss(*flags);
        std::string tok;
        while (iss >> tok) args.push_back(std::move(tok));
    }

    return run_command(std::move(args), [callback = std::move(callback)](
        const std::string&, const std::string& err, int code) {
        auto actions = parse_dry_run_log(err);
        bool any_action = std::ranges::any_of(actions, [](auto& a) { return !a.is_error; });
        if (code != 0 && !any_action) {
            // Surface rclone's own error text; JSON lines carry it in "msg".
            std::string msg;
            std::vector<std::string> seen;
            std::istringstream ss(err);
            std::string line;
            while (std::getline(ss, line)) {
                if (line.empty()) continue;
                try {
                    auto j = json::parse(line);
                    if (j.value("level", "") != "error") continue;
                    line = j.value("msg", "");
                } catch (const json::exception&) {}
                // Skip the retry summaries and anything already reported
                if (line.empty() || line.starts_with("Attempt ")
                    || std::ranges::find(seen, line) != seen.end()) continue;
                seen.push_back(line);
                if (!msg.empty()) msg += '\n';
                msg += line;
            }
            callback(std::unexpected(msg.empty() ? "rclone dry run failed" : msg));
            return;
        }
        callback(std::move(actions));
    });
}

std::vector<DryRunAction> RcloneCli::parse_dry_run_log(const std::string& log) {
    std::vector<DryRunAction> actions;
    std::istringstream ss(log);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.empty() || line.front() != '{') continue;
        json j;
        try { j = json::parse(line); } catch (const json::exception&) { continue; }
        if (!j.is_object() || !j.contains("object") || !j["object"].is_string()) continue;

        DryRunAction a;
        a.path  = j["object"].get<std::string>();
        a.is_fs = j.value("objectType", "").ends_with("Fs");
        if (j.contains("skipped") && j["skipped"].is_string()) {
            a.skipped = j["skipped"].get<std::string>();
        } else if (j.value("level", "") == "error") {
            a.is_error = true;
            a.message  = j.value("msg", "");
        } else {
            continue;
        }
        actions.push_back(std::move(a));
    }
    return actions;
}

} // namespace mtsync::rclone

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

#include "views/settings_view.hpp"
#include "log/activity_log.hpp"
#include "sandbox.hpp"
#include "widgets/adw_wrapper.hpp"
#include "widgets/theme.hpp"
#include "widgets/tooltips.hpp"
#include <adwaita.h>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <format>
#include <glibmm/i18n.h>
#include <limits>
#include <optional>
#include <string_view>

namespace mtsync {

namespace fs = std::filesystem;

SettingsView::SettingsView(Settings& settings)
    : Gtk::Box(Gtk::Orientation::VERTICAL)
    , m_settings(settings) {
    setup_ui();
}

SettingsView::~SettingsView() {
    // Children are destroyed after this destructor runs, and destroying a
    // focused entry emits focus-leave; drop every handler that points here first.
    m_unmap_conn.disconnect();
    for (auto* obj : m_signal_sources)
        g_signal_handlers_disconnect_by_data(obj, this);
    if (m_error_toast)
        g_object_unref(m_error_toast);
    m_log_off_idle.disconnect();
    if (m_log_off_dialog) {
        g_signal_handlers_disconnect_by_data(m_log_off_dialog, this);
        g_object_unref(m_log_off_dialog);
    }
}

namespace {

std::string trimmed(const std::string& s) {
    const char* ws = " \t\n\r\f\v";
    auto first = s.find_first_not_of(ws);
    if (first == std::string::npos) return {};
    auto last = s.find_last_not_of(ws);
    return s.substr(first, last - first + 1);
}

// Whole-string integer parse: "12abc", "", "1.5" and overflow are rejected.
std::optional<int> parse_int(const std::string& s) {
    int v = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

} // namespace

void SettingsView::add_entry_field(Gtk::Widget* row,
                                   std::function<CommitResult(const std::string&)> commit,
                                   std::function<std::string()> stored_text) {
    m_entries.push_back({row, std::move(commit), std::move(stored_text)});

    // Enter: commit, and on success drop focus so the edit visibly ends.
    g_signal_connect(row->gobj(), "entry-activated",
        G_CALLBACK(+[](AdwEntryRow* r, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            auto* field = self->find_entry_field(GTK_WIDGET(r));
            if (field && self->commit_entry(*field, CommitMode::Interactive))
                self->clear_entry_focus();
        }), this);

    // Typing only clears a previous error outline; nothing is saved until commit.
    g_signal_connect(row->gobj(), "changed",
        G_CALLBACK(+[](GtkEditable* e, gpointer) {
            gtk_widget_remove_css_class(GTK_WIDGET(e), "error");
        }), this);

    // Focus left the row (Tab, click elsewhere, window deactivated): commit.
    auto* focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "leave",
        G_CALLBACK(+[](GtkEventControllerFocus* c, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            auto* w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(c));
            auto* field = self->find_entry_field(w);
            if (!field) return;
            // While the page is being hidden, the unmap handler reverts bad
            // values silently instead of toasting over another page.
            self->commit_entry(*field, self->get_mapped() ? CommitMode::Interactive
                                                          : CommitMode::Silent);
        }), this);
    gtk_widget_add_controller(row->gobj(), focus);

    m_signal_sources.push_back(G_OBJECT(row->gobj()));
    m_signal_sources.push_back(G_OBJECT(focus));
}

SettingsView::EntryField* SettingsView::find_entry_field(GtkWidget* row) {
    for (auto& f : m_entries)
        if (f.row->gobj() == row) return &f;
    return nullptr;
}

bool SettingsView::commit_entry(EntryField& field, CommitMode mode) {
    std::string text = trimmed(adw::entry_row_get_text(field.row));
    int old_retention = m_settings.activity_log_retention_days;

    if (field.row == m_log_retention_row && old_retention != kActivityLogOff
        && parse_int(text) == kActivityLogOff) {
        if (mode == CommitMode::Silent)  // can't ask: keep the stored value
            adw::entry_row_set_text(field.row, field.stored_text().c_str());
        else
            confirm_log_off();
        return false;
    }

    CommitResult r = field.commit(text);
    if (!r.error.empty()) {
        if (mode == CommitMode::Silent) {
            // Page is going away: put back the stored value rather than leave
            // a rejected value on screen that doesn't match what's saved.
            adw::entry_row_set_text(field.row, field.stored_text().c_str());
            field.row->remove_css_class("error");
        } else {
            field.row->add_css_class("error");
            show_error_toast(r.error);
        }
        return false;
    }

    field.row->remove_css_class("error");
    if (r.changed) {
        save();
        if (m_settings.activity_log_retention_days != old_retention)
            activity_log::prune(m_settings.activity_log_retention_days);
    }
    return true;
}

void SettingsView::confirm_log_off() {
    // The dialog takes focus from the row, which commits the row again.
    if (m_log_off_pending) return;
    m_log_off_pending = true;
    // Not presented from here: this can run inside a focus change.
    m_log_off_idle = Glib::signal_idle().connect([this]() -> bool {
        present_log_off_dialog();
        return false;
    });
}

void SettingsView::present_log_off_dialog() {
    auto* root = get_root();
    if (!root || !get_mapped()) {  // the user switched to another page
        finish_log_off(false);
        return;
    }

    auto* dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(
        _("Turn Off the Activity Log?"),
        _("All activity log entries and error log files will be permanently deleted, and no new ones will be saved.")));
    adw_alert_dialog_add_response(dlg, "cancel", _("Cancel"));
    adw_alert_dialog_add_response(dlg, "delete", _("Delete"));
    adw_alert_dialog_set_response_appearance(dlg, "delete", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_default_response(dlg, "cancel");
    adw_alert_dialog_set_close_response(dlg, "cancel");

    g_signal_connect(dlg, "response",
        G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
            static_cast<SettingsView*>(data)->finish_log_off(
                std::string_view(response) == "delete");
        }), this);

    m_log_off_dialog = ADW_DIALOG(g_object_ref_sink(dlg));
    adw_dialog_present(m_log_off_dialog, GTK_WIDGET(root->gobj()));
}

void SettingsView::finish_log_off(bool confirmed) {
    if (confirmed) {
        m_settings.activity_log_retention_days = kActivityLogOff;
        save();  // before pruning, so the daemon stops logging first
        activity_log::prune(kActivityLogOff);
    }
    adw::entry_row_set_text(m_log_retention_row,
        std::format("{}", m_settings.activity_log_retention_days).c_str());
    g_clear_object(&m_log_off_dialog);
    m_log_off_pending = false;
}

void SettingsView::show_error_toast(const std::string& message) {
    auto* overlay = gtk_widget_get_ancestor(GTK_WIDGET(gobj()), ADW_TYPE_TOAST_OVERLAY);
    if (!overlay) return;
    // One error at a time: replace the previous toast instead of queueing.
    if (m_error_toast) {
        adw_toast_dismiss(m_error_toast);
        g_object_unref(m_error_toast);
    }
    m_error_toast = adw_toast_new(message.c_str());
    g_object_ref(m_error_toast);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(overlay), m_error_toast);
}

void SettingsView::clear_entry_focus() {
    if (auto* root = gtk_widget_get_root(GTK_WIDGET(gobj())))
        gtk_root_set_focus(root, nullptr);
}

void SettingsView::save() {
    save_settings(m_settings);
}

void SettingsView::write_autostart(bool enable) {
    auto autostart_dir = fs::path(sandbox::real_config_dir()) / "autostart";
    auto desktop_file  = autostart_dir / "mtsync-daemon.desktop";

    if (enable) {
        std::error_code ec;
        fs::create_directories(autostart_dir, ec);
        std::ofstream f(desktop_file);
        f << "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Mt. Sync Daemon\n"
             "Exec=" << sandbox::autostart_exec() << "\n"
             "X-GNOME-Autostart-enabled=true\n";
    } else {
        std::error_code ec;
        fs::remove(desktop_file, ec);
    }
}

void SettingsView::setup_ui() {
    set_vexpand(true);

    auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_vexpand(true);
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    append(*scroll);

    auto* clamp = Glib::wrap(GTK_WIDGET(adw_clamp_new()));
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp->gobj()), 600);
    clamp->set_margin_top(24);
    clamp->set_margin_bottom(24);
    clamp->set_margin_start(12);
    clamp->set_margin_end(12);
    scroll->set_child(*clamp);

    auto* vbox = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 18);
    adw_clamp_set_child(ADW_CLAMP(clamp->gobj()), GTK_WIDGET(vbox->gobj()));

    // ── Notifications ─────────────────────────────────────────────────────────
    auto* notif_group = adw::preferences_group();
    adw::preferences_group_set_title(notif_group, _("Notifications"));
    vbox->append(*notif_group);

    m_notify_start_row = adw::switch_row();
    adw::preferences_row_set_title(m_notify_start_row, _("On Job Start"));
    m_notify_start_row->set_tooltip_text(_("Show a desktop notification whenever a sync, copy, move, or mount job begins running"));
    adw::switch_row_set_active(m_notify_start_row, m_settings.notify_on_start);
    adw::preferences_group_add(notif_group, m_notify_start_row);

    m_notify_completion_row = adw::switch_row();
    adw::preferences_row_set_title(m_notify_completion_row, _("On Completion"));
    m_notify_completion_row->set_tooltip_text(_("Show a desktop notification when a job finishes successfully"));
    adw::switch_row_set_active(m_notify_completion_row, m_settings.notify_on_completion);
    adw::preferences_group_add(notif_group, m_notify_completion_row);

    m_notify_errors_row = adw::switch_row();
    adw::preferences_row_set_title(m_notify_errors_row, _("On Completion with Errors/Warnings"));
    m_notify_errors_row->set_tooltip_text(_("Show a desktop notification when a job finishes but encountered errors or warnings during the transfer"));
    adw::switch_row_set_active(m_notify_errors_row, m_settings.notify_on_errors);
    adw::preferences_group_add(notif_group, m_notify_errors_row);

    // ── Start Up & Shut Down ──────────────────────────────────────────────────
    auto* general_group = adw::preferences_group();
    adw::preferences_group_set_title(general_group, _("Start Up & Shut Down"));
    vbox->append(*general_group);

    m_autostart_row = adw::switch_row();
    adw::preferences_row_set_title(m_autostart_row, _("Start daemon on login"));
    m_autostart_row->set_tooltip_text(_("Automatically start the Mt. Sync background daemon when you log in, so scheduled jobs run even when the app window is closed"));
    adw::switch_row_set_active(m_autostart_row, m_settings.start_daemon_on_login);
    adw::preferences_group_add(general_group, m_autostart_row);

    m_minimized_row = adw::switch_row();
    adw::preferences_row_set_title(m_minimized_row, _("Start minimized to tray"));
    m_minimized_row->set_tooltip_text(_("Launch Mt. Sync with the window hidden; the app appears only as a system tray icon until you open it"));
    adw::switch_row_set_active(m_minimized_row, m_settings.start_minimized);
    adw::preferences_group_add(general_group, m_minimized_row);

    m_tray_row = adw::switch_row();
    adw::preferences_row_set_title(m_tray_row, _("Shutdown daemon when closing application"));
    m_tray_row->set_tooltip_text(_("Stop the background daemon and all running jobs when the app window is closed; when off, the daemon keeps running and scheduled jobs continue in the background"));
    adw::switch_row_set_active(m_tray_row, m_settings.shutdown_daemon_on_close);
    adw::preferences_group_add(general_group, m_tray_row);

    // ── Appearance ────────────────────────────────────────────────────────────
    auto* appearance_group = adw::preferences_group();
    adw::preferences_group_set_title(appearance_group, _("Appearance"));
    vbox->append(*appearance_group);

    m_theme_row = adw::combo_row();
    adw::preferences_row_set_title(m_theme_row, _("Theme"));
    m_theme_row->set_tooltip_text(_("Choose a light or dark appearance, or follow your desktop's setting"));
    // Same order as the Theme enum
    const char* theme_names[] = {C_("theme", "System"), C_("theme", "Light"), C_("theme", "Dark"), nullptr};
    auto* theme_list = gtk_string_list_new(theme_names);
    adw::combo_row_set_string_list_model(m_theme_row, theme_list);
    g_object_unref(theme_list);
    adw_combo_row_set_selected(ADW_COMBO_ROW(m_theme_row->gobj()),
        static_cast<guint>(m_settings.theme));
    adw::preferences_group_add(appearance_group, m_theme_row);

    m_tooltips_row = adw::switch_row();
    adw::preferences_row_set_title(m_tooltips_row, _("Show tooltips"));
    m_tooltips_row->set_tooltip_text(_("Show a short description when the pointer rests on a button or setting"));
    adw::switch_row_set_active(m_tooltips_row, m_settings.show_tooltips);
    adw::preferences_group_add(appearance_group, m_tooltips_row);

    // ── Transfers ─────────────────────────────────────────────────────────────
    auto* transfers_group = adw::preferences_group();
    adw::preferences_group_set_title(transfers_group, _("Transfers"));
    vbox->append(*transfers_group);

    m_bandwidth_row = adw::entry_row();
    adw::preferences_row_set_title(m_bandwidth_row, _("Default bandwidth limit (e.g. 10M)"));
    if (!m_settings.default_bandwidth.empty())
        adw::entry_row_set_text(m_bandwidth_row, m_settings.default_bandwidth.c_str());
    adw::preferences_group_add(transfers_group, m_bandwidth_row);

    m_checksums_row = adw::switch_row();
    adw::preferences_row_set_title(m_checksums_row, _("Verify checksums"));
    m_checksums_row->set_tooltip_text(_("Verify file integrity using checksums during transfers — slower but guarantees bit-perfect copies"));
    adw::switch_row_set_active(m_checksums_row, m_settings.verify_checksums);
    adw::preferences_group_add(transfers_group, m_checksums_row);

    m_transfers_row = adw::entry_row();
    adw::preferences_row_set_title(m_transfers_row, _("Parallel transfers"));
    adw::entry_row_set_text(m_transfers_row,
        std::format("{}", m_settings.parallel_transfers).c_str());
    adw::preferences_group_add(transfers_group, m_transfers_row);

    m_retries_row = adw::entry_row();
    adw::preferences_row_set_title(m_retries_row, _("Retries on failure"));
    adw::entry_row_set_text(m_retries_row,
        std::format("{}", m_settings.retries).c_str());
    adw::preferences_group_add(transfers_group, m_retries_row);

    m_watch_debounce_row = adw::entry_row();
    adw::preferences_row_set_title(m_watch_debounce_row, _("Watch mode debounce (ms)"));
    m_watch_debounce_row->set_tooltip_text(_("How long to wait after the last detected file change before syncing a job with \"Watch for Changes\" enabled — default per job unless overridden"));
    adw::entry_row_set_text(m_watch_debounce_row,
        std::format("{}", m_settings.watch_debounce_ms).c_str());
    adw::preferences_group_add(transfers_group, m_watch_debounce_row);

    m_watch_max_wait_row = adw::entry_row();
    adw::preferences_row_set_title(m_watch_max_wait_row, _("Watch mode max wait (ms)"));
    m_watch_max_wait_row->set_tooltip_text(_("Upper bound on how long a burst of file changes can keep postponing a watch-triggered sync — guarantees a sync still runs periodically during a sustained storm of changes"));
    adw::entry_row_set_text(m_watch_max_wait_row,
        std::format("{}", m_settings.watch_max_wait_ms).c_str());
    adw::preferences_group_add(transfers_group, m_watch_max_wait_row);

    // ── Activity Log ──────────────────────────────────────────────────────────
    auto* log_group = adw::preferences_group();
    adw::preferences_group_set_title(log_group, _("Activity Log"));
    vbox->append(*log_group);

    m_log_retention_row = adw::entry_row();
    adw::preferences_row_set_title(m_log_retention_row, _("Delete entries older than (days)"));
    m_log_retention_row->set_tooltip_text(_("Automatically delete activity log entries and their error log files older than this many days. Enter 0 to keep everything, or -1 to keep no activity log."));
    adw::entry_row_set_text(m_log_retention_row,
        std::format("{}", m_settings.activity_log_retention_days).c_str());
    adw::preferences_group_add(log_group, m_log_retention_row);

    auto* log_hint = Gtk::make_managed<Gtk::Label>(
        _("0 keeps all entries. -1 turns the activity log off, so the reason a job failed isn't saved either. Old entries and error log files are removed daily and when this value changes."));
    log_hint->add_css_class("dim-label");
    log_hint->set_xalign(0.0f);
    log_hint->set_margin_start(12);
    log_hint->set_margin_top(4);
    log_hint->set_wrap(true);
    vbox->append(*log_hint);

    // ── rclone ────────────────────────────────────────────────────────────────
    auto* rclone_group = adw::preferences_group();
    adw::preferences_group_set_title(rclone_group, "rclone");
    vbox->append(*rclone_group);

    m_rclone_path_row = adw::entry_row();
    adw::preferences_row_set_title(m_rclone_path_row, _("rclone binary path"));
    if (!m_settings.rclone_path.empty())
        adw::entry_row_set_text(m_rclone_path_row, m_settings.rclone_path.c_str());
    adw::preferences_group_add(rclone_group, m_rclone_path_row);

    auto* rclone_hint = Gtk::make_managed<Gtk::Label>(
        _("Leave empty to use PATH lookup. Restart required."));
    rclone_hint->add_css_class("dim-label");
    rclone_hint->set_xalign(0.0f);
    rclone_hint->set_margin_start(12);
    rclone_hint->set_margin_top(4);
    vbox->append(*rclone_hint);

    m_global_flags_row = adw::entry_row();
    adw::preferences_row_set_title(m_global_flags_row, _("Global rclone flags"));
    if (!m_settings.global_rclone_flags.empty())
        adw::entry_row_set_text(m_global_flags_row, m_settings.global_rclone_flags.c_str());
    adw::preferences_group_add(rclone_group, m_global_flags_row);

    auto* flags_hint = Gtk::make_managed<Gtk::Label>(
        _("Added to every job at execution time (e.g. --log-level DEBUG --checkers 8)."));
    flags_hint->add_css_class("dim-label");
    flags_hint->set_xalign(0.0f);
    flags_hint->set_margin_start(12);
    flags_hint->set_margin_top(4);
    vbox->append(*flags_hint);

    // ── Signal wiring (after all member pointers are stored) ──────────────────

    g_signal_connect(m_autostart_row->gobj(), "notify::active",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            self->m_settings.start_daemon_on_login =
                adw::switch_row_get_active(self->m_autostart_row);
            write_autostart(self->m_settings.start_daemon_on_login);
            self->save();
        }), this);

    g_signal_connect(m_minimized_row->gobj(), "notify::active",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            self->m_settings.start_minimized =
                adw::switch_row_get_active(self->m_minimized_row);
            self->save();
        }), this);

    g_signal_connect(m_tray_row->gobj(), "notify::active",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            self->m_settings.shutdown_daemon_on_close =
                adw::switch_row_get_active(self->m_tray_row);
            self->save();
        }), this);

    g_signal_connect(m_theme_row->gobj(), "notify::selected",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            guint selected = adw::combo_row_get_selected(self->m_theme_row);
            if (selected > static_cast<guint>(Theme::Dark)) return;  // no selection
            self->m_settings.theme = static_cast<Theme>(selected);
            apply_theme(self->m_settings.theme);
            self->save();
        }), this);

    g_signal_connect(m_tooltips_row->gobj(), "notify::active",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            self->m_settings.show_tooltips =
                adw::switch_row_get_active(self->m_tooltips_row);
            set_tooltips_visible(self->m_settings.show_tooltips);
            self->save();
        }), this);

    g_signal_connect(m_checksums_row->gobj(), "notify::active",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            self->m_settings.verify_checksums =
                adw::switch_row_get_active(self->m_checksums_row);
            self->save();
        }), this);

    g_signal_connect(m_notify_start_row->gobj(), "notify::active",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            self->m_settings.notify_on_start =
                adw::switch_row_get_active(self->m_notify_start_row);
            self->save();
        }), this);

    g_signal_connect(m_notify_completion_row->gobj(), "notify::active",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            self->m_settings.notify_on_completion =
                adw::switch_row_get_active(self->m_notify_completion_row);
            self->save();
        }), this);

    g_signal_connect(m_notify_errors_row->gobj(), "notify::active",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            self->m_settings.notify_on_errors =
                adw::switch_row_get_active(self->m_notify_errors_row);
            self->save();
        }), this);

    for (auto* row : {m_autostart_row, m_minimized_row, m_tray_row, m_theme_row, m_tooltips_row, m_checksums_row,
                      m_notify_start_row, m_notify_completion_row, m_notify_errors_row})
        m_signal_sources.push_back(G_OBJECT(row->gobj()));

    // ── Text rows: validated, committed on Enter / focus leave / page hide ────

    auto free_text = [this](std::string Settings::* member) {
        return [this, member](const std::string& text) {
            CommitResult r;
            r.changed = (m_settings.*member != text);
            m_settings.*member = text;
            return r;
        };
    };
    auto stored_string = [this](std::string Settings::* member) {
        return [this, member]() { return m_settings.*member; };
    };
    auto bounded_int = [this](int Settings::* member, int min, int max, const char* error) {
        return [this, member, min, max, error](const std::string& text) {
            CommitResult r;
            auto v = parse_int(text);
            if (!v || *v < min || *v > max) {
                r.error = _(error);
                return r;
            }
            r.changed = (m_settings.*member != *v);
            m_settings.*member = *v;
            return r;
        };
    };
    auto stored_int = [this](int Settings::* member) {
        return [this, member]() { return std::format("{}", m_settings.*member); };
    };
    constexpr int no_max = std::numeric_limits<int>::max();

    add_entry_field(m_bandwidth_row,
        free_text(&Settings::default_bandwidth), stored_string(&Settings::default_bandwidth));
    add_entry_field(m_transfers_row,
        bounded_int(&Settings::parallel_transfers, 1, no_max,
            N_("Parallel transfers must be a whole number, 1 or more.")),
        stored_int(&Settings::parallel_transfers));
    add_entry_field(m_retries_row,
        bounded_int(&Settings::retries, 0, no_max,
            N_("Retries on failure must be a whole number, 0 or more.")),
        stored_int(&Settings::retries));
    add_entry_field(m_watch_debounce_row,
        bounded_int(&Settings::watch_debounce_ms, 1, no_max,
            N_("Watch mode debounce must be a whole number of milliseconds, 1 or more.")),
        stored_int(&Settings::watch_debounce_ms));
    add_entry_field(m_watch_max_wait_row,
        bounded_int(&Settings::watch_max_wait_ms, 1, no_max,
            N_("Watch mode max wait must be a whole number of milliseconds, 1 or more.")),
        stored_int(&Settings::watch_max_wait_ms));
    add_entry_field(m_log_retention_row,
        bounded_int(&Settings::activity_log_retention_days, kActivityLogOff, 36500,
            N_("Days to keep activity log entries must be a whole number from -1 to 36500.")),
        stored_int(&Settings::activity_log_retention_days));
    add_entry_field(m_rclone_path_row,
        free_text(&Settings::rclone_path), stored_string(&Settings::rclone_path));
    add_entry_field(m_global_flags_row,
        free_text(&Settings::global_rclone_flags), stored_string(&Settings::global_rclone_flags));

    // Clicking anywhere on the page that isn't a text row ends editing. GTK
    // doesn't move focus on clicks on blank space, labels or group titles, so
    // without this the focus outline stays on the last edited row. The gesture
    // runs in the capture phase and never claims the click, so switches and
    // other widgets still receive it.
    auto* click = gtk_gesture_click_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(click), GTK_PHASE_CAPTURE);
    g_signal_connect(click, "pressed",
        G_CALLBACK(+[](GtkGestureClick*, int, double x, double y, gpointer data) {
            auto* self = static_cast<SettingsView*>(data);
            auto* page = GTK_WIDGET(self->gobj());
            auto* picked = gtk_widget_pick(page, x, y, GTK_PICK_DEFAULT);
            if (picked && gtk_widget_get_ancestor(picked, ADW_TYPE_ENTRY_ROW))
                return;  // clicked into a text row: normal focus handling
            auto* root = gtk_widget_get_root(page);
            auto* focus = root ? gtk_root_get_focus(root) : nullptr;
            if (focus && gtk_widget_get_ancestor(focus, ADW_TYPE_ENTRY_ROW)
                      && gtk_widget_is_ancestor(focus, page))
                gtk_root_set_focus(root, nullptr);  // focus-leave commits the row
        }), this);
    gtk_widget_add_controller(GTK_WIDGET(gobj()), GTK_EVENT_CONTROLLER(click));
    m_signal_sources.push_back(G_OBJECT(click));

    // Leaving the page (other tab, window closed) commits whatever was typed.
    m_unmap_conn = signal_unmap().connect([this]() {
        for (auto& field : m_entries)
            commit_entry(field, CommitMode::Silent);
    });
}

} // namespace mtsync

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

#include "settings.hpp"
#include <adwaita.h>
#include <functional>
#include <gtkmm.h>
#include <string>
#include <vector>

namespace mtsync {

class SettingsView : public Gtk::Box {
public:
    explicit SettingsView(Settings& settings);
    ~SettingsView() override;

    // Scrolls to the activity log retention row and focuses it.
    void focus_log_retention();

private:
    Settings&    m_settings;

    // General
    Gtk::Widget* m_autostart_row   = nullptr;
    Gtk::Widget* m_minimized_row   = nullptr;
    Gtk::Widget* m_tray_row        = nullptr;
    // Appearance
    Gtk::Widget* m_theme_row       = nullptr;
    Gtk::Widget* m_tooltips_row    = nullptr;
    // Transfers
    Gtk::Widget* m_bandwidth_row   = nullptr;
    Gtk::Widget* m_checksums_row   = nullptr;
    Gtk::Widget* m_transfers_row   = nullptr;
    Gtk::Widget* m_retries_row     = nullptr;
    Gtk::Widget* m_watch_debounce_row = nullptr;
    Gtk::Widget* m_watch_max_wait_row = nullptr;
    // rclone
    Gtk::Widget* m_rclone_path_row       = nullptr;
    Gtk::Widget* m_global_flags_row      = nullptr;
    // Notifications
    Gtk::Widget* m_notify_start_row      = nullptr;
    Gtk::Widget* m_notify_completion_row = nullptr;
    Gtk::Widget* m_notify_errors_row     = nullptr;
    // Activity log
    Gtk::Widget* m_log_retention_row     = nullptr;

    // An editable text row. Edits are committed on Enter, when focus leaves
    // the row, or when the page is hidden — not on every keystroke.
    struct CommitResult {
        bool        changed = false;  // stored setting differs from before
        std::string error;            // non-empty: value rejected, nothing saved
    };
    struct EntryField {
        Gtk::Widget* row = nullptr;
        // Validates the row's trimmed text and, if valid, writes it into m_settings.
        std::function<CommitResult(const std::string& text)> commit;
        // The text that represents the currently stored value (used to revert).
        std::function<std::string()> stored_text;
    };
    std::vector<EntryField> m_entries;

    // Objects whose signal handlers point at this view; disconnected in the destructor.
    std::vector<GObject*> m_signal_sources;
    sigc::connection      m_unmap_conn;
    AdwToast*             m_error_toast = nullptr;  // owned ref, or nullptr
    // Confirmation for turning the activity log off: scheduled or on screen.
    bool                  m_log_off_pending = false;
    sigc::connection      m_log_off_idle;
    AdwDialog*            m_log_off_dialog = nullptr;  // owned ref, or nullptr

    enum class CommitMode { Interactive, Silent };

    void setup_ui();
    void save();
    void add_entry_field(Gtk::Widget* row,
                         std::function<CommitResult(const std::string&)> commit,
                         std::function<std::string()> stored_text);
    EntryField* find_entry_field(GtkWidget* row);
    // Returns true if the row's value is valid (and saved if it changed).
    bool commit_entry(EntryField& field, CommitMode mode);
    // Asks before turning the activity log off, which deletes all of it.
    void confirm_log_off();
    void present_log_off_dialog();
    void finish_log_off(bool confirmed);
    void show_error_toast(const std::string& message);
    void clear_entry_focus();
    static void write_autostart(bool enable);
};

} // namespace mtsync

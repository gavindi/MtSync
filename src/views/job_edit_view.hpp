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

#include "rclone/rclone_types.hpp"
#include <adwaita.h>
#include <gtkmm.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mtsync {

namespace rclone { class RcloneManager; }
class CompareDialog;
class LocationPickerDialog;

// The form for adding or editing a job, shown in the tab it is opened from.
class JobEditView : public Gtk::Box {
public:
    using DoneCallback = std::function<void(rclone::Job)>;

    JobEditView(rclone::RcloneManager& manager, DoneCallback on_done);
    JobEditView(rclone::RcloneManager& manager, const rclone::Job& job,
                  DoneCallback on_done);
    JobEditView(rclone::RcloneManager& manager, rclone::JobType type,
                  const std::string& src, const std::string& dst,
                  const std::vector<std::string>& includes,
                  DoneCallback on_done);
    ~JobEditView() override;
    void set_save_callback(DoneCallback cb);

    // Slides the form in over the page that `from` is on. The page owns the
    // form, so create it with Gtk::make_managed.
    void present_over(Gtk::Widget& from);

private:
    rclone::RcloneManager& m_manager;
    DoneCallback           m_on_done;
    DoneCallback           m_on_save;
    std::optional<rclone::Job> m_editing;
    std::vector<std::string>  m_includes;

    // Job section
    Gtk::Widget* m_type_combo              = nullptr;
    Gtk::Widget* m_source_entry            = nullptr;
    Gtk::Widget* m_dest_entry              = nullptr;
    Gtk::Label*  m_source_hint             = nullptr;
    Gtk::Label*  m_dest_hint               = nullptr;
    Gtk::Widget* m_includes_entry          = nullptr;
    Gtk::Widget* m_dry_run_switch          = nullptr;
    Gtk::Widget* m_bisync_switch           = nullptr;
    Gtk::Widget* m_bisync_force_switch     = nullptr;
    Gtk::Widget* m_enable_checksum_switch  = nullptr;
    Gtk::Widget* m_mount_startup_switch    = nullptr;
    Gtk::Widget* m_cache_mode_row          = nullptr;

    // Advanced section
    Gtk::Widget* m_advanced_expander        = nullptr;
    Gtk::Widget* m_bandwidth_entry          = nullptr;
    Gtk::Widget* m_parallel_transfers_entry = nullptr;
    Gtk::Widget* m_retries_entry            = nullptr;
    Gtk::Widget* m_extra_flags_entry        = nullptr;

    // Schedule section — enable toggle
    Gtk::Widget* m_schedule_switch = nullptr;

    // Schedule section — watch-for-changes toggle
    Gtk::Widget* m_watch_switch = nullptr;

    // Schedule section — cron editor inputs
    Gtk::Widget*      m_preset_combo     = nullptr;
    Gtk::Widget*      m_minute_entry     = nullptr;
    Gtk::Widget*      m_hour_entry       = nullptr;
    Gtk::Widget*      m_dom_entry        = nullptr;
    Gtk::CheckButton* m_dow_checks[7]    = {};
    Gtk::CheckButton* m_month_checks[12] = {};
    bool              m_preset_updating  = false;

    // Schedule section — preview panel
    Gtk::Calendar* m_preview_calendar   = nullptr;
    Gtk::Box*      m_upcoming_box       = nullptr;
    Gtk::Label*    m_preview_cron_label = nullptr;
    Gtk::Label*    m_preview_desc_label = nullptr;

    // Buttons
    Gtk::Button* m_dry_run_btn = nullptr;
    Gtk::Button* m_action_btn  = nullptr;
    Gtk::Button* m_save_btn    = nullptr;

    // Number rows in the Advanced section, checked when focus leaves them and
    // before the job is used. Blank means "use the default from Settings".
    struct NumberField {
        Gtk::Widget*        row   = nullptr;
        int                 min   = 0;
        const char*         error = nullptr;  // untranslated
        GtkEventController* focus = nullptr;
    };
    std::vector<NumberField> m_number_fields;
    Gtk::Label*              m_error_label = nullptr;

    // Dry-run preview opened from m_dry_run_btn
    std::unique_ptr<CompareDialog> m_compare_dialog;

    // Picker opened from the button in the source or destination row
    std::unique_ptr<LocationPickerDialog> m_picker;
    // Filter text the picker last wrote; empty if it wrote none
    std::string m_picked_filters;

    // Signal handlers that receive `this`, and the objects they are on
    std::vector<gpointer> m_connected;
    void connect(gpointer instance, const char* signal, GCallback callback);
    void drop_handlers();

    void setup_ui(rclone::JobType initial_type,
                  const std::string& initial_src,
                  const std::string& initial_dst);

    // Form helpers
    void add_number_field(Gtk::Widget* row, int min, const char* error);
    bool check_number(const NumberField& field);  // marks the row if invalid
    void update_error_label();
    // Checks every number; if one is invalid, shows it and returns false.
    bool validate();
    rclone::Job build_job() const;
    // Slides the form out; false if it is already on its way out.
    bool leave();
    // Leaves and passes the job to `callback`, if the form is valid.
    void submit(const DoneCallback& callback);

    // Cron helpers
    rclone::Job get_cron_job() const;
    std::string dow_to_cron() const;
    std::string month_to_cron() const;
    void set_dow_from_cron(const std::string& s);
    void set_month_from_cron(const std::string& s);

    // Preview
    void update_preview();
    void refresh_calendar_marks();

    void update_path_hints();
    void open_picker(bool for_source);
    void update_dry_run_btn();
    void on_dry_run();
    void on_commit();
    void on_save();
};

} // namespace mtsync

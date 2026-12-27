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

#include "views/backend_edit_view.hpp"
#include "widgets/adw_wrapper.hpp"
#include "widgets/provider_icon.hpp"
#include <algorithm>
#include <sstream>
#include <unordered_set>
#include <giomm.h>
#include <glibmm/i18n.h>

namespace mtsync {

namespace {

// Descriptions come from rclone at run time, so xgettext can't see them. The
// ones many providers share are listed here to be translated; the rest are
// shown in English. The text must match rclone's exactly.
[[maybe_unused]] constexpr const char* translatable_descriptions[] = {
    N_("Description of the remote."),
    N_("The encoding for the backend."),
    N_("OAuth Client Secret."),
    N_("Auth server URL."),
    N_("Token server url."),
    N_("Use client credentials OAuth flow."),
    N_("OAuth Client Id."),
    N_("Password."),
    N_("Max time before closing idle connections."),
    N_("Include old versions in directory listings."),
    N_("Delete files permanently rather than putting them into the trash."),
    N_("Minimum time to sleep between API calls."),
    N_("ID of the root folder."),
    N_("Endpoint for the service."),
    N_("Cutoff for switching to chunked upload."),
    N_("Upload chunk size."),
    N_("Only show files that are in the trash."),
};

// Joins wrapped lines and collapses runs of whitespace
std::string collapse_whitespace(const std::string& text) {
    std::istringstream in(text);
    std::string out, word;
    while (in >> word) {
        if (!out.empty()) out += ' ';
        out += word;
    }
    return out;
}

// The first paragraph of rclone's help for an option, or only its first
// sentence if the paragraph is long. Untranslated.
std::string short_description(const std::string& help) {
    constexpr size_t max_length = 160;
    constexpr size_t wrapped_line_length = 60;  // shorter lines weren't cut by wrapping

    std::istringstream in(help);
    std::string text, line;
    size_t previous_length = 0;
    while (std::getline(in, line)) {
        line = collapse_whitespace(line);
        if (line.empty()) {
            if (text.empty()) continue;
            break;
        }
        if (!text.empty()) {
            // "Client Id\nSetting your own is recommended." is a heading, then a sentence
            bool heading = previous_length < wrapped_line_length &&
                           g_ascii_isalnum(text.back()) && g_ascii_isupper(line.front());
            if (heading) break;
            text += ' ';
        }
        text += line;
        previous_length = line.size();
    }
    if (text.size() <= max_length) return text;

    for (auto pos = text.find(". "); pos != std::string::npos; pos = text.find(". ", pos + 1)) {
        // A capital letter must follow, so "e.g. this" doesn't end a sentence
        if (g_ascii_isupper(text[pos + 2])) return text.substr(0, pos + 1);
    }
    return text;
}

// AdwEntryRow has no subtitle, so put a label under its contents. The label
// can't be a row of its own: GtkListBox can't step over an unfocusable row, so
// Tab would skip the rest of the form.
void add_entry_row_description(Gtk::Widget* row, const std::string& text) {
    auto* list_row = GTK_LIST_BOX_ROW(row->gobj());
    auto* content = gtk_list_box_row_get_child(list_row);
    if (!content) return;

    auto* label = Gtk::make_managed<Gtk::Label>(text);
    label->set_xalign(0.0f);
    label->set_wrap(true);
    label->set_wrap_mode(Pango::WrapMode::WORD_CHAR);
    label->set_margin_start(12);
    label->set_margin_end(12);
    label->set_margin_bottom(8);
    label->add_css_class("caption");
    label->add_css_class("dim-label");

    auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
    // Adwaita's side margins only apply to a direct child of the row
    gtk_widget_set_margin_start(content, 12);
    gtk_widget_set_margin_end(content, 12);
    g_object_ref(content);
    gtk_list_box_row_set_child(list_row, nullptr);
    gtk_box_append(box->gobj(), content);
    g_object_unref(content);
    box->append(*label);
    gtk_list_box_row_set_child(list_row, GTK_WIDGET(box->gobj()));

    // Keyboard focus lands on the inner GtkText, so describe that one
    gtk_accessible_update_relation(
        GTK_ACCESSIBLE(gtk_editable_get_delegate(GTK_EDITABLE(row->gobj()))),
        GTK_ACCESSIBLE_RELATION_DESCRIBED_BY, label->gobj(), nullptr, -1);
}

void add_option_description(Gtk::Widget* row, const std::string& help) {
    auto text = short_description(help);
    if (text.empty()) return;  // gettext("") returns the catalog header

    if (ADW_IS_ACTION_ROW(row->gobj()))
        adw::action_row_set_subtitle(row, _(text.c_str()));
    else
        add_entry_row_description(row, _(text.c_str()));

    // Offer the full help on hover when there is more of it
    if (collapse_whitespace(help) != text)
        row->set_tooltip_text(help.substr(0, help.find_last_not_of(" \t\r\n") + 1));
}

} // namespace

// ── ProviderItem implementation ──

Glib::RefPtr<ProviderItem> ProviderItem::create(int index, const std::string& name,
                                                  const std::string& prefix,
                                                  const std::string& description,
                                                  const std::string& type) {
    return Glib::make_refptr_for_instance(new ProviderItem(index, name, prefix, description, type));
}

ProviderItem::ProviderItem(int index, const std::string& name, const std::string& prefix,
                           const std::string& description, const std::string& type)
    : Glib::ObjectBase("MtSyncProviderItem"),
      m_index(index), m_name(name), m_prefix(prefix),
      m_description(description), m_type(type) {
}

BackendEditView::BackendEditView(rclone::RcloneManager& manager, DoneCallback on_done)
    : Gtk::Box(Gtk::Orientation::VERTICAL)
    , m_manager(manager)
    , m_on_done(std::move(on_done)) {
    setup_ui();
    load_providers();
}

BackendEditView::BackendEditView(rclone::RcloneManager& manager,
                                   const rclone::RemoteInfo& remote,
                                   DoneCallback on_done)
    : Gtk::Box(Gtk::Orientation::VERTICAL)
    , m_manager(manager)
    , m_on_done(std::move(on_done))
    , m_editing(remote) {
    setup_ui();
    load_providers();
}

void BackendEditView::setup_ui() {
    m_scroll.set_vexpand(true);
    m_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    append(m_scroll);

    auto* clamp = Glib::wrap(GTK_WIDGET(adw_clamp_new()));
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp->gobj()), 600);
    clamp->set_margin_top(24);
    clamp->set_margin_bottom(24);
    clamp->set_margin_start(12);
    clamp->set_margin_end(12);
    m_scroll.set_child(*clamp);

    auto* vbox = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 18);
    adw_clamp_set_child(ADW_CLAMP(clamp->gobj()), GTK_WIDGET(vbox->gobj()));

    // Basic settings group
    auto* basic_group = adw::preferences_group();
    adw::preferences_group_set_title(basic_group, _("Remote Settings"));
    vbox->append(*basic_group);

    // Name entry
    m_name_row = adw::entry_row();
    adw::preferences_row_set_title(m_name_row, _("Name"));
    if (m_editing) {
        adw::entry_row_set_text(m_name_row, m_editing->name.c_str());
        gtk_widget_set_sensitive(m_name_row->gobj(), false);
    }
    adw::preferences_group_add(basic_group, m_name_row);

    // Provider combo with icon factory
    m_provider_combo = adw::combo_row();
    adw::preferences_row_set_title(m_provider_combo, _("Provider"));
    m_provider_model = Gio::ListStore<ProviderItem>::create();
    adw::combo_row_set_model(m_provider_combo, G_LIST_MODEL(m_provider_model->gobj()));
    adw_combo_row_set_enable_search(ADW_COMBO_ROW(m_provider_combo->gobj()), true);

    // Factory for the selected item display
    auto factory = Gtk::SignalListItemFactory::create();
    factory->signal_setup().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        auto* icon = Gtk::make_managed<Gtk::Image>();
        icon->set_pixel_size(20);
        icon->set_valign(Gtk::Align::CENTER);
        auto* label = Gtk::make_managed<Gtk::Label>();
        label->set_halign(Gtk::Align::START);
        label->set_hexpand(true);
        label->set_ellipsize(Pango::EllipsizeMode::END);
        box->append(*icon);
        box->append(*label);
        item->set_child(*box);
    });
    factory->signal_bind().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* box = dynamic_cast<Gtk::Box*>(item->get_child());
        if (!box) return;
        auto icon_w = dynamic_cast<Gtk::Image*>(box->get_first_child());
        auto* label = dynamic_cast<Gtk::Label*>(box->get_first_child()->get_next_sibling());
        auto prov = item->get_item();
        if (!prov || !icon_w || !label) return;
        auto pi = std::dynamic_pointer_cast<ProviderItem>(prov);
        if (!pi) return;
        set_provider_icon(icon_w, pi->get_type());
        label->set_text(pi->get_name());
    });
    adw_combo_row_set_factory(ADW_COMBO_ROW(m_provider_combo->gobj()), GTK_LIST_ITEM_FACTORY(factory->gobj()));

    // Factory for the popup list
    auto list_factory = Gtk::SignalListItemFactory::create();
    list_factory->signal_setup().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        auto* icon = Gtk::make_managed<Gtk::Image>();
        icon->set_pixel_size(20);
        icon->set_valign(Gtk::Align::CENTER);
        auto* label = Gtk::make_managed<Gtk::Label>();
        label->set_halign(Gtk::Align::START);
        label->set_hexpand(true);
        label->set_ellipsize(Pango::EllipsizeMode::END);
        box->append(*icon);
        box->append(*label);
        item->set_child(*box);
    });
    list_factory->signal_bind().connect([](const Glib::RefPtr<Gtk::ListItem>& item) {
        auto* box = dynamic_cast<Gtk::Box*>(item->get_child());
        if (!box) return;
        auto icon_w = dynamic_cast<Gtk::Image*>(box->get_first_child());
        auto* label = dynamic_cast<Gtk::Label*>(box->get_first_child()->get_next_sibling());
        auto prov = item->get_item();
        if (!prov || !icon_w || !label) return;
        auto pi = std::dynamic_pointer_cast<ProviderItem>(prov);
        if (!pi) return;
        set_provider_icon(icon_w, pi->get_type());
        label->set_text(pi->get_name());
    });
    adw_combo_row_set_list_factory(ADW_COMBO_ROW(m_provider_combo->gobj()), GTK_LIST_ITEM_FACTORY(list_factory->gobj()));

    adw::preferences_group_add(basic_group, m_provider_combo);

    // Connect provider selection change
    g_signal_connect(m_provider_combo->gobj(), "notify::selected",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<BackendEditView*>(data);
            auto idx = adw::combo_row_get_selected(self->m_provider_combo);
            if (idx != GTK_INVALID_LIST_POSITION) {
                auto item = self->m_provider_model->get_item(idx);
                if (item) {
                    auto pi = std::dynamic_pointer_cast<ProviderItem>(item);
                    if (pi) self->on_provider_selected(pi->get_index());
                }
            }
        }), this);

    // OAuth group (hidden by default, shown for OAuth providers)
    m_oauth_group = adw::preferences_group();
    adw::preferences_group_set_title(m_oauth_group, _("Authorization"));
    m_oauth_group->set_visible(false);

    auto* oauth_row = adw::action_row();
    adw::preferences_row_set_title(oauth_row, _("OAuth Login"));
    adw::action_row_set_subtitle(oauth_row,
        _("Click Authorize to sign in via your browser"));

    m_authorize_btn.add_css_class("suggested-action");
    m_authorize_btn.set_valign(Gtk::Align::CENTER);
    m_authorize_btn.set_tooltip_text(_("Open a browser window to sign in and grant rclone access to this storage provider via OAuth"));
    m_authorize_btn.signal_clicked().connect(
        sigc::mem_fun(*this, &BackendEditView::on_authorize));
    adw::action_row_add_suffix(oauth_row, &m_authorize_btn);

    m_oauth_spinner.set_spinning(false);
    m_oauth_spinner.set_visible(false);
    m_oauth_spinner.set_valign(Gtk::Align::CENTER);
    adw::action_row_add_suffix(oauth_row, &m_oauth_spinner);

    adw::preferences_group_add(m_oauth_group, oauth_row);

    m_oauth_status.set_xalign(0);
    m_oauth_status.add_css_class("dim-label");
    m_oauth_status.set_margin_start(12);
    m_oauth_status.set_visible(false);

    vbox->append(*m_oauth_group);
    vbox->append(m_oauth_status);

    // Form group for dynamic fields (created empty, populated on provider select)
    m_form_group = adw::preferences_group();
    adw::preferences_group_set_title(m_form_group, _("Options"));
    vbox->append(*m_form_group);

    // Advanced options expander (inside a separate group)
    auto* advanced_group = adw::preferences_group();
    m_advanced_expander = adw::expander_row();
    adw::preferences_row_set_title(m_advanced_expander, _("Advanced Options"));
    adw::preferences_group_add(advanced_group, m_advanced_expander);
    vbox->append(*advanced_group);

    // Save / Cancel buttons
    auto* btn_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 12);
    btn_box->set_halign(Gtk::Align::CENTER);
    btn_box->set_margin_top(12);

    m_save_status.set_wrap(true);
    m_save_status.add_css_class("error");
    m_save_status.set_visible(false);
    vbox->append(m_save_status);

    m_save_btn = Gtk::make_managed<Gtk::Button>(m_editing ? _("Update") : _("Save"));
    m_save_btn->add_css_class("suggested-action");
    m_save_btn->set_tooltip_text(_("Save the remote configuration and return to the remotes list"));
    m_save_btn->signal_clicked().connect(sigc::mem_fun(*this, &BackendEditView::on_save));
    btn_box->append(*m_save_btn);

    auto* cancel_btn = Gtk::make_managed<Gtk::Button>(_("Cancel"));
    cancel_btn->set_tooltip_text(_("Discard all unsaved changes and return to the remotes list"));
    cancel_btn->signal_clicked().connect([this]() {
        if (m_on_done) m_on_done();
    });
    btn_box->append(*cancel_btn);

    vbox->append(*btn_box);
}

void BackendEditView::load_providers() {
    m_manager.cli().get_providers([this](auto result) {
        if (!result.has_value()) return;
        m_providers = std::move(result.value());

        static const std::unordered_set<std::string> excluded = {
            "memory", "alias", "union", "cache", "crypt"
        };
        m_providers.erase(
            std::remove_if(m_providers.begin(), m_providers.end(),
                [](const rclone::ProviderInfo& p) {
                    return excluded.count(p.name) > 0;
                }),
            m_providers.end());

        std::sort(m_providers.begin(), m_providers.end(),
            [](const rclone::ProviderInfo& a, const rclone::ProviderInfo& b) {
                return a.name < b.name;
            });

        m_provider_model->remove_all();
        for (size_t i = 0; i < m_providers.size(); ++i) {
            auto& p = m_providers[i];
            // p.name is the string rclone writes as the remote's config type
            auto item = ProviderItem::create(static_cast<int>(i), p.name, p.prefix, p.description, p.name);
            m_provider_model->append(item);
        }

        // If editing, select the matching provider
        if (m_editing) {
            for (size_t i = 0; i < m_providers.size(); ++i) {
                if (m_providers[i].name == m_editing->type ||
                    m_providers[i].prefix == m_editing->type) {
                    adw_combo_row_set_selected(
                        ADW_COMBO_ROW(m_provider_combo->gobj()),
                        static_cast<guint>(i));
                    break;
                }
            }
        }
    });
}

void BackendEditView::on_provider_selected(int index) {
    if (index < 0 || index >= static_cast<int>(m_providers.size())) return;
    m_selected_provider = index;
    m_oauth_token.clear();

    // Show/hide OAuth group based on provider
    bool oauth = m_providers[index].needs_oauth();
    m_oauth_group->set_visible(oauth);
    m_oauth_status.set_visible(false);
    m_authorize_btn.set_sensitive(true);
    m_authorize_btn.set_label(_("Authorize"));
    m_oauth_spinner.set_visible(false);
    m_oauth_spinner.set_spinning(false);

    build_form(m_providers[index]);
}

void BackendEditView::build_form(const rclone::ProviderInfo& provider) {
    // Clear existing dynamic fields
    for (auto& f : m_fields) {
        if (f.type == "advanced_bool" || f.type == "advanced_string" ||
            f.type == "advanced_password" || f.type == "advanced_combo") {
            adw::expander_row_remove(m_advanced_expander, f.widget);
        } else {
            adw_preferences_group_remove(
                ADW_PREFERENCES_GROUP(m_form_group->gobj()),
                f.widget->gobj());
        }
    }
    m_fields.clear();

    for (auto& opt : provider.options) {
        // Skip the token field — we handle it via OAuth authorize
        if (opt.name == "token") continue;

        Gtk::Widget* widget = nullptr;
        std::string type;

        if (opt.type == "bool") {
            widget = adw::switch_row();
            adw::preferences_row_set_title(widget, opt.name.c_str());
            if (opt.default_value == "true")
                adw::switch_row_set_active(widget, true);
            type = "bool";
        } else if (opt.is_password) {
            widget = adw::password_entry_row();
            adw::preferences_row_set_title(widget, opt.name.c_str());
            type = "password";
        } else if (opt.exclusive && !opt.examples.empty()) {
            widget = adw::combo_row();
            adw::preferences_row_set_title(widget, opt.name.c_str());
            auto* model = gtk_string_list_new(nullptr);
            for (auto& ex : opt.examples) {
                auto label = ex.help.empty() ? ex.value : ex.value + " - " + ex.help;
                gtk_string_list_append(model, label.c_str());
            }
            adw::combo_row_set_string_list_model(widget, model);
            type = "combo";
        } else {
            widget = adw::entry_row();
            adw::preferences_row_set_title(widget, opt.name.c_str());
            if (!opt.default_value.empty())
                adw::entry_row_set_text(widget, opt.default_value.c_str());
            type = "string";
        }

        add_option_description(widget, opt.help);

        // Pre-fill if editing
        if (m_editing && m_editing->params.contains(opt.name)) {
            auto val = m_editing->params[opt.name].get<std::string>();
            if (type == "bool") {
                adw::switch_row_set_active(widget, val == "true");
            } else if (type == "string" || type == "password") {
                adw::entry_row_set_text(widget, val.c_str());
            }
        }

        // Place in appropriate container
        if (opt.advanced) {
            adw::expander_row_add_row(m_advanced_expander, widget);
            type = "advanced_" + type;
        } else {
            adw::preferences_group_add(m_form_group, widget);
        }

        m_fields.push_back({opt.name, widget, type});
    }
}

void BackendEditView::on_authorize() {
    if (m_selected_provider < 0 ||
        m_selected_provider >= static_cast<int>(m_providers.size())) return;

    auto& provider = m_providers[m_selected_provider];

    // Get client_id and client_secret from form fields if the user filled them
    std::string client_id, client_secret;
    for (auto& f : m_fields) {
        if (f.option_name == "client_id") {
            auto base = f.type;
            if (base.starts_with("advanced_")) base = base.substr(9);
            if (base == "string") client_id = adw::entry_row_get_text(f.widget);
        } else if (f.option_name == "client_secret") {
            auto base = f.type;
            if (base.starts_with("advanced_")) base = base.substr(9);
            if (base == "string" || base == "password")
                client_secret = adw::entry_row_get_text(f.widget);
        }
    }

    // Update UI to show authorizing state
    m_authorize_btn.set_sensitive(false);
    m_authorize_btn.set_label(_("Waiting..."));
    m_oauth_spinner.set_visible(true);
    m_oauth_spinner.set_spinning(true);
    m_oauth_status.set_visible(true);
    m_oauth_status.set_text(_("Browser opened — complete sign-in to continue..."));

    std::string backend = provider.prefix.empty() ? provider.name : provider.prefix;

    m_manager.cli().authorize(backend, client_id, client_secret,
        [this, weak_alive = std::weak_ptr<bool>(m_alive)](auto result) {
            if (weak_alive.expired()) return;
            m_oauth_spinner.set_spinning(false);
            m_oauth_spinner.set_visible(false);
            m_authorize_btn.set_sensitive(true);

            if (result.has_value()) {
                m_oauth_token = std::move(result.value());
                m_authorize_btn.set_label(_("Authorized"));
                m_authorize_btn.remove_css_class("suggested-action");
                m_authorize_btn.add_css_class("success");
                m_oauth_status.set_text(_("Authorization successful."));
            } else {
                m_authorize_btn.set_label(_("Retry"));
                m_oauth_status.set_text(std::string(_("Authorization failed: ")) + result.error());
            }
        });
}

void BackendEditView::on_save() {
    std::string name = adw::entry_row_get_text(m_name_row);
    if (name.empty()) return;

    auto params = collect_params();
    auto idx = adw::combo_row_get_selected(m_provider_combo);
    if (idx == GTK_INVALID_LIST_POSITION || idx >= m_providers.size()) return;

    // Include OAuth token if we have one
    if (!m_oauth_token.empty())
        params.emplace_back("token", m_oauth_token);

    std::string provider_type = m_providers[idx].prefix.empty()
        ? m_providers[idx].name : m_providers[idx].prefix;

    m_save_btn->set_sensitive(false);
    m_save_status.set_visible(false);

    auto callback = [this, weak_alive = std::weak_ptr<bool>(m_alive)](auto result) {
        if (weak_alive.expired()) return;
        m_save_btn->set_sensitive(true);
        if (result.has_value()) {
            if (m_on_done) m_on_done();
        } else {
            m_save_status.set_text(std::string(_("Could not save remote: ")) + result.error());
            m_save_status.set_visible(true);
        }
    };

    if (m_editing) {
        m_manager.cli().config_update(name, params, std::move(callback));
    } else {
        m_manager.cli().config_create(name, provider_type, params, std::move(callback));
    }
}

std::vector<std::pair<std::string, std::string>> BackendEditView::collect_params() {
    std::vector<std::pair<std::string, std::string>> params;
    for (auto& f : m_fields) {
        std::string base_type = f.type;
        if (base_type.starts_with("advanced_"))
            base_type = base_type.substr(9);

        std::string val;
        if (base_type == "bool") {
            val = adw::switch_row_get_active(f.widget) ? "true" : "false";
        } else if (base_type == "string" || base_type == "password") {
            val = adw::entry_row_get_text(f.widget);
        } else if (base_type == "combo") {
            auto sel = adw::combo_row_get_selected(f.widget);
            for (auto& provider : m_providers) {
                for (auto& opt : provider.options) {
                    if (opt.name == f.option_name && sel < opt.examples.size()) {
                        val = opt.examples[sel].value;
                        break;
                    }
                }
                if (!val.empty()) break;
            }
        }

        if (!val.empty())
            params.emplace_back(f.option_name, val);
    }
    return params;
}

} // namespace mtsync

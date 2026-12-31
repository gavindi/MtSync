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

#include <adwaita.h>
#include <gtkmm.h>
#include <gtkmm/sorter.h>

// Thin C++ helpers over the libadwaita C API.
// Since libadwaitamm doesn't exist, we call the C API directly and use
// Glib::wrap() to embed the resulting GtkWidget* into the gtkmm widget tree.

namespace adw {

inline void init() {
    adw_init();
}

// --- Header Bar ---

inline Gtk::Widget* header_bar() {
    auto* w = adw_header_bar_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void header_bar_set_title_widget(Gtk::Widget* header, Gtk::Widget* title) {
    adw_header_bar_set_title_widget(
        ADW_HEADER_BAR(header->gobj()),
        title->gobj());
}

inline void header_bar_pack_start(Gtk::Widget* header, Gtk::Widget* child) {
    adw_header_bar_pack_start(
        ADW_HEADER_BAR(header->gobj()),
        child->gobj());
}

// --- View Stack ---

inline AdwViewStack* view_stack_new() {
    return ADW_VIEW_STACK(adw_view_stack_new());
}

inline Gtk::Widget* view_stack_widget(AdwViewStack* stack) {
    return Glib::wrap(GTK_WIDGET(stack));
}

inline AdwViewStackPage* view_stack_add_titled(
    AdwViewStack* stack, Gtk::Widget* child,
    const char* name, const char* title) {
    return adw_view_stack_add_titled(stack, child->gobj(), name, title);
}

// --- View Switcher ---

inline Gtk::Widget* view_switcher(AdwViewStack* stack) {
    auto* sw = adw_view_switcher_new();
    adw_view_switcher_set_stack(ADW_VIEW_SWITCHER(sw), stack);
    adw_view_switcher_set_policy(ADW_VIEW_SWITCHER(sw), ADW_VIEW_SWITCHER_POLICY_WIDE);
    return Glib::wrap(GTK_WIDGET(sw));
}

// --- Toolbar View ---

inline Gtk::Widget* toolbar_view() {
    auto* w = adw_toolbar_view_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void toolbar_view_add_top_bar(Gtk::Widget* toolbar, Gtk::Widget* bar) {
    adw_toolbar_view_add_top_bar(
        ADW_TOOLBAR_VIEW(toolbar->gobj()),
        bar->gobj());
}

inline void toolbar_view_set_content(Gtk::Widget* toolbar, Gtk::Widget* content) {
    adw_toolbar_view_set_content(
        ADW_TOOLBAR_VIEW(toolbar->gobj()),
        content->gobj());
}

// A toolbar view with `header` blended into `content`.
inline Gtk::Widget* toolbar_view_with(Gtk::Widget* header, Gtk::Widget* content) {
    auto* toolbar = toolbar_view();
    toolbar_view_add_top_bar(toolbar, header);
    toolbar_view_set_content(toolbar, content);
    return toolbar;
}

// An invisible titlebar widget stops GTK drawing its default title bar (the
// same thing AdwApplicationWindow does internally), so that a header bar in the
// window's content can take its place. Call before the window is shown.
inline void window_hide_titlebar(Gtk::Window& window) {
    auto* no_titlebar = Gtk::make_managed<Gtk::Box>();
    no_titlebar->set_visible(false);
    window.set_titlebar(*no_titlebar);
}

// Makes `header` the window's only title bar, blended into `content`. The
// header bar carries the window buttons. Call before the window is shown.
// Returns the toolbar view.
inline Gtk::Widget* window_set_content(
    Gtk::Window& window, Gtk::Widget* header, Gtk::Widget* content) {
    window_hide_titlebar(window);
    auto* toolbar = toolbar_view_with(header, content);
    window.set_child(*toolbar);
    return toolbar;
}

// --- Toast Overlay ---

inline Gtk::Widget* toast_overlay() {
    auto* w = adw_toast_overlay_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void toast_overlay_set_child(Gtk::Widget* overlay, Gtk::Widget* child) {
    adw_toast_overlay_set_child(
        ADW_TOAST_OVERLAY(overlay->gobj()),
        child->gobj());
}

inline void toast_overlay_add_toast(Gtk::Widget* overlay, const char* title) {
    auto* toast = adw_toast_new(title);
    adw_toast_overlay_add_toast(
        ADW_TOAST_OVERLAY(overlay->gobj()),
        toast);
}

// --- Preferences Group ---

inline Gtk::Widget* preferences_group() {
    auto* w = adw_preferences_group_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void preferences_group_set_title(Gtk::Widget* group, const char* title) {
    // Group titles are always parsed as markup, so a plain "&" must be escaped.
    char* escaped = g_markup_escape_text(title, -1);
    adw_preferences_group_set_title(
        ADW_PREFERENCES_GROUP(group->gobj()), escaped);
    g_free(escaped);
}

inline void preferences_group_add(Gtk::Widget* group, Gtk::Widget* child) {
    adw_preferences_group_add(
        ADW_PREFERENCES_GROUP(group->gobj()),
        child->gobj());
}

inline void preferences_group_set_header_suffix(Gtk::Widget* group, Gtk::Widget* suffix) {
    adw_preferences_group_set_header_suffix(
        ADW_PREFERENCES_GROUP(group->gobj()),
        suffix->gobj());
}

// --- Preferences Row (base class for all row types) ---

inline Gtk::Widget* preferences_row_new() {
    auto* w = adw_preferences_row_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void preferences_row_set_title(Gtk::Widget* row, const char* title) {
    // Titles and subtitles are plain text (paths, remote names), not markup.
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row->gobj()), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row->gobj()), title);
}

// --- Action Row ---

inline Gtk::Widget* action_row() {
    auto* w = adw_action_row_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void action_row_set_subtitle(Gtk::Widget* row, const char* subtitle) {
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row->gobj()), FALSE);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row->gobj()), subtitle);
}

inline void action_row_add_prefix(Gtk::Widget* row, Gtk::Widget* prefix) {
    adw_action_row_add_prefix(ADW_ACTION_ROW(row->gobj()), prefix->gobj());
}

inline void action_row_add_suffix(Gtk::Widget* row, Gtk::Widget* suffix) {
    adw_action_row_add_suffix(ADW_ACTION_ROW(row->gobj()), suffix->gobj());
}

inline void action_row_set_activatable_widget(Gtk::Widget* row, Gtk::Widget* widget) {
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row->gobj()), widget->gobj());
}

// --- Navigation View ---

inline Gtk::Widget* navigation_view() {
    auto* w = adw_navigation_view_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void navigation_view_push_page(Gtk::Widget* nav, AdwNavigationPage* page) {
    adw_navigation_view_push(
        ADW_NAVIGATION_VIEW(nav->gobj()), page);
}

inline void navigation_view_pop(Gtk::Widget* nav) {
    adw_navigation_view_pop(ADW_NAVIGATION_VIEW(nav->gobj()));
}

inline AdwNavigationPage* navigation_page_new(Gtk::Widget* child, const char* title) {
    return ADW_NAVIGATION_PAGE(
        adw_navigation_page_new(child->gobj(), title));
}

// The navigation view around `widget`, if `widget` is on its visible page.
// Null while that page slides out: it still receives clicks then, so check this
// before acting on one.
inline AdwNavigationView* navigation_view_showing(Gtk::Widget* widget) {
    auto* nav = gtk_widget_get_ancestor(widget->gobj(), ADW_TYPE_NAVIGATION_VIEW);
    if (!nav) return nullptr;
    auto* page = adw_navigation_view_get_visible_page(ADW_NAVIGATION_VIEW(nav));
    return page && gtk_widget_is_ancestor(widget->gobj(), GTK_WIDGET(page))
        ? ADW_NAVIGATION_VIEW(nav) : nullptr;
}

// --- Entry Row ---

inline Gtk::Widget* entry_row() {
    auto* w = adw_entry_row_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline const char* entry_row_get_text(Gtk::Widget* row) {
    return gtk_editable_get_text(GTK_EDITABLE(row->gobj()));
}

inline void entry_row_set_text(Gtk::Widget* row, const char* text) {
    gtk_editable_set_text(GTK_EDITABLE(row->gobj()), text);
}

// --- Password Entry Row ---

inline Gtk::Widget* password_entry_row() {
    auto* w = adw_password_entry_row_new();
    return Glib::wrap(GTK_WIDGET(w));
}

// --- Switch Row ---

inline Gtk::Widget* switch_row() {
    auto* w = adw_switch_row_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline bool switch_row_get_active(Gtk::Widget* row) {
    return adw_switch_row_get_active(ADW_SWITCH_ROW(row->gobj()));
}

inline void switch_row_set_active(Gtk::Widget* row, bool active) {
    adw_switch_row_set_active(ADW_SWITCH_ROW(row->gobj()), active);
}

// --- Combo Row ---

inline Gtk::Widget* combo_row() {
    auto* w = adw_combo_row_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void combo_row_set_model(Gtk::Widget* row, GListModel* model) {
    adw_combo_row_set_model(ADW_COMBO_ROW(row->gobj()), model);
}

inline void combo_row_set_string_list_model(Gtk::Widget* row, GtkStringList* model) {
    adw_combo_row_set_model(ADW_COMBO_ROW(row->gobj()), G_LIST_MODEL(model));
    auto* expr = gtk_property_expression_new(GTK_TYPE_STRING_OBJECT, nullptr, "string");
    adw_combo_row_set_expression(ADW_COMBO_ROW(row->gobj()), expr);
}

inline guint combo_row_get_selected(Gtk::Widget* row) {
    return adw_combo_row_get_selected(ADW_COMBO_ROW(row->gobj()));
}

// --- Expander Row ---

inline Gtk::Widget* expander_row() {
    auto* w = adw_expander_row_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void expander_row_add_row(Gtk::Widget* expander, Gtk::Widget* child) {
    adw_expander_row_add_row(ADW_EXPANDER_ROW(expander->gobj()), child->gobj());
}

inline void expander_row_remove(Gtk::Widget* expander, Gtk::Widget* child) {
    adw_expander_row_remove(ADW_EXPANDER_ROW(expander->gobj()), child->gobj());
}

// --- Custom Sorter (GtkCustomSorter has no gtkmm binding) ---
// Comparator receives GObject* items directly from the list model.

template <typename Func>
inline Glib::RefPtr<Gtk::Sorter> make_sorter(Func&& f) {
    using Fn = std::function<int(GObject*, GObject*)>;
    auto* fn = new Fn(std::forward<Func>(f));
    GtkCustomSorter* sorter = gtk_custom_sorter_new(
        [](gconstpointer a, gconstpointer b, gpointer data) -> gint {
            return (*static_cast<Fn*>(data))(G_OBJECT(a), G_OBJECT(b));
        },
        fn,
        [](gpointer data) { delete static_cast<Fn*>(data); });
    // take_copy=false: take ownership of the ref returned by gtk_custom_sorter_new
    return Glib::wrap(GTK_SORTER(sorter), false);
}

// --- Header Bar title button visibility ---

inline void header_bar_set_show_start_title_buttons(Gtk::Widget* header, bool show) {
    adw_header_bar_set_show_start_title_buttons(
        ADW_HEADER_BAR(header->gobj()), show ? TRUE : FALSE);
}

inline void header_bar_set_show_end_title_buttons(Gtk::Widget* header, bool show) {
    adw_header_bar_set_show_end_title_buttons(
        ADW_HEADER_BAR(header->gobj()), show ? TRUE : FALSE);
}

// --- Spinner ---
// AdwSpinner requires libadwaita >= 1.6; fall back to GtkSpinner on older distros.

inline Gtk::Widget* spinner() {
#if ADW_CHECK_VERSION(1, 6, 0)
    return Glib::wrap(GTK_WIDGET(adw_spinner_new()));
#else
    auto* s = gtk_spinner_new();
    gtk_spinner_start(GTK_SPINNER(s));
    return Glib::wrap(s);
#endif
}

// --- Status Page (for empty states) ---

inline Gtk::Widget* status_page() {
    auto* w = adw_status_page_new();
    return Glib::wrap(GTK_WIDGET(w));
}

inline void status_page_set_icon_name(Gtk::Widget* page, const char* icon) {
    adw_status_page_set_icon_name(ADW_STATUS_PAGE(page->gobj()), icon);
}

inline void status_page_set_title(Gtk::Widget* page, const char* title) {
    adw_status_page_set_title(ADW_STATUS_PAGE(page->gobj()), title);
}

inline void status_page_set_description(Gtk::Widget* page, const char* desc) {
    adw_status_page_set_description(ADW_STATUS_PAGE(page->gobj()), desc);
}

inline void status_page_set_child(Gtk::Widget* page, Gtk::Widget* child) {
    adw_status_page_set_child(ADW_STATUS_PAGE(page->gobj()), child->gobj());
}

// --- Carousel ---

inline AdwCarousel* carousel_new() {
    return ADW_CAROUSEL(adw_carousel_new());
}

inline Gtk::Widget* carousel_widget(AdwCarousel* carousel) {
    return Glib::wrap(GTK_WIDGET(carousel));
}

inline void carousel_append(AdwCarousel* carousel, Gtk::Widget* child) {
    adw_carousel_append(carousel, child->gobj());
}

inline void carousel_scroll_to(AdwCarousel* carousel, Gtk::Widget* child, bool animate) {
    adw_carousel_scroll_to(carousel, child->gobj(), animate ? TRUE : FALSE);
}

inline guint carousel_get_n_pages(AdwCarousel* carousel) {
    return adw_carousel_get_n_pages(carousel);
}

inline Gtk::Widget* carousel_indicator_dots(AdwCarousel* carousel) {
    auto* w = adw_carousel_indicator_dots_new();
    adw_carousel_indicator_dots_set_carousel(ADW_CAROUSEL_INDICATOR_DOTS(w), carousel);
    return Glib::wrap(GTK_WIDGET(w));
}

} // namespace adw

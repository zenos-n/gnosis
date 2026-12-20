#include "browser.hpp"
#include "policy.hpp"

Browser::Browser(std::string address) : url(std::move(address)) {
  name = Policy::title(url);
  overlay_ = gtk_overlay_new();
  g_object_ref_sink(overlay_);
  gtk_widget_set_hexpand(overlay_, true);
  gtk_widget_set_vexpand(overlay_, true);
  g_object_set_data(G_OBJECT(overlay_), "browser", this);
  area_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_focusable(area_, true); gtk_widget_set_hexpand(area_, true); gtk_widget_set_vexpand(area_, true);
  gtk_overlay_set_child(GTK_OVERLAY(overlay_), area_);
  error_page_ = adw_status_page_new();
  auto* retry = gtk_button_new_with_label("Try Again");
  gtk_widget_add_css_class(retry, "pill");
  gtk_widget_set_halign(retry, GTK_ALIGN_CENTER);
  adw_status_page_set_child(ADW_STATUS_PAGE(error_page_), retry);
  g_signal_connect_swapped(retry, "clicked", G_CALLBACK(+[](Browser* self) { self->reload(); }), this);
  gtk_overlay_add_overlay(GTK_OVERLAY(overlay_), error_page_); gtk_widget_set_visible(error_page_, false);
  g_signal_connect(area_, "map", G_CALLBACK(+[](GtkWidget*, Browser* self) { if (!self->defer_start) self->start(); self->set_visible(true); }), this);
  g_signal_connect(area_, "unmap", G_CALLBACK(+[](GtkWidget*, Browser* self) { self->set_visible(false); }), this);
}
Browser::~Browser() {
  if (brave_) { brave_->close(); brave_.reset(); }
  g_signal_handlers_disconnect_by_data(area_, this);
  g_signal_handlers_disconnect_by_data(adw_status_page_get_child(ADW_STATUS_PAGE(error_page_)), this);
  g_clear_object(&thumbnail_);
  g_object_set_data(G_OBJECT(overlay_), "browser", nullptr);
  g_object_unref(overlay_);
}
void Browser::changed() {
  if (on_changed)
    on_changed();
}
void Browser::ensure_brave_page() {
  if (brave_) return;
  brave_ = GnosisBrave::Page::create(area_, private_mode);
  brave_->set_extension_popup(is_extension_popup, extension_owner_tab_id);
  brave_->popup_size_changed = [this](int width, int height) {
    if (!closing && on_popup_size) on_popup_size(width, height);
  };
  brave_->changed = [this] { url = brave_->uri; name = brave_->title; loading = brave_->loading; progress = brave_->progress; changed(); };
  brave_->favicon_changed = [this](const std::string& page, const std::string& icon, GdkTexture* image) {
    if (!closing && on_favicon) on_favicon(page, icon, image);
  };
  brave_->navigation_started = [this](const std::string& value) { main_navigation_uri_ = value; if (on_load_start) on_load_start(value); };
  brave_->load_finished = [this](int status) {
    if (on_load_end) on_load_end(status);
    auto owner = shared_from_this();
    brave_->snapshot([owner](GdkTexture* image, const std::string&) { if (!owner->closing && image) g_set_object(&owner->thumbnail_, GDK_PAINTABLE(image)); });
  };
  brave_->closed = [this] { if (on_closed) on_closed(); };
  brave_->tls_changed = [this] { if (on_security_changed) on_security_changed(); };
  brave_->fullscreen_changed = [this](bool value) { if (on_fullscreen_changed) on_fullscreen_changed(value); };
  brave_->open_uri = [this](const std::string& uri) {
    if (closing) return false;
    if (on_open_uri && on_open_uri(uri)) return true;
    auto child = on_create_popup(uri);
    if (!child || child->closing) return false;
    child->defer_start = false;
    child->navigate(uri);
    if (child->on_ready) child->on_ready();
    return true;
  };
  brave_->failed = [this](const std::string& error) {
    loaded = false; loading = false; progress = 0;
    show_error("Browser Process Stopped", error); changed();
  };
  changed();
  brave_->create_popup = [this](const std::string& uri) -> std::shared_ptr<GnosisBrave::Page> {
    if (closing || !on_create_popup) return {};
    auto child = on_create_popup(uri);
    if (!child || child->closing) return {};
    child->ensure_brave_page();
    child->defer_start = false; child->loaded = true;
    return child->brave_;
  };
  brave_->popup_ready = [this] { if (!closing && on_ready) on_ready(); };
}
void Browser::start() {
  // Mapping an existing tab must not navigate it again.
  if (closing) return;
  if (loaded) {
    if (brave_) brave_->start(); // An unparented view could not start until mapped.
    return;
  }
  ensure_brave_page();
  brave_->navigate(url); loaded = true;
}
void Browser::close() {
  closing = true;
  if (brave_) brave_->close();
  if (on_closed) on_closed();
}
void Browser::shutdown() {
  closing = true;
  if (brave_) brave_->close();
}
void Browser::navigate(const std::string& address) {
  url = address; main_navigation_uri_ = address; if (brave_) brave_->navigate(address); else start();
}
void Browser::reload() {
  gtk_widget_set_visible(error_page_, false);
  if (brave_ && !brave_->is_closed()) brave_->reload();
  else { brave_.reset(); loaded = false; start(); }
}
void Browser::back() {
  if (brave_) { brave_->back(); return; }
}
void Browser::forward() {
  if (brave_) { brave_->forward(); return; }
}
void Browser::set_visible(bool visible) {
  if (brave_) { brave_->set_visible(visible); return; }
}
GdkTexture* Browser::snapshot_texture() {
  return thumbnail_ && GDK_IS_TEXTURE(thumbnail_) ? GDK_TEXTURE(g_object_ref(thumbnail_)) : nullptr;
}
void Browser::show_error(const std::string& title, const std::string& description) {
  adw_status_page_set_title(ADW_STATUS_PAGE(error_page_), title.c_str());
  adw_status_page_set_description(ADW_STATUS_PAGE(error_page_), description.c_str());
  gtk_widget_set_visible(error_page_, true);
}

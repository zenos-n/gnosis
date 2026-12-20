#pragma once
#include "brave/browser.hpp"
#include <adwaita.h>
#include <functional>
#include <memory>
#include <string>

class Browser final : public std::enable_shared_from_this<Browser> {
public:
  explicit Browser(std::string address);
  ~Browser();
  std::function<void(const std::string&, const std::string&, const std::string&)> on_page_message;
  bool private_mode = false;
  GtkWidget* widget() const { return overlay_; }
  GtkWidget* surface() const { return area_; }
  std::string url;
  std::string name;
  GdkTexture* snapshot_texture();
  bool loading = false;
  double progress = 0;
  bool closing = false;
  bool loaded = false;
  bool defer_start = false;
  bool is_extension_popup = false;
  int extension_owner_tab_id = -1;
  void start();
  void navigate(const std::string& address);
  void reload();
  void back();
  void forward();
  void close();
  void shutdown();
  void set_visible(bool visible);
  bool can_back() const { return brave_ && brave_->can_back; }
  bool can_forward() const { return brave_ && brave_->can_forward; }
  std::shared_ptr<GnosisBrave::Page> brave_page() const { return brave_; }
  void focus_native() { if (brave_) brave_->focus(); else gtk_widget_grab_focus(area_); }
  const std::string& requested_uri() const { return main_navigation_uri_.empty() ? url : main_navigation_uri_; }

  std::function<void(int)> on_load_end;
  std::function<void(const std::string&)> on_load_start;
  std::function<void()> on_changed, on_closed, on_ready, on_security_changed;
  std::function<void(int, int)> on_popup_size;
  std::function<void(bool)> on_fullscreen_changed;
  std::function<void(const std::string&, const std::string&, GdkTexture*)> on_favicon;
  std::function<std::shared_ptr<Browser>(const std::string&)> on_create_popup;
  std::function<bool(const std::string&)> on_open_uri;
private:
  std::shared_ptr<GnosisBrave::Page> brave_;
  std::string main_navigation_uri_;
  GtkWidget *overlay_, *area_, *error_page_;
  GdkPaintable* thumbnail_ = nullptr;
  void changed();
  void ensure_brave_page();
  void show_error(const std::string&, const std::string&);
};

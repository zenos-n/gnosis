// SPDX-License-Identifier: GPL-3.0-or-later
#include "browser.hpp"
#include <adwaita.h>
#include <dlfcn.h>
#include <unistd.h>
#include <cstring>

static GtkWindow* window;
static AdwTabView* tabs;
static AdwTabPage* closing_tab;
static GObject* retained_embed;
static std::shared_ptr<GnosisBrave::Page> closing_page, survivor;
static int stage;
static bool busy;
static gint64 started, requested;

static void fail(const char* reason) {
  g_printerr("TAB_DESTROY_FAIL stage=%d %s\n", stage, reason);
  _exit(77);
}
static GtkWidget* find(GtkWidget* widget, const char* type) {
  if (!strcmp(G_OBJECT_TYPE_NAME(widget), type)) return widget;
  for (auto* child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child))
    if (auto* result = find(child, type)) return result;
  return nullptr;
}
static std::shared_ptr<GnosisBrave::Page> active() {
  auto embed = reinterpret_cast<void*(*)(void*)>(dlsym(RTLD_DEFAULT, "ephy_window_get_active_embed"));
  auto view = reinterpret_cast<void*(*)(void*)>(dlsym(RTLD_DEFAULT, "ephy_embed_get_web_view"));
  auto backend = reinterpret_cast<std::shared_ptr<GnosisBrave::Page>(*)(void*)>(dlsym(RTLD_DEFAULT, "_Z27ephy_engine_view_brave_pageP15_EphyEngineView"));
  return backend(view(embed(window)));
}
static gboolean tick(gpointer) {
  if (g_get_monotonic_time() - started > 20 * G_USEC_PER_SEC) fail("timeout");
  if (busy) return G_SOURCE_CONTINUE;
  if (stage == 0) {
    if (closing_page->session.empty() || closing_page->loading || closing_page->uri.find("fixture") == std::string::npos)
      return G_SOURCE_CONTINUE;
    closing_tab = adw_tab_view_get_selected_page(tabs);
    // Model a pending snapshot/task that outlives removal from the GTK tab bar.
    retained_embed = G_OBJECT(g_object_ref(adw_tab_page_get_child(closing_tab)));
    gtk_widget_activate_action(GTK_WIDGET(window), "win.new-tab", nullptr);
    survivor = active();
    survivor->navigate(closing_page->uri + "?survivor");
    stage = 1;
  } else if (stage == 1) {
    if (survivor->session.empty() || survivor->loading || survivor->uri.find("survivor") == std::string::npos)
      return G_SOURCE_CONTINUE;
    requested = g_get_monotonic_time();
    stage = 2;
    adw_tab_view_close_page(tabs, closing_tab);
  } else if (stage == 2) {
    if (adw_tab_view_get_n_pages(tabs) != 1) return G_SOURCE_CONTINUE;
    busy = true;
    survivor->command("Target.getTargets", "{}", [](JsonObject* result, const std::string& error) {
      busy = false;
      if (!result || !error.empty()) fail("target inspection failed");
      auto* targets = json_object_get_array_member(result, "targetInfos");
      bool present = false, survivor_present = false;
      for (guint i = 0; i < json_array_get_length(targets); ++i) {
        auto* info = json_array_get_object_element(targets, i);
        const char* target = json_object_get_string_member(info, "targetId");
        present |= closing_page->target == target;
        survivor_present |= survivor->target == target;
      }
      if (present) {
        if (g_get_monotonic_time() - requested > 400000)
          fail("GTK tab removed but Brave target still alive while widget retained");
        return;
      }
      if (!survivor_present || survivor->is_closed()) fail("unrelated tab was destroyed");
      if (!closing_page->is_closed()) fail("closed target still has an active page wrapper");
      g_print("TAB_DESTROY_PASS actual Brave target gone in %.1fms while GTK embed retained; survivor preserved\n",
              (g_get_monotonic_time() - requested) / 1000.0);
      g_clear_object(&retained_embed);
      closing_page.reset(); survivor.reset();
      stage = 3;
      g_action_group_activate_action(G_ACTION_GROUP(g_application_get_default()), "quit", nullptr);
    });
  }
  return stage == 3 ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
}
static gboolean start(gpointer) {
  window = gtk_application_get_active_window(GTK_APPLICATION(g_application_get_default()));
  if (!window) return G_SOURCE_CONTINUE;
  tabs = ADW_TAB_VIEW(find(GTK_WIDGET(window), "AdwTabView"));
  if (!tabs) return G_SOURCE_CONTINUE;
  auto settings = reinterpret_cast<GSettings*(*)(const char*)>(dlsym(RTLD_DEFAULT, "ephy_settings_get"));
  g_settings_set_boolean(settings("com.neg-zero.Gnosis"), "ask-for-default", false);
  closing_page = active();
  started = g_get_monotonic_time();
  g_timeout_add(20, tick, nullptr);
  return G_SOURCE_REMOVE;
}
__attribute__((constructor)) static void setup() {
  char exe[2048]; auto size = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (size < 0) return;
  exe[size] = 0;
  if (strstr(exe, "/.gnosis-wrapped")) g_timeout_add_seconds(2, start, nullptr);
}

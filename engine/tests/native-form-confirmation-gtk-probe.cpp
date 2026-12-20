// SPDX-License-Identifier: GPL-3.0-or-later
#include "browser.hpp"
#include <adwaita.h>
#include <algorithm>
#include <dlfcn.h>
#include <unistd.h>
#include <cstring>

static GtkWindow* window;
static AdwTabView* tabs;
static std::shared_ptr<GnosisBrave::Page> page;
static AdwDialog* answered;
static bool busy, loading_feedback;
static int stage;
static gint64 started, action_time, last_tick, heartbeat_max;
static const char* base;
static char* token;

static void fail(const char* reason) {
  g_printerr("FORM_CONFIRMATION_FAIL stage=%d %s\n", stage, reason);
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
static void evaluate(const std::string& script, std::function<void(JsonObject*)> next) {
  busy = true;
  page->command("Runtime.evaluate", "{\"expression\":" + GnosisBrave::quote(script) + ",\"returnByValue\":true}",
    [next](JsonObject* result, const std::string& error) {
      busy = false;
      if (!result || !error.empty() || json_object_has_member(result, "exceptionDetails")) fail("fixture script");
      next(json_object_get_object_member(result, "result"));
    });
}
static void when(const std::string& condition, std::function<void()> next) {
  evaluate(condition, [next](JsonObject* result) {
    if (json_object_get_boolean_member_with_default(result, "value", false)) next();
  });
}
static void reload() {
  action_time = g_get_monotonic_time();
  loading_feedback = false;
  if (!gtk_widget_activate_action(GTK_WIDGET(window), "toolbar.reload", nullptr)) fail("reload action");
}
static void navigate(const char* path) {
  auto embed = reinterpret_cast<void*(*)(void*)>(dlsym(RTLD_DEFAULT, "ephy_window_get_active_embed"));
  auto open = reinterpret_cast<void*(*)(void*, const char*, void*, int)>(dlsym(RTLD_DEFAULT, "ephy_link_open"));
  action_time = g_get_monotonic_time();
  loading_feedback = false;
  open(window, (std::string(base) + path).c_str(), embed(window), 0);
}
static void arm(std::function<void()> next) {
  page->command("Input.dispatchMouseEvent", "{\"type\":\"mousePressed\",\"button\":\"left\",\"buttons\":1,\"x\":25,\"y\":25,\"clickCount\":1}");
  page->command("Input.dispatchMouseEvent", "{\"type\":\"mouseReleased\",\"button\":\"left\",\"buttons\":0,\"x\":25,\"y\":25,\"clickCount\":1}");
  evaluate("window.closeChecks=0;window.onbeforeunload=e=>{window.closeChecks++;e.preventDefault();e.returnValue='';};navigator.userActivation.hasBeenActive",
    [next](JsonObject* result) {
      if (!json_object_get_boolean_member(result, "value")) fail("mouse input did not activate the document");
      next();
    });
}
static void respond(AdwDialog* dialog, const char* text) {
  g_set_weak_pointer(&answered, dialog);
  std::function<GtkWidget*(GtkWidget*)> button = [&](GtkWidget* widget) -> GtkWidget* {
    if (GTK_IS_BUTTON(widget)) {
      const char* label = gtk_button_get_label(GTK_BUTTON(widget));
      std::string clean;
      if (label) for (; *label; ++label) if (*label != '_') clean += *label;
      if (clean == text) return widget;
    }
    for (auto* child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child))
      if (auto* result = button(child)) return result;
    return nullptr;
  };
  auto* target = button(GTK_WIDGET(dialog));
  if (!target) fail("dialog response button");
  g_signal_emit_by_name(target, "clicked");
}
static void feedback(const char* label) {
  double elapsed = (g_get_monotonic_time() - action_time) / 1000.0;
  g_printerr("FORM_CONFIRMATION_FEEDBACK %s %.1fms\n", label, elapsed);
  if (elapsed >= 400) fail("feedback exceeds 400ms");
}
static void new_tab() {
  gtk_widget_activate_action(GTK_WIDGET(window), "win.new-tab", nullptr);
  page = active();
  page->navigate(std::string(base) + "/fixture");
}
static gboolean tick(gpointer) {
  if (!page) return G_SOURCE_REMOVE; // Application shutdown released the last window.
  gint64 now = g_get_monotonic_time();
  heartbeat_max = std::max(heartbeat_max, now - last_tick);
  last_tick = now;
  if (now - started > 45 * G_USEC_PER_SEC) fail("timeout");
  if ((stage == 1 || stage == 2 || stage == 5) && !loading_feedback &&
      adw_tab_page_get_loading(adw_tab_view_get_selected_page(tabs))) {
    feedback("visible loading indicator");
    loading_feedback = true;
  }
  static int previous_stage = -1;
  if (stage != previous_stage) {
    g_printerr("FORM_CONFIRMATION_STAGE %d busy=%d\n", stage, busy);
    previous_stage = stage;
  }
  auto* dialog = adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(window));
  if (dialog && dialog != answered) {
    if (!ADW_IS_ALERT_DIALOG(dialog)) fail("unexpected dialog");
    const char* heading = adw_alert_dialog_get_heading(ADW_ALERT_DIALOG(dialog));
    if (strstr(heading, "Default Browser")) { respond(dialog, "No"); return G_SOURCE_CONTINUE; }
    if (strcmp(heading, "Leave This Page?") || (stage != 3 && stage != 6 && stage != 8)) fail("spurious form confirmation");
    feedback("native leave dialog");
    respond(dialog, stage == 8 ? "Leave" : "Keep Open");
    ++stage;
    action_time = now;
    return G_SOURCE_CONTINUE;
  }
  // fixtureReady is set while the document is still parsing. Wait until
  // loading finishes so the toolbar action really reloads the document.
  if (busy || page->loading || (dialog && dialog == answered) || page->session.empty()) return G_SOURCE_CONTINUE;
  switch (stage) {
    case 0:
      when("window.fixtureReady===true", [] {
        evaluate("window.fixtureToken", [](JsonObject* result) {
          g_free(token);
          token = g_strdup(json_object_get_string_member(result, "value"));
          stage = 1; reload();
        });
      }); break;
    case 1:
      when("window.fixtureReady===true && window.fixtureToken!==" + GnosisBrave::quote(token), [] {
        if (!loading_feedback) feedback("populated form reload"); stage = 2; navigate("/next");
      }); break;
    case 2:
      when("window.fixtureReady===true && location.pathname==='/next'", [] {
        if (!loading_feedback) feedback("populated form navigation"); arm([] { stage = 3; reload(); });
      }); break;
    case 4:
      if (now - action_time < 200000) break;
      if (now - action_time > 2000000) {
        evaluate("JSON.stringify({path:location.pathname,checks:window.closeChecks})", [](JsonObject* result) {
          g_printerr("FORM_CONFIRMATION_CANCEL_STATE %s\n", json_object_get_string_member(result, "value"));
          fail("cancel did not preserve expected document state");
        });
        break;
      }
      when("location.pathname==='/next' && window.closeChecks===1", [] {
        evaluate("window.fixtureToken", [](JsonObject* result) {
          g_free(token);
          token = g_strdup(json_object_get_string_member(result, "value"));
          evaluate("window.onbeforeunload=null;true", [](JsonObject*) { stage = 5; reload(); });
        });
      }); break;
    case 5:
      when("window.fixtureReady===true && window.fixtureToken!==" + GnosisBrave::quote(token), [] {
        if (!loading_feedback) feedback("saved form reload"); arm([] { stage = 6; navigate("/protected"); });
      }); break;
    case 7:
      if (now - action_time < 200000) break;
      when("location.pathname==='/next' && window.closeChecks===1", [] { stage = 8; navigate("/protected"); }); break;
    case 9:
      when("window.fixtureReady===true && location.pathname==='/protected'", [] { stage = 10; new_tab(); }); break;
    case 10:
      when("window.fixtureReady===true && location.pathname==='/fixture'", [] {
        stage = 11; action_time = g_get_monotonic_time();
        adw_tab_view_close_page(tabs, adw_tab_view_get_selected_page(tabs));
      }); break;
    case 11:
      if (adw_tab_view_get_n_pages(tabs) == 1) {
        feedback("populated form tab close"); stage = 12; new_tab();
      } break;
    case 12:
      when("window.fixtureReady===true && location.pathname==='/fixture'", [] {
        stage = 13; action_time = g_get_monotonic_time(); gtk_window_close(window);
      }); break;
  }
  return G_SOURCE_CONTINUE;
}
static gboolean start(gpointer) {
  window = gtk_application_get_active_window(GTK_APPLICATION(g_application_get_default()));
  if (!window) return G_SOURCE_CONTINUE;
  tabs = ADW_TAB_VIEW(find(GTK_WIDGET(window), "AdwTabView"));
  if (!tabs) return G_SOURCE_CONTINUE;
  page = active();
  base = g_getenv("GNOSIS_FORM_FIXTURE_BASE");
  auto settings = reinterpret_cast<GSettings*(*)(const char*)>(dlsym(RTLD_DEFAULT, "ephy_settings_get"));
  // Existing profiles keep this retired preference; it must not revive the heuristic.
  g_settings_set_boolean(settings("com.neg-zero.Gnosis"), "warn-on-close-unsubmitted-data", true);
  g_signal_connect(g_application_get_default(), "shutdown", G_CALLBACK(+[](GApplication*, gpointer) {
    if (stage != 13) fail("unexpected shutdown");
    feedback("populated form window close");
    if (heartbeat_max >= 400000) fail("UI heartbeat exceeds 400ms");
    g_printerr("FORM_CONFIRMATION_PASS populated/hidden/autofilled forms, reload/navigation Cancel and Leave, saved state, tab/window close; heartbeat %.1fms\n", heartbeat_max / 1000.0);
    page.reset();
    g_clear_pointer(&token, g_free);
  }), nullptr);
  started = last_tick = g_get_monotonic_time();
  g_timeout_add(20, tick, nullptr);
  return G_SOURCE_REMOVE;
}
__attribute__((constructor)) static void setup() {
  char exe[2048]; auto size = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (size < 0) return;
  exe[size] = 0;
  if (strstr(exe, "/.gnosis-wrapped")) g_timeout_add_seconds(2, start, nullptr);
}

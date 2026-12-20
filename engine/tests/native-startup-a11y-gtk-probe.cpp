/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <gtk/gtk.h>
#include <unistd.h>
#include <link.h>
#include <cstdlib>
#include <cstring>
static gint64 started, last, worst;
static bool painted, repainted;
static GtkWidget* find_widget(GtkWidget* widget, const char* type) {
  if (!strcmp(G_OBJECT_TYPE_NAME(widget), type)) return widget;
  for (auto* child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child))
    if (auto* found = find_widget(child, type)) return found;
  return nullptr;
}
static gboolean finish(gpointer) {
  // Check loaded objects after startup, including libraries pulled in by plugins.
  if (dl_iterate_phdr(+[](dl_phdr_info* info, size_t, void*) -> int {
    const char* name = strrchr(info->dlpi_name, '/');
    name = name ? name + 1 : info->dlpi_name;
    if (g_str_has_prefix(name, "libcef.so") || g_str_has_prefix(name, "libwebkitgtk-") ||
        g_str_has_prefix(name, "libjavascriptcoregtk-")) {
      g_printerr("Unexpected browser library: %s\n", name);
      return 1;
    }
    return 0;
  }, nullptr)) _exit(77);
  g_print("STARTUP_A11Y_PASS heartbeat_max_ms=%.1f\n", worst / 1000.0);
  if (!painted || !repainted || worst >= 400000) _exit(77);
  g_action_group_activate_action(G_ACTION_GROUP(g_application_get_default()), "quit", nullptr);
  return G_SOURCE_REMOVE;
}
static void after_paint(GdkFrameClock*, gpointer data) {
  if (repainted) return;
  auto* window = GTK_WIDGET(data);
  if (gtk_widget_get_width(window) < 400) return;
  auto* location = find_widget(window, "EphyLocationEntry");
  auto* entry = location ? find_widget(location, "GtkEntry") : nullptr;
  if (!entry || !gtk_widget_get_mapped(entry) || !gtk_widget_is_sensitive(entry)) return;
  auto* renderer = gtk_native_get_renderer(GTK_NATIVE(window));
  if (painted) {
    if (strcmp(gtk_editable_get_text(GTK_EDITABLE(entry)), "startup.example")) _exit(77);
    g_print("STARTUP_A11Y_REPAINT renderer=%s ms=%.1f\n", G_OBJECT_TYPE_NAME(renderer),
            (g_get_monotonic_time() - started) / 1000.0);
    repainted = true;
    return;
  }
  painted = true;
  const double elapsed = (g_get_monotonic_time() - started) / 1000.0;
  g_print("STARTUP_A11Y_PAINT ms=%.1f renderer=%s\n", elapsed, G_OBJECT_TYPE_NAME(renderer));
  if (elapsed >= 400) _exit(77);
  if (!gtk_editable_get_editable(GTK_EDITABLE(entry)) || !gtk_widget_grab_focus(entry)) _exit(77);
  gtk_editable_set_text(GTK_EDITABLE(entry), "startup.example");
  if (strcmp(gtk_editable_get_text(GTK_EDITABLE(entry)), "startup.example")) _exit(77);
  const double editable = (g_get_monotonic_time() - started) / 1000.0;
  g_print("STARTUP_A11Y_EDIT ms=%.1f\n", editable);
  if (editable >= 400) _exit(77);
  g_timeout_add(700, finish, nullptr);
}
static gboolean heartbeat(gpointer) {
  const auto now = g_get_monotonic_time();
  if (last) worst = MAX(worst, now - last);
  last = now;
  return G_SOURCE_CONTINUE;
}
static gboolean find_window(gpointer) {
  auto* app = g_application_get_default();
  if (!app || !GTK_IS_APPLICATION(app)) return G_SOURCE_CONTINUE;
  auto* windows = gtk_application_get_windows(GTK_APPLICATION(app));
  if (!windows) return G_SOURCE_CONTINUE;
  auto* window = GTK_WIDGET(windows->data);
  auto* clock = gtk_widget_get_frame_clock(window);
  if (!clock || !gtk_widget_get_mapped(window)) return G_SOURCE_CONTINUE;
  g_signal_connect_object(clock, "after-paint", G_CALLBACK(after_paint), window, G_CONNECT_DEFAULT);
  gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_AFTER_PAINT);
  gtk_widget_queue_draw(window);
  return G_SOURCE_REMOVE;
}
__attribute__((constructor)) static void setup() {
  char executable[4096];
  const auto size = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
  if (size < 0) return;
  executable[size] = 0;
  const auto* name = std::strrchr(executable, '/');
  if (!name || std::strcmp(name, "/.gnosis-wrapped") || !std::getenv("GNOSIS_STARTUP_A11Y_TEST")) return;
  started = g_ascii_strtoll(g_getenv("GNOSIS_STARTUP_A11Y_TEST"), nullptr, 10);
  last = started;
  g_timeout_add(10, heartbeat, nullptr);
  g_timeout_add(1, find_window, nullptr);
}

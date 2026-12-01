/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <gtk/gtk.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
static gint64 started, last, worst;
static bool painted;
static gboolean finish(gpointer) {
  g_print("STARTUP_A11Y_PASS heartbeat_max_ms=%.1f\n", worst / 1000.0);
  if (!painted || worst >= 400000) _exit(77);
  g_action_group_activate_action(G_ACTION_GROUP(g_application_get_default()), "quit", nullptr);
  return G_SOURCE_REMOVE;
}
static void after_paint(GdkFrameClock*, gpointer) {
  if (painted) return;
  painted = true;
  const double elapsed = (g_get_monotonic_time() - started) / 1000.0;
  g_print("STARTUP_A11Y_PAINT ms=%.1f\n", elapsed);
  if (elapsed >= 400) _exit(77);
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
  if (!clock || !gtk_widget_get_mapped(window) || gtk_widget_get_width(window) < 400) return G_SOURCE_CONTINUE;
  g_signal_connect(clock, "after-paint", G_CALLBACK(after_paint), nullptr);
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

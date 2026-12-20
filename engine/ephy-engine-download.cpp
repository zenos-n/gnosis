/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ephy-engine-download.h"
#include "ephy-engine-session.h"
#include <libsoup/soup.h>
#include <algorithm>
#include <fcntl.h>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
std::set<EphyEngineDownload*> live;
struct Download {
  EphyEngineSession *session = nullptr;
  GApplication *application = nullptr;
  std::function<void()> native_cancel;
  std::string uri, response_uri, mime, destination, partial;
  guint64 total = 0, received = 0;
  double progress = 0;
  gint64 started = g_get_monotonic_time();
  gint64 ended = 0;
  bool overwrite = false, cancelled = false, announced = false, terminal = false, target_started = false;
  bool native = false, native_completed = false;
  GError *error = nullptr;
  ~Download() {
    if (!partial.empty()) unlink(partial.c_str());
    g_clear_error(&error);
    g_clear_object(&session);
    if (application) { g_application_release(application); g_object_unref(application); }
  }
};
enum { PROP_NONE, PROP_DESTINATION, PROP_MIME, PROP_PROGRESS, PROP_COUNT };
GParamSpec *properties[PROP_COUNT];
enum { DECIDE_DESTINATION, CREATED_DESTINATION, FINISHED, FAILED, SIGNAL_COUNT };
guint signals[SIGNAL_COUNT];
}
struct _EphyEngineDownload { GObject parent; Download *data; };
G_DEFINE_TYPE(EphyEngineDownload, ephy_engine_download, G_TYPE_OBJECT)
static void ephy_engine_download_class_init(EphyEngineDownloadClass *klass) {
  auto *object = G_OBJECT_CLASS(klass);
  object->finalize = +[](GObject *object) {
    live.erase(EPHY_ENGINE_DOWNLOAD(object));
    delete EPHY_ENGINE_DOWNLOAD(object)->data;
    G_OBJECT_CLASS(ephy_engine_download_parent_class)->finalize(object);
  };
  object->get_property = +[](GObject *object, guint id, GValue *value, GParamSpec *spec) {
    auto *data = EPHY_ENGINE_DOWNLOAD(object)->data;
    switch (id) {
    case PROP_DESTINATION: g_value_set_string(value, data->destination.empty() ? nullptr : data->destination.c_str()); break;
    case PROP_MIME: g_value_set_string(value, data->mime.c_str()); break;
    case PROP_PROGRESS: g_value_set_double(value, data->progress); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
    }
  };
  properties[PROP_DESTINATION] = g_param_spec_string("destination", nullptr, nullptr, nullptr, G_PARAM_READABLE);
  properties[PROP_MIME] = g_param_spec_string("mime-type", nullptr, nullptr, nullptr, G_PARAM_READABLE);
  properties[PROP_PROGRESS] = g_param_spec_double("estimated-progress", nullptr, nullptr, 0, 1, 0, G_PARAM_READABLE);
  g_object_class_install_properties(object, PROP_COUNT, properties);
  signals[DECIDE_DESTINATION] = g_signal_new("decide-destination", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
    g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 1, G_TYPE_STRING);
  signals[CREATED_DESTINATION] = g_signal_new("created-destination", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
    nullptr, nullptr, nullptr, G_TYPE_NONE, 1, G_TYPE_STRING);
  signals[FINISHED] = g_signal_new("finished", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
    nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  signals[FAILED] = g_signal_new("failed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
    nullptr, nullptr, nullptr, G_TYPE_NONE, 1, G_TYPE_ERROR);
}
static void ephy_engine_download_init(EphyEngineDownload *download) { download->data = new Download; }
namespace {
EphyEngineDownload *create(EphyEngineSession *session, const std::string& uri) {
  auto *download = EPHY_ENGINE_DOWNLOAD(g_object_new(EPHY_TYPE_ENGINE_DOWNLOAD, nullptr));
  auto *data = download->data;
  live.insert(download);
  data->session = EPHY_ENGINE_SESSION(g_object_ref(session));
  data->uri = data->response_uri = uri;
  if (auto *application = g_application_get_default()) {
    data->application = G_APPLICATION(g_object_ref(application));
    g_application_hold(application);
  }
  return download;
}
void announce(EphyEngineDownload *download) {
  if (download->data->announced) return;
  download->data->announced = true;
  g_signal_emit_by_name(download->data->session, "download-started", download);
}
void set_error(Download *data, GIOErrorEnum code, const char *message) {
  if (!data->error) data->error = g_error_new_literal(G_IO_ERROR, code, message);
}
void finish(EphyEngineDownload *download, bool complete);
void start_target(EphyEngineDownload *download) {
  auto *data = download->data;
    if (data->destination.empty() || data->terminal || data->cancelled || data->target_started) return;
    data->target_started = true;
    g_autofree char *uri = g_filename_to_uri(data->destination.c_str(), nullptr, nullptr);
    g_signal_emit(download, signals[CREATED_DESTINATION], 0, uri);
    if (data->native_completed && !data->terminal) finish(download, true);
}
void finish(EphyEngineDownload *download, bool complete) {
  g_object_ref(download);
  auto *data = download->data;
  data->terminal = true;
  data->ended = g_get_monotonic_time();
  live.erase(download);
  announce(download);
  g_object_notify_by_pspec(G_OBJECT(download), properties[PROP_MIME]);
  if (complete && !data->cancelled && !data->error) {
    auto *source = g_file_new_for_path(data->partial.c_str());
    auto *destination = g_file_new_for_path(data->destination.c_str());
    g_file_move(source, destination, data->overwrite ? G_FILE_COPY_OVERWRITE : G_FILE_COPY_NONE,
                nullptr, nullptr, nullptr, &data->error);
    g_object_unref(source); g_object_unref(destination);
  } else if (!data->error) {
    set_error(data, data->cancelled ? G_IO_ERROR_CANCELLED : G_IO_ERROR_FAILED,
              data->cancelled ? "Download cancelled" : "Chromium interrupted the download");
  }
  if (!data->partial.empty()) { unlink(data->partial.c_str()); data->partial.clear(); }
  data->native_cancel = nullptr;
  if (data->error) g_signal_emit(download, signals[FAILED], 0, data->error);
  else g_signal_emit(download, signals[FINISHED], 0);
  g_clear_object(&data->session);
  if (data->application) {
    g_application_release(data->application);
    g_clear_object(&data->application);
  }
  g_object_unref(download);
}
}
EphyEngineDownload *ephy_engine_download_native_begin(EphyEngineSession *session, const std::string& uri,
    const std::string& suggested, const std::string& staging, std::function<void()> cancel) {
  auto *download = create(session, uri);
  auto *data = download->data;
  data->native = true; data->native_cancel = std::move(cancel); data->partial = staging;
  g_autofree char *name = g_path_get_basename(suggested.empty() ? "download" : suggested.c_str());
  g_autofree char *content_type = g_content_type_guess(name, nullptr, 0, nullptr);
  g_autofree char *mime = content_type ? g_content_type_get_mime_type(content_type) : nullptr;
  data->mime = mime ? mime : "application/octet-stream";
  announce(download);
  g_message("Brave download connected to GTK manager");
  g_object_notify_by_pspec(G_OBJECT(download), properties[PROP_MIME]);
  if (data->terminal) return download;
  gboolean handled = false;
  g_signal_emit(download, signals[DECIDE_DESTINATION], 0, name, &handled);
  if (!handled && data->destination.empty()) ephy_engine_download_cancel(download);
  else start_target(download);
  return download;
}
void ephy_engine_download_native_update(EphyEngineDownload *download, guint64 received, guint64 total,
                                         const std::string& state) {
  auto *data = download->data;
  if (!data->native || data->terminal) return;
  data->received = received; data->total = total;
  data->progress = total ? std::clamp(double(received) / total, 0., 1.) : 0;
  if (state == "completed") data->progress = 1;
  g_object_notify_by_pspec(G_OBJECT(download), properties[PROP_PROGRESS]);
  if (state == "completed") {
    g_message("Brave download completed: %" G_GUINT64_FORMAT " bytes", received);
    data->native_completed = true;
    // The GTK destination chooser may still be open after a fast transfer.
    if (data->target_started) finish(download, true);
  } else if (state == "canceled") finish(download, false);
  else if (state == "failed") ephy_engine_download_native_fail(download, "The Brave download service stopped");
}
void ephy_engine_download_native_fail(EphyEngineDownload *download, const std::string& message) {
  if (download->data->terminal) return;
  set_error(download->data, G_IO_ERROR_FAILED, message.c_str()); finish(download, false);
}
// Standalone shell requests (e.g. web app manifests) have no tab. Keep their
// HTTP session cookie-free and stream to a private file off the GTK thread.
static void start_uri_download(EphyEngineDownload *download) {
  auto *data = download->data;
  g_autoptr(SoupMessage) message = soup_message_new("GET", data->uri.c_str());
  if (!message) {
    set_error(data, G_IO_ERROR_INVALID_ARGUMENT, "Expected an HTTP download address");
    finish(download, false);
    return;
  }
  g_autofree char *path = nullptr;
  int fd = g_file_open_tmp("gnosis-download-XXXXXX", &path, &data->error);
  if (fd < 0) { finish(download, false); return; }
  close(fd);
  data->partial = path;
  auto cancel = std::shared_ptr<GCancellable>(g_cancellable_new(), g_object_unref);
  data->native_cancel = [cancel] { g_cancellable_cancel(cancel.get()); };
  g_autoptr(GTask) task = g_task_new(download, cancel.get(), +[](GObject *object, GAsyncResult *result, gpointer) {
    auto *download = EPHY_ENGINE_DOWNLOAD(object);
    auto *data = download->data;
    if (data->terminal) return;
    auto size = g_task_propagate_int(G_TASK(result), &data->error);
    if (size < 0) { finish(download, false); return; }
    auto *message = SOUP_MESSAGE(g_task_get_task_data(G_TASK(result)));
    auto *headers = soup_message_get_response_headers(message);
    const char *mime = soup_message_headers_get_content_type(headers, nullptr);
    if (mime) data->mime = mime;
    data->received = data->total = size;
    data->progress = 1;
    announce(download);
    if (data->terminal) return;
    if (data->destination.empty()) {
      gboolean handled = false;
      g_autofree char *name = g_path_get_basename(g_uri_get_path(soup_message_get_uri(message)));
      g_signal_emit(download, signals[DECIDE_DESTINATION], 0, name, &handled);
      if (!handled && data->destination.empty()) ephy_engine_download_cancel(download);
    }
    if (data->terminal) return;
    data->native_completed = true;
    if (data->target_started) finish(download, true);
  }, nullptr);
  g_object_set_data_full(G_OBJECT(task), "staging", g_strdup(path), g_free);
  g_task_set_task_data(task, g_steal_pointer(&message), g_object_unref);
  g_task_run_in_thread(task, +[](GTask *task, gpointer object, gpointer user, GCancellable *cancel) {
    GError *error = nullptr;
    auto *message = SOUP_MESSAGE(user);
    g_autoptr(SoupSession) session = soup_session_new();
    g_autoptr(GInputStream) stream = soup_session_send(session, message, cancel, &error);
    if (!stream) { g_task_return_error(task, error); return; }
    if (!SOUP_STATUS_IS_SUCCESSFUL(soup_message_get_status(message))) {
      g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "HTTP %u", soup_message_get_status(message));
      return;
    }
    g_autoptr(GFile) file = g_file_new_for_path(static_cast<const char*>(g_object_get_data(G_OBJECT(task), "staging")));
    g_autoptr(GFileOutputStream) output = g_file_replace(file, nullptr, false, G_FILE_CREATE_PRIVATE, cancel, &error);
    if (!output) { g_task_return_error(task, error); return; }
    auto size = g_output_stream_splice(G_OUTPUT_STREAM(output), stream, G_OUTPUT_STREAM_SPLICE_CLOSE_TARGET, cancel, &error);
    if (error) g_task_return_error(task, error);
    else g_task_return_int(task, size);
  });
}

EphyEngineDownload *ephy_engine_session_download_uri(EphyEngineSession *session, const char *uri) {
  g_return_val_if_fail(EPHY_IS_ENGINE_SESSION(session) && uri && *uri, nullptr);
  auto *download = create(session, uri);
  // Start on the next GTK turn so callers can connect signals and choose a destination.
  g_idle_add_full(G_PRIORITY_DEFAULT, +[](gpointer p) -> gboolean {
    auto *download = EPHY_ENGINE_DOWNLOAD(p);
    auto *data = download->data;
    if (data->terminal) return G_SOURCE_REMOVE;
    if (!g_uri_is_valid(data->uri.c_str(), G_URI_FLAGS_NONE, nullptr)) {
      set_error(data, G_IO_ERROR_INVALID_ARGUMENT, "Invalid download address");
      finish(download, false); return G_SOURCE_REMOVE;
    }
    start_uri_download(download);
    return G_SOURCE_REMOVE;
  }, g_object_ref(download), g_object_unref);
  return download;
}
const char *ephy_engine_download_get_uri(EphyEngineDownload *d) { return d->data->uri.c_str(); }
const char *ephy_engine_download_get_response_uri(EphyEngineDownload *d) { return d->data->response_uri.c_str(); }
const char *ephy_engine_download_get_mime_type(EphyEngineDownload *d) { return d->data->mime.empty() ? nullptr : d->data->mime.c_str(); }
guint64 ephy_engine_download_get_content_length(EphyEngineDownload *d) { return d->data->total; }
guint64 ephy_engine_download_get_received_data_length(EphyEngineDownload *d) { return d->data->received; }
double ephy_engine_download_get_estimated_progress(EphyEngineDownload *d) { return d->data->progress; }
double ephy_engine_download_get_elapsed_time(EphyEngineDownload *d) { return ((d->data->ended ? d->data->ended : g_get_monotonic_time()) - d->data->started) / double(G_TIME_SPAN_SECOND); }
const char *ephy_engine_download_get_destination(EphyEngineDownload *d) { return d->data->destination.empty() ? nullptr : d->data->destination.c_str(); }
void ephy_engine_download_set_destination(EphyEngineDownload *d, const char *path) {
  g_return_if_fail(EPHY_IS_ENGINE_DOWNLOAD(d) && path && g_path_is_absolute(path));
  if (d->data->target_started || d->data->terminal) return;
  d->data->destination = path;
  g_object_notify_by_pspec(G_OBJECT(d), properties[PROP_DESTINATION]);
  start_target(d);
}
gboolean ephy_engine_download_get_allow_overwrite(EphyEngineDownload *d) { return d->data->overwrite; }
void ephy_engine_download_set_allow_overwrite(EphyEngineDownload *d, gboolean overwrite) { d->data->overwrite = overwrite; }
gboolean ephy_engine_download_destination_exists(EphyEngineDownload *d, const char *path) {
  if (g_file_test(path, G_FILE_TEST_EXISTS)) return true;
  return std::any_of(live.begin(), live.end(), [d, path](auto *other) {
    return other != d && other->data->destination == path;
  });
}
void ephy_engine_download_cancel(EphyEngineDownload *d) {
  if (d->data->terminal) return;
  d->data->cancelled = true;
    auto cancel = std::move(d->data->native_cancel);
    if (cancel) cancel();
    finish(d, false); return;
}
void ephy_engine_downloads_shutdown() {
  // Native cancellation finishes synchronously and removes the object from
  // live. Hold a snapshot while callbacks update the manager and application.
  std::vector<EphyEngineDownload*> pending(live.begin(), live.end());
  for (auto *download : pending) g_object_ref(download);
  for (auto *download : pending) { ephy_engine_download_cancel(download); g_object_unref(download); }
}

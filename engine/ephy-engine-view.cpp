/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ephy-engine-view.h"
#include "brave/compositor.h"
#include "ephy-engine-scheme.h"
#include "ephy-engine-extensions.h"
#include "select/browser.hpp"
#include "select/extensions.hpp"
#include "select/policy.hpp"
#include "select/process-dumps.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace {
using Reply = std::function<void(JsonObject*, const std::string&)>;
std::string member(JsonObject* object, const char* key) {
  return json_object_get_string_member_with_default(object, key, "");
}
class ScriptEvaluation;
class Protocol final : public std::enable_shared_from_this<Protocol> {
public:
  std::weak_ptr<GnosisBrave::Page> brave;
  std::map<int, Reply> pending;
  std::map<ScriptEvaluation*, std::weak_ptr<ScriptEvaluation>> evaluations;
  void notify_evaluations();
  std::function<void()> on_same_document;
  struct Context { std::string frame, unique; bool main = false; };
  std::map<int, Context> contexts;
  std::string main_frame;
  guint64 document_epoch = 0;
  unsigned serial = 0;
  int send(const char* method, JsonObject* args, Reply done = {}) {
    if (auto page = brave.lock()) {
      if (serial == G_MAXINT) serial = 0;
      const int id = ++serial;
      if (done) pending[id] = std::move(done);
      g_autoptr(JsonNode) node = json_node_new(JSON_NODE_OBJECT);
      if (args) json_node_set_object(node, args);
      g_autofree char *params = args ? json_to_string(node, false) : g_strdup("{}");
      auto current = shared_from_this();
      page->command(method, params, [current, id](JsonObject* result, const std::string& error) {
        auto found = current->pending.find(id); if (found == current->pending.end()) return;
        auto callback = std::move(found->second); current->pending.erase(found);
        callback(result, error);
      });
      return id;
    }
    if (done) done(nullptr, "Browser is not ready");
    return 0;
  }
  void event(const std::string& method, JsonObject* args) {
    if (method != "Runtime.executionContextCreated" && method != "Runtime.executionContextDestroyed" &&
        method != "Runtime.executionContextsCleared" && method != "Page.frameNavigated" &&
        method != "Page.navigatedWithinDocument") return;
    if (!args) return;
    if (method == "Page.navigatedWithinDocument") {
      if (member(args, "frameId") == main_frame && on_same_document) {
        // Sending another DevTools command inside its event dispatch is reentrant.
        g_idle_add_full(G_PRIORITY_DEFAULT, +[](gpointer p) -> gboolean {
          auto current = *static_cast<std::shared_ptr<Protocol>*>(p);
          if (!current->brave.expired() && current->on_same_document) current->on_same_document();
          return G_SOURCE_REMOVE;
        }, new std::shared_ptr<Protocol>(shared_from_this()), +[](gpointer p) { delete static_cast<std::shared_ptr<Protocol>*>(p); });
      }
      return;
    }
    if (method == "Runtime.executionContextCreated") {
      auto context = json_object_get_object_member(args, "context");
      auto aux = context ? json_object_get_object_member(context, "auxData") : nullptr;
      if (context && aux)
        contexts[json_object_get_int_member(context, "id")] = {member(aux, "frameId"), member(context, "uniqueId"), bool(json_object_get_boolean_member_with_default(aux, "isDefault", false))};
    } else if (method == "Runtime.executionContextDestroyed") {
      auto it = contexts.find(json_object_get_int_member(args, "executionContextId"));
      if (it != contexts.end() && (!json_object_has_member(args, "executionContextUniqueId") ||
          it->second.unique == member(args, "executionContextUniqueId"))) {
        if (it->second.main && it->second.frame == main_frame) ++document_epoch;
        contexts.erase(it);
      }
    } else if (method == "Runtime.executionContextsCleared") {
      contexts.clear();
      ++document_epoch;
    } else if (method == "Page.frameNavigated") {
      auto frame = json_object_get_object_member(args, "frame");
      if (frame && !json_object_has_member(frame, "parentId")) {
        main_frame = member(frame, "id");
        ++document_epoch;
      }
    }
    if (method != "Runtime.executionContextCreated") notify_evaluations();
  }
  void fail(int id, const char *message) {
    auto it = pending.find(id);
    if (it == pending.end()) return;
    auto done = std::move(it->second); pending.erase(it);
    done(nullptr, message);
  }
  void cancel_pending(const char *message) {
    auto calls = std::move(pending);
    for (auto& [id, reply] : calls) reply(nullptr, message);
  }
  void stop() {
    brave.reset();
    on_same_document = nullptr;
    contexts.clear();
    cancel_pending("Tab was closed");
  }
};
struct ViewData;
Extensions* runtime = nullptr;
std::vector<ViewData*> views;
}

struct _EphyEngineHistoryItem { GObject parent; char* uri; char* title; int id; bool alternate; };
typedef struct _EphyEngineHistoryItemClass { GObjectClass parent; } EphyEngineHistoryItemClass;
G_DEFINE_TYPE(EphyEngineHistoryItem, ephy_engine_history_item, G_TYPE_OBJECT)
static void ephy_engine_history_item_class_init(EphyEngineHistoryItemClass* klass) {
  G_OBJECT_CLASS(klass)->finalize = +[](GObject* object) {
    auto* item = reinterpret_cast<EphyEngineHistoryItem*>(object);
    g_free(item->uri); g_free(item->title);
    G_OBJECT_CLASS(ephy_engine_history_item_parent_class)->finalize(object);
  };
}
static void ephy_engine_history_item_init(EphyEngineHistoryItem*) {}
struct _EphyEngineHistory { GObject parent; ViewData* view; std::vector<EphyEngineHistoryItem*>* items; int current; };
typedef struct _EphyEngineHistoryClass { GObjectClass parent; } EphyEngineHistoryClass;
G_DEFINE_TYPE(EphyEngineHistory, ephy_engine_history, G_TYPE_OBJECT)
static void ephy_engine_history_class_init(EphyEngineHistoryClass* klass) {
  G_OBJECT_CLASS(klass)->finalize = +[](GObject* object) {
    auto* h = reinterpret_cast<EphyEngineHistory*>(object);
    for (auto* item : *h->items) g_object_unref(item);
    delete h->items;
    G_OBJECT_CLASS(ephy_engine_history_parent_class)->finalize(object);
  };
  g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
    G_TYPE_NONE, 2, G_TYPE_POINTER, G_TYPE_POINTER);
}
static void ephy_engine_history_init(EphyEngineHistory* h) { h->items = new std::vector<EphyEngineHistoryItem*>; h->current = -1; }
struct _EphyEngineFind { GObject parent; ViewData* view; char* text; guint options; guint64 generation; };
typedef struct _EphyEngineFindClass { GObjectClass parent; } EphyEngineFindClass;
G_DEFINE_TYPE(EphyEngineFind, ephy_engine_find, G_TYPE_OBJECT)
static void ephy_engine_find_class_init(EphyEngineFindClass* klass) {
  G_OBJECT_CLASS(klass)->finalize = +[](GObject* object) {
    g_free(reinterpret_cast<EphyEngineFind*>(object)->text);
    G_OBJECT_CLASS(ephy_engine_find_parent_class)->finalize(object);
  };
  for (auto* name : {"found-text", "counted-matches"})
    g_signal_new(name, G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 1, G_TYPE_UINT);
  g_signal_new("failed-to-find-text", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("search-result", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
    G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
}
static void ephy_engine_find_init(EphyEngineFind*) {}
struct _EphyEngineInspector { GObject parent; ViewData* view; };
typedef struct _EphyEngineInspectorClass { GObjectClass parent; } EphyEngineInspectorClass;
G_DEFINE_TYPE(EphyEngineInspector, ephy_engine_inspector, G_TYPE_OBJECT)
static void ephy_engine_inspector_class_init(EphyEngineInspectorClass* klass) {
  for (auto* name : {"attach", "closed"})
    g_signal_new(name, G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 0);
}
static void ephy_engine_inspector_init(EphyEngineInspector*) {}
struct _EphyEngineResource { GObject parent; GWeakRef view; char *uri; EphyEngineResponse *response; };
typedef struct _EphyEngineResourceClass { GObjectClass parent; } EphyEngineResourceClass;
G_DEFINE_TYPE(EphyEngineResource, ephy_engine_resource, G_TYPE_OBJECT)
static void ephy_engine_resource_class_init(EphyEngineResourceClass *klass) {
  G_OBJECT_CLASS(klass)->finalize = +[](GObject *object) {
    auto *resource = reinterpret_cast<EphyEngineResource*>(object);
    g_weak_ref_clear(&resource->view); g_free(resource->uri); g_clear_object(&resource->response);
    G_OBJECT_CLASS(ephy_engine_resource_parent_class)->finalize(object);
  };
  g_signal_new("finished", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
    nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
}
static void ephy_engine_resource_init(EphyEngineResource *resource) { g_weak_ref_init(&resource->view, nullptr); }
static EphyEngineResource *new_resource(EphyEngineView *view, const char *uri) {
  auto *resource = reinterpret_cast<EphyEngineResource*>(g_object_new(ephy_engine_resource_get_type(), nullptr));
  g_weak_ref_set(&resource->view, view); resource->uri = g_strdup(uri);
  return resource;
}
struct _EphyEngineSessionState { gatomicrefcount refs; GBytes* bytes; };
namespace {
struct ViewData {
  EphyEngineView* self;
  GWeakRef extension_owner;
  std::shared_ptr<Browser> browser;
  std::shared_ptr<Protocol> protocol;
  EphyEngineHistory* history;
  EphyEngineFind* find;
  EphyEngineInspector* inspector;
  EphyEngineResource* resource;
  EphyEngineResponse* pending_response = nullptr;
  std::string pending_loader;
  std::map<std::string, std::string> alternate_uris;
  std::set<std::string> page_message_handlers;
  EphyEngineSession* session = nullptr;
  EphyEngineSettings* settings = nullptr;
  EphyEnginePopupProperties popup_properties{};
  bool creating_popup = false;
  bool native_popup = false;
  GdkTexture* favicon = nullptr;
  std::string uri, title, charset;
  std::string user_agent_override;
  bool has_user_agent_override = false;
  bool playing_audio = false, loading = false, muted = false, disposed = false, detached = false;
  double progress = 0, zoom = 1;
  explicit ViewData(EphyEngineView* view) : self(view) {
    g_weak_ref_init(&extension_owner, nullptr);
    browser = std::make_shared<Browser>("about:blank");
    settings = EPHY_ENGINE_SETTINGS(g_object_ref(ephy_engine_settings_get_default()));
    protocol = std::make_shared<Protocol>();
    protocol->on_same_document = [this] { if (!disposed) update_history(false); };
    history = reinterpret_cast<EphyEngineHistory*>(g_object_new(ephy_engine_history_get_type(), nullptr)); history->view = this;
    find = reinterpret_cast<EphyEngineFind*>(g_object_new(ephy_engine_find_get_type(), nullptr)); find->view = this;
    inspector = reinterpret_cast<EphyEngineInspector*>(g_object_new(ephy_engine_inspector_get_type(), nullptr)); inspector->view = this;
    resource = new_resource(view, "about:blank");
    browser->on_changed = [this] { changed(); };
    browser->on_popup_size = [this](int width, int height) {
      if (disposed || detached || !browser->is_extension_popup) return;
      auto* root = gtk_widget_get_root(GTK_WIDGET(self));
      if (!root) return;
      const int max_width = std::max(100, std::min(800, gtk_widget_get_width(GTK_WIDGET(root)) - 32));
      const int max_height = std::max(100, std::min(600, gtk_widget_get_height(GTK_WIDGET(root)) - 100));
      gtk_widget_set_size_request(GTK_WIDGET(self), std::clamp(width, 25, max_width),
                                  std::clamp(height, 25, max_height));
      g_signal_emit_by_name(self, "extension-popup-size-changed");
    };
    browser->on_security_changed = [this] { if (!disposed) g_signal_emit_by_name(self, "tls-info-changed"); };
    browser->on_fullscreen_changed = [this](bool value) {
      if (disposed) return;
      gboolean handled = false;
      g_signal_emit_by_name(self, value ? "enter-fullscreen" : "leave-fullscreen", &handled);
    };
    browser->on_open_uri = [this](const std::string& uri) {
      if (disposed || detached || browser->is_extension_popup) return false;
      gboolean handled = false;
      g_signal_emit_by_name(self, "open-new-uri", uri.c_str(), &handled);
      return bool(handled);
    };
    browser->on_create_popup = [this](const std::string&) -> std::shared_ptr<Browser> {
      if (disposed || detached) return nullptr;
      g_autoptr(EphyEngineView) keep_alive = EPHY_ENGINE_VIEW(g_object_ref(self));
      g_autoptr(EphyEngineView) owner = browser->is_extension_popup ?
        EPHY_ENGINE_VIEW(g_weak_ref_get(&extension_owner)) : EPHY_ENGINE_VIEW(g_object_ref(self));
      if (!owner || data(owner)->disposed || data(owner)->detached ||
          !gtk_widget_get_root(GTK_WIDGET(owner)) ||
          (browser->is_extension_popup && data(owner)->browser->private_mode)) return nullptr;
      auto *parent = data(owner);
      EphyEnginePopupProperties properties{};
      GtkWidget *child = nullptr;
      parent->creating_popup = true;
      g_signal_emit_by_name(owner, "create-popup", &properties, &child);
      parent->creating_popup = false;
      if (!child || !EPHY_IS_ENGINE_VIEW(child)) return nullptr;
      auto *popup = data(EPHY_ENGINE_VIEW(child));
      if (disposed || popup->disposed || popup == this || popup->session != session ||
          popup->browser->private_mode != browser->private_mode || !popup->browser->defer_start ||
          popup->browser->loaded || popup->browser->closing) return nullptr;
      popup->popup_properties = properties;
      popup->native_popup = true;
      return popup->browser;
    };
    browser->on_ready = [this] {
      if (!native_popup || disposed || detached) return;
      g_autoptr(EphyEngineView) keep_alive = EPHY_ENGINE_VIEW(g_object_ref(self));
      g_signal_emit_by_name(self, "ready-to-show");
    };
    browser->on_page_message = [this](const std::string& url, const std::string& name, const std::string& payload) {
      if (disposed || detached || !page_message_handlers.contains(name) ||
          (name == "fxa" ? !url.starts_with("https://accounts.firefox.com/") :
                           !alternate_uris.contains(url) && !url.starts_with("ephy-about:"))) return;
      g_autoptr(JsonParser) parser = json_parser_new();
      if (!json_parser_load_from_data(parser, payload.c_str(), payload.size(), nullptr)) return;
      g_autoptr(EphyEngineView) keep_alive = EPHY_ENGINE_VIEW(g_object_ref(self));
      g_signal_emit(self, g_signal_lookup("page-message", EPHY_TYPE_ENGINE_VIEW),
                    g_quark_from_string(name.c_str()), json_parser_get_root(parser));
    };
    browser->on_favicon = [this](const std::string& page, const std::string& icon, GdkTexture* texture) {
      if (disposed) return;
      if (texture && !browser->private_mode)
        ephy_engine_favicon_database_store(ephy_engine_favicon_database_get_default(), page.c_str(), icon.c_str(), texture);
      if (page == browser->url && g_set_object(&favicon, texture))
        g_object_notify(G_OBJECT(self), "favicon");
    };
    browser->on_closed = [this] { gboolean handled = FALSE; g_signal_emit_by_name(self, "close", &handled); };
    browser->on_load_start = [this](const std::string& url) {
      g_clear_object(&resource);
      resource = new_resource(self, visible_uri(url).c_str());
      g_signal_emit_by_name(self, "load-changed", EPHY_ENGINE_LOAD_STARTED);
    };
    browser->on_load_end = [this](int) {
      update_history();
    };
    gtk_widget_set_parent(browser->widget(), GTK_WIDGET(self));
    views.push_back(this);
  }
  static ViewData* data(EphyEngineView*);
  const std::string& visible_uri(const std::string& url) const {
    auto found = alternate_uris.find(url);
    return found == alternate_uris.end() ? url : found->second;
  }
  void apply_user_agent() {
    if (protocol->brave.expired() || disposed) return;
    g_autofree char *agent = has_user_agent_override ? g_strdup(user_agent_override.c_str()) : ephy_engine_settings_dup_user_agent();
    g_autoptr(JsonObject) args = json_object_new();
    json_object_set_string_member(args, "userAgent", agent ? agent : "");
    // Chromium applies the network override synchronously; its renderer reply needs a document.
    protocol->send("Emulation.setUserAgentOverride", args, [this](auto, const auto& error) {
      if (disposed) return;
      if (!error.empty()) g_warning("Could not apply Chromium user agent: %s", error.c_str());
    });
  }
  void changed() {
    if (disposed) return;
    if (auto page = browser->brave_page(); page && protocol->brave.expired()) {
      protocol->brave = page;
      page->firefox_sync = page_message_handlers.contains("fxa");
      page->audio_changed = [this](bool playing) {
        if (!disposed && playing_audio != playing) {
          playing_audio = playing;
          g_object_notify(G_OBJECT(self), "is-playing-audio");
        }
      };
      page->zoom_changed = [this](double factor) {
        if (!disposed && !detached && zoom != factor) {
          zoom = factor; g_object_notify(G_OBJECT(self),"zoom-level");
        }
      };
      page->set_zoom(zoom);
      page->download_begin = [this](const std::string& uri, const std::string& name, const std::string& staging,
                                     std::function<void()> cancel) -> GnosisBrave::DownloadProgress {
        if (disposed || detached) return {};
        auto* download = ephy_engine_download_native_begin(session ? session : ephy_engine_session_get_default(),
          uri, name, staging, std::move(cancel));
        auto keep = std::shared_ptr<EphyEngineDownload>(download, [](auto* value) { g_object_unref(value); });
        return [keep](guint64 received, guint64 total, const std::string& state) {
          ephy_engine_download_native_update(keep.get(), received, total, state);
        };
      };
      page->internal_resource = [this](const std::string& uri, bool main, GnosisBrave::ResourceReply reply) {
        if (disposed || detached) { reply(nullptr, "", "The view is closed"); return; }
        ephy_engine_uri_scheme_fetch_async(self, uri.c_str(), main, nullptr,
          +[](GObject*, GAsyncResult* result, gpointer user) {
            std::unique_ptr<GnosisBrave::ResourceReply> reply(static_cast<GnosisBrave::ResourceReply*>(user));
            g_autoptr(GError) error = nullptr; g_autofree char* mime = nullptr;
            g_autoptr(GBytes) bytes = ephy_engine_uri_scheme_fetch_finish(result, &mime, &error);
            (*reply)(bytes, mime ? mime : "application/octet-stream", error ? error->message : "");
          }, new GnosisBrave::ResourceReply(std::move(reply)));
      };
      page->page_message = [this](const std::string& uri, const std::string& name, const std::string& payload) {
        if (!disposed && !detached && browser->on_page_message) browser->on_page_message(uri, name, payload);
      };
      auto current = protocol;
      page->event = [this, current](const std::string& method, JsonObject* params) {
        if (disposed || !params) return;
        current->event(method, params);
        // Network.responseReceived precedes the document commit. Bind the
        // response to its loader so redirects and subframes cannot replace it.
        if (method == "Network.responseReceived") {
          const bool document = member(params, "type") == "Document" &&
                                member(params, "frameId") == current->main_frame;
          auto signal = g_signal_lookup("resource-response", EPHY_TYPE_ENGINE_VIEW);
          bool observed = g_signal_has_handler_pending(self, signal, 0, TRUE);
          if (!document && !observed) return;
          auto* source = json_object_get_object_member(params, "response");
          if (!source) return;
          auto url = browser->brave_page()->canonical_uri(member(source, "url"));
          g_autoptr(EphyEngineResponse) response = ephy_engine_response_new(url.c_str(), source);
          if (document) {
            g_set_object(&pending_response, response);
            pending_loader = member(params, "loaderId");
          }
          if (observed) g_signal_emit_by_name(self, "resource-response", url.c_str(), response);
        } else if (method == "Page.frameNavigated") {
          auto* frame = json_object_get_object_member(params, "frame");
          if (frame && !json_object_has_member(frame, "parentId")) {
            if (pending_response && !pending_loader.empty() && pending_loader == member(frame, "loaderId"))
              g_set_object(&resource->response, pending_response);
            g_clear_object(&pending_response);
            if (playing_audio) { playing_audio = false; g_object_notify(G_OBJECT(self), "is-playing-audio"); }
          }
        }
      };
    }
    if (uri != visible_uri(browser->url)) { uri = visible_uri(browser->url); g_object_notify(G_OBJECT(self), "uri"); }
    if (title != browser->name) { title = browser->name; g_object_notify(G_OBJECT(self), "title"); }
    if (loading != browser->loading) { loading = browser->loading; g_object_notify(G_OBJECT(self), "is-loading"); }
    if (progress != browser->progress) { progress = browser->progress; g_object_notify(G_OBJECT(self), "estimated-load-progress"); }
    g_object_notify(G_OBJECT(self), "can-go-back"); g_object_notify(G_OBJECT(self), "can-go-forward");
  }
  void update_history(bool load_events = true) {
    auto expected = std::shared_ptr<EphyEngineResource>(static_cast<EphyEngineResource*>(g_object_ref(resource)),
      [](auto *resource) { g_object_unref(resource); });
    protocol->send("Page.getNavigationHistory", nullptr, [this, expected, load_events](auto reply, const auto& error) {
      if (disposed || resource != expected.get()) return;
      g_autoptr(EphyEngineView) keep_alive = EPHY_ENGINE_VIEW(g_object_ref(self));
      if (error.empty() && reply && json_object_has_member(reply, "entries")) {
        for (auto* item : *history->items) g_object_unref(item);
        history->items->clear();
        history->current = json_object_get_int_member(reply, "currentIndex");
        auto entries = json_object_get_array_member(reply, "entries");
        for (size_t i = 0; i < json_array_get_length(entries); i++) {
          auto entry = json_array_get_object_element(entries, i);
          auto* item = reinterpret_cast<EphyEngineHistoryItem*>(g_object_new(ephy_engine_history_item_get_type(), nullptr));
          auto url = member(entry, "url");
          if (auto page = browser->brave_page()) url = page->canonical_uri(url);
          item->uri = g_strdup(visible_uri(url).c_str());
          item->alternate = alternate_uris.contains(url);
          item->title = g_strdup(member(entry, "title").c_str());
          item->id = json_object_get_int_member(entry, "id"); history->items->push_back(item);
        }
        g_signal_emit_by_name(history, "changed", nullptr, nullptr);
      }
      if (load_events) {
        g_signal_emit_by_name(resource, "finished");
        g_signal_emit_by_name(self, "load-changed", EPHY_ENGINE_LOAD_COMMITTED);
        g_signal_emit_by_name(self, "load-changed", EPHY_ENGINE_LOAD_FINISHED);
      }
    });
  }
  void close() {
    if (disposed) return;
    disposed = true;
    protocol->stop();
    browser->shutdown();
  }
  ~ViewData() {
    std::erase(views, this);
    g_weak_ref_clear(&extension_owner);
    g_clear_object(&pending_response);
    protocol->stop();
    for (GObject* object : {G_OBJECT(history), G_OBJECT(find), G_OBJECT(inspector), G_OBJECT(resource)}) g_object_unref(object);
    g_clear_object(&session); g_clear_object(&settings);
    g_clear_object(&favicon);
  }
};
}
typedef struct { ViewData* data; } EphyEngineViewPrivate;
G_DEFINE_TYPE_WITH_PRIVATE(EphyEngineView, ephy_engine_web_view, GTK_TYPE_WIDGET)
ViewData* ViewData::data(EphyEngineView* view) { return static_cast<EphyEngineViewPrivate*>(ephy_engine_web_view_get_instance_private(view))->data; }
namespace {
ViewData* data(EphyEngineView* view) { return ViewData::data(view); }
enum { P_NONE, P_TITLE, P_URI, P_LOADING, P_PROGRESS, P_ZOOM, P_MUTED, P_AUDIO, P_FAVICON, P_BACK, P_FORWARD,
 P_RESPONSIVE, P_SESSION, P_SETTINGS, P_RELATED, P_AUTOMATION, P_CSP };
void unsupported(GTask* task, const char* message) {
  g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "%s", message); g_object_unref(task);
}
}
static void ephy_engine_web_view_class_init(EphyEngineViewClass* klass) {
  auto* object_class = G_OBJECT_CLASS(klass); auto* widget_class = GTK_WIDGET_CLASS(klass);
  widget_class->grab_focus = +[](GtkWidget* widget) -> gboolean { data(EPHY_ENGINE_VIEW(widget))->browser->focus_native(); return true; };
  widget_class->root = +[](GtkWidget *widget) {
    data(EPHY_ENGINE_VIEW(widget))->detached = false;
    GTK_WIDGET_CLASS(ephy_engine_web_view_parent_class)->root(widget);
  };
  widget_class->unroot = +[](GtkWidget *widget) {
    auto *view = data(EPHY_ENGINE_VIEW(widget));
    view->detached = true;
    // Pending GTasks retain their source widget, so disposal alone cannot cancel them.
    view->protocol->cancel_pending("Tab detached from its window");
    GTK_WIDGET_CLASS(ephy_engine_web_view_parent_class)->unroot(widget);
  };
  gtk_widget_class_set_layout_manager_type(widget_class, GTK_TYPE_BIN_LAYOUT);
  object_class->dispose = +[](GObject* object) {
    auto* d = data(EPHY_ENGINE_VIEW(object));
    if (d) {
      d->close();
      if (gtk_widget_get_parent(d->browser->widget())) gtk_widget_unparent(d->browser->widget());
    }
    G_OBJECT_CLASS(ephy_engine_web_view_parent_class)->dispose(object);
  };
  object_class->finalize = +[](GObject* object) { delete data(EPHY_ENGINE_VIEW(object)); G_OBJECT_CLASS(ephy_engine_web_view_parent_class)->finalize(object); };
  object_class->get_property = +[](GObject* object, guint id, GValue* value, GParamSpec* spec) {
    auto* d = data(EPHY_ENGINE_VIEW(object));
    switch(id) {
    case P_TITLE: g_value_set_string(value, d->title.c_str()); break;
    case P_URI: g_value_set_string(value, d->uri.c_str()); break;
    case P_LOADING: g_value_set_boolean(value, d->loading); break;
    case P_PROGRESS: g_value_set_double(value, d->progress); break;
    case P_ZOOM: g_value_set_double(value, d->zoom); break;
    case P_MUTED: g_value_set_boolean(value, d->muted); break;
    case P_AUDIO: g_value_set_boolean(value, d->playing_audio); break;
    case P_RESPONSIVE: g_value_set_boolean(value, true); break;
    case P_BACK: g_value_set_boolean(value, d->browser->can_back()); break;
    case P_FORWARD: g_value_set_boolean(value, d->browser->can_forward()); break;
    case P_FAVICON: g_value_set_object(value, d->favicon); break;
    case P_SESSION: g_value_set_object(value, d->session); break;
    case P_SETTINGS: g_value_set_object(value, d->settings); break;
    case P_RELATED: g_value_set_object(value, nullptr); break;
    case P_AUTOMATION: g_value_set_boolean(value, false); break;
    case P_CSP: g_value_set_string(value, nullptr); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
    }
  };
  object_class->set_property = +[](GObject* object, guint id, const GValue* value, GParamSpec* spec) {
    auto* d = data(EPHY_ENGINE_VIEW(object));
    switch(id) {
    case P_SESSION: {
      auto* session = EPHY_ENGINE_SESSION(g_value_get_object(value));
      g_set_object(reinterpret_cast<GObject**>(&d->session), G_OBJECT(session ? session : ephy_engine_session_get_default()));
      d->browser->private_mode = ephy_engine_session_is_ephemeral(d->session);
      break;
    }
    case P_SETTINGS: {
      auto *settings = EPHY_ENGINE_SETTINGS(g_value_get_object(value));
      g_set_object(reinterpret_cast<GObject**>(&d->settings), G_OBJECT(settings ? settings : ephy_engine_settings_get_default()));
      break;
    }
    case P_RELATED: {
      auto* related = EPHY_ENGINE_VIEW(g_value_get_object(value));
      if (related) {
        g_set_object(reinterpret_cast<GObject**>(&d->session), G_OBJECT(data(related)->session));
        d->browser->private_mode = data(related)->browser->private_mode;
        d->browser->defer_start = data(related)->creating_popup;
      }
      break;
    }
    case P_AUTOMATION: case P_CSP: break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
    }
  };
  auto flags = GParamFlags(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
  auto construct = GParamFlags(G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
  for (auto [id, name] : {std::pair{P_TITLE,"title"}, {P_URI,"uri"}})
    g_object_class_install_property(object_class, id, g_param_spec_string(name, nullptr, nullptr, "", flags));
  for (auto [id, name] : {std::pair{P_LOADING,"is-loading"}, {P_MUTED,"is-muted"}, {P_AUDIO,"is-playing-audio"}, {P_BACK,"can-go-back"}, {P_FORWARD,"can-go-forward"}, {P_RESPONSIVE,"is-web-process-responsive"}})
    g_object_class_install_property(object_class, id, g_param_spec_boolean(name, nullptr, nullptr, id==P_RESPONSIVE, flags));
  g_object_class_install_property(object_class, P_PROGRESS, g_param_spec_double("estimated-load-progress", nullptr, nullptr, 0, 1, 0, flags));
  g_object_class_install_property(object_class, P_ZOOM, g_param_spec_double("zoom-level", nullptr, nullptr, .1, 10, 1, flags));
  g_object_class_install_property(object_class, P_FAVICON, g_param_spec_object("favicon", nullptr, nullptr, GDK_TYPE_TEXTURE, flags));
  for (auto [id, name, type] : {std::tuple{P_SESSION,"network-session",EPHY_TYPE_ENGINE_SESSION}, {P_SETTINGS,"settings",EPHY_TYPE_ENGINE_SETTINGS}, {P_RELATED,"related-view",EPHY_TYPE_ENGINE_VIEW}})
    g_object_class_install_property(object_class, id, g_param_spec_object(name, nullptr, nullptr, type, construct));
  g_object_class_install_property(object_class, P_AUTOMATION, g_param_spec_boolean("is-controlled-by-automation", nullptr, nullptr, false, construct));
  g_object_class_install_property(object_class, P_CSP, g_param_spec_string("default-content-security-policy", nullptr, nullptr, nullptr, construct));
  g_signal_new("open-link", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, GTK_TYPE_WIDGET, 3, G_TYPE_STRING, G_TYPE_BOOLEAN, G_TYPE_BOOLEAN);
  g_signal_new("load-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, load_changed), nullptr, nullptr, nullptr, G_TYPE_NONE, 1, G_TYPE_INT);
  g_signal_new("load-failed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, load_failed), g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 3, G_TYPE_INT, G_TYPE_STRING, G_TYPE_ERROR);
  g_signal_new("create-popup", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, create_popup), g_signal_accumulator_first_wins, nullptr, nullptr, GTK_TYPE_WIDGET, 1, G_TYPE_POINTER);
  g_signal_new("open-new-uri", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 1, G_TYPE_STRING);
  g_signal_new("popup-geometry-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("extension-popup-size-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("ready-to-show", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, ready_to_show), nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("tls-info-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("run-as-modal", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, run_as_modal), nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("close", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, close), nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("permission-request", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, permission_request), g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 1, EPHY_TYPE_ENGINE_PERMISSION);
  g_signal_new("enter-fullscreen", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, enter_fullscreen), g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 0);
  g_signal_new("leave-fullscreen", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, leave_fullscreen), g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 0);
  g_signal_new("load-failed-with-tls-errors", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET(EphyEngineViewClass, load_failed_with_tls_errors), g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 3, G_TYPE_STRING, G_TYPE_TLS_CERTIFICATE, G_TYPE_TLS_CERTIFICATE_FLAGS);
  g_signal_new("page-message", G_TYPE_FROM_CLASS(klass), static_cast<GSignalFlags>(G_SIGNAL_RUN_LAST | G_SIGNAL_DETAILED),
               0, nullptr, nullptr, nullptr, G_TYPE_NONE, 1, JSON_TYPE_NODE);
  g_signal_new("resource-response", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
               nullptr, nullptr, nullptr, G_TYPE_NONE, 2, G_TYPE_STRING, EPHY_TYPE_ENGINE_RESPONSE);
  g_signal_new("authentication-request", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
               g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 1,
               EPHY_TYPE_ENGINE_AUTHENTICATION);
  g_signal_new("client-certificate-request", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
               g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 1,
               EPHY_TYPE_ENGINE_CLIENT_CERTIFICATE);
  g_signal_new("webstore-install-blocked", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
               nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("open-external-uri", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
               g_signal_accumulator_true_handled, nullptr, nullptr, G_TYPE_BOOLEAN, 4,
               G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN, G_TYPE_CANCELLABLE);
}
static void ephy_engine_web_view_init(EphyEngineView* view) {
  static_cast<EphyEngineViewPrivate*>(ephy_engine_web_view_get_instance_private(view))->data = new ViewData(view);
}

char* ephy_engine_dup_version_info() {
  const char* version = g_getenv("GNOSIS_BRAVE_VERSION");
  return version ? g_strdup_printf("Brave %s", version) : g_strdup("Brave");
}
JsonArray *ephy_engine_extensions_dup_installed(void) {
  return ephy_engine_extensions_dup_native_snapshot();
}
gint ephy_engine_web_view_get_extension_tab_id(EphyEngineView *view) {
  g_return_val_if_fail(EPHY_IS_ENGINE_VIEW(view), -1);
  auto *d = data(view);
  if (d->disposed || d->browser->private_mode || d->browser->is_extension_popup || d->browser->closing) return -1;
  if (auto page = d->browser->brave_page()) return page->native_tab_id();
  return -1;
}
gboolean ephy_engine_web_view_set_extension_popup(EphyEngineView *popup, EphyEngineView *owner) {
  g_return_val_if_fail(EPHY_IS_ENGINE_VIEW(popup), false);
  g_return_val_if_fail(EPHY_IS_ENGINE_VIEW(owner), false);
  auto *view = data(popup), *parent = data(owner);
  if (view == parent || view->disposed || parent->disposed || view->browser->private_mode ||
      parent->browser->private_mode || parent->browser->is_extension_popup || view->browser->loaded) return false;
  if (auto page = parent->browser->brave_page()) {
    const int tab = page->native_tab_id();
    if (tab < 0) return false;
    view->browser->extension_owner_tab_id = tab;
  }
  view->browser->is_extension_popup = true;
  g_weak_ref_set(&view->extension_owner, owner);
  return true;
}
void ephy_engine_views_preferences_changed(const char *property) {
  if (strcmp(property, "user-agent")) return;
  for (auto *view : views) view->apply_user_agent();
}
void ephy_engine_web_view_set_user_agent_override(EphyEngineView *view, const char *agent) {
  auto *d = data(view);
  d->has_user_agent_override = agent != nullptr;
  d->user_agent_override = agent ? agent : "";
  d->apply_user_agent();
}
gboolean ephy_engine_prepare_startup() {
  if (!prevent_memory_core_dumps()) {
    g_printerr("Cannot disable Chromium memory core dumps; refusing to start.\n");
    return false;
  }
  if (!GnosisBrave::composited()) g_setenv("GDK_BACKEND", "x11", true);
  return true;
}
gboolean ephy_engine_initialize(const char* profile) {
  try { runtime = new Extensions(profile); }
  catch (const std::exception& error) { g_printerr("Extensions: %s\n", error.what()); return false; }
  GnosisBrave::initialize(profile);
  ephy_engine_extensions_initialize_brave(runtime);
  GnosisBrave::initialize_extensions([] {
    g_signal_emit_by_name(ephy_engine_session_get_default(), "extensions-changed");
  });
  return true;
}
void ephy_engine_set_automation_mode(gboolean enabled) { GnosisBrave::set_automation_mode(enabled); }
gboolean ephy_engine_prepare_shutdown() {
  if (!runtime) return true;
  ephy_engine_downloads_shutdown();
  for (auto* view : views) view->browser->shutdown();
  ephy_engine_extensions_close();
  GnosisBrave::shutdown();
  return true;
}
void ephy_engine_shutdown() {
  delete runtime; runtime = nullptr;
  ephy_engine_clear_scheme_handlers();
}
EphyEngineHistoryItem* ephy_engine_back_forward_list_get_current_item(EphyEngineHistory* h) {
  return h->current >= 0 && h->current < int(h->items->size()) ? h->items->at(h->current) : nullptr;
}
EphyEngineHistoryItem* ephy_engine_back_forward_list_get_back_item(EphyEngineHistory* h) {
  return h->current > 0 ? h->items->at(h->current-1) : nullptr;
}
EphyEngineHistoryItem* ephy_engine_back_forward_list_get_forward_item(EphyEngineHistory* h) {
  return h->current+1 < int(h->items->size()) ? h->items->at(h->current+1) : nullptr;
}
GList* ephy_engine_back_forward_list_get_back_list_with_limit(EphyEngineHistory* h, guint limit) {
  GList* list = nullptr;
  for (int i=h->current-1; i>=0 && limit--; i--) list = g_list_append(list, h->items->at(i));
  return list;
}
GList* ephy_engine_back_forward_list_get_forward_list_with_limit(EphyEngineHistory* h, guint limit) {
  GList* list = nullptr;
  for (int i=h->current+1; i<int(h->items->size()) && limit--; i++) list = g_list_append(list, h->items->at(i));
  return list;
}
const gchar* ephy_engine_back_forward_list_item_get_uri(EphyEngineHistoryItem* i) { return i->uri; }
const gchar* ephy_engine_back_forward_list_item_get_original_uri(EphyEngineHistoryItem* i) { return i->uri; }
const gchar* ephy_engine_back_forward_list_item_get_title(EphyEngineHistoryItem* i) { return i->title; }
gboolean ephy_engine_web_view_is_controlled_by_automation(EphyEngineView*) { return false; }
void ephy_engine_web_view_try_close(EphyEngineView* v) { data(v)->browser->close(); }
namespace {
struct NativeCloseCall {
  GTask* task;
  std::weak_ptr<GnosisBrave::Page> page;
  gulong cancel_handler = 0;
  bool complete = false;
  ~NativeCloseCall() { g_object_unref(task); }
};
}
void ephy_engine_web_view_check_close(EphyEngineView* view, GCancellable* cancel,
                                     GAsyncReadyCallback callback, gpointer user) {
  g_return_if_fail(EPHY_IS_ENGINE_VIEW(view));
  auto call = std::make_shared<NativeCloseCall>();
  call->task = g_task_new(view, cancel, callback, user);
  g_task_set_source_tag(call->task, reinterpret_cast<gpointer>(ephy_engine_web_view_check_close));
  if (g_task_return_error_if_cancelled(call->task)) return;
  auto page = data(view)->browser->brave_page();
  if (!page) { g_task_return_int(call->task, 1); return; }
  call->page = page;
  if (cancel) call->cancel_handler = g_cancellable_connect(cancel, G_CALLBACK(+[](GCancellable*, gpointer data) {
    auto weak = *static_cast<std::weak_ptr<NativeCloseCall>*>(data);
    g_idle_add_full(G_PRIORITY_DEFAULT, +[](gpointer data) -> gboolean {
      if (auto call = static_cast<std::weak_ptr<NativeCloseCall>*>(data)->lock(); call && !call->complete)
        if (auto page = call->page.lock()) page->cancel_close();
      return G_SOURCE_REMOVE;
    }, new std::weak_ptr<NativeCloseCall>(weak), +[](gpointer data) { delete static_cast<std::weak_ptr<NativeCloseCall>*>(data); });
  }), new std::weak_ptr<NativeCloseCall>(call), +[](gpointer data) { delete static_cast<std::weak_ptr<NativeCloseCall>*>(data); });
  page->request_close([call](bool approved, bool prompted, const std::string& error) {
    call->complete = true;
    if (call->cancel_handler) {
      g_cancellable_disconnect(g_task_get_cancellable(call->task), call->cancel_handler);
      call->cancel_handler = 0;
    }
    if (g_task_return_error_if_cancelled(call->task)) return;
    if (!error.empty()) g_task_return_new_error(call->task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", error.c_str());
    else g_task_return_int(call->task, (approved ? 1 : 0) | (prompted ? 2 : 0));
  });
}
gboolean ephy_engine_web_view_check_close_finish(EphyEngineView* view, GAsyncResult* result,
                                                 gboolean* prompted, GError** error) {
  g_return_val_if_fail(g_task_is_valid(result, view), FALSE);
  const auto flags = g_task_propagate_int(G_TASK(result), error);
  if (prompted) *prompted = flags >= 0 && (flags & 2);
  return flags >= 0 && (flags & 1);
}
gboolean ephy_engine_web_view_commit_close(EphyEngineView* view) {
  g_return_val_if_fail(EPHY_IS_ENGINE_VIEW(view), FALSE);
  if (!ephy_engine_web_view_close_is_approved(view)) return FALSE;
  // Pending tasks can retain a detached GTK widget; its document must end now.
  data(view)->close();
  return TRUE;
}
gboolean ephy_engine_web_view_close_is_approved(EphyEngineView* view) {
  g_return_val_if_fail(EPHY_IS_ENGINE_VIEW(view), FALSE);
  if (auto page = data(view)->browser->brave_page()) return page->close_is_approved();
  return TRUE;
}
gboolean ephy_engine_web_view_forward_shortcut(EphyEngineView* view, GtkEventControllerKey* controller) {
  auto page = data(view)->browser->brave_page();
  if (!page) return FALSE;
  auto* root = gtk_widget_get_root(GTK_WIDGET(view));
  auto* focus = root ? gtk_root_get_focus(root) : nullptr;
  if (!focus || (focus != page->widget() &&
      !(GNOSIS_IS_COMPOSITOR_VIEW(focus) && gtk_widget_is_ancestor(focus, page->widget())))) return FALSE;
  return gtk_event_controller_key_forward(controller, focus);
}
gboolean ephy_engine_web_view_handle_vim_key(EphyEngineView* view, guint key, GdkModifierType modifiers) {
  if (auto page=data(view)->browser->brave_page()) return page->handle_vim_key(key,modifiers);
  return false;
}
void ephy_engine_web_view_cancel_close(EphyEngineView* view) {
  g_return_if_fail(EPHY_IS_ENGINE_VIEW(view));
  if (auto page = data(view)->browser->brave_page()) page->cancel_close();
}
void ephy_engine_web_view_load_uri(EphyEngineView* v, const gchar* uri) {
  auto *view = data(v);
  view->browser->navigate(uri ? uri : "about:blank");
}
void ephy_engine_web_view_register_page_message_handler(EphyEngineView* view, const char* name) {
  g_return_if_fail(EPHY_IS_ENGINE_VIEW(view));
  g_return_if_fail(name && *name && strlen(name) <= 128);
  data(view)->page_message_handlers.insert(name);
}
void ephy_engine_web_view_unregister_page_message_handler(EphyEngineView* view, const char* name) {
  g_return_if_fail(EPHY_IS_ENGINE_VIEW(view));
  g_return_if_fail(name);
  data(view)->page_message_handlers.erase(name);
}
gboolean ephy_engine_web_view_has_native_uri(EphyEngineView* view, const char* uri) {
  g_return_val_if_fail(EPHY_IS_ENGINE_VIEW(view), false);
  if (!uri) return false;
  auto *d = data(view);
  return !d->disposed && !d->detached && !d->browser->closing && d->browser->requested_uri() == uri;
}
gboolean ephy_engine_web_view_is_current_page(EphyEngineView* view, const char* uri) {
  if (!ephy_engine_web_view_has_native_uri(view, uri)) return false;
  if (auto page = data(view)->browser->brave_page()) return page->is_internal_page(uri);
  return false;
}
gboolean ephy_engine_web_view_send_page_message(EphyEngineView* view, const char* expected_uri,
                                                const char* name, JsonNode* message) {
  g_return_val_if_fail(EPHY_IS_ENGINE_VIEW(view), false);
  if (!expected_uri || !name || !message || !ephy_engine_web_view_is_current_page(view, expected_uri)) return false;
  auto *d = data(view);
  const std::string uri = expected_uri;
  if (!uri.starts_with("ephy-about:") && !d->alternate_uris.contains(uri)) return false;
  g_autofree char *json = json_to_string(message, false);
  if (auto page = d->browser->brave_page()) return json && page->send_page_message(uri, name, json);
  return false;
}
void ephy_engine_web_view_load_alternate_html(EphyEngineView* v, const gchar* content, const gchar* content_uri, const gchar*) {
  // CDP frameNavigated splits URL fragments into a separate field. Keep the
  // unique document token inside the opaque payload so every event has the
  // same lookup key and session saving never sees the data-URL transport.
  g_autofree char *id = g_uuid_string_random();
  const std::string document = "<!--gnosis-alternate-" + std::string(id) + "-->\n" + content;
  char* encoded = g_base64_encode(reinterpret_cast<const guchar*>(document.data()), document.size());
  std::string url = "data:text/html;charset=utf-8;base64," + std::string(encoded); g_free(encoded);
  auto *d = data(v);
  // Keep the opaque data origin, but expose and save the intended page address.
  d->alternate_uris[url] = content_uri ? content_uri : "about:blank";
  d->browser->navigate(url);
  d->changed();
  if (!d->browser->private_mode && content_uri && *content_uri) {
    struct CachedIcon { GWeakRef view; std::string uri; };
    auto* pending = new CachedIcon; g_weak_ref_init(&pending->view, v); pending->uri = content_uri;
    ephy_engine_favicon_database_get_favicon(ephy_engine_favicon_database_get_default(), content_uri, nullptr,
      +[](GObject* database, GAsyncResult* result, gpointer data) {
        std::unique_ptr<CachedIcon> pending(static_cast<CachedIcon*>(data));
        auto* view = EPHY_ENGINE_VIEW(g_weak_ref_get(&pending->view)); g_weak_ref_clear(&pending->view);
        g_autoptr(GError) error = nullptr;
        auto* icon = ephy_engine_favicon_database_get_favicon_finish(EPHY_ENGINE_FAVICON_DATABASE(database), result, &error);
        if (view) {
          auto* d = ViewData::data(view);
          if (!d->disposed && !d->browser->private_mode && !d->favicon && d->visible_uri(d->browser->url) == pending->uri && icon) {
            g_set_object(&d->favicon, icon); g_object_notify(G_OBJECT(view), "favicon");
          }
          g_object_unref(view);
        }
        g_clear_object(&icon);
      }, pending);
  }
}
void ephy_engine_web_view_stop_loading(EphyEngineView* v) { if (auto page = data(v)->browser->brave_page()) page->stop(); }
gboolean ephy_engine_web_view_is_loading(EphyEngineView* v) { return data(v)->loading; }
gboolean ephy_engine_web_view_is_playing_audio(EphyEngineView* v) { return data(v)->playing_audio; }
void ephy_engine_web_view_set_is_muted(EphyEngineView* v, gboolean value) {
  auto *d = data(v);
  d->muted = value;
  if (auto page = d->browser->brave_page())
    page->command("Runtime.evaluate", "{\"expression\":" + GnosisBrave::quote(std::string("document.querySelectorAll('audio,video').forEach(e=>e.muted=") + (value ? "true)" : "false)")) + "}", {});
  g_object_notify(G_OBJECT(v), "is-muted");
}
gboolean ephy_engine_web_view_get_is_muted(EphyEngineView* v) { return data(v)->muted; }
guint64 ephy_engine_web_view_get_page_id(EphyEngineView* v) { return reinterpret_cast<guintptr>(v); }
const gchar* ephy_engine_web_view_get_title(EphyEngineView* v) { return data(v)->title.c_str(); }
void ephy_engine_web_view_reload(EphyEngineView* v) {
  auto *d = data(v);
  if (d->alternate_uris.contains(d->browser->url)) ephy_engine_web_view_load_uri(v, d->uri.c_str());
  else d->browser->reload();
}
void ephy_engine_web_view_reload_bypass_cache(EphyEngineView* v) {
  if (auto page = data(v)->browser->brave_page()) { page->reload(true); return; }
  if (data(v)->alternate_uris.contains(data(v)->browser->url)) ephy_engine_web_view_reload(v);
  else data(v)->browser->reload();
}
gdouble ephy_engine_web_view_get_estimated_load_progress(EphyEngineView* v) { return data(v)->progress; }
void ephy_engine_web_view_go_back(EphyEngineView* v) { data(v)->browser->back(); }
void ephy_engine_web_view_go_forward(EphyEngineView* v) { data(v)->browser->forward(); }
gboolean ephy_engine_web_view_can_go_back(EphyEngineView* v) { return data(v)->browser->can_back(); }
gboolean ephy_engine_web_view_can_go_forward(EphyEngineView* v) { return data(v)->browser->can_forward(); }
EphyEngineHistory* ephy_engine_web_view_get_back_forward_list(EphyEngineView* v) { return data(v)->history; }
void ephy_engine_web_view_go_to_back_forward_list_item(EphyEngineView* v, EphyEngineHistoryItem* item) {
  if (item->alternate || item->id < 0) { ephy_engine_web_view_load_uri(v, item->uri); return; }
  g_autoptr(JsonObject) args = json_object_new(); json_object_set_int_member(args, "entryId", item->id);
  data(v)->protocol->send("Page.navigateToHistoryEntry", args);
}
const gchar* ephy_engine_web_view_get_uri(EphyEngineView* v) { return data(v)->uri.empty() ? nullptr : data(v)->uri.c_str(); }
GdkTexture* ephy_engine_web_view_get_favicon(EphyEngineView* v) { return data(v)->favicon; }
const gchar* ephy_engine_web_view_get_custom_charset(EphyEngineView* v) { return data(v)->charset.empty()?nullptr:data(v)->charset.c_str(); }
void ephy_engine_web_view_set_custom_charset(EphyEngineView* v, const gchar* charset) {
  auto* d=data(v); d->charset=charset?charset:"";
  g_warning("Chromium does not expose a per-tab encoding override");
}
const EphyEnginePopupProperties* ephy_engine_web_view_get_popup_properties(EphyEngineView* v) { return &data(v)->popup_properties; }
namespace { std::string native_user_css, native_user_js; }
void ephy_engine_set_user_stylesheet(const char* source) {
  native_user_css = source ? source : "";
  GnosisBrave::set_user_content(native_user_css, native_user_js);
}
void ephy_engine_set_user_javascript(const char* source) {
  native_user_js = source ? source : "";
  GnosisBrave::set_user_content(native_user_css, native_user_js);
}
gboolean ephy_engine_web_view_show_password_manager(EphyEngineView* view) {
  if (auto page = data(view)->browser->brave_page()) { page->show_password_manager(); return true; }
  return false;
}
GtkWidget* ephy_engine_web_view_create_translation_controls(EphyEngineView* view) {
  if (auto page = data(view)->browser->brave_page()) return page->create_translation_controls();
  return nullptr;
}
void ephy_engine_web_view_set_zoom_level(EphyEngineView* v, gdouble zoom) {
  g_return_if_fail(std::isfinite(zoom));
  auto* d=data(v); d->zoom=std::clamp(zoom,.1,10.);
  if(auto page=d->browser->brave_page()) page->set_zoom(d->zoom);
  g_object_notify(G_OBJECT(v),"zoom-level");
}
gdouble ephy_engine_web_view_get_zoom_level(EphyEngineView* v) { return data(v)->zoom; }
void ephy_engine_web_view_execute_editing_command(EphyEngineView* v, const gchar* command) {
  auto* d=data(v);
  if (auto page = d->browser->brave_page()) { page->edit(command); return; }
}
EphyEngineFind* ephy_engine_web_view_get_find_controller(EphyEngineView* v) { return data(v)->find; }
namespace {
struct NativeFindReply {
  GWeakRef controller, view;
  guint64 generation, document;
  guint limit;
  bool count_only, update_count;
  NativeFindReply(EphyEngineFind* find, guint maximum, bool count, bool update)
    : generation(find->generation), document(find->view->protocol->document_epoch),
      limit(maximum), count_only(count), update_count(update) {
    g_weak_ref_init(&controller, find); g_weak_ref_init(&view, find->view->self);
  }
  ~NativeFindReply() { g_weak_ref_clear(&controller); g_weak_ref_clear(&view); }
};
void native_find(EphyEngineFind* find, bool forward, bool count_only, bool update_count, guint limit) {
  auto page = find->view->browser->brave_page();
  if (!page) return;
  auto reply = std::make_shared<NativeFindReply>(find, limit, count_only, update_count);
  page->find(find->text ? find->text : "", forward,
    !(find->options & EPHY_ENGINE_FIND_OPTIONS_CASE_INSENSITIVE), !count_only,
    [reply](JsonObject* result, const std::string& error) {
      auto* view = EPHY_ENGINE_VIEW(g_weak_ref_get(&reply->view));
      auto* find = reinterpret_cast<EphyEngineFind*>(g_weak_ref_get(&reply->controller));
      if (!view || !find) { g_clear_object(&view); g_clear_object(&find); return; }
      auto* current = data(view);
      if (!current->disposed && !current->detached && current->find == find &&
          find->generation == reply->generation && current->protocol->document_epoch == reply->document) {
        const auto total = result && error.empty() ? json_object_get_int_member_with_default(result, "count", 0) : 0;
        const auto active = result && error.empty() ? json_object_get_int_member_with_default(result, "ordinal", 0) : 0;
        const auto count = static_cast<guint>(std::clamp<gint64>(total, 0, reply->limit ? reply->limit : G_MAXUINT));
        const auto ordinal = static_cast<guint>(std::clamp<gint64>(active, 0, count));
        if (reply->count_only || reply->update_count) g_signal_emit_by_name(find, "counted-matches", count);
        if (!reply->count_only) {
          g_signal_emit_by_name(find, "search-result", count, ordinal);
          if (count) g_signal_emit_by_name(find, "found-text", count);
          else g_signal_emit_by_name(find, "failed-to-find-text");
        }
      }
      g_object_unref(find); g_object_unref(view);
    });
}
}
void ephy_engine_find_controller_search(EphyEngineFind* f,const gchar* text,guint32 options,guint limit) {
  g_free(f->text); f->text=g_strdup(text); f->options=options;
  ++f->generation;
  if(f->view->browser->brave_page()) { native_find(f, !(options&EPHY_ENGINE_FIND_OPTIONS_BACKWARDS), false, true, limit); return; }
}
void ephy_engine_find_controller_search_finish(EphyEngineFind* f) {
  ++f->generation;
  if(auto page=f->view->browser->brave_page()) { page->stop_find(); return; }
}
void ephy_engine_find_controller_search_next(EphyEngineFind* f) {
  ++f->generation;
  if(f->view->browser->brave_page()) { native_find(f, true, false, false, G_MAXUINT); return; }
}
void ephy_engine_find_controller_search_previous(EphyEngineFind* f) {
  ++f->generation;
  if(f->view->browser->brave_page()) { native_find(f, false, false, false, G_MAXUINT); return; }
}
void ephy_engine_find_controller_count_matches(EphyEngineFind* f,const gchar* text,guint32 options,guint limit) {
  if(!f->view->browser->brave_page()) { ephy_engine_find_controller_search(f,text,options,limit); return; }
  g_free(f->text); f->text=g_strdup(text); f->options=options; ++f->generation;
  native_find(f, !(options&EPHY_ENGINE_FIND_OPTIONS_BACKWARDS), true, false, limit);
}
gboolean ephy_engine_find_controller_uses_native_results(EphyEngineFind* f) { return true; }
gboolean ephy_engine_find_controller_supports_word_starts(EphyEngineFind* f) { return !ephy_engine_find_controller_uses_native_results(f); }
guint32 ephy_engine_find_controller_get_options(EphyEngineFind* f) { return f->options; }
gboolean ephy_engine_web_inspector_is_open(EphyEngineInspector* i) {
  if (auto page = i->view->browser->brave_page()) return page->devtools_open();
  return false;
}
void ephy_engine_web_inspector_show(EphyEngineInspector* i) {
  if (auto page = i->view->browser->brave_page()) { page->show_devtools(); return; }
}
void ephy_engine_web_inspector_close(EphyEngineInspector* i) { if (auto page = i->view->browser->brave_page()) page->close_devtools(); }
namespace {
class ScriptEvaluation final : public std::enable_shared_from_this<ScriptEvaluation> {
public:
  ScriptEvaluation(EphyEngineView *view, const char *script, gssize length, const char *world,
                   const char *source, GCancellable *cancel, GAsyncReadyCallback callback, gpointer user)
    : task_(g_task_new(view, cancel, callback, user)), view_(data(view)), protocol_(view_->protocol),
      script_(script, length < 0 ? strlen(script) : size_t(length)), world_(world ? world : ""),
      epoch_(protocol_->document_epoch) {
    if (source && *source) {
      g_autofree char *uri = g_uri_escape_string(source, ":/?#[]@!$&'()*+,;=%", false);
      script_ += std::string("\n//# sourceURL=") + uri;
    }
  }
  ~ScriptEvaluation() { g_object_unref(task_); }
  void start() {
    auto self = shared_from_this();
    if (auto *cancel = g_task_get_cancellable(task_)) {
      cancel_handler_ = g_cancellable_connect(cancel, G_CALLBACK(+[](GCancellable*, gpointer p) {
        // Cancellation may originate off the GTK thread, or during connect().
        g_idle_add_full(G_PRIORITY_DEFAULT, +[](gpointer p) -> gboolean {
          if (auto self = static_cast<std::weak_ptr<ScriptEvaluation>*>(p)->lock()) {
            if (!self->complete_) {
              self->protocol_->fail(self->pending_, "Operation was cancelled");
              self->fail(G_IO_ERROR_CANCELLED, "Operation was cancelled");
            }
          }
          return G_SOURCE_REMOVE;
        }, new std::weak_ptr<ScriptEvaluation>(*static_cast<std::weak_ptr<ScriptEvaluation>*>(p)),
          +[](gpointer p) { delete static_cast<std::weak_ptr<ScriptEvaluation>*>(p); });
      }), new std::weak_ptr<ScriptEvaluation>(self),
        +[](gpointer p) { delete static_cast<std::weak_ptr<ScriptEvaluation>*>(p); });
    }
    if (!ready()) return;
    protocol_->evaluations[this] = self;
    pending_ = protocol_->send("Runtime.enable", nullptr, [self](auto, const auto& error) {
      if (self->ready(error)) self->get_frame();
    });
  }
  void context_changed() {
    if (!ready()) protocol_->pending.erase(pending_);
  }
private:
  GTask *task_;
  ViewData *view_;
  std::shared_ptr<Protocol> protocol_;
  std::string script_, world_, context_;
  guint64 epoch_;
  gulong cancel_handler_ = 0;
  int pending_ = 0;
  bool complete_ = false;
  void finish() {
    complete_ = true;
    protocol_->evaluations.erase(this);
    if (cancel_handler_) {
      g_cancellable_disconnect(g_task_get_cancellable(task_), cancel_handler_);
      cancel_handler_ = 0;
    }
  }
  void fail(GIOErrorEnum code, const char *message) {
    if (complete_) return;
    finish();
    g_task_return_new_error(task_, G_IO_ERROR, code, "%s", message);
  }
  bool ready(const std::string& error = {}) {
    if (complete_) return false;
    auto *cancel = g_task_get_cancellable(task_);
    if (cancel && g_cancellable_is_cancelled(cancel)) fail(G_IO_ERROR_CANCELLED, "Operation was cancelled");
    else if (view_->disposed || view_->detached) fail(G_IO_ERROR_CLOSED, "Tab was closed or detached from its window");
    else if (protocol_->document_epoch != epoch_) fail(G_IO_ERROR_CANCELLED, "Document changed during script evaluation");
    else if (!context_.empty() && std::none_of(protocol_->contexts.begin(), protocol_->contexts.end(),
               [this](const auto& entry) { return entry.second.unique == context_; }))
      fail(G_IO_ERROR_CANCELLED, "The script execution context was destroyed");
    else if (!error.empty()) fail(G_IO_ERROR_FAILED, error.c_str());
    return !complete_;
  }
  void get_frame() {
    auto self = shared_from_this();
    pending_ = protocol_->send("Page.getFrameTree", nullptr, [self](auto reply, const auto& error) {
      if (!self->ready(error)) return;
      auto tree = reply ? json_object_get_object_member(reply, "frameTree") : nullptr;
      auto frame = tree ? json_object_get_object_member(tree, "frame") : nullptr;
      auto id = frame ? member(frame, "id") : "";
      if (id.empty()) { self->fail(G_IO_ERROR_FAILED, "Chromium did not provide the document frame"); return; }
      self->protocol_->main_frame = id;
      if (self->world_.empty()) {
        for (const auto& [number, context] : self->protocol_->contexts) {
          if (context.main && context.frame == id) { self->evaluate(context.unique); return; }
        }
        self->fail(G_IO_ERROR_FAILED, "The document execution context is unavailable");
      } else self->create_world(id);
    });
  }
  void create_world(const std::string& frame) {
    g_autoptr(JsonObject) args = json_object_new();
    json_object_set_string_member(args, "frameId", std::string(frame).c_str());
    json_object_set_string_member(args, "worldName", std::string("Gnosis page " + world_).c_str());
    json_object_set_boolean_member(args, "grantUniveralAccess", false);
    auto self = shared_from_this();
    pending_ = protocol_->send("Page.createIsolatedWorld", args, [self](auto reply, const auto& error) {
      if (!self->ready(error)) return;
      auto it = reply ? self->protocol_->contexts.find(json_object_get_int_member(reply, "executionContextId")) : self->protocol_->contexts.end();
      if (it == self->protocol_->contexts.end()) { self->fail(G_IO_ERROR_FAILED, "The isolated execution context is unavailable"); return; }
      self->evaluate(it->second.unique);
    });
  }
  void evaluate(const std::string& context) {
    if (context.empty()) { fail(G_IO_ERROR_FAILED, "Chromium did not provide a unique execution context"); return; }
    context_ = context;
    g_autoptr(JsonObject) args = json_object_new();
    json_object_set_string_member(args, "expression", std::string(script_).c_str());
    // Numeric context IDs can be reused after navigation to another process.
    json_object_set_string_member(args, "uniqueContextId", std::string(context).c_str());
    json_object_set_boolean_member(args, "returnByValue", true);
    json_object_set_boolean_member(args, "awaitPromise", true);
    auto self = shared_from_this();
    pending_ = protocol_->send("Runtime.evaluate", args, [self](auto reply, const auto& error) {
      if (!self->ready(error)) return;
      if (!reply || json_object_has_member(reply, "exceptionDetails")) {
        self->fail(G_IO_ERROR_FAILED, "JavaScript evaluation failed"); return;
      }
      auto remote = json_object_get_object_member(reply, "result");
      if (!remote || !json_object_has_member(remote, "type")) {
        self->fail(G_IO_ERROR_INVALID_DATA, "Chromium did not return a script result"); return;
      }
      if (json_object_has_member(remote, "objectId")) {
        g_autoptr(JsonObject) release = json_object_new();
        json_object_set_string_member(release, "objectId", std::string(member(remote, "objectId")).c_str());
        self->protocol_->send("Runtime.releaseObject", release);
        json_object_remove_member(remote, "objectId");
      }
      auto *value = json_object_ref(remote);
      self->finish();
      g_task_return_pointer(self->task_, value, reinterpret_cast<GDestroyNotify>(json_object_unref));
    });
  }
};
void Protocol::notify_evaluations() {
  // Chromium may destroy a document without replying to its awaited scripts.
  const auto watching = evaluations;
  for (const auto& [evaluation, weak] : watching)
    if (auto call = weak.lock()) call->context_changed();
}
}
void ephy_engine_web_view_evaluate_javascript(EphyEngineView *view, const char *script, gssize length,
                                            const char *world, const char *source, GCancellable *cancel,
                                            GAsyncReadyCallback callback, gpointer user) {
  g_return_if_fail(EPHY_IS_ENGINE_VIEW(view));
  g_return_if_fail(script);
  std::make_shared<ScriptEvaluation>(view, script, length, world, source, cancel, callback, user)->start();
}
JsonObject* ephy_engine_web_view_evaluate_javascript_finish(EphyEngineView *view, GAsyncResult *result, GError **error) {
  g_return_val_if_fail(g_task_is_valid(result, view), nullptr);
  return static_cast<JsonObject*>(g_task_propagate_pointer(G_TASK(result), error));
}
EphyEngineResource* ephy_engine_web_view_get_main_resource(EphyEngineView* v) { return data(v)->resource; }
EphyEngineInspector* ephy_engine_web_view_get_inspector(EphyEngineView* v) { return data(v)->inspector; }
const gchar* ephy_engine_web_resource_get_uri(EphyEngineResource* r) { return r->uri; }
EphyEngineResponse* ephy_engine_web_resource_get_response(EphyEngineResource* r) { return r->response; }
void ephy_engine_web_resource_get_data(EphyEngineResource* r,GCancellable* cancel,GAsyncReadyCallback cb,gpointer user) {
  auto* task=g_task_new(r,cancel,cb,user);
  if (g_task_return_error_if_cancelled(task)) { g_object_unref(task); return; }
  auto *view = EPHY_ENGINE_VIEW(g_weak_ref_get(&r->view));
  if (!view || data(view)->disposed || data(view)->resource != r) {
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CLOSED, "The resource's document is no longer active");
    g_object_unref(task);
  } else if (auto page = data(view)->browser->brave_page()) {
    page->command("Runtime.evaluate", R"({"expression":"document.documentElement.outerHTML","returnByValue":true})",
      [task](JsonObject* reply, const std::string& error) {
        auto *remote = reply ? json_object_get_object_member(reply, "result") : nullptr;
        if (!remote || !json_object_has_member(remote, "value"))
          g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", error.empty() ? "Document source unavailable" : error.c_str());
        else {
          auto html = member(remote, "value");
          g_task_return_pointer(task, g_bytes_new(html.data(), html.size()), (GDestroyNotify)g_bytes_unref);
        }
        g_object_unref(task);
      });
  }
  else unsupported(task,"Browser is not ready");
  g_clear_object(&view);
}
guchar* ephy_engine_web_resource_get_data_finish(EphyEngineResource*,GAsyncResult* result,gsize* length,GError** error) {
  auto* bytes=static_cast<GBytes*>(g_task_propagate_pointer(G_TASK(result),error));if(!bytes)return nullptr;
  auto* copy=static_cast<guchar*>(g_bytes_unref_to_data(bytes,length));return copy;
}
void ephy_engine_web_view_save_to_file(EphyEngineView* v,GFile* file,EphyEngineSaveMode,GCancellable* cancel,GAsyncReadyCallback cb,gpointer user) {
  auto* task=g_task_new(v,cancel,cb,user); g_object_ref(file);
  g_autoptr(JsonObject) args = json_object_new(); json_object_set_string_member(args, "format", "mhtml");
  data(v)->protocol->send("Page.captureSnapshot",args,[task,file](auto reply,const auto& error) {
    if(!error.empty()||!reply)g_task_return_new_error(task,G_IO_ERROR,G_IO_ERROR_FAILED,"%s",error.c_str());
    else {
      auto text=member(reply, "data"); GError* failure=nullptr;
      if(g_file_replace_contents(file,text.data(),text.size(),nullptr,false,G_FILE_CREATE_PRIVATE,nullptr,g_task_get_cancellable(task),&failure))g_task_return_boolean(task,true);
      else g_task_return_error(task,failure);
    }
    g_object_unref(file);g_object_unref(task);
  });
}
gboolean ephy_engine_web_view_get_tls_info(EphyEngineView* v,GTlsCertificate** certificate,GTlsCertificateFlags* errors) {
  if(certificate)*certificate=nullptr;if(errors)*errors=GTlsCertificateFlags(0);
  if (auto page = data(v)->browser->brave_page()) return page->tls_info(certificate, errors);
  return false;
}
gboolean ephy_engine_web_view_tls_is_secure(EphyEngineView* view) {
  if (auto page = data(view)->browser->brave_page()) return page->tls_secure();
  return true;
}
void ephy_engine_web_view_get_snapshot(EphyEngineView* v,EphyEngineSnapshotRegion region,EphyEngineSnapshotOptions,GCancellable* cancel,GAsyncReadyCallback cb,gpointer user) {
  auto* task=g_task_new(v,cancel,cb,user);
  if (g_task_return_error_if_cancelled(task)) { g_object_unref(task); return; }
  if (auto page = data(v)->browser->brave_page()) {
    page->snapshot([task](GdkTexture* texture, const std::string& error) {
      if (g_task_return_error_if_cancelled(task)) { g_object_unref(task); return; }
      if (texture) g_task_return_pointer(task, g_object_ref(texture), g_object_unref);
      else g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", error.c_str());
      g_object_unref(task);
    }, region == EPHY_ENGINE_SNAPSHOT_REGION_FULL_DOCUMENT);
    return;
  }
  auto* texture=data(v)->browser->snapshot_texture();
  if(!texture){unsupported(task,"The tab has no readable frame");return;}
  g_task_return_pointer(task,texture,g_object_unref);g_object_unref(task);
}
GdkTexture* ephy_engine_web_view_get_snapshot_finish(EphyEngineView*,GAsyncResult* r,GError** e) { return GDK_TEXTURE(g_task_propagate_pointer(G_TASK(r),e)); }
EphyEngineSessionState* ephy_engine_web_view_get_session_state(EphyEngineView* v) {
  auto* d=data(v);auto* value=g_variant_ref_sink(g_variant_new("(ss)",d->uri.c_str(),d->title.c_str()));auto* bytes=g_variant_get_data_as_bytes(value);
  auto* state=ephy_engine_web_view_session_state_new(bytes);g_bytes_unref(bytes);g_variant_unref(value);return state;
}
void ephy_engine_web_view_restore_session_state(EphyEngineView* v,EphyEngineSessionState* state) {
  auto* value=g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE("(ss)"),state->bytes,false));
  if(g_variant_is_normal_form(value)) {
    const char *uri,*title; g_variant_get(value,"(&s&s)",&uri,&title);
    auto *d = data(v);
    for (auto *item : *d->history->items) g_object_unref(item);
    d->history->items->clear();
    auto *item = reinterpret_cast<EphyEngineHistoryItem*>(g_object_new(ephy_engine_history_item_get_type(), nullptr));
    item->uri = g_strdup(uri); item->title = g_strdup(title); item->id = -1;
    d->history->items->push_back(item); d->history->current = 0;
    d->browser->url=uri; d->browser->name=title; d->changed();
    g_signal_emit_by_name(d->history, "changed", nullptr, nullptr);
  }
  g_variant_unref(value);
}
EphyEngineSessionState* ephy_engine_web_view_session_state_new(GBytes* bytes) { auto* state=new EphyEngineSessionState;g_atomic_ref_count_init(&state->refs);state->bytes=g_bytes_ref(bytes);return state; }
EphyEngineSessionState* ephy_engine_web_view_session_state_ref(EphyEngineSessionState* s) { g_atomic_ref_count_inc(&s->refs);return s; }
void ephy_engine_web_view_session_state_unref(EphyEngineSessionState* s) { if(g_atomic_ref_count_dec(&s->refs)){g_bytes_unref(s->bytes);delete s;} }
GBytes* ephy_engine_web_view_session_state_serialize(EphyEngineSessionState* s) { return g_bytes_ref(s->bytes); }
void ephy_engine_web_view_set_cors_allowlist(EphyEngineView*,const gchar* const*) { /* Internal schemes enforce their own access policy. */ }
gboolean ephy_engine_web_view_get_is_web_process_responsive(EphyEngineView* v) { return !data(v)->disposed; }
void ephy_engine_web_view_terminate_web_process(EphyEngineView* v) { data(v)->protocol->send("Page.crash",nullptr); }

std::shared_ptr<GnosisBrave::Page> ephy_engine_view_brave_page(EphyEngineView* view) { return data(view)->browser->brave_page(); }
guint64 ephy_engine_web_view_get_document_epoch(EphyEngineView* view) { return data(view)->protocol->document_epoch; }

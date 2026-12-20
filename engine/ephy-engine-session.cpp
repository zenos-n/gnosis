/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ephy-engine-session.h"
#include "ephy-engine-scheme.h"
#include "ephy-engine-settings.h"
#include "brave/browser.hpp"
#include "ephy-engine-origin.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace {
using PermissionKey = std::pair<EphyEnginePermissionKind, std::pair<std::string, std::string>>;
std::optional<PermissionKey> permission_key(EphyEnginePermissionKind kind, const char *uri, const char *top_uri) {
  if (kind != EPHY_ENGINE_PERMISSION_NOTIFICATIONS && kind != EPHY_ENGINE_PERMISSION_LOCATION &&
      kind != EPHY_ENGINE_PERMISSION_MICROPHONE && kind != EPHY_ENGINE_PERMISSION_CAMERA) return {};
  g_autoptr(EphyEngineOrigin) origin = ephy_engine_origin_new_for_uri(uri);
  if (!origin) return {};
  g_autoptr(EphyEngineOrigin) top = top_uri ? ephy_engine_origin_new_for_uri(top_uri) : nullptr;
  if (top_uri && !top) return {};
  g_autofree char *canonical = ephy_engine_origin_to_string(origin);
  g_autofree char *canonical_top = top ? ephy_engine_origin_to_string(top) : nullptr;
  return PermissionKey{kind, {canonical, canonical_top ? canonical_top : ""}};
}
struct Session {
  bool ephemeral = false;
  std::map<PermissionKey, EphyEnginePermissionState> permissions;
};
}
struct _EphyEngineSession { GObject parent; std::shared_ptr<Session> *data; };
G_DEFINE_TYPE(EphyEngineSession, ephy_engine_session, G_TYPE_OBJECT)
static void ephy_engine_session_class_init(EphyEngineSessionClass *klass) {
  g_signal_new("extensions-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
               nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
  g_signal_new("download-started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
               nullptr, nullptr, nullptr, G_TYPE_NONE, 1, EPHY_TYPE_ENGINE_DOWNLOAD);
  G_OBJECT_CLASS(klass)->finalize = +[](GObject *object) {
    auto *session = EPHY_ENGINE_SESSION(object);
    delete session->data;
    G_OBJECT_CLASS(ephy_engine_session_parent_class)->finalize(object);
  };
}
static void ephy_engine_session_init(EphyEngineSession *session) {
  session->data = new std::shared_ptr<Session>(std::make_shared<Session>());
}
EphyEngineSession *ephy_engine_session_new(gboolean ephemeral) {
  auto *session = EPHY_ENGINE_SESSION(g_object_new(EPHY_TYPE_ENGINE_SESSION, nullptr));
  (*session->data)->ephemeral = ephemeral;
  return session;
}
EphyEngineSession *ephy_engine_session_get_default() {
  static auto *session = ephy_engine_session_new(false);
  return session;
}
gboolean ephy_engine_session_is_ephemeral(EphyEngineSession *session) {
  g_return_val_if_fail(EPHY_IS_ENGINE_SESSION(session), true);
  return (*session->data)->ephemeral;
}
gboolean ephy_engine_session_set_permission(EphyEngineSession *session, EphyEnginePermissionKind kind,
  const char *uri, const char *top_uri, EphyEnginePermissionState state) {
  g_return_val_if_fail(EPHY_IS_ENGINE_SESSION(session), false);
  if (state != EPHY_ENGINE_PERMISSION_STATE_ASK && state != EPHY_ENGINE_PERMISSION_STATE_ALLOW && state != EPHY_ENGINE_PERMISSION_STATE_DENY) return false;
  auto key = permission_key(kind, uri, top_uri);
  if (!key) return false;
  auto data = *session->data;
  data->permissions[*key] = state;
  return true;
}
EphyEnginePermissionState ephy_engine_session_get_permission(EphyEngineSession *session, EphyEnginePermissionKind kind,
  const char *uri, const char *top_uri) {
  g_return_val_if_fail(EPHY_IS_ENGINE_SESSION(session), EPHY_ENGINE_PERMISSION_STATE_ASK);
  auto key = permission_key(kind, uri, top_uri);
  if (!key) return EPHY_ENGINE_PERMISSION_STATE_ASK;
  const auto& permissions = (*session->data)->permissions;
  auto it = permissions.find(*key);
  if (it == permissions.end() && top_uri) it = permissions.find({kind, {key->second.first, ""}});
  return it == permissions.end() ? EPHY_ENGINE_PERMISSION_STATE_ASK : it->second;
}
void ephy_engine_session_import_permissions(EphyEngineSession *session, const EphyEnginePermissionRecord *records, gsize count) {
  g_return_if_fail(EPHY_IS_ENGINE_SESSION(session));
  g_return_if_fail(records || !count);
  auto data = *session->data;
  if (data->ephemeral) return;
  for (gsize i = 0; i < count; ++i) {
    const auto& record = records[i];
    auto key = permission_key(record.kind, record.origin, nullptr);
    if (key && (record.state == EPHY_ENGINE_PERMISSION_STATE_ASK || record.state == EPHY_ENGINE_PERMISSION_STATE_ALLOW || record.state == EPHY_ENGINE_PERMISSION_STATE_DENY))
      data->permissions[*key] = record.state;
  }
}
void ephy_engine_session_prefetch_dns(EphyEngineSession *session, const char *host) {
  if (!host || !*host) return;
  if (ephy_engine_session_is_ephemeral(session)) return;
  g_autoptr(GResolver) resolver = g_resolver_get_default();
  g_resolver_lookup_by_name_async(resolver, host, nullptr, +[](GObject* source, GAsyncResult* result, gpointer) {
    auto *addresses = g_resolver_lookup_by_name_finish(G_RESOLVER(source), result, nullptr);
    if (addresses) g_resolver_free_addresses(addresses);
  }, nullptr);
}
namespace {
std::string cookie_json(JsonObject* object) {
  g_autoptr(JsonNode) node = json_node_new(JSON_NODE_OBJECT); json_node_set_object(node, object);
  g_autofree char* json = json_to_string(node, false); return json;
}
void native_cookie_done(GTask* task, const std::string& error) {
  if (!g_task_return_error_if_cancelled(task)) {
    if (error.empty()) g_task_return_boolean(task, true);
    else g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", error.c_str());
  }
  g_object_unref(task);
}
struct NativeCookieDeletion : std::enable_shared_from_this<NativeCookieDeletion> {
  GTask* task;
  bool private_profile;
  std::vector<std::string> cookies;
  size_t index = 0;
  ~NativeCookieDeletion() { g_object_unref(task); }
  void next() {
    if (g_task_return_error_if_cancelled(task)) return;
    if (index == cookies.size()) { g_task_return_boolean(task, true); return; }
    GnosisBrave::browser_command(private_profile, "Network.deleteCookies", cookies[index++],
      [self = shared_from_this()](JsonObject*, const std::string& error) {
        if (!error.empty()) g_task_return_new_error(self->task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", error.c_str());
        else self->next();
      });
  }
};
void native_delete_cookies(EphyEngineSession* session, GTask* task, const char* domain,
                           const char* name = nullptr, const char* path = nullptr) {
  if (!domain || !*domain || (name && (!path || !*path))) {
    native_cookie_done(task, "A cookie domain, name and path are required for selective deletion"); return;
  }
  auto deletion = std::make_shared<NativeCookieDeletion>();
  deletion->task = task; deletion->private_profile = ephy_engine_session_is_ephemeral(session);
  const std::string wanted_domain = domain ? domain : "", wanted_name = name ? name : "", wanted_path = path ? path : "";
  const bool individual = name != nullptr;
  GnosisBrave::browser_command(deletion->private_profile, "Storage.getCookies", "{}",
    [deletion, wanted_domain, wanted_name, wanted_path, individual](JsonObject* result, const std::string& error) {
      if (!error.empty()) { g_task_return_new_error(deletion->task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", error.c_str()); return; }
      auto* cookies = result ? json_object_get_array_member(result, "cookies") : nullptr;
      for (guint i = 0; cookies && i < json_array_get_length(cookies); ++i) {
        auto* cookie = json_array_get_object_element(cookies, i);
        auto str = [cookie](const char* key) { return std::string(json_object_get_string_member_with_default(cookie, key, "")); };
        if (!wanted_domain.empty() && wanted_domain != str("domain")) continue;
        if (individual && (wanted_name != str("name") || wanted_path != str("path"))) continue;
        if (json_object_get_boolean_member_with_default(cookie, "partitionKeyOpaque", false)) {
          g_task_return_new_error(deletion->task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "An opaque partition cookie cannot be deleted individually"); return;
        }
        g_autoptr(JsonObject) parameters = json_object_new();
        for (const char* key : {"name", "domain", "path"}) json_object_set_string_member(parameters, key, str(key).c_str());
        if (auto* partition = json_object_get_member(cookie, "partitionKey"))
          json_object_set_member(parameters, "partitionKey", json_node_copy(partition));
        deletion->cookies.push_back(cookie_json(parameters));
      }
      deletion->next();
    });
}
}
void ephy_engine_session_clear_website_storage(EphyEngineSession* session, const char* const* types,
                                               GCancellable* cancel, GAsyncReadyCallback callback, gpointer user) {
  auto* task = g_task_new(session, cancel, callback, user);
  if (g_task_return_error_if_cancelled(task)) { g_object_unref(task); return; }
  g_autoptr(JsonArray) array = json_array_new();
  for (unsigned i = 0; types && types[i]; ++i) json_array_add_string_element(array, types[i]);
  g_autoptr(JsonNode) node = json_node_new(JSON_NODE_ARRAY); json_node_set_array(node, array);
  g_autofree char* json = json_to_string(node, false);
  GnosisBrave::clear_website_data(ephy_engine_session_is_ephemeral(session), json,
    [task](JsonObject*, const std::string& error) { native_cookie_done(task, error); });
}
gboolean ephy_engine_session_clear_website_storage_finish(EphyEngineSession* session, GAsyncResult* result, GError** error) {
  g_return_val_if_fail(g_task_is_valid(result, session), false);
  return g_task_propagate_boolean(G_TASK(result), error);
}
void ephy_engine_session_get_cookies(EphyEngineSession *session, const char *uri, GCancellable *cancel, GAsyncReadyCallback callback, gpointer user) {
  auto *task = g_task_new(session, cancel, callback, user);
    if (g_task_return_error_if_cancelled(task)) { g_object_unref(task); return; }
    const std::string filter = uri ? uri : "";
    GnosisBrave::browser_command(ephy_engine_session_is_ephemeral(session), "Storage.getCookies", "{}",
      [task, filter](JsonObject* result, const std::string& error) {
        if (!error.empty()) { native_cookie_done(task, error); return; }
        GList* list = nullptr;
        g_autoptr(GUri) uri = filter.empty() ? nullptr : g_uri_parse(filter.c_str(), G_URI_FLAGS_PARSE_RELAXED, nullptr);
        auto* cookies = result ? json_object_get_array_member(result, "cookies") : nullptr;
        for (guint i = 0; cookies && i < json_array_get_length(cookies); ++i) {
          auto* value = json_array_get_object_element(cookies, i);
          auto* cookie = soup_cookie_new(json_object_get_string_member(value, "name"), json_object_get_string_member(value, "value"),
            json_object_get_string_member(value, "domain"), json_object_get_string_member(value, "path"), -1);
          if (!cookie) continue;
          soup_cookie_set_secure(cookie, json_object_get_boolean_member_with_default(value, "secure", false));
          soup_cookie_set_http_only(cookie, json_object_get_boolean_member_with_default(value, "httpOnly", false));
          const char* same_site = json_object_get_string_member_with_default(value, "sameSite", "None");
          soup_cookie_set_same_site_policy(cookie, !strcmp(same_site,"Strict") ? SOUP_SAME_SITE_POLICY_STRICT :
            !strcmp(same_site,"Lax") ? SOUP_SAME_SITE_POLICY_LAX : SOUP_SAME_SITE_POLICY_NONE);
          const double expires = json_object_get_double_member_with_default(value, "expires", -1);
          if (expires > 0) { auto* date = g_date_time_new_from_unix_utc((gint64)expires); soup_cookie_set_expires(cookie, date); g_date_time_unref(date); }
          if (!filter.empty() && (!uri || !soup_cookie_applies_to_uri(cookie, uri))) soup_cookie_free(cookie);
          else list = g_list_prepend(list, cookie);
        }
        list = g_list_reverse(list);
        if (g_task_return_error_if_cancelled(task)) g_list_free_full(list, (GDestroyNotify)soup_cookie_free);
        else g_task_return_pointer(task, list, +[](gpointer value) { g_list_free_full(static_cast<GList*>(value), (GDestroyNotify)soup_cookie_free); });
        g_object_unref(task);
      });
}
GList *ephy_engine_session_get_cookies_finish(EphyEngineSession *session, GAsyncResult *result, GError **error) {
  g_return_val_if_fail(g_task_is_valid(result, session), nullptr);
  return static_cast<GList*>(g_task_propagate_pointer(G_TASK(result), error));
}
void ephy_engine_session_add_cookie(EphyEngineSession *session, SoupCookie *source, GCancellable *cancel, GAsyncReadyCallback callback, gpointer user) {
  auto *task = g_task_new(session, cancel, callback, user);
    if (g_task_return_error_if_cancelled(task)) { g_object_unref(task); return; }
    g_autoptr(JsonObject) cookie = json_object_new();
    for (auto [key, value] : {std::pair{"name",soup_cookie_get_name(source)}, {"value",soup_cookie_get_value(source)},
      {"domain",soup_cookie_get_domain(source)}, {"path",soup_cookie_get_path(source)}})
      json_object_set_string_member(cookie, key, value ? value : "");
    json_object_set_boolean_member(cookie, "secure", soup_cookie_get_secure(source));
    json_object_set_boolean_member(cookie, "httpOnly", soup_cookie_get_http_only(source));
    auto same_site = soup_cookie_get_same_site_policy(source);
    if (same_site != SOUP_SAME_SITE_POLICY_NONE || soup_cookie_get_secure(source))
      json_object_set_string_member(cookie, "sameSite", same_site == SOUP_SAME_SITE_POLICY_STRICT ? "Strict" : same_site == SOUP_SAME_SITE_POLICY_LAX ? "Lax" : "None");
    if (auto* expires = soup_cookie_get_expires(source)) json_object_set_double_member(cookie, "expires", g_date_time_to_unix(expires));
    GnosisBrave::browser_command(ephy_engine_session_is_ephemeral(session), "Storage.setCookies", "{\"cookies\":[" + cookie_json(cookie) + "]}",
      [task](JsonObject*, const std::string& error) { native_cookie_done(task, error); });
}
gboolean ephy_engine_session_add_cookie_finish(EphyEngineSession *session, GAsyncResult *result, GError **error) {
  g_return_val_if_fail(g_task_is_valid(result, session), false);
  return g_task_propagate_boolean(G_TASK(result), error);
}
void ephy_engine_session_delete_cookie(EphyEngineSession *session, SoupCookie *cookie, GCancellable *cancel, GAsyncReadyCallback callback, gpointer user) {
  auto *task = g_task_new(session, cancel, callback, user);
    native_delete_cookies(session, task, soup_cookie_get_domain(cookie), soup_cookie_get_name(cookie), soup_cookie_get_path(cookie)); return;
}
gboolean ephy_engine_session_delete_cookie_finish(EphyEngineSession *session, GAsyncResult *result, GError **error) {
  g_return_val_if_fail(g_task_is_valid(result, session), false);
  return g_task_propagate_boolean(G_TASK(result), error);
}
void ephy_engine_session_clear_cookies(EphyEngineSession *session, const char *domain, GCancellable *cancel, GAsyncReadyCallback callback, gpointer user) {
  g_return_if_fail(EPHY_IS_ENGINE_SESSION(session));
  auto *task = g_task_new(session, cancel, callback, user);
  if (domain && !*domain) {
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Cookie domain must not be empty");
    g_object_unref(task); return;
  }
    if (g_task_return_error_if_cancelled(task)) { g_object_unref(task); return; }
    if (domain) native_delete_cookies(session, task, domain);
    else GnosisBrave::browser_command(ephy_engine_session_is_ephemeral(session), "Storage.clearCookies", "{}",
      [task](JsonObject*, const std::string& error) { native_cookie_done(task, error); });
}
gboolean ephy_engine_session_clear_cookies_finish(EphyEngineSession *session, GAsyncResult *result, GError **error) {
  g_return_val_if_fail(g_task_is_valid(result, session), false);
  return g_task_propagate_boolean(G_TASK(result), error);
}
void ephy_engine_session_clear_cache(EphyEngineSession *session, GCancellable *cancel, GAsyncReadyCallback callback, gpointer user) {
  g_return_if_fail(EPHY_IS_ENGINE_SESSION(session));
  auto *task = g_task_new(session, cancel, callback, user);
  if (g_task_return_error_if_cancelled(task)) { g_object_unref(task); return; }
    GnosisBrave::browser_command(ephy_engine_session_is_ephemeral(session), "Network.clearBrowserCache", "{}",
      [task](JsonObject*, const std::string& error) { native_cookie_done(task, error); });
}
gboolean ephy_engine_session_clear_cache_finish(EphyEngineSession *session, GAsyncResult *result, GError **error) {
  g_return_val_if_fail(g_task_is_valid(result, session), false);
  return g_task_propagate_boolean(G_TASK(result), error);
}

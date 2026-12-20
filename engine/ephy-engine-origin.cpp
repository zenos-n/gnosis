/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ephy-engine-origin.h"
#include <string>

struct _EphyEngineOrigin {
  gatomicrefcount refs;
  std::string scheme, host, serialized;
  guint16 port;
};
EphyEngineOrigin *ephy_engine_origin_new_for_uri(const char *uri) {
  if (!uri) return nullptr;
  std::string url(uri);
  // Blob and filesystem documents inherit the embedded URL's origin.
  if (g_ascii_strncasecmp(uri, "blob:", 5) == 0) url.erase(0, 5);
  else if (g_ascii_strncasecmp(uri, "filesystem:", 11) == 0) url.erase(0, 11);
  g_autoptr(GUri) parsed = g_uri_parse(url.c_str(), G_URI_FLAGS_ENCODED, nullptr);
  if (!parsed || !g_uri_get_host(parsed) || !*g_uri_get_host(parsed)) return nullptr;
  std::string scheme = g_uri_get_scheme(parsed);
  if (scheme != "https" && scheme != "http" && scheme != "ws" && scheme != "wss" && scheme != "ftp")
    return nullptr;
  g_autofree char *host = g_ascii_strdown(g_uri_get_host(parsed), -1);
  int port = g_uri_get_port(parsed);
  if ((port == 443 && (scheme == "https" || scheme == "wss")) ||
      (port == 80 && (scheme == "http" || scheme == "ws")) ||
      (port == 21 && scheme == "ftp")) port = -1;
  g_autofree char *serialized = g_uri_join(G_URI_FLAGS_NONE, scheme.c_str(), nullptr, host, port, "", nullptr, nullptr);
  auto *origin = new EphyEngineOrigin;
  g_atomic_ref_count_init(&origin->refs);
  origin->scheme = scheme;
  origin->host = host;
  origin->serialized = serialized;
  origin->port = port < 0 ? 0 : port;
  return origin;
}
EphyEngineOrigin *ephy_engine_origin_new(const char *scheme, const char *host, guint16 port) {
  if (!scheme || !host || !*host) return nullptr;
  std::string hostname(host);
  if (hostname.find(':') != std::string::npos && hostname.front() != '[') hostname = "[" + hostname + "]";
  return ephy_engine_origin_new_for_uri((std::string(scheme) + "://" + hostname + (port ? ":" + std::to_string(port) : "") + "/").c_str());
}
EphyEngineOrigin *ephy_engine_origin_ref(EphyEngineOrigin *origin) {
  g_return_val_if_fail(origin, nullptr);
  g_atomic_ref_count_inc(&origin->refs);
  return origin;
}
void ephy_engine_origin_unref(EphyEngineOrigin *origin) {
  if (origin && g_atomic_ref_count_dec(&origin->refs)) delete origin;
}
const char *ephy_engine_origin_get_protocol(EphyEngineOrigin *origin) { return origin ? origin->scheme.c_str() : nullptr; }
const char *ephy_engine_origin_get_host(EphyEngineOrigin *origin) { return origin ? origin->host.c_str() : nullptr; }
guint16 ephy_engine_origin_get_port(EphyEngineOrigin *origin) { return origin ? origin->port : 0; }
char *ephy_engine_origin_to_string(EphyEngineOrigin *origin) { return origin ? g_strdup(origin->serialized.c_str()) : nullptr; }

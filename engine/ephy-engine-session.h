/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <gio/gio.h>
#include <libsoup/soup.h>
#include "ephy-engine-download.h"
#include "ephy-engine-permission.h"

G_BEGIN_DECLS
#define EPHY_TYPE_ENGINE_SESSION (ephy_engine_session_get_type())
G_DECLARE_FINAL_TYPE(EphyEngineSession, ephy_engine_session, EPHY, ENGINE_SESSION, GObject)
EphyEngineSession *ephy_engine_session_new(gboolean ephemeral);
EphyEngineSession *ephy_engine_session_get_default(void);
gboolean ephy_engine_session_is_ephemeral(EphyEngineSession *);
void ephy_engine_session_clear_website_storage(EphyEngineSession *, const char *const *types,
                                               GCancellable *, GAsyncReadyCallback, gpointer);
gboolean ephy_engine_session_clear_website_storage_finish(EphyEngineSession *, GAsyncResult *, GError **);

typedef struct {
  EphyEnginePermissionKind kind;
  const char *origin;
  EphyEnginePermissionState state;
} EphyEnginePermissionRecord;
/* UI-thread APIs. A NULL top origin means wildcard scope when setting and the
 * wildcard scope when querying. Unsupported kinds and opaque origins cannot be set. */
gboolean ephy_engine_session_set_permission(EphyEngineSession *, EphyEnginePermissionKind,
  const char *origin, const char *top_origin, EphyEnginePermissionState);
EphyEnginePermissionState ephy_engine_session_get_permission(EphyEngineSession *, EphyEnginePermissionKind,
  const char *origin, const char *top_origin);
void ephy_engine_session_import_permissions(EphyEngineSession *, const EphyEnginePermissionRecord *, gsize count);
void ephy_engine_session_clear_cache(EphyEngineSession *, GCancellable *, GAsyncReadyCallback, gpointer);
gboolean ephy_engine_session_clear_cache_finish(EphyEngineSession *, GAsyncResult *, GError **);
void ephy_engine_session_prefetch_dns(EphyEngineSession *, const char *host);
void ephy_engine_session_get_cookies(EphyEngineSession *, const char *uri, GCancellable *, GAsyncReadyCallback, gpointer);
GList *ephy_engine_session_get_cookies_finish(EphyEngineSession *, GAsyncResult *, GError **);
void ephy_engine_session_add_cookie(EphyEngineSession *, SoupCookie *, GCancellable *, GAsyncReadyCallback, gpointer);
gboolean ephy_engine_session_add_cookie_finish(EphyEngineSession *, GAsyncResult *, GError **);
void ephy_engine_session_delete_cookie(EphyEngineSession *, SoupCookie *, GCancellable *, GAsyncReadyCallback, gpointer);
gboolean ephy_engine_session_delete_cookie_finish(EphyEngineSession *, GAsyncResult *, GError **);
/* A NULL domain clears all cookies in this session, including partitioned cookies. */
void ephy_engine_session_clear_cookies(EphyEngineSession *, const char *domain, GCancellable *, GAsyncReadyCallback, gpointer);
gboolean ephy_engine_session_clear_cookies_finish(EphyEngineSession *, GAsyncResult *, GError **);
G_END_DECLS

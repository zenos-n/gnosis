/* SPDX-License-Identifier: GPL-3.0-or-later
 * Present embedded-browser notifications and portal file pickers with the
 * GTK shell's identity and parent. Keep native payloads and callbacks intact.
 */
#define _GNU_SOURCE
#include <dbus/dbus.h>
#include <dlfcn.h>
#include <glib.h>
#include <stdlib.h>
#include <string.h>

/* ZenOS binds shared directories into a private home at startup. The
 * desktop picker, however, returns host paths, including new files directly
 * under HOME. Resolve only explicit OpenFile results via the read-only view.
 * Keep SaveFile, other portals and ordinary file access untouched. */
static GMutex picker_lock;
static GHashTable *open_requests;
static dbus_int32_t response_slot = -1;

static void remember_picker(DBusMessage *request) {
  if (!g_getenv("ZENOS_REAL_HOME") ||
      !dbus_message_is_method_call(request, "org.freedesktop.portal.FileChooser", "OpenFile"))
    return;
  DBusMessageIter args, options;
  const char *token = NULL;
  if (!dbus_message_iter_init(request, &args) || !dbus_message_iter_next(&args) ||
      !dbus_message_iter_next(&args)) return;
  dbus_message_iter_recurse(&args, &options);
  while (dbus_message_iter_get_arg_type(&options) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter entry, value;
    const char *key;
    dbus_message_iter_recurse(&options, &entry);
    dbus_message_iter_get_basic(&entry, &key);
    if (!dbus_message_iter_next(&entry)) return;
    dbus_message_iter_recurse(&entry, &value);
    if (!strcmp(key, "directory") && dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_BOOLEAN) {
      dbus_bool_t directory;
      dbus_message_iter_get_basic(&value, &directory);
      if (directory) return;
    }
    if (!strcmp(key, "handle_token") && dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_STRING)
      dbus_message_iter_get_basic(&value, &token);
    dbus_message_iter_next(&options);
  }
  if (!token || !*token) return;
  g_mutex_lock(&picker_lock);
  if (!open_requests) open_requests = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  /* A crashed portal may never send a response. Bound stale tokens. */
  if (g_hash_table_size(open_requests) >= 128) g_hash_table_remove_all(open_requests);
  g_hash_table_add(open_requests, g_strdup(token));
  g_mutex_unlock(&picker_lock);
}

static char *picker_uri(const char *uri) {
  const char *home = g_getenv("HOME"), *real = g_getenv("ZENOS_REAL_HOME");
  if (!home || !real || !g_str_has_prefix(uri, "file:///")) return NULL;
  g_autofree char *expected = g_build_filename(home, ".realhome", NULL);
  if (strcmp(real, expected)) return NULL;
  g_autofree char *path = g_filename_from_uri(uri, NULL, NULL);
  if (!path) return NULL;
  g_autofree char *dir = g_path_get_dirname(path);
  const char *name = strrchr(path, '/');
  if (strcmp(dir, home) || !name || !name[1] || name[1] == '.') return NULL;
  g_autofree char *target = g_build_filename(real, name + 1, NULL);
  return g_filename_to_uri(target, NULL, NULL);
}

static dbus_bool_t copy_uris(DBusMessageIter *entry, DBusMessageIter *output) {
  DBusMessageIter variant, array, out_variant, out_array;
  dbus_message_iter_recurse(entry, &variant);
  if (dbus_message_iter_get_arg_type(&variant) != DBUS_TYPE_ARRAY ||
      dbus_message_iter_get_element_type(&variant) != DBUS_TYPE_STRING) return FALSE;
  dbus_message_iter_recurse(&variant, &array);
  if (!dbus_message_iter_open_container(output, DBUS_TYPE_VARIANT, "as", &out_variant) ||
      !dbus_message_iter_open_container(&out_variant, DBUS_TYPE_ARRAY, "s", &out_array)) return FALSE;
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_STRING) {
    const char *uri;
    dbus_message_iter_get_basic(&array, &uri);
    g_autofree char *mapped = picker_uri(uri);
    if (mapped) uri = mapped;
    if (!dbus_message_iter_append_basic(&out_array, DBUS_TYPE_STRING, &uri)) return FALSE;
    dbus_message_iter_next(&array);
  }
  return dbus_message_iter_close_container(&out_variant, &out_array) &&
         dbus_message_iter_close_container(output, &out_variant);
}

typedef enum { PLAIN, NOTIFICATION, PICKER } CopyMode;
static dbus_bool_t copy_value(DBusMessageIter *from, DBusMessageIter *to, const char *replacement, unsigned depth, CopyMode mode) {
  if (depth > 32) return FALSE;
  int type = dbus_message_iter_get_arg_type(from);
  if (replacement && type == DBUS_TYPE_STRING)
    return dbus_message_iter_append_basic(to, type, &replacement);
  if (dbus_type_is_basic(type)) {
    DBusBasicValue value;
    dbus_message_iter_get_basic(from, &value);
    return dbus_message_iter_append_basic(to, type, &value);
  }
  if (type != DBUS_TYPE_ARRAY && type != DBUS_TYPE_VARIANT && type != DBUS_TYPE_STRUCT && type != DBUS_TYPE_DICT_ENTRY)
    return FALSE;
  DBusMessageIter input, output;
  dbus_message_iter_recurse(from, &input);
  char *signature = NULL;
  const char *contained = NULL;
  if (type == DBUS_TYPE_ARRAY) {
    signature = dbus_message_iter_get_signature(from); contained = signature ? signature + 1 : NULL;
  } else if (type == DBUS_TYPE_VARIANT) {
    signature = dbus_message_iter_get_signature(&input); contained = signature;
  }
  if (!dbus_message_iter_open_container(to, type, contained, &output)) { dbus_free(signature); return FALSE; }
  dbus_free(signature);
  const char *key = NULL;
  unsigned index = 0;
  while (dbus_message_iter_get_arg_type(&input) != DBUS_TYPE_INVALID) {
    if (type == DBUS_TYPE_DICT_ENTRY && !index && dbus_message_iter_get_arg_type(&input) == DBUS_TYPE_STRING)
      dbus_message_iter_get_basic(&input, &key);
    dbus_bool_t ok;
    if (mode == PICKER && depth == 1 && index == 1 && key && !strcmp(key, "uris")) {
      ok = copy_uris(&input, &output);
    } else if (mode == NOTIFICATION && type == DBUS_TYPE_DICT_ENTRY && index == 1 && key && !strcmp(key, "desktop-entry") &&
        dbus_message_iter_get_arg_type(&input) == DBUS_TYPE_VARIANT) {
      DBusMessageIter value;
      const char *application = "com.neg-zero.Gnosis";
      ok = dbus_message_iter_open_container(&output, DBUS_TYPE_VARIANT, "s", &value) &&
           dbus_message_iter_append_basic(&value, DBUS_TYPE_STRING, &application) &&
           dbus_message_iter_close_container(&output, &value);
    } else ok = copy_value(&input, &output, NULL, depth + 1, mode);
    if (!ok) { dbus_message_iter_abandon_container(to, &output); return FALSE; }
    ++index;
    if (!dbus_message_iter_next(&input)) break;
  }
  return dbus_message_iter_close_container(to, &output);
}

/* Chromium reads signals through libdbus iterators. Keep the translated
 * message alive exactly as long as its original, including repeated reads. */
typedef dbus_bool_t (*InitIter)(DBusMessage *, DBusMessageIter *);
static void release_response(void *p) { dbus_message_unref(p); }

dbus_bool_t dbus_message_iter_init(DBusMessage *message, DBusMessageIter *iter) {
  InitIter init = (InitIter)dlsym(RTLD_NEXT, "dbus_message_iter_init");
  if (!dbus_message_is_signal(message, "org.freedesktop.portal.Request", "Response") ||
      !dbus_message_has_signature(message, "ua{sv}")) return init(message, iter);
  const char *path = dbus_message_get_path(message);
  if (!path || !g_str_has_prefix(path, "/org/freedesktop/portal/desktop/request/"))
    return init(message, iter);
  g_mutex_lock(&picker_lock);
  DBusMessage *copy = response_slot < 0 ? NULL : dbus_message_get_data(message, response_slot);
  if (!copy && open_requests && g_hash_table_remove(open_requests, strrchr(path, '/') + 1)) {
    DBusMessageIter input, output;
    dbus_uint32_t status;
    init(message, &input);
    dbus_message_iter_get_basic(&input, &status);
    if (!status && (response_slot >= 0 || dbus_message_allocate_data_slot(&response_slot))) {
      copy = dbus_message_new_signal(path, "org.freedesktop.portal.Request", "Response");
      if (copy) {
        dbus_message_iter_init_append(copy, &output);
        if (!dbus_message_iter_append_basic(&output, DBUS_TYPE_UINT32, &status) ||
            !dbus_message_iter_next(&input) || !copy_value(&input, &output, NULL, 0, PICKER) ||
            !dbus_message_set_data(message, response_slot, copy, release_response)) {
          dbus_message_unref(copy);
          copy = NULL;
        }
      }
    }
  }
  g_mutex_unlock(&picker_lock);
  return init(copy ? copy : message, iter);
}

extern int gnosis_adapter_enabled(const char *id);
static DBusMessage *notification_message(DBusMessage *source) {
  if (!gnosis_adapter_enabled("notifications")) return NULL;
  if (!dbus_message_is_method_call(source, "org.freedesktop.Notifications", "Notify") ||
      !dbus_message_has_path(source, "/org/freedesktop/Notifications")) return NULL;
  DBusMessageIter input, output;
  const char *name = NULL;
  if (!dbus_message_iter_init(source, &input) || dbus_message_iter_get_arg_type(&input) != DBUS_TYPE_STRING) return NULL;
  dbus_message_iter_get_basic(&input, &name);
  if (!name || (strcmp(name,"Brave") && strcmp(name,"Brave Browser"))) return NULL;
  DBusMessage *message = dbus_message_new_method_call(dbus_message_get_destination(source),
    dbus_message_get_path(source), dbus_message_get_interface(source), dbus_message_get_member(source));
  if (!message) return NULL;
  dbus_message_set_auto_start(message, dbus_message_get_auto_start(source));
  dbus_message_set_no_reply(message, dbus_message_get_no_reply(source));
  dbus_message_iter_init_append(message, &output);
  unsigned index = 0;
  do {
    const char *replacement = index == 0 ? "Gnosis" : NULL;
    if (index == 2 && dbus_message_iter_get_arg_type(&input) == DBUS_TYPE_STRING) {
      const char *icon = NULL;
      dbus_message_iter_get_basic(&input, &icon);
      if (icon && (!*icon || !strcmp(icon,"brave-browser") || !strcmp(icon,"brave"))) {
        replacement = getenv("GNOSIS_NOTIFICATION_ICON");
        if (!replacement || !*replacement) replacement = "com.neg-zero.Gnosis";
      }
    }
    if (!copy_value(&input, &output, replacement, 0, NOTIFICATION)) { dbus_message_unref(message); return NULL; }
    ++index;
  } while (dbus_message_iter_next(&input));
  return message;
}

extern char *gnosis_portal_parent(void);
static DBusMessage *portal_message(DBusMessage *source) {
  if (!dbus_message_has_destination(source, "org.freedesktop.portal.Desktop") ||
      !dbus_message_has_path(source, "/org/freedesktop/portal/desktop") ||
      !(dbus_message_is_method_call(source, "org.freedesktop.portal.FileChooser", "OpenFile") ||
        dbus_message_is_method_call(source, "org.freedesktop.portal.FileChooser", "SaveFile") ||
        dbus_message_is_method_call(source, "org.freedesktop.portal.FileChooser", "SaveFiles")) ||
      !dbus_message_has_signature(source, "ssa{sv}")) return NULL;
  remember_picker(source);
  g_autofree char *parent = gnosis_portal_parent();
  if (!parent || !*parent) return NULL;
  DBusMessage *message = dbus_message_new_method_call(dbus_message_get_destination(source),
    dbus_message_get_path(source), dbus_message_get_interface(source), dbus_message_get_member(source));
  if (!message) return NULL;
  dbus_message_set_auto_start(message, dbus_message_get_auto_start(source));
  dbus_message_set_no_reply(message, dbus_message_get_no_reply(source));
  DBusMessageIter input, output;
  dbus_message_iter_init(source, &input); dbus_message_iter_init_append(message, &output);
  unsigned index = 0;
  do {
    if (!copy_value(&input, &output, index++ == 0 ? parent : NULL, 0, PLAIN)) {
      dbus_message_unref(message); return NULL;
    }
  } while (dbus_message_iter_next(&input));
  return message;
}

static DBusMessage *presentation_message(DBusMessage *source) {
  DBusMessage *message = portal_message(source);
  return message ? message : notification_message(source);
}

dbus_bool_t dbus_connection_send_with_reply(DBusConnection *connection, DBusMessage *message,
                                            DBusPendingCall **pending, int timeout) {
  typedef dbus_bool_t (*Send)(DBusConnection *, DBusMessage *, DBusPendingCall **, int);
  Send real = (Send)dlsym(RTLD_NEXT,"dbus_connection_send_with_reply");
  DBusMessage *replacement = presentation_message(message);
  dbus_bool_t result = real(connection, replacement ? replacement : message, pending, timeout);
  if (replacement) { dbus_message_set_serial(message, dbus_message_get_serial(replacement)); dbus_message_unref(replacement); }
  return result;
}

dbus_bool_t dbus_connection_send(DBusConnection *connection, DBusMessage *message, dbus_uint32_t *serial) {
  typedef dbus_bool_t (*Send)(DBusConnection *, DBusMessage *, dbus_uint32_t *);
  Send real = (Send)dlsym(RTLD_NEXT,"dbus_connection_send");
  DBusMessage *replacement = presentation_message(message);
  dbus_bool_t result = real(connection, replacement ? replacement : message, serial);
  if (replacement) { dbus_message_set_serial(message, dbus_message_get_serial(replacement)); dbus_message_unref(replacement); }
  return result;
}

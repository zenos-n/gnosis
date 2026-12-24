/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <string.h>
#include <glib.h>
static const char *parent = "wayland:real-gtk-window";
int gnosis_adapter_enabled(const char *id) { (void)id; return 1; }
char *gnosis_portal_parent(void) { return g_strdup(parent); }
#include "native-notifications.c"
static void option(DBusMessageIter *options, const char *key, const char *str) {
  DBusMessageIter entry, value;
  assert(dbus_message_iter_open_container(options, DBUS_TYPE_DICT_ENTRY, NULL, &entry));
  assert(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key));
  assert(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &value));
  assert(dbus_message_iter_append_basic(&value, DBUS_TYPE_STRING, &str));
  assert(dbus_message_iter_close_container(&entry, &value));
  assert(dbus_message_iter_close_container(options, &entry));
}

static void test_picker(const char *method, unsigned status, const char *response_token, gboolean translate) {
  DBusMessage *request = dbus_message_new_method_call("org.freedesktop.portal.Desktop",
    "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser", method);
  DBusMessageIter args, options, entry, value, array;
  const char *empty = "", *key = "uris";
  dbus_message_iter_init_append(request, &args);
  dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &empty);
  dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &empty);
  dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &options);
  option(&options, "handle_token", "pick");
  dbus_message_iter_close_container(&args, &options);
  DBusMessage *outgoing = portal_message(request);
  assert(outgoing);
  dbus_message_unref(outgoing);
  dbus_message_unref(request);

  g_autofree char *path = g_strconcat("/org/freedesktop/portal/desktop/request/1_55/", response_token, NULL);
  DBusMessage *response = dbus_message_new_signal(path, "org.freedesktop.portal.Request", "Response");
  const char *uris[] = {"file:///test/home/new%20file.jpg", "file:///test/home/Documents/scan.pdf",
                        "file:///test/home/.private", "file:///tmp/test", "file:///test/home/../other"};
  dbus_message_iter_init_append(response, &args);
  dbus_message_iter_append_basic(&args, DBUS_TYPE_UINT32, &status);
  dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &options);
  dbus_message_iter_open_container(&options, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
  dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
  dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as", &value);
  dbus_message_iter_open_container(&value, DBUS_TYPE_ARRAY, "s", &array);
  for (unsigned i = 0; i < G_N_ELEMENTS(uris); ++i)
    dbus_message_iter_append_basic(&array, DBUS_TYPE_STRING, &uris[i]);
  dbus_message_iter_close_container(&value, &array);
  dbus_message_iter_close_container(&entry, &value);
  dbus_message_iter_close_container(&options, &entry);
  option(&options, "other", uris[0]);
  dbus_message_iter_close_container(&args, &options);
  dbus_message_lock(response);
  for (int pass = 0; pass < 2; ++pass) {
    const char *actual;
    assert(dbus_message_iter_init(response, &args));
    assert(dbus_message_iter_next(&args));
    dbus_message_iter_recurse(&args, &options);
    dbus_message_iter_recurse(&options, &entry);
    dbus_message_iter_next(&entry);
    dbus_message_iter_recurse(&entry, &value);
    dbus_message_iter_recurse(&value, &array);
    for (unsigned i = 0; i < G_N_ELEMENTS(uris); ++i) {
      dbus_message_iter_get_basic(&array, &actual);
      assert(!strcmp(actual, !i && translate ? "file:///test/home/.realhome/new%20file.jpg" : uris[i]));
      dbus_message_iter_next(&array);
    }
    assert(dbus_message_iter_next(&options));
    dbus_message_iter_recurse(&options, &entry);
    dbus_message_iter_next(&entry);
    dbus_message_iter_recurse(&entry, &value);
    dbus_message_iter_get_basic(&value, &actual);
    assert(!strcmp(actual, uris[0]));
  }
  dbus_message_unref(response);
}

int main(void) {
  g_setenv("HOME", "/test/home", TRUE);
  g_setenv("ZENOS_REAL_HOME", "/test/home/.realhome", TRUE);
  test_picker("SaveFile", 0, "pick", FALSE);
  test_picker("OpenFile", 1, "pick", FALSE);
  test_picker("OpenFile", 0, "other", FALSE);
  test_picker("OpenFile", 0, "pick", TRUE);
  g_unsetenv("ZENOS_REAL_HOME");
  test_picker("OpenFile", 0, "pick", FALSE);
  g_print("PORTAL_OPEN_PASS mixed URIs, cancellation, save, repeated reads and ordinary homes\n");
  for (unsigned method = 0; method < 3; ++method) {
    const char *methods[] = {"OpenFile", "SaveFile", "SaveFiles"};
    DBusMessage *source = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser", methods[method]);
    DBusMessageIter args, options, entry, value;
    dbus_message_iter_init_append(source, &args);
    const char *empty = "", *title = "Choose a directory";
    dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &empty);
    dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &title);
    dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &options);
    for (unsigned i = 0; i < 2; ++i) {
      const char *key = i ? "directory" : "modal"; dbus_bool_t yes = TRUE;
      dbus_message_iter_open_container(&options, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
      dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
      dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &value);
      dbus_message_iter_append_basic(&value, DBUS_TYPE_BOOLEAN, &yes);
      dbus_message_iter_close_container(&entry, &value);
      dbus_message_iter_close_container(&options, &entry);
    }
    dbus_message_iter_close_container(&args, &options);
    DBusMessage *copy = portal_message(source); assert(copy);
    const char *actual;
    dbus_message_iter_init(copy, &args); dbus_message_iter_get_basic(&args, &actual);
    assert(!strcmp(actual, parent));
    dbus_message_iter_next(&args); dbus_message_iter_get_basic(&args, &actual); assert(!strcmp(actual, title));
    dbus_message_iter_next(&args); dbus_message_iter_recurse(&args, &options);
    for (unsigned i = 0; i < 2; ++i) {
      dbus_message_iter_recurse(&options, &entry); dbus_message_iter_get_basic(&entry, &actual);
      assert(!strcmp(actual, i ? "directory" : "modal"));
      dbus_message_iter_next(&entry); dbus_message_iter_recurse(&entry, &value);
      dbus_bool_t yes = FALSE; dbus_message_iter_get_basic(&value, &yes); assert(yes);
      dbus_message_iter_next(&options);
    }
    assert(dbus_message_has_signature(copy, "ssa{sv}"));
    dbus_message_unref(copy);
    parent = ""; assert(!portal_message(source)); parent = "wayland:real-gtk-window";
    dbus_message_unref(source);
  }
  g_print("PORTAL_PARENT_PASS open/save/directory modal flags, parent substitution, unchanged options, missing-parent fallback\n");
}

#include "oauth_store.h"
#include <string>

#if defined(_WIN32)
#include <windows.h>

#include <wincred.h>

static std::wstring target_name(std::string_view client_id) {
  return L"libgetmedia.youtube.oauth." +
         std::wstring(client_id.begin(), client_id.end());
}

oauth_store_result oauth_store_get(std::string_view client_id,
                                   std::string &token) {
  PCREDENTIALW credential = nullptr;
  if (!CredReadW(target_name(client_id).c_str(), CRED_TYPE_GENERIC, 0,
                 &credential))
    return GetLastError() == ERROR_NOT_FOUND ? oauth_store_result::not_found
                                             : oauth_store_result::unavailable;
  token.assign(reinterpret_cast<const char *>(credential->CredentialBlob),
               credential->CredentialBlobSize);
  if (credential->CredentialBlob)
    SecureZeroMemory(credential->CredentialBlob,
                     credential->CredentialBlobSize);
  CredFree(credential);
  return oauth_store_result::ok;
}

oauth_store_result oauth_store_set(std::string_view client_id,
                                   std::string_view token) {
  if (token.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE)
    return oauth_store_result::unavailable;
  std::wstring target = target_name(client_id);
  CREDENTIALW credential{};
  credential.Type = CRED_TYPE_GENERIC;
  credential.TargetName = target.data();
  credential.CredentialBlobSize = static_cast<DWORD>(token.size());
  credential.CredentialBlob =
      reinterpret_cast<LPBYTE>(const_cast<char *>(token.data()));
  credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
  return CredWriteW(&credential, 0) ? oauth_store_result::ok
                                    : oauth_store_result::unavailable;
}

oauth_store_result oauth_store_remove(std::string_view client_id) {
  if (CredDeleteW(target_name(client_id).c_str(), CRED_TYPE_GENERIC, 0))
    return oauth_store_result::ok;
  return GetLastError() == ERROR_NOT_FOUND ? oauth_store_result::not_found
                                           : oauth_store_result::unavailable;
}

#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

namespace {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

struct no_keychain_ui {
  Boolean previous = true;
  bool ready = false;

  no_keychain_ui() {
    ready = SecKeychainGetUserInteractionAllowed(&previous) == errSecSuccess &&
            SecKeychainSetUserInteractionAllowed(false) == errSecSuccess;
  }

  ~no_keychain_ui() {
    if (ready)
      SecKeychainSetUserInteractionAllowed(previous);
  }
};

#pragma clang diagnostic pop

struct cf_ref {
  CFTypeRef value = nullptr;

  ~cf_ref() {
    if (value)
      CFRelease(value);
  }
};

CFMutableDictionaryRef query(std::string_view id) {
  CFMutableDictionaryRef q =
      CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks);
  if (!q)
    return nullptr;
  CFStringRef account = CFStringCreateWithBytes(
      nullptr, reinterpret_cast<const UInt8 *>(id.data()),
      static_cast<CFIndex>(id.size()), kCFStringEncodingUTF8, false);
  if (!account) {
    CFRelease(q);
    return nullptr;
  }
  CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
  CFDictionarySetValue(q, kSecAttrService,
                       CFSTR("gg.zfo.libgetmedia.youtube.oauth"));
  CFDictionarySetValue(q, kSecAttrAccount, account);
  CFRelease(account);
  return q;
}
} // namespace

oauth_store_result oauth_store_get(std::string_view client_id,
                                   std::string &token) {
  no_keychain_ui no_ui;
  if (!no_ui.ready)
    return oauth_store_result::unavailable;
  cf_ref q{query(client_id)};
  if (!q.value)
    return oauth_store_result::unavailable;
  CFDictionarySetValue((CFMutableDictionaryRef)q.value, kSecReturnData,
                       kCFBooleanTrue);
  CFTypeRef found = nullptr;
  OSStatus status = SecItemCopyMatching((CFDictionaryRef)q.value, &found);
  cf_ref data{found};
  if (status == errSecItemNotFound)
    return oauth_store_result::not_found;
  if (status != errSecSuccess || !found ||
      CFGetTypeID(found) != CFDataGetTypeID())
    return oauth_store_result::unavailable;
  auto bytes = (CFDataRef)found;
  token.assign(reinterpret_cast<const char *>(CFDataGetBytePtr(bytes)),
               static_cast<size_t>(CFDataGetLength(bytes)));
  return oauth_store_result::ok;
}

oauth_store_result oauth_store_set(std::string_view client_id,
                                   std::string_view token) {
  no_keychain_ui no_ui;
  if (!no_ui.ready)
    return oauth_store_result::unavailable;
  cf_ref q{query(client_id)};
  cf_ref data{CFDataCreate(nullptr,
                           reinterpret_cast<const UInt8 *>(token.data()),
                           static_cast<CFIndex>(token.size()))};
  if (!q.value || !data.value)
    return oauth_store_result::unavailable;
  cf_ref changes{CFDictionaryCreateMutable(nullptr, 0,
                                           &kCFTypeDictionaryKeyCallBacks,
                                           &kCFTypeDictionaryValueCallBacks)};
  if (!changes.value)
    return oauth_store_result::unavailable;
  CFDictionarySetValue((CFMutableDictionaryRef)changes.value, kSecValueData,
                       data.value);
  OSStatus status =
      SecItemUpdate((CFDictionaryRef)q.value, (CFDictionaryRef)changes.value);
  if (status == errSecItemNotFound) {
    CFDictionarySetValue((CFMutableDictionaryRef)q.value, kSecValueData,
                         data.value);
    status = SecItemAdd((CFDictionaryRef)q.value, nullptr);
  }
  return status == errSecSuccess ? oauth_store_result::ok
                                 : oauth_store_result::unavailable;
}

oauth_store_result oauth_store_remove(std::string_view client_id) {
  no_keychain_ui no_ui;
  if (!no_ui.ready)
    return oauth_store_result::unavailable;
  cf_ref q{query(client_id)};
  if (!q.value)
    return oauth_store_result::unavailable;
  OSStatus status = SecItemDelete((CFDictionaryRef)q.value);
  return status == errSecSuccess        ? oauth_store_result::ok
         : status == errSecItemNotFound ? oauth_store_result::not_found
                                        : oauth_store_result::unavailable;
}

#else
#define SECRET_API_SUBJECT_TO_CHANGE
#include <libsecret/secret.h>

static const SecretSchema *schema() {
  static const SecretSchema s = [] {
    SecretSchema value{};
    value.name = "gg.zfo.libgetmedia.youtube.oauth";
    value.flags = SECRET_SCHEMA_NONE;
    value.attributes[0].name = "client-id";
    value.attributes[0].type = SECRET_SCHEMA_ATTRIBUTE_STRING;
    return value;
  }();
  return &s;
}

struct secret_search {
  SecretService *service = nullptr;
  GHashTable *attributes = nullptr;
  GList *items = nullptr;
  GError *error = nullptr;

  explicit secret_search(std::string_view client_id) {
    std::string id(client_id);
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (!bus)
      return;
    GVariant *owner = g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "NameHasOwner",
        g_variant_new("(s)", "org.freedesktop.secrets"), G_VARIANT_TYPE("(b)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 3000, nullptr, &error);
    g_object_unref(bus);
    if (!owner)
      return;
    gboolean present = FALSE;
    g_variant_get(owner, "(b)", &present);
    g_variant_unref(owner);
    if (!present)
      return;
    service =
        secret_service_get_sync(SECRET_SERVICE_OPEN_SESSION, nullptr, &error);
    if (!service)
      return;
    attributes =
        secret_attributes_build(schema(), "client-id", id.c_str(), nullptr);
    if (!attributes)
      return;
    items = secret_service_search_sync(
        service, schema(), attributes,
        static_cast<SecretSearchFlags>(SECRET_SEARCH_ALL |
                                       SECRET_SEARCH_LOAD_SECRETS),
        nullptr, &error);
  }

  ~secret_search() {
    if (items)
      g_list_free_full(items, g_object_unref);
    if (attributes)
      g_hash_table_unref(attributes);
    if (service)
      g_object_unref(service);
    if (error)
      g_error_free(error);
  }

  bool available() const { return service && attributes && !error; }
};

oauth_store_result oauth_store_get(std::string_view client_id,
                                   std::string &token) {
  secret_search search(client_id);
  if (!search.available())
    return oauth_store_result::unavailable;
  bool locked = false;
  for (GList *it = search.items; it; it = it->next) {
    auto *item = SECRET_ITEM(it->data);
    if (secret_item_get_locked(item)) {
      locked = true;
      continue;
    }
    SecretValue *value = secret_item_get_secret(item);
    if (!value)
      return oauth_store_result::unavailable;
    gsize length = 0;
    const gchar *bytes = secret_value_get(value, &length);
    if (!bytes || !length) {
      secret_value_unref(value);
      return oauth_store_result::unavailable;
    }
    token.assign(bytes, length);
    secret_value_unref(value);
    return oauth_store_result::ok;
  }
  return locked ? oauth_store_result::unavailable
                : oauth_store_result::not_found;
}

oauth_store_result oauth_store_set(std::string_view client_id,
                                   std::string_view token) {
  secret_search search(client_id);
  if (!search.available())
    return oauth_store_result::unavailable;
  GError *error = nullptr;
  SecretCollection *collection = secret_collection_for_alias_sync(
      search.service, SECRET_COLLECTION_DEFAULT, SECRET_COLLECTION_NONE,
      nullptr, &error);
  if (error) {
    g_error_free(error);
    error = nullptr;
  }
  if (!collection)
    return oauth_store_result::unavailable;
  if (secret_collection_get_locked(collection)) {
    g_object_unref(collection);
    return oauth_store_result::unavailable;
  }
  std::string id(client_id);
  GVariantBuilder attributes, properties;
  g_variant_builder_init(&attributes, G_VARIANT_TYPE("a{ss}"));
  g_variant_builder_add(&attributes, "{ss}", "client-id", id.c_str());
  g_variant_builder_add(&attributes, "{ss}", "xdg:schema", schema()->name);
  g_variant_builder_init(&properties, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&properties, "{sv}",
                        "org.freedesktop.Secret.Item.Label",
                        g_variant_new_string("libgetmedia YouTube OAuth"));
  g_variant_builder_add(&properties, "{sv}",
                        "org.freedesktop.Secret.Item.Attributes",
                        g_variant_builder_end(&attributes));
  SecretValue *value = secret_value_new(
      token.data(), static_cast<gssize>(token.size()), "text/plain");
  GVariant *encoded =
      value ? secret_service_encode_dbus_secret(search.service, value)
            : nullptr;
  GVariant *reply = nullptr;
  if (encoded) {
    auto *proxy = G_DBUS_PROXY(search.service);
    reply = g_dbus_connection_call_sync(
        g_dbus_proxy_get_connection(proxy), g_dbus_proxy_get_name(proxy),
        g_dbus_proxy_get_object_path(G_DBUS_PROXY(collection)),
        "org.freedesktop.Secret.Collection", "CreateItem",
        g_variant_new("(@a{sv}@(oayays)b)", g_variant_builder_end(&properties),
                      encoded, TRUE),
        G_VARIANT_TYPE("(oo)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, nullptr,
        &error);
  } else
    g_variant_builder_clear(&properties);
  if (value)
    secret_value_unref(value);
  g_object_unref(collection);
  if (error)
    g_error_free(error);
  if (!reply)
    return oauth_store_result::unavailable;
  const gchar *item_path = nullptr, *prompt_path = nullptr;
  g_variant_get(reply, "(&o&o)", &item_path, &prompt_path);
  bool done = item_path && std::string_view(item_path) != "/" && prompt_path &&
              std::string_view(prompt_path) == "/";
  g_variant_unref(reply);
  return done ? oauth_store_result::ok : oauth_store_result::unavailable;
}

oauth_store_result oauth_store_remove(std::string_view client_id) {
  secret_search search(client_id);
  if (!search.available())
    return oauth_store_result::unavailable;
  if (!search.items)
    return oauth_store_result::not_found;
  auto *proxy = G_DBUS_PROXY(search.service);
  for (GList *it = search.items; it; it = it->next) {
    auto *item = SECRET_ITEM(it->data);
    if (secret_item_get_locked(item))
      return oauth_store_result::unavailable;
    GError *error = nullptr;
    GVariant *reply = g_dbus_connection_call_sync(
        g_dbus_proxy_get_connection(proxy), g_dbus_proxy_get_name(proxy),
        g_dbus_proxy_get_object_path(G_DBUS_PROXY(item)),
        "org.freedesktop.Secret.Item", "Delete", nullptr, G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, nullptr, &error);
    if (error)
      g_error_free(error);
    if (!reply)
      return oauth_store_result::unavailable;
    const gchar *prompt = nullptr;
    g_variant_get(reply, "(&o)", &prompt);
    bool done = prompt && std::string_view(prompt) == "/";
    g_variant_unref(reply);
    if (!done)
      return oauth_store_result::unavailable;
  }
  return oauth_store_result::ok;
}
#endif

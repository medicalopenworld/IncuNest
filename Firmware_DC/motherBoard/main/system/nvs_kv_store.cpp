#include "system/nvs_kv_store.h"

#include "esp_log.h"
#include "nvs.h"

namespace {

const char *TAG = "NVS";

KvStatus statusOf(esp_err_t err)
{
  if (err == ESP_OK) {
    return KvStatus::Ok;
  }
  // A missing namespace or key, or a key of another type: NVS answers
  // NOT_FOUND for all three, as Preferences' get*() falls back to its default.
  if (err == ESP_ERR_NVS_NOT_FOUND || err == ESP_ERR_NVS_TYPE_MISMATCH) {
    return KvStatus::Missing;
  }
  return KvStatus::Error;
}

// Opens, runs fn(handle) and closes. Read-only opens do not create the
// namespace, so a read never writes to flash.
template <typename Fn> esp_err_t withNs(const char *ns, nvs_open_mode_t mode, Fn fn)
{
  nvs_handle_t h = 0;
  esp_err_t err  = nvs_open(ns, mode, &h);
  if (err != ESP_OK) {
    return err;
  }
  err = fn(h);
  if (err == ESP_OK && mode == NVS_READWRITE) {
    err = nvs_commit(h);
  }
  nvs_close(h);
  return err;
}

template <typename Fn> KvStatus write(const char *ns, const char *key, int *writes, Fn fn)
{
  ++*writes;
  const esp_err_t err = withNs(ns, NVS_READWRITE, fn);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "write %s:%s failed: %s", ns, key, esp_err_to_name(err));
  }
  return statusOf(err);
}

} // namespace

bool NvsKvStore::hasKey(const char *ns, const char *key)
{
  nvs_type_t type = NVS_TYPE_ANY;
  return withNs(ns, NVS_READONLY, [&](nvs_handle_t h) { return nvs_find_key(h, key, &type); }) ==
         ESP_OK;
}

KvStatus NvsKvStore::getU8(const char *ns, const char *key, uint8_t *out)
{
  return statusOf(withNs(ns, NVS_READONLY, [&](nvs_handle_t h) { return nvs_get_u8(h, key, out); }));
}

KvStatus NvsKvStore::getU16(const char *ns, const char *key, uint16_t *out)
{
  return statusOf(withNs(ns, NVS_READONLY, [&](nvs_handle_t h) { return nvs_get_u16(h, key, out); }));
}

KvStatus NvsKvStore::getI32(const char *ns, const char *key, int32_t *out)
{
  return statusOf(withNs(ns, NVS_READONLY, [&](nvs_handle_t h) { return nvs_get_i32(h, key, out); }));
}

KvStatus NvsKvStore::getU32(const char *ns, const char *key, uint32_t *out)
{
  return statusOf(withNs(ns, NVS_READONLY, [&](nvs_handle_t h) { return nvs_get_u32(h, key, out); }));
}

KvStatus NvsKvStore::getBlob(const char *ns, const char *key, void *buf, size_t *len)
{
  return statusOf(withNs(ns, NVS_READONLY, [&](nvs_handle_t h) {
    size_t stored  = 0;
    esp_err_t err  = nvs_get_blob(h, key, nullptr, &stored);
    if (err != ESP_OK) {
      return err;
    }
    if (stored > *len) {
      return ESP_ERR_NVS_INVALID_LENGTH;
    }
    err = nvs_get_blob(h, key, buf, &stored);
    *len = stored;
    return err;
  }));
}

KvStatus NvsKvStore::setU8(const char *ns, const char *key, uint8_t v)
{
  return write(ns, key, &writes_, [&](nvs_handle_t h) { return nvs_set_u8(h, key, v); });
}

KvStatus NvsKvStore::setU16(const char *ns, const char *key, uint16_t v)
{
  return write(ns, key, &writes_, [&](nvs_handle_t h) { return nvs_set_u16(h, key, v); });
}

KvStatus NvsKvStore::setI32(const char *ns, const char *key, int32_t v)
{
  return write(ns, key, &writes_, [&](nvs_handle_t h) { return nvs_set_i32(h, key, v); });
}

KvStatus NvsKvStore::setU32(const char *ns, const char *key, uint32_t v)
{
  return write(ns, key, &writes_, [&](nvs_handle_t h) { return nvs_set_u32(h, key, v); });
}

KvStatus NvsKvStore::setBlob(const char *ns, const char *key, const void *buf, size_t len)
{
  return write(ns, key, &writes_, [&](nvs_handle_t h) { return nvs_set_blob(h, key, buf, len); });
}

KvStatus NvsKvStore::setStr(const char *ns, const char *key, const char *v)
{
  return write(ns, key, &writes_, [&](nvs_handle_t h) { return nvs_set_str(h, key, v); });
}

KvStatus NvsKvStore::eraseKey(const char *ns, const char *key)
{
  return write(ns, key, &writes_, [&](nvs_handle_t h) {
    const esp_err_t err = nvs_erase_key(h, key);
    return (err == ESP_ERR_NVS_NOT_FOUND) ? ESP_OK : err; // nothing to remove
  });
}

KvStatus NvsKvStore::eraseNamespace(const char *ns)
{
  return write(ns, "*", &writes_, [&](nvs_handle_t h) { return nvs_erase_all(h); });
}

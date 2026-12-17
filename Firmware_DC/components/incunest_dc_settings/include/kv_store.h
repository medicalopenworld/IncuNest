/*
 * Key-value store with the semantics of NVS as the current firmware uses it
 * through Arduino Preferences: values live in a namespace, under a key, with a
 * type; reading a key with another type finds nothing.
 *
 * The motherBoard implements it on NVS (components/incunest_dc_nvs_kv); the
 * host tests implement it on memory. Nothing else in incunest_dc_settings
 * knows which one it talks to.
 *
 * Type mapping of Arduino Preferences, which the current firmware wrote with
 * and which must be kept so that both firmwares read each other's data:
 *   putBool / putUChar -> u8      putUShort -> u16
 *   putInt             -> i32     putUInt   -> u32
 *   putFloat           -> blob of 4 bytes (not a numeric NVS type)
 *   putString          -> str     putBytes  -> blob
 * Checked against the NVS of a V19 written by firmware 18.65.0.
 */
#pragma once

#include <cstddef>
#include <cstdint>

enum class KvStatus {
  Ok,
  Missing, // no such key with that type (NVS cannot tell the two apart)
  Error,   // the store failed, or a blob/string did not fit the buffer
};

class KvStore {
public:
  virtual ~KvStore() = default;

  // True if the key exists in the namespace, with any type (Preferences::isKey).
  virtual bool hasKey(const char *ns, const char *key) = 0;

  virtual KvStatus getU8(const char *ns, const char *key, uint8_t *out)   = 0;
  virtual KvStatus getU16(const char *ns, const char *key, uint16_t *out) = 0;
  virtual KvStatus getI32(const char *ns, const char *key, int32_t *out)  = 0;
  virtual KvStatus getU32(const char *ns, const char *key, uint32_t *out) = 0;
  // *len: capacity of buf on entry, size of the stored blob on return. A blob
  // larger than the capacity is an Error and leaves buf untouched.
  virtual KvStatus getBlob(const char *ns, const char *key, void *buf, size_t *len) = 0;

  // Each write is committed before it returns, like Preferences.
  virtual KvStatus setU8(const char *ns, const char *key, uint8_t v)   = 0;
  virtual KvStatus setU16(const char *ns, const char *key, uint16_t v) = 0;
  virtual KvStatus setI32(const char *ns, const char *key, int32_t v)  = 0;
  virtual KvStatus setU32(const char *ns, const char *key, uint32_t v) = 0;
  virtual KvStatus setBlob(const char *ns, const char *key, const void *buf, size_t len) = 0;
  virtual KvStatus setStr(const char *ns, const char *key, const char *v) = 0;

  // Removes one key (Preferences::remove). Ok also when it was not there.
  virtual KvStatus eraseKey(const char *ns, const char *key) = 0;

  // Removes every key of the namespace (Preferences::clear).
  virtual KvStatus eraseNamespace(const char *ns) = 0;
};

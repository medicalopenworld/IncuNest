/*
 * KvStore on the NVS of the board, with the behaviour of Arduino Preferences:
 * each operation opens the namespace, does its work, commits and closes.
 * nvs_flash_init() must have run before.
 */
#pragma once

#include "kv_store.h"

class NvsKvStore : public KvStore {
public:
  bool hasKey(const char *ns, const char *key) override;

  KvStatus getU8(const char *ns, const char *key, uint8_t *out) override;
  KvStatus getU16(const char *ns, const char *key, uint16_t *out) override;
  KvStatus getI32(const char *ns, const char *key, int32_t *out) override;
  KvStatus getU32(const char *ns, const char *key, uint32_t *out) override;
  KvStatus getBlob(const char *ns, const char *key, void *buf, size_t *len) override;

  KvStatus setU8(const char *ns, const char *key, uint8_t v) override;
  KvStatus setU16(const char *ns, const char *key, uint16_t v) override;
  KvStatus setI32(const char *ns, const char *key, int32_t v) override;
  KvStatus setU32(const char *ns, const char *key, uint32_t v) override;
  KvStatus setBlob(const char *ns, const char *key, const void *buf, size_t len) override;
  KvStatus setStr(const char *ns, const char *key, const char *v) override;

  KvStatus eraseKey(const char *ns, const char *key) override;
  KvStatus eraseNamespace(const char *ns) override;

  // Writes done since boot: a normal boot must leave it at 0.
  int writes() const { return writes_; }

private:
  int writes_ = 0;
};

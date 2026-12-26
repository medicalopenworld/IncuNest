/*
 * KvStore on memory, with the NVS behaviour the settings rely on: a value has
 * a type, reading it with another type finds nothing, hasKey() sees any type.
 * Counts writes, so a test can check that a normal boot writes nothing.
 */
#pragma once

#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kv_store.h"

class FakeKvStore : public KvStore {
public:
  enum class Type { U8, U16, I32, U32, Blob, Str };

  struct Entry {
    Type type;
    std::vector<uint8_t> bytes;
  };

  using Key = std::pair<std::string, std::string>;

  std::map<Key, Entry> entries;
  int writes = 0;
  bool fail_writes = false; // every write answers Error and stores nothing
  bool fail_reads  = false; // every read answers Error, and hasKey() false

  // ---- Seeding, without counting writes ----
  void putU8(const char *ns, const char *key, uint8_t v) { put(ns, key, Type::U8, &v, sizeof(v)); }
  void putU16(const char *ns, const char *key, uint16_t v) { put(ns, key, Type::U16, &v, sizeof(v)); }
  void putI32(const char *ns, const char *key, int32_t v) { put(ns, key, Type::I32, &v, sizeof(v)); }
  void putU32(const char *ns, const char *key, uint32_t v) { put(ns, key, Type::U32, &v, sizeof(v)); }
  void putFloat(const char *ns, const char *key, float v) { put(ns, key, Type::Blob, &v, sizeof(v)); }
  void putBlob(const char *ns, const char *key, const void *b, size_t n) { put(ns, key, Type::Blob, b, n); }
  void putStr(const char *ns, const char *key, const char *s) { put(ns, key, Type::Str, s, std::strlen(s) + 1); }

  bool has(const char *ns, const char *key, Type type) const
  {
    auto it = entries.find({ns, key});
    return it != entries.end() && it->second.type == type;
  }
  float floatOf(const char *ns, const char *key) const
  {
    float v = 0.0f;
    std::memcpy(&v, entries.at({ns, key}).bytes.data(), sizeof(v));
    return v;
  }
  template <typename T> T valueOf(const char *ns, const char *key) const
  {
    T v{};
    std::memcpy(&v, entries.at({ns, key}).bytes.data(), sizeof(v));
    return v;
  }

  // ---- KvStore ----
  bool hasKey(const char *ns, const char *key) override
  {
    return !fail_reads && entries.count({ns, key}) != 0;
  }

  KvStatus getU8(const char *ns, const char *key, uint8_t *out) override { return get(ns, key, Type::U8, out, sizeof(*out)); }
  KvStatus getU16(const char *ns, const char *key, uint16_t *out) override { return get(ns, key, Type::U16, out, sizeof(*out)); }
  KvStatus getI32(const char *ns, const char *key, int32_t *out) override { return get(ns, key, Type::I32, out, sizeof(*out)); }
  KvStatus getU32(const char *ns, const char *key, uint32_t *out) override { return get(ns, key, Type::U32, out, sizeof(*out)); }
  KvStatus getBlob(const char *ns, const char *key, void *buf, size_t *len) override
  {
    if (fail_reads) {
      return KvStatus::Error;
    }
    auto it = entries.find({ns, key});
    if (it == entries.end() || it->second.type != Type::Blob) {
      return KvStatus::Missing;
    }
    if (it->second.bytes.size() > *len) {
      return KvStatus::Error;
    }
    std::memcpy(buf, it->second.bytes.data(), it->second.bytes.size());
    *len = it->second.bytes.size();
    return KvStatus::Ok;
  }

  KvStatus setU8(const char *ns, const char *key, uint8_t v) override { return set(ns, key, Type::U8, &v, sizeof(v)); }
  KvStatus setU16(const char *ns, const char *key, uint16_t v) override { return set(ns, key, Type::U16, &v, sizeof(v)); }
  KvStatus setI32(const char *ns, const char *key, int32_t v) override { return set(ns, key, Type::I32, &v, sizeof(v)); }
  KvStatus setU32(const char *ns, const char *key, uint32_t v) override { return set(ns, key, Type::U32, &v, sizeof(v)); }
  KvStatus setBlob(const char *ns, const char *key, const void *b, size_t n) override { return set(ns, key, Type::Blob, b, n); }
  KvStatus setStr(const char *ns, const char *key, const char *s) override { return set(ns, key, Type::Str, s, std::strlen(s) + 1); }

  KvStatus eraseKey(const char *ns, const char *key) override
  {
    ++writes;
    if (fail_writes) {
      return KvStatus::Error;
    }
    entries.erase({ns, key});
    return KvStatus::Ok;
  }

  KvStatus eraseNamespace(const char *ns) override
  {
    ++writes;
    if (fail_writes) {
      return KvStatus::Error;
    }
    for (auto it = entries.begin(); it != entries.end();) {
      it = (it->first.first == ns) ? entries.erase(it) : std::next(it);
    }
    return KvStatus::Ok;
  }

private:
  void put(const char *ns, const char *key, Type type, const void *b, size_t n)
  {
    const auto *p           = static_cast<const uint8_t *>(b);
    entries[{ns, key}] = Entry{type, std::vector<uint8_t>(p, p + n)};
  }
  KvStatus set(const char *ns, const char *key, Type type, const void *b, size_t n)
  {
    ++writes;
    if (fail_writes) {
      return KvStatus::Error;
    }
    put(ns, key, type, b, n);
    return KvStatus::Ok;
  }
  KvStatus get(const char *ns, const char *key, Type type, void *out, size_t n)
  {
    if (fail_reads) {
      return KvStatus::Error;
    }
    auto it = entries.find({ns, key});
    if (it == entries.end() || it->second.type != type) {
      return KvStatus::Missing;
    }
    std::memcpy(out, it->second.bytes.data(), n);
    return KvStatus::Ok;
  }
};

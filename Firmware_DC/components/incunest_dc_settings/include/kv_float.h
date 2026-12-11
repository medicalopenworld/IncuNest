/*
 * Floats in a KvStore the way Arduino Preferences keeps them: a 4-byte blob.
 */
#pragma once

#include "kv_store.h"

// A blob of another size is taken as missing (Preferences would copy its first
// bytes over the default: not worth reproducing).
inline float kvGetFloatOr(KvStore &kv, const char *ns, const char *key, float def)
{
  float v    = 0.0f;
  size_t len = sizeof(v);
  if (kv.getBlob(ns, key, &v, &len) == KvStatus::Ok && len == sizeof(v)) {
    return v;
  }
  return def;
}

inline KvStatus kvSetFloat(KvStore &kv, const char *ns, const char *key, float v)
{
  return kv.setBlob(ns, key, &v, sizeof(v));
}

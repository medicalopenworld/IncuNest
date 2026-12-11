/*
 * Hours of use since the last service of each actuator: a port of
 * Firmware/motherBoard/src/modules/service/service_hours.cpp on a KvStore.
 *
 * The base of each actuator (its lifetime hours when it was last serviced) is
 * the float "svc_b_*" of mb_rt, and the time of that service the u32
 * "svc_e_*" (written, never read, as in the current firmware). The lifetime
 * hours themselves are the mb_rt counters of DeviceSettings.
 */
#pragma once

#include <cstdint>

#include "kv_store.h"
#include "service_hours_proto.h" // ServiceReport, ServiceActuator
#include "settings.h"

class ServiceStore {
public:
  // ServiceHours_Init(): reads the bases; a missing one is 0.
  void load(KvStore &kv);

  // ServiceHours_BuildReport(): hours since service and threshold of each one.
  void buildReport(const DeviceSettings &s, ServiceReport *out) const;

  // ServiceHours_MarkDone(): the base becomes the lifetime hours of now. The
  // copy in memory changes only if both writes succeed, so that the display
  // never shows a service that a restart would undo. false if id is out of
  // range or the store failed.
  bool markDone(KvStore &kv, uint8_t id, const DeviceSettings &s, uint32_t epoch_utc);

  float base(uint8_t id) const { return id < SVC_COUNT ? base_[id] : 0.0f; }

private:
  float base_[SVC_COUNT] = {0.0f, 0.0f, 0.0f, 0.0f};
};

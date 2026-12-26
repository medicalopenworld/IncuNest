#pragma once
/*
 * Snapshot of the PPG waveform for ThingsBoard, as PpgSnapshot and
 * PpgSnapshotPublish of the current firmware: 8 s of ppg_disp at 50 Hz (400
 * samples), started by the RPC capturePPG or every 5 min while the probe is
 * applied with a valid signal, and sent as a real time series
 * (PPG_snapshot_v1, 12 points a message, one message every 250 ms), then
 * PPG_snapshot_fs_v1 and PPG_snapshot_n_v1.
 */
#include <stdint.h>

#include "mqtt_client.h"

enum class PpgCapture : uint8_t { Started, Busy, SignalNotReady };

// From the SpO2 task, once per sample read (50 Hz), with now_ms from
// esp_log_timestamp(). Nothing while no capture runs.
void ppgSnapshotFeed(float ppg_disp, uint32_t now_ms);

// Gate: probe applied and rsqi == 1, as the current firmware. now_ms is
// esp_log_timestamp(), the clock of ppgSnapshotFeed.
PpgCapture ppgSnapshotRequest(uint32_t now_ms);

// From the ThingsBoard client task, every turn while connected: the
// automatic capture and one message of a ready snapshot at a time.
// automatic false (over the 2G, as the current firmware): only on request.
void ppgSnapshotStep(esp_mqtt_client_handle_t c, uint32_t now_ms, bool automatic);

// The link went down: a send under way is dropped (as the current firmware
// after its timeout).
void ppgSnapshotDisconnected();

struct PpgSnapshotStatus {
  const char *state; // "idle", "capturing", "ready", "sending"
  uint16_t samples;
  uint32_t captures;
  uint32_t sent;
  uint32_t not_ready;
};
PpgSnapshotStatus ppgSnapshotStatus();

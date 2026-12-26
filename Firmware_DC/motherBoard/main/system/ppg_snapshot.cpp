#include "system/ppg_snapshot.h"

#include <ArduinoJson.h>
#include <cstdio>

#include "config/telemetry_keys.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "modules/spo2/spo2_module.h"
#include "modules/util/ppg_snapshot_plan.h"
#include "system/system_clock.h"
#include "tb_telemetry.h"

namespace {

const char *const TAG = "PPG_SNAP";

// As PpgSnapshot.h and transport_policy.h of the current firmware.
constexpr uint32_t kFsHz          = 50; // one sample of ppg_disp every 20 ms
constexpr uint32_t kDurationS     = 8;
constexpr uint16_t kSamples       = kFsHz * kDurationS;
constexpr uint32_t kCaptureMaxMs  = kDurationS * 1000u * 3u; // a capture that stalls is dropped
constexpr uint32_t kAutoPeriodMs  = 5u * 60u * 1000u;        // TX_PPG_AUTOCAPTURE_WIFI_MS
constexpr size_t kChunkJsonMax    = 1024;

static_assert(PPG_SNAPSHOT_CHUNK_JSON_BUDGET < kChunkJsonMax, "a chunk fits its buffer");

enum class State : uint8_t { Idle, Capturing, Ready, Sending };

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
State s_state      = State::Idle;
uint32_t s_start_ms = 0;
uint32_t s_done_ms  = 0; // when the last sample came in
uint16_t s_count    = 0;
float s_buf[kSamples];
PpgSnapshotStatus s_status = {};

// Client task only.
PpgAutoCapture s_auto      = {};
uint16_t s_next            = 0;
uint64_t s_last_ts         = 0;
uint32_t s_send_start      = 0;
uint32_t s_last_chunk      = 0;
char s_json[kChunkJsonMax];

const char *stateName(State s)
{
  switch (s) {
  case State::Capturing:
    return "capturing";
  case State::Ready:
    return "ready";
  case State::Sending:
    return "sending";
  default:
    return "idle";
  }
}

void setState(State s)
{
  portENTER_CRITICAL(&s_mux);
  s_state = s;
  portEXIT_CRITICAL(&s_mux);
}

bool publish(esp_mqtt_client_handle_t c, const char *json, size_t len)
{
  return c != nullptr && len > 0 &&
         esp_mqtt_client_publish(c, kTbTelemetryTopic, json, static_cast<int>(len), 0, 0) >= 0;
}

bool sendChunk(esp_mqtt_client_handle_t c)
{
  static StaticJsonDocument<PPG_SNAPSHOT_CHUNK_DOC_CAPACITY> doc; // client task only; off its stack
  JsonArray series   = doc.to<JsonArray>();
  const uint16_t end = ppg_chunk_to_json(series, s_buf, s_next, kSamples, s_last_ts, 1000u / kFsHz);
  const size_t n     = serializeJson(series, s_json, sizeof(s_json));
  if (n == 0 || n >= sizeof(s_json) - 1 || !publish(c, s_json, n)) {
    return false;
  }
  s_next = end;
  return true;
}

void finish(const char *outcome)
{
  ESP_LOGI(TAG, "snapshot %s: %u of %u samples, %lu ms", outcome, static_cast<unsigned>(s_next),
           static_cast<unsigned>(kSamples), static_cast<unsigned long>(esp_log_timestamp() - s_send_start));
  setState(State::Idle);
}

} // namespace

void ppgSnapshotFeed(float ppg_disp, uint32_t now_ms)
{
  portENTER_CRITICAL(&s_mux);
  if (s_state == State::Capturing) {
    if (static_cast<uint32_t>(now_ms - s_start_ms) > kCaptureMaxMs) {
      s_state = State::Idle; // the AFE stopped delivering: free the slot
    } else {
      s_buf[s_count++] = ppg_disp;
      if (s_count >= kSamples) {
        s_state   = State::Ready;
        s_done_ms = now_ms;
      }
    }
  }
  portEXIT_CRITICAL(&s_mux);
}

PpgCapture ppgSnapshotRequest(uint32_t now_ms)
{
  const bool signal = spo2SignalValid();
  PpgCapture r      = PpgCapture::Started;
  portENTER_CRITICAL(&s_mux);
  const bool stalled = s_state == State::Capturing && static_cast<uint32_t>(now_ms - s_start_ms) > kCaptureMaxMs;
  if (s_state != State::Idle && !stalled) {
    r = PpgCapture::Busy;
  } else if (!signal) {
    s_state = State::Idle;
    r       = PpgCapture::SignalNotReady;
    s_status.not_ready++;
  } else {
    s_count    = 0;
    s_start_ms = now_ms;
    s_state    = State::Capturing;
    s_status.captures++;
  }
  portEXIT_CRITICAL(&s_mux);
  return r;
}

void ppgSnapshotStep(esp_mqtt_client_handle_t c, uint32_t now_ms, bool automatic)
{
  if (automatic && ppg_autocapture_due(&s_auto, now_ms, kAutoPeriodMs, PPG_SNAPSHOT_AUTO_RETRY_MS)) {
    // The capture runs on the clock of the SpO2 task (esp_log_timestamp), not
    // on now_ms (esp_timer): the two differ by a few ms, and a start ahead of
    // the first sample would read as a stalled capture.
    ppg_autocapture_record(&s_auto, now_ms, ppgSnapshotRequest(esp_log_timestamp()) != PpgCapture::SignalNotReady);
  }

  portENTER_CRITICAL(&s_mux);
  const State st          = s_state;
  const uint32_t done_ms  = s_done_ms;
  portEXIT_CRITICAL(&s_mux);

  if (st == State::Ready) {
    const uint32_t epoch = systemClockNowEpoch();
    if (epoch == 0) {
      ESP_LOGW(TAG, "snapshot dropped: the clock has no time");
      setState(State::Idle);
      return;
    }
    // The last sample is stamped when it came in, not now: a capture that
    // ended while the link was down waits in Ready until the next connection.
    const uint64_t age_ms = static_cast<uint32_t>(esp_log_timestamp() - done_ms);
    const uint64_t now_ts = static_cast<uint64_t>(epoch) * 1000u;
    if (age_ms >= now_ts) {
      setState(State::Idle);
      return;
    }
    s_next       = 0;
    s_last_ts    = now_ts - age_ms;
    s_send_start = now_ms;
    s_last_chunk = 0;
    setState(State::Sending);
    return;
  }
  if (st != State::Sending) {
    return;
  }
  if (ppg_elapsed(now_ms, s_send_start, PPG_SNAPSHOT_PUBLISH_TIMEOUT_MS)) {
    finish("ABANDONED (timeout)");
    return;
  }
  if (s_last_chunk != 0 && !ppg_elapsed(now_ms, s_last_chunk, PPG_SNAPSHOT_CHUNK_GAP_MS)) {
    return;
  }
  s_last_chunk = (now_ms != 0) ? now_ms : 1;
  if (s_next < kSamples) {
    sendChunk(c); // a failed chunk is tried again on the next turn
    return;
  }
  const int n = snprintf(s_json, sizeof(s_json), "{\"%s\":%lu,\"%s\":%u}", PPG_SNAPSHOT_FS_KEY,
                         static_cast<unsigned long>(kFsHz), PPG_SNAPSHOT_N_KEY, static_cast<unsigned>(kSamples));
  if (n > 0 && publish(c, s_json, static_cast<size_t>(n))) {
    portENTER_CRITICAL(&s_mux);
    s_status.sent++;
    portEXIT_CRITICAL(&s_mux);
    finish("sent");
  }
}

void ppgSnapshotDisconnected()
{
  portENTER_CRITICAL(&s_mux);
  if (s_state == State::Sending) {
    s_state = State::Idle;
  }
  portEXIT_CRITICAL(&s_mux);
}

PpgSnapshotStatus ppgSnapshotStatus()
{
  portENTER_CRITICAL(&s_mux);
  PpgSnapshotStatus st = s_status;
  st.state             = stateName(s_state);
  st.samples           = s_count;
  portEXIT_CRITICAL(&s_mux);
  return st;
}

#include "protocol/CommTask.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config/board.h"
#include "modules/sensors/sensors_module.h"
#include "protocol.h"
#include "system/system_clock.h"

namespace {

const char *TAG = "COMM";

constexpr uart_port_t kUart       = UART_NUM_1;
constexpr int kUartRxBytes        = 2048;
constexpr size_t kLineMax         = 256;
constexpr TickType_t kRxWait      = pdMS_TO_TICKS(10);
constexpr uint32_t kStackBytes    = 4096;
constexpr UBaseType_t kPriority   = 5;

constexpr uint32_t kStatePeriodMs = 1000;
constexpr uint32_t kTelPeriodMs   = 1000;
constexpr uint32_t kTelOffsetMs   = 500; // CTRL,TEL goes between two CTRL,STATE
constexpr uint32_t kTimePeriodMs  = 10000;

constexpr int HW_NUM       = 19;
constexpr char HW_REVISION = 'A';

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED; // guards s_status
HmiLinkStatus s_status = {};
uint32_t s_last_line_ms = 0;
bool s_state_requested  = false; // written and read by the task only

int32_t s_serial_number = 0;
int s_language          = 1;
char s_fw_version[20]   = "DC";

void sendLine(const char *line)
{
  uart_write_bytes(kUart, line, strlen(line));
}

// --- transmission -----------------------------------------------------------

void send_state_to_hmi(void)
{
  portENTER_CRITICAL(&s_mux);
  const HMI_CommandMessage cmd = s_status.last_cmd;
  portEXIT_CRITICAL(&s_mux);

  const SensorsSnapshot sensors = sensorsSnapshot();
  const int skinProbeState =
      sensorReadingFresh(sensors.skin_ok_ms) ? SKIN_PROBE_VALID : SKIN_PROBE_NOT_CONNECTED;

  // Nothing is actuated in this stage: `act` and `photo` are what the board
  // applies, 0. Mode and set points are the echo of the display, as today.
  const int actuationApplied = 0;
  const int photoApplied     = 0;
  // No alarm system yet: no alarms, nothing silenced, no test, nothing latched.
  const int alarmCount           = 0;
  const unsigned alarmBitmask    = 0;
  const unsigned silencedBitmask = 0;
  const unsigned latchedBitmask  = 0;
  const int audioSilenced        = 0;
  const int silenceLeftS         = 0;
  // The bench WiFi is a development aid, not the connectivity of the device.
  const int commStatus = COMM_STATUS_NONE;
  const int linkBars   = -1;
  const double photoTimeRemaining = 0.0;

  // 23 fields. The 24th of the protocol (activeSeq, the baby in charge) is
  // left out on purpose: the display takes a missing field as "unknown",
  // whereas 0 would tell it that the board has no baby and make it forget its
  // own. Baby profiles are not ported yet.
  char msg[224];
  const int n = snprintf(
      msg, sizeof(msg),
      "CTRL,STATE,%d,%d,%.2f,%.2f,%.0f,%d,%d,%ld,%d,%c,%s,%d,%d,%d,%.2f,%d,%d,0x%X,0x%X,%d,%d,%d,0x%X\n",
      actuationApplied, cmd.controlMode, cmd.desiredAirTemperature, cmd.desiredSkinTemperature,
      cmd.desiredHumidity, photoApplied, audioSilenced, static_cast<long>(s_serial_number), HW_NUM,
      HW_REVISION, s_fw_version, alarmCount, cmd.skinModeEnabled, commStatus, photoTimeRemaining,
      s_language, skinProbeState, alarmBitmask, silencedBitmask, ALARM_TEST_IDLE, silenceLeftS,
      linkBars, latchedBitmask);
  if (n <= 0 || n >= static_cast<int>(sizeof(msg))) {
    ESP_LOGE(TAG, "CTRL,STATE does not fit: not sent");
    return;
  }
  sendLine(msg);
}

void send_tel_to_hmi(void)
{
  const SensorsSnapshot sensors = sensorsSnapshot();
  const double telAir =
      sensorReadingFresh(sensors.air_ok_ms) ? sensors.air_c : PROTO_TEL_TEMP_UNAVAILABLE;
  const double telSkin =
      sensorReadingFresh(sensors.skin_ok_ms) ? sensors.skin_c : PROTO_TEL_TEMP_UNAVAILABLE;
  const int telHum = sensorReadingFresh(sensors.humidity_ok_ms)
                         ? static_cast<int>(sensors.humidity_pct)
                         : PROTO_TEL_HUM_UNAVAILABLE;
  char msg[64];
  snprintf(msg, sizeof(msg), "CTRL,TEL,%.1f,%.1f,%d,%d\n", telAir, telSkin, telHum,
           COMM_STATUS_NONE);
  sendLine(msg);
}

void send_time_to_hmi(void)
{
  char msg[56];
  snprintf(msg, sizeof(msg), "CTRL,TIME,%lu,%d,%d,%d\n",
           static_cast<unsigned long>(systemClockNowEpoch()), tz_source_quarters(),
           static_cast<int>(tz_source_origin()), static_cast<int>(systemClockSource()));
  sendLine(msg);
}

// --- reception --------------------------------------------------------------

void count(uint32_t HmiLinkStatus::*counter)
{
  portENTER_CRITICAL(&s_mux);
  (s_status.*counter)++;
  portEXIT_CRITICAL(&s_mux);
}

bool sameCommand(const HMI_CommandMessage &a, const HMI_CommandMessage &b)
{
  return a.actuation == b.actuation && a.controlMode == b.controlMode &&
         a.desiredAirTemperature == b.desiredAirTemperature &&
         a.desiredSkinTemperature == b.desiredSkinTemperature &&
         a.desiredHumidity == b.desiredHumidity && a.phototherapyMode == b.phototherapyMode &&
         a.muteAlarm == b.muteAlarm && a.language == b.language &&
         a.skinModeEnabled == b.skinModeEnabled &&
         a.photoMinutesRemaining == b.photoMinutesRemaining;
}

void handleCommand(const char *line)
{
  int act = 0, skinE = 0, mode = 0, photo = 0, mute = 0, lang = 0;
  int photoMin = 0; // field 10 is optional
  double air = 0.0, skin = 0.0, hum = 0.0;
  const int parsed = sscanf(line, "HMI,%d,%d,%d,%lf,%lf,%lf,%d,%d,%d,%d", &act, &skinE, &mode, &air,
                            &skin, &hum, &photo, &mute, &lang, &photoMin);
  // sscanf takes "nan" and "inf" as numbers: a line with them is malformed.
  if (parsed < 9 || (photo != 0 && photo != 1) || photoMin < 0 || !std::isfinite(air) ||
      !std::isfinite(skin) || !std::isfinite(hum)) {
    count(&HmiLinkStatus::rx_malformed);
    return;
  }
  HMI_CommandMessage cmd     = {};
  cmd.actuation              = act;
  cmd.controlMode            = mode;
  cmd.desiredAirTemperature  = air;
  cmd.desiredSkinTemperature = skin;
  cmd.desiredHumidity        = hum;
  cmd.phototherapyMode       = photo;
  cmd.muteAlarm              = mute;
  cmd.language               = lang;
  cmd.skinModeEnabled        = skinE;
  cmd.photoMinutesRemaining  = photoMin;

  portENTER_CRITICAL(&s_mux);
  const bool changed = !sameCommand(cmd, s_status.last_cmd);
  s_status.last_cmd  = cmd;
  s_status.rx_commands++;
  portEXIT_CRITICAL(&s_mux);
  s_language = lang;

  if (changed) {
    ESP_LOGI(TAG, "display command (stored, not applied): %s", line);
  }
}

void handleRtcSeed(const char *line)
{
  unsigned long epoch = 0;
  int tzq = 0, tzsrc = 0;
  char extra = 0;
  if (sscanf(line, "HMI,RTC_TIME,%lu,%d,%d%c", &epoch, &tzq, &tzsrc, &extra) != 3 ||
      epoch < PROTO_EPOCH_MIN || epoch >= PROTO_EPOCH_MAX || tzq < PROTO_TZ_QUARTERS_MIN ||
      tzq > PROTO_TZ_QUARTERS_MAX || tzsrc < TZ_SOURCE_NONE || tzsrc > TZ_SOURCE_MANUAL) {
    count(&HmiLinkStatus::rx_malformed);
    return;
  }
  if (systemClockSet(static_cast<uint32_t>(epoch), PROTO_TIME_SOURCE_RTC)) {
    if (tzsrc != TZ_SOURCE_NONE) {
      tz_source_set(tzq, static_cast<TzSource>(tzsrc));
    }
    ESP_LOGI(TAG, "clock seeded from the RTC of the display, epoch %lu, tzq %d", epoch, tzq);
  }
}

void handleUnhandled(const char *line)
{
  static uint32_t last_log_ms = 0;
  portENTER_CRITICAL(&s_mux);
  s_status.rx_unhandled++;
  size_t i = 0;
  for (; i + 1 < sizeof(s_status.last_unhandled) && line[i] != '\0'; i++) {
    const char c = line[i];
    // Kept printable and free of what would break the JSON it is shown in.
    s_status.last_unhandled[i] = (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') ? c : '?';
  }
  s_status.last_unhandled[i] = '\0';
  portEXIT_CRITICAL(&s_mux);

  const uint32_t now = esp_log_timestamp();
  if (last_log_ms == 0 || now - last_log_ms >= 10000) {
    last_log_ms = (now != 0) ? now : 1;
    ESP_LOGW(TAG, "line of the display not handled in this stage: %.39s", line);
  }
}

void parse_line(const char *line)
{
  if (strncmp(line, "HMI,", 4) != 0) {
    count(&HmiLinkStatus::rx_noise);
    return;
  }
  // Any line of the display counts as its heartbeat, whatever it says.
  const uint32_t now = esp_log_timestamp();
  portENTER_CRITICAL(&s_mux);
  s_last_line_ms     = (now != 0) ? now : 1;
  s_status.ever_seen = true;
  s_status.rx_lines++;
  portEXIT_CRITICAL(&s_mux);

  if (strcmp(line, "HMI,UI_READY") == 0 || strcmp(line, "HMI,REQ,STATE") == 0) {
    s_state_requested = true;
    return;
  }
  if (strncmp(line, "HMI,RTC_TIME,", 13) == 0) {
    handleRtcSeed(line);
    return;
  }
  const char first = line[4];
  if ((first >= '0' && first <= '9') || first == '-') {
    handleCommand(line);
    return;
  }
  handleUnhandled(line);
}

// Splits the stream into lines. A line longer than the buffer is dropped
// whole: nothing is ever done with part of a line.
void feed(const uint8_t *data, int len)
{
  static char line[kLineMax];
  static size_t used   = 0;
  static bool overflow = false;
  for (int i = 0; i < len; i++) {
    const char c = static_cast<char>(data[i]);
    if (c == '\r') {
      continue;
    }
    if (c == '\n') {
      if (overflow) {
        count(&HmiLinkStatus::rx_noise);
      } else if (used > 0) {
        line[used] = '\0';
        parse_line(line);
      }
      used     = 0;
      overflow = false;
    } else if (used < sizeof(line) - 1) {
      line[used++] = c;
    } else {
      overflow = true;
    }
  }
}

bool due(uint32_t now, uint32_t *next, uint32_t period)
{
  if (static_cast<int32_t>(now - *next) < 0) {
    return false;
  }
  *next += period;
  if (static_cast<int32_t>(now - *next) >= 0) {
    *next = now + period; // fell behind: do not send a burst to catch up
  }
  return true;
}

void Communication_Task(void *)
{
  const uint32_t start = esp_log_timestamp();
  uint32_t next_state  = start;
  uint32_t next_tel    = start + kTelOffsetMs;
  uint32_t next_time   = start; // the first CTRL,TIME goes out at once
  bool link_was_alive  = false;
  ESP_LOGI(TAG, "link with the display started (UART%d, TX=IO%d RX=IO%d)", static_cast<int>(kUart),
           static_cast<int>(UART_MB_TX_PIN), static_cast<int>(UART_MB_RX_PIN));

  for (;;) {
    uint8_t chunk[128];
    const int len = uart_read_bytes(kUart, chunk, sizeof(chunk), kRxWait);
    if (len > 0) {
      feed(chunk, len);
    }

    const uint32_t now = esp_log_timestamp();
    const HmiLinkStatus status = CommunicationHost_Status();
    const bool link_alive = status.ever_seen && status.alive;
    if (link_alive != link_was_alive) {
      if (link_alive) {
        ESP_LOGI(TAG, "display heard");
      } else {
        ESP_LOGW(TAG, "display silent for more than %u ms",
                 static_cast<unsigned>(PROTO_HMI_LINK_TIMEOUT_MS));
      }
      link_was_alive = link_alive;
    }

    const bool state_due = due(now, &next_state, kStatePeriodMs);
    if (s_state_requested || state_due) {
      s_state_requested = false;
      send_state_to_hmi();
    }
    if (due(now, &next_tel, kTelPeriodMs)) {
      send_tel_to_hmi();
    }
    if (due(now, &next_time, kTimePeriodMs)) {
      send_time_to_hmi();
    }
  }
}

} // namespace

void CommunicationHost_Init(const StoredSettings &settings)
{
  s_serial_number = settings.serialNumber;
  s_language      = settings.language;
  // Shown by the display as the version of the motherBoard. "DC-" tells it
  // apart from the version numbers of the current firmware.
  snprintf(s_fw_version, sizeof(s_fw_version), "DC-%.15s", esp_app_get_description()->version);

  // What the current firmware echoes before the first command of the display.
  HMI_CommandMessage initial = {};
  initial.controlMode        = 1;
  initial.language           = 1;
  s_status.last_cmd          = initial;

  uart_config_t cfg = {};
  cfg.baud_rate     = PROTO_UART_BAUD;
  cfg.data_bits     = UART_DATA_8_BITS;
  cfg.parity        = UART_PARITY_DISABLE;
  cfg.stop_bits     = UART_STOP_BITS_1;
  cfg.flow_ctrl     = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk    = UART_SCLK_DEFAULT;
  esp_err_t err     = uart_driver_install(kUart, kUartRxBytes, 0, 0, nullptr, 0);
  if (err == ESP_OK) {
    err = uart_param_config(kUart, &cfg);
  }
  if (err == ESP_OK) {
    err = uart_set_pin(kUart, UART_MB_TX_PIN, UART_MB_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "UART of the display not available: %s", esp_err_to_name(err));
    return;
  }
  if (xTaskCreate(Communication_Task, "comm", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "communication task not started");
  }
}

HmiLinkStatus CommunicationHost_Status(void)
{
  const uint32_t now = esp_log_timestamp();
  portENTER_CRITICAL(&s_mux);
  HmiLinkStatus status = s_status;
  const uint32_t last  = s_last_line_ms;
  portEXIT_CRITICAL(&s_mux);
  status.silence_ms = status.ever_seen ? (now - last) : 0;
  status.alive      = status.ever_seen && status.silence_ms <= PROTO_HMI_LINK_TIMEOUT_MS;
  return status;
}

bool CommunicationHost_HmiAlive(uint32_t max_silence_ms)
{
  const HmiLinkStatus status = CommunicationHost_Status();
  return !status.ever_seen || status.silence_ms <= max_silence_ms;
}

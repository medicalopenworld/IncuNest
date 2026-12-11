#include "protocol/CommTask.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "drivers/rtc_pcf8563.h"
#include "protocol.h"
#include "system/rtc_store.h"
#include "tasks/UITask.h"

namespace {

const char *TAG = "COMM";

constexpr uart_port_t kUart     = UART_NUM_0;
constexpr int kUartRxBytes      = 2048;
constexpr size_t kLineMax       = 256;
constexpr TickType_t kRxWait    = pdMS_TO_TICKS(10);
constexpr uint32_t kStackBytes  = 4096;
constexpr UBaseType_t kPriority = 3;
constexpr uint32_t kKeepalivePeriodMs = 1000;

portMUX_TYPE s_mux       = portMUX_INITIALIZER_UNLOCKED; // guards s_status
BoardLinkStatus s_status = {};
uint32_t s_last_line_ms  = 0; // 0: no line of the board yet
uint32_t s_board_epoch_ms = 0; // when s_status.clock.board_epoch was received

// RTC of this board, read once at start, before the task exists.
uint32_t s_rtc_epoch_boot = 0; // 0: nothing that can be trusted
uint32_t s_rtc_boot_ms    = 0;
RtcStoredTz s_rtc_tz      = {0, TZ_SOURCE_NONE, PROTO_TIME_SOURCE_NONE};

void sendLine(const char *line)
{
  uart_write_bytes(kUart, line, strlen(line));
}

void count(uint32_t BoardLinkStatus::*counter)
{
  portENTER_CRITICAL(&s_mux);
  (s_status.*counter)++;
  portEXIT_CRITICAL(&s_mux);
}

// --- reception --------------------------------------------------------------

void handleTel(const char *line)
{
  double air = 0.0, skin = 0.0, hum = 0.0;
  if (sscanf(line, "CTRL,TEL,%lf,%lf,%lf", &air, &skin, &hum) != 3 || !std::isfinite(air) ||
      !std::isfinite(skin) || !std::isfinite(hum)) {
    count(&BoardLinkStatus::rx_malformed);
    return;
  }
  BoardTelemetry tel = {};
  tel.air_valid      = !PROTO_TEL_TEMP_IS_UNAVAILABLE(air);
  tel.air_c          = air;
  tel.skin_valid     = !PROTO_TEL_TEMP_IS_UNAVAILABLE(skin);
  tel.skin_c         = skin;
  tel.humidity_valid = hum >= 0.0;
  tel.humidity_pct   = hum;
  portENTER_CRITICAL(&s_mux);
  s_status.tel       = tel;
  s_status.tel_known = true;
  portEXIT_CRITICAL(&s_mux);
}

void handleState(const char *line)
{
  int act = 0, mode = 0, photo = 0, mute = 0, sn = 0, hwNum = 0, numAlarms = 0, skinE = 0;
  int commStatus = 0, lang = 0, probeState = 0;
  unsigned alarmBitmask = 0;
  double airSet = 0.0, skinSet = 0.0, humSet = 0.0, photoTimeRemaining = 0.0;
  char hwRev    = '?';
  char fwVer[20] = "";
  const int parsed = sscanf(
      line, "CTRL,STATE,%d,%d,%lf,%lf,%lf,%d,%d,%d,%d,%c,%19[^,],%d,%d,%d,%lf,%d,%d,0x%X", &act,
      &mode, &airSet, &skinSet, &humSet, &photo, &mute, &sn, &hwNum, &hwRev, fwVer, &numAlarms,
      &skinE, &commStatus, &photoTimeRemaining, &lang, &probeState, &alarmBitmask);
  // 18 fields are what this stage reads; boards send 23 or 24.
  if (parsed < 18 || !std::isfinite(airSet) || !std::isfinite(skinSet) || !std::isfinite(humSet) ||
      !std::isfinite(photoTimeRemaining) || photoTimeRemaining < 0.0 || (photo != 0 && photo != 1)) {
    count(&BoardLinkStatus::rx_malformed);
    return;
  }
  BoardState state             = {};
  state.actuation              = act;
  state.controlMode            = mode;
  state.desiredAirTemperature  = airSet;
  state.desiredSkinTemperature = skinSet;
  state.desiredHumidity        = humSet;
  state.phototherapyMode       = photo;
  state.serialNumber           = sn;
  state.hwNum                  = hwNum;
  state.hwRev                  = hwRev;
  snprintf(state.fwVer, sizeof(state.fwVer), "%s", fwVer);
  state.skinModeEnabled        = skinE;
  state.photoMinutesRemaining  = static_cast<int>(photoTimeRemaining); // sent as MM.SS
  state.language               = lang;
  state.alarmBitmask           = alarmBitmask;
  portENTER_CRITICAL(&s_mux);
  s_status.state       = state;
  s_status.state_known = true;
  portEXIT_CRITICAL(&s_mux);
}

// Offers the board the time the RTC kept, brought to now with the clock of
// the ESP32 so that the touch bus is not used again for it.
void offerRtcTime(void)
{
  if (s_rtc_epoch_boot == 0) {
    return;
  }
  const uint32_t epoch = s_rtc_epoch_boot + (esp_log_timestamp() - s_rtc_boot_ms) / 1000u;
  char msg[48];
  // The time zone travels whole with the epoch; zeros mean "time, no zone".
  snprintf(msg, sizeof(msg), "HMI,RTC_TIME,%lu,%d,%u\n", static_cast<unsigned long>(epoch),
           static_cast<int>(s_rtc_tz.tzQuarters), static_cast<unsigned>(s_rtc_tz.tzSource));
  sendLine(msg);
  portENTER_CRITICAL(&s_mux);
  s_status.clock.seeds_sent++;
  portEXIT_CRITICAL(&s_mux);
}

void handleTime(const char *line)
{
  unsigned long epoch = 0;
  int tzq = 0, tzsrc = 0, src = 0;
  const int n = sscanf(line, "CTRL,TIME,%lu,%d,%d,%d", &epoch, &tzq, &tzsrc, &src);
  if (n < 1 || (epoch != 0 && (epoch < PROTO_EPOCH_MIN || epoch >= PROTO_EPOCH_MAX)) ||
      tzq < PROTO_TZ_QUARTERS_MIN || tzq > PROTO_TZ_QUARTERS_MAX || tzsrc < TZ_SOURCE_NONE ||
      tzsrc > TZ_SOURCE_MANUAL) {
    count(&BoardLinkStatus::rx_malformed);
    return;
  }
  const uint32_t now = esp_log_timestamp();
  portENTER_CRITICAL(&s_mux);
  s_status.clock.board_epoch = static_cast<uint32_t>(epoch);
  s_board_epoch_ms           = now;
  s_status.clock.board_time_src =
      (n >= 4 && src >= PROTO_TIME_SOURCE_NONE && src <= PROTO_TIME_SOURCE_MANUAL)
          ? src
          : PROTO_TIME_SOURCE_NONE;
  s_status.clock.tz_quarters = tzq;
  s_status.clock.tz_source   = tzsrc;
  portEXIT_CRITICAL(&s_mux);

  if (epoch == 0) {
    // The board has no time. One offer per broadcast received, never on our
    // own: the board sets the pace and the link gains no traffic of its own.
    offerRtcTime();
  }
}

void parse_line(const char *line)
{
  if (strncmp(line, "CTRL,", 5) != 0) {
    count(&BoardLinkStatus::rx_noise);
    return;
  }
  const uint32_t now = esp_log_timestamp();
  portENTER_CRITICAL(&s_mux);
  s_last_line_ms = (now != 0) ? now : 1;
  s_status.rx_lines++;
  portEXIT_CRITICAL(&s_mux);

  if (strncmp(line, "CTRL,TEL,", 9) == 0) {
    handleTel(line);
  } else if (strncmp(line, "CTRL,STATE,", 11) == 0) {
    handleState(line);
  } else if (strncmp(line, "CTRL,TIME,", 10) == 0) {
    handleTime(line);
  } else {
    count(&BoardLinkStatus::rx_ignored);
  }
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
        count(&BoardLinkStatus::rx_noise);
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

// --- transmission -----------------------------------------------------------

void sendKeepalive(const BoardLinkStatus &status)
{
  if (!status.alive || !status.state_known) {
    // Nothing is known about the board: only ask. Never a command line built
    // from old or default values, which a board would obey.
    sendLine("HMI,REQ,STATE\n");
    return;
  }
  const BoardState &st = status.state;
  char msg[96];
  const int n = snprintf(msg, sizeof(msg), "HMI,%d,%d,%d,%0.2f,%0.2f,%0.0f,%d,%d,%d,%d\n",
                         st.actuation, st.skinModeEnabled, st.controlMode, st.desiredAirTemperature,
                         st.desiredSkinTemperature, st.desiredHumidity, st.phototherapyMode,
                         0 /* mute: never asked from here */, st.language,
                         st.phototherapyMode ? st.photoMinutesRemaining : 0);
  if (n > 0 && n < static_cast<int>(sizeof(msg))) {
    sendLine(msg);
  }
}

void Communication_Task(void *)
{
  bool ui_ready_sent  = false;
  bool link_was_alive = false;
  uint32_t next_keepalive = esp_log_timestamp();

  offerRtcTime();

  for (;;) {
    uint8_t chunk[128];
    const int len = uart_read_bytes(kUart, chunk, sizeof(chunk), kRxWait);
    if (len > 0) {
      feed(chunk, len);
    }

    const uint32_t now           = esp_log_timestamp();
    const BoardLinkStatus status = Communication_Status();
    if (status.alive != link_was_alive) {
      if (status.alive) {
        ESP_LOGI(TAG, "board heard");
      } else {
        ESP_LOGW(TAG, "board silent for more than %u ms",
                 static_cast<unsigned>(PROTO_BOARD_LINK_TIMEOUT_MS));
      }
      link_was_alive = status.alive;
    }

    if (!ui_ready_sent && UI_IsReady()) {
      sendLine("HMI,UI_READY\n");
      ui_ready_sent = true;
    }
    if (static_cast<int32_t>(now - next_keepalive) >= 0) {
      next_keepalive = now + kKeepalivePeriodMs;
      sendKeepalive(status);
    }
  }
}

} // namespace

void Communication_Start(void)
{
  // UART0 is already the console, at the baud rate of the protocol. With the
  // driver installed and the console routed through it, a log line and a
  // protocol line are each written under the same lock and do not mix.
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
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "UART of the board not available: %s", esp_err_to_name(err));
    return;
  }
  uart_vfs_dev_use_driver(kUart);

  // The RTC is the only part of the unit that keeps the time with the power
  // off. Read once, here; a chip that is missing, has a flat cell or holds
  // something that cannot be trusted is not an error: the unit starts with
  // no date.
  s_rtc_tz = rtcStoreLoad();
  uint32_t rtc_epoch = 0;
  if (rtcRead(&rtc_epoch)) {
    s_rtc_epoch_boot              = rtc_epoch;
    s_rtc_boot_ms                 = esp_log_timestamp();
    s_status.clock.rtc_epoch_boot = rtc_epoch;
    ESP_LOGI(TAG, "RTC holds epoch %lu, stored time zone %d quarters (source %u)",
             static_cast<unsigned long>(rtc_epoch), static_cast<int>(s_rtc_tz.tzQuarters),
             static_cast<unsigned>(s_rtc_tz.tzSource));
  } else {
    ESP_LOGW(TAG, "RTC without a time that can be trusted");
  }
  if (xTaskCreate(Communication_Task, "comm", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "communication task not started");
  }
}

BoardLinkStatus Communication_Status(void)
{
  const uint32_t now = esp_log_timestamp();
  portENTER_CRITICAL(&s_mux);
  const uint32_t last = s_last_line_ms;
  const bool alive    = last != 0 && (now - last) <= PROTO_BOARD_LINK_TIMEOUT_MS;
  if (!alive) {
    // What was known belongs to a link that is gone: it must come again.
    s_status.state_known          = false;
    s_status.tel_known            = false;
    s_status.clock.board_epoch    = 0;
    s_status.clock.board_time_src = PROTO_TIME_SOURCE_NONE;
  }
  s_status.alive         = alive;
  BoardLinkStatus status = s_status;
  const uint32_t at_ms   = s_board_epoch_ms;
  portEXIT_CRITICAL(&s_mux);
  if (status.clock.board_epoch != 0) {
    status.clock.board_epoch += (now - at_ms) / 1000u;
  }
  return status;
}

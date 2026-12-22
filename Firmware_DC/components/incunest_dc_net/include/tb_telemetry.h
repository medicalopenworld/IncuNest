// What the unit tells ThingsBoard, pure part (E1.3, step 3): the telemetry
// messages, the alarm keys and when each message is due. No ESP-IDF, so it
// builds and is tested on a PC. The connection itself is tb_client in the
// motherBoard project.
//
// The key names and the conditions under which each key is sent are those of
// the current firmware over WiFi (Firmware/motherBoard/src/tasks/Wifi_OTA.cpp,
// addTelemetriesToWIFIJSON() and addConfigTelemetriesToWIFIJSON()), so the
// dashboards and rule chains of the server read a DC unit as they read any
// other. Differences, on purpose:
//   - a measurement without value is not sent (there: 0 or the last value);
//   - an alarm that clears is reported false at once (there: only when every
//     alarm had cleared, so one that cleared while another stayed active kept
//     reading as active on the server);
//   - Control_mode goes out once each time the temperature control starts
//     (there: once per run of any control, so it was missing when the
//     temperature was switched on with the humidity control already running);
//   - what was sent is remembered only once the broker took the message: the
//     caller keeps the state returned in *next only if the publish went well.
// Not sent yet, each waiting for a decision: the pulse oximeter (the current
// keys carry values of the library that DC does not expose), the battery and
// charger, the position, the hardware test and every baby_* key (personal
// data).
#pragma once

#include <stddef.h>
#include <stdint.h>

constexpr char kTbTelemetryTopic[]  = "v1/devices/me/telemetry";
constexpr char kTbAttributesTopic[] = "v1/devices/me/attributes";

// TELEMETRIES_DECIMALS of the current firmware.
constexpr int kTbDecimals = 2;

// The telemetry key of an alarm (alarm_ids.h), nullptr if it has none.
const char *tbAlarmKey(unsigned alarm_id);

// The periodic message. A float that is not finite means "no value".
struct TbPeriodicInput {
  float skin_c;
  float air_c;
  float air_redundant_c;
  float ambient_c;       // sent only together with ambient_rh_pct
  float ambient_rh_pct;
  float humidity_pct;

  float system_a;
  float system_v;
  float v5_a; // the 5 V output of the humidifier
  float v5_v;

  bool temperature_control;
  bool humidity_control;
  bool phototherapy;
  bool skin_mode;              // the control follows the skin probe
  float desired_temperature_c;
  int desired_humidity_pct;

  float fan_a;
  float heater_a;
  float lamp_a;
  bool fan_commanded;
  float fan_rpm;
  int fan_pwm; // 0..255

  // Hours of use (usage_hours.h).
  float standby_h;
  float control_h;
  float heater_h;
  float fan_h;
  float humidifier_h;
  float photo_h;

  uint32_t alarms; // being signalled, one bit per AlarmId

  bool cellular; // going out over the 2G
  int csq;       // AT+CSQ, sent only over the 2G and with a value (0..31)
};

// What the last message that reached the broker said, where the next one
// depends on it.
struct TbTelemetryState {
  bool mode_posted         = false; // Control_mode went out for this run of the temperature control
  uint32_t alarms_reported = 0;     // alarms last reported as true
  uint32_t alarms_told     = 0;     // alarms reported as true at any time since the start
};

// A new connection: what was handed to the old one may have been lost with
// it (QoS 0). The mode goes again, and so does the "false" of every alarm
// ever reported, or the server would show a cleared alarm as active.
TbTelemetryState tbStateForNewConnection(const TbTelemetryState &state);

// Builds the periodic message. *next is what the state becomes if the message
// is delivered. Returns the length, 0 if it does not fit (out is then empty
// and *next equals state).
size_t tbBuildTelemetry(const TbPeriodicInput &in, const TbTelemetryState &state,
                        TbTelemetryState *next, char *out, size_t len);

// The message sent once after each connection: who the unit is.
struct TbConfigInput {
  int32_t serial;
  int reset_reason;       // esp_reset_reason()
  int hw_num;             // 19 for the V19
  char hw_revision;       // 'A'
  const char *fw_version; // as CTRL,STATE gives it to the display
  uint32_t free_heap;
  uint32_t min_free_heap;
  uint32_t uptime_s;
  int hmi_boot_count; // -1: unknown, not sent
  int hmi_last_reset; // -1: unknown, not sent
  int language;
  bool calibrated;       // the skin probe has its two-point calibration
  bool fan_has_feedback; // the start-up test saw the tachometer
  bool cellular;         // going out over the 2G; the fields below only then
  const char *ccid;      // nullptr or "": not known, not sent
  const char *imei;
  const char *apn;
  const char *oper;
  uint32_t modem_power_cycles; // VBAT of the modem cut since the start-up
};

size_t tbBuildConfig(const TbConfigInput &in, char *out, size_t len);

// Which way the unit reaches ThingsBoard. As the current firmware, the WiFi
// wins whenever it has an address, whether or not the server answers on it.
enum class TbPath : uint8_t { None, Wifi, Cellular };
const char *tbPathName(TbPath p);

// How long the WiFi must be gone before the 2G takes over: a short drop is
// not worth a TLS handshake of mobile data.
constexpr uint32_t kTbWifiGoneMs = 30000;
TbPath tbChoosePath(bool wifi_up, uint32_t wifi_down_ms, bool ppp_up);

// How often the telemetry goes out. WiFi: TX_WIFI_PUBLISH_MS. 2G: the periods
// of the unit (mb_gprs, seconds), by what it is doing, as GPRSSetPostPeriod().
struct TbCellularPeriods {
  int32_t control_s;
  int32_t phototherapy_s;
  int32_t standby_s;
};
uint32_t tbPeriodMs(TbPath path, bool control, bool phototherapy, const TbCellularPeriods &p);

// The wait before connecting again after `fails` failures in a row (1 = the
// first). WiFi: always 30 s, TX_THINGSBOARD_RECONNECT_MS. 2G: it doubles up
// to 16 min, since every try costs the mobile data of a TLS handshake.
uint32_t tbRetryMs(TbPath path, uint32_t fails);

// When each message is due. TX_WIFI_PUBLISH_MS of the current firmware.
class TbPublishSchedule {
 public:
  static constexpr uint32_t kPeriodMs = 5000;

  // The broker accepted the connection: the configuration and a first
  // telemetry message are due at once.
  void connected(void);
  void disconnected(void);

  bool configDue(void) const { return up_ && !config_sent_; }
  void configSent(void) { config_sent_ = true; }

  bool telemetryDue(uint32_t now_ms, uint32_t period_ms = kPeriodMs) const;
  // Called for a message handed to the broker, and also for one that could
  // not be built or sent: the next try waits a full period either way.
  void telemetryTried(uint32_t now_ms);

 private:
  bool up_          = false;
  bool config_sent_ = false;
  bool ever_tried_  = false;
  uint32_t last_ms_ = 0;
};

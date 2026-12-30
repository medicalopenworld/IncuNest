#include "debug/board_state.h"

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

#include "esp_log.h"

#include "drivers/bq25730.h"
#include "modules/actuators/actuators_module.h"
#include "modules/alarms/alarms_module.h"
#include "modules/baby/baby_module.h"
#include "modules/spo2/spo2_module.h"
#include "modules/sensors/sensors_module.h"
#include "skin_probe.h"
#include "protocol/CommTask.h"
#include "system/hw_test.h"
#include "system/board_sensors.h"
#include "system/i2c_bus.h"
#include "system/power_rails.h"
#include "system/stored_settings.h"
#include "system/system_clock.h"
#include "system/tb_client.h"
#include "system/tb_ota_client.h"
#include "system/crash_reporter.h"
#include "system/ppg_snapshot.h"
#include "system/modem_manager.h"
#include "system/wifi_manager.h"

namespace {

struct Writer {
  char *buf;
  size_t len;
  size_t used;

  void add(const char *fmt, ...) __attribute__((format(printf, 2, 3)))
  {
    if (used >= len) {
      return;
    }
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf + used, len - used, fmt, args);
    va_end(args);
    if (n > 0) {
      used += static_cast<size_t>(n);
    }
  }
};

void addRail(Writer &out, const char *name, Rail rail)
{
  float volts = 0.0f;
  float amps  = 0.0f;
  if (boardReadRail(rail, &volts, &amps)) {
    out.add(",\"%s\":{\"v\":%.3f,\"a\":%.3f}", name, static_cast<double>(volts),
            static_cast<double>(amps));
  } else {
    out.add(",\"%s\":null", name);
  }
}

// Adds ,"name":value with the given number of decimals; null if not a number.
void addNumber(Writer &out, const char *name, float value, int decimals)
{
  if (std::isnan(value)) {
    out.add(",\"%s\":null", name);
  } else {
    out.add(",\"%s\":%.*f", name, decimals, static_cast<double>(value));
  }
}

// What answers on each bus, as boardStateScanBuses() found it at start-up.
// The scan addresses every device with the probe of the I2C driver. Until
// 2026-12-30 it was done inside the state query, from the HTTP task and once
// a minute: with the sensors being read from their own task it gave addresses
// where there is nothing, on both buses, cost readings of the air sensor, of
// the skin probe ADC and of the charger, and raised the alarm of the air
// sensor (finding PRB-147). At start-up nothing else uses the buses.
uint8_t s_found[16];
uint8_t s_found_j14[16];
size_t s_count     = 0;
size_t s_count_j14 = 0;
uint32_t s_scan_ms = 0;
bool s_scanned     = false;

} // namespace

void boardStateScanBuses(void)
{
  s_count     = i2cBusScan(I2cBus::Main, s_found, sizeof(s_found));
  // Empty when J14 is left as USB port (no air sensor found at start-up).
  s_count_j14 = i2cBusScan(I2cBus::AirSensor, s_found_j14, sizeof(s_found_j14));
  s_scan_ms   = esp_log_timestamp();
  s_scanned   = true;
}

size_t boardStateJson(char *buf, size_t len)
{
  Writer out = {buf, len, 0};
  out.add(",\"board\":{\"mains_ok\":%d", mainsPresentPin() ? 1 : 0);

  const uint32_t now_ms = esp_log_timestamp();
  out.add(",\"i2c\":[");
  for (size_t i = 0; i < s_count; i++) {
    out.add((i == 0) ? "%u" : ",%u", static_cast<unsigned>(s_found[i]));
  }
  out.add("],\"i2c_j14\":[");
  for (size_t i = 0; i < s_count_j14; i++) {
    out.add((i == 0) ? "%u" : ",%u", static_cast<unsigned>(s_found_j14[i]));
  }
  out.add("],\"i2c_scan_age_s\":%d", s_scanned ? static_cast<int>((now_ms - s_scan_ms) / 1000u) : -1);

  addRail(out, "system", Rail::System);
  addRail(out, "heater", Rail::Heater);
  addRail(out, "fan", Rail::Fan);
  addRail(out, "phototherapy", Rail::Phototherapy);
  addRail(out, "usb", Rail::Usb);

  // Skin probe and air sensor belong to the sensors task: its last result.
  const SensorsSnapshot sensors = sensorsSnapshot();
  if (sensors.skin_read_ok) {
    out.add(",\"skin\":{\"mv\":%.2f,\"saturated\":%s", static_cast<double>(sensors.skin_mv),
            sensors.skin_saturated ? "true" : "false");
    addNumber(out, "ohm", adcToResistance(sensors.skin_mv), 1);
    out.add(",\"reading\":\"%s\"", sensors.skin_reading == SkinProbeReading::Ok      ? "ok"
                                   : sensors.skin_reading == SkinProbeReading::Short ? "short"
                                                                                     : "open");
    // Raw: the table alone, this conversion. Filtered and the temperature of
    // the device: null when there is no recent valid value.
    addNumber(out, "c_raw", adcToCelsius(sensors.skin_mv), 2);
    const bool fresh = sensorReadingFresh(sensors.skin_ok_ms);
    addNumber(out, "c_filtered", fresh ? sensors.skin_filtered_c : NAN, 2);
    addNumber(out, "c", fresh ? sensors.skin_c : NAN, 2);
    out.add(",\"calibrated\":%s}", sensors.skin_calibrated ? "true" : "false");
  } else {
    out.add(",\"skin\":null");
  }
  // How many readings each sensor was asked for, and how many it did not give.
  out.add(",\"sensor_reads\":{\"skin\":%u,\"skin_fails\":%u,\"air\":%u,\"air_fails\":%u}",
          static_cast<unsigned>(sensors.skin_reads), static_cast<unsigned>(sensors.skin_fails),
          static_cast<unsigned>(sensors.air_reads), static_cast<unsigned>(sensors.air_fails));
  if (sensorReadingFresh(sensors.air_ok_ms)) {
    out.add(",\"air\":{\"c\":%.2f", static_cast<double>(sensors.air_c));
    addNumber(out, "rh", sensorReadingFresh(sensors.humidity_ok_ms) ? sensors.humidity_pct : NAN, 1);
    addNumber(out, "c_redundant",
              sensorReadingFresh(sensors.air_redundant_ok_ms) ? sensors.air_redundant_c : NAN, 2);
    out.add("}");
  } else {
    out.add(",\"air\":null");
  }

  out.add(",\"actuators\":");
  const size_t act_len =
      (out.used < out.len) ? actuatorsJson(out.buf + out.used, out.len - out.used) : 0;
  if (act_len > 0) {
    out.used += act_len;
  } else {
    out.add("null"); // did not fit
  }
  if (sensorReadingFresh(sensors.ambient_ok_ms)) {
    out.add(",\"ambient\":{\"c\":%.2f,\"rh\":%.1f}", static_cast<double>(sensors.ambient_c),
            static_cast<double>(sensors.ambient_rh_pct));
  } else {
    out.add(",\"ambient\":null");
  }

  // Charger: last reading of the sensors task.
  if (sensorReadingFresh(sensors.charger_ok_ms)) {
    const ChargerMeasurements &c = sensors.charger;
    out.add(",\"charger\":{\"state\":\"%s\",\"status\":%u,\"vbus_mv\":%u,\"vbat_mv\":%u,"
            "\"vsys_mv\":%u,\"iin_ma\":%u,\"ichg_ma\":%u,\"idchg_ma\":%u}",
            chargerStateName(c.state), static_cast<unsigned>(c.status),
            static_cast<unsigned>(c.vbus_mv), static_cast<unsigned>(c.vbat_mv),
            static_cast<unsigned>(c.vsys_mv), static_cast<unsigned>(c.iin_ma),
            static_cast<unsigned>(c.ichg_ma), static_cast<unsigned>(c.idchg_ma));
  } else {
    out.add(",\"charger\":null");
  }
  // What the supervisor of the charger has done (block B5).
  {
    const ChargerSupervisorStatus &cs = sensors.charger_sup;
    out.add(",\"charging\":{\"configured\":%s,\"attempts\":%u,\"failures\":%u,\"retry_s\":%u,"
            "\"diff\":\"0x%X\",\"policy\":\"%s\",\"applied\":\"%s\",\"float\":%s,"
            "\"reconfig_failing\":%s,\"comm_fault\":%s,\"stack_free\":%u}",
            cs.configured ? "true" : "false", static_cast<unsigned>(cs.config_attempts),
            static_cast<unsigned>(cs.config_failures),
            static_cast<unsigned>(cs.retry_wait_ms / 1000u),
            static_cast<unsigned>(sensors.charger_config_diff),
            charge_policy_name(cs.policy_wanted), charge_policy_name(cs.policy_applied),
            cs.in_float ? "true" : "false", cs.reconfig_failing ? "true" : "false",
            sensors.charger_comm_fault ? "true" : "false",
            static_cast<unsigned>(sensors.stack_free));
  }
  // The mains, as read 5 times a second for the detector of the alarm
  // (its state is in "alarms").
  out.add(",\"mains\":{\"valid\":%s,\"present\":%s,\"reg\":%d,\"pin\":%d,\"pin_usable\":%s,"
          "\"samples\":%u}",
          sensors.mains_valid ? "true" : "false", sensors.mains_present ? "true" : "false",
          sensors.mains_reg_valid ? (sensors.mains_reg_present ? 1 : 0) : -1,
          sensors.mains_pin ? 1 : 0, sensors.mains_pin_usable ? "true" : "false",
          static_cast<unsigned>(sensors.mains_samples));
  out.add(",\"battery\":{\"state\":%u,\"bars\":%u,\"pct\":%u,\"known\":%s,\"low\":%s}",
          static_cast<unsigned>(sensors.battery_state), static_cast<unsigned>(sensors.battery_level),
          static_cast<unsigned>(sensors.battery_pct), sensors.battery_known ? "true" : "false",
          sensors.battery_low ? "true" : "false");

  // The WiFi of the product (E1.3). No password and no SSID here: the SSID
  // is in the log when it joins.
  const WifiManagerStatus wifi = wifiManagerStatus();
  out.add(",\"net\":{\"started\":%s,\"up\":%s,\"rssi\":%d,\"bars\":%d,\"comm\":%d,"
          "\"stored\":%s,\"pending\":%s,\"attempts\":%u,\"joins\":%u,\"drops\":%u,"
          "\"last_reason\":%d,\"ntp\":%s,\"dwell_days\":%u,\"tz_requests\":%u,\"tz_ok\":%u,"
          "\"tls_internal_peak\":%d,\"stack_free\":%d}",
          wifi.started ? "true" : "false", wifi.up ? "true" : "false", wifi.rssi, wifi.bars,
          wifi.comm_status, wifi.has_stored ? "true" : "false",
          wifi.trying_pending ? "true" : "false", static_cast<unsigned>(wifi.attempts),
          static_cast<unsigned>(wifi.joins), static_cast<unsigned>(wifi.drops), wifi.last_reason,
          wifi.ntp_synced ? "true" : "false", static_cast<unsigned>(wifi.dwell_days),
          static_cast<unsigned>(wifi.tz_requests), static_cast<unsigned>(wifi.tz_ok),
          wifi.tls_internal_peak, wifi.stack_free);

  // The 2G link (E1.4). Internal RAM in bytes free at each point.
  const ModemManagerStatus modem = modemManagerStatus();
  if (modem.enabled) {
    out.add(",\"modem\":{\"phase\":\"%s\",\"fault\":\"%s\",\"crash_hold\":%s,\"retry_in_s\":%u,"
            "\"csq\":%d,\"reg\":%d,\"oper\":\"%s\",\"module\":\"%s\",\"ccid\":\"%s\",\"apn\":\"%s\","
            "\"ppp\":%s,\"tries\":%u,\"onlines\":%u,\"drops\":%u,\"fails\":%u,"
            "\"boot_ms\":%u,\"net_ms\":%u,\"dial_ms\":%u,",
            modem.phase, modem.fault, modem.crash_hold ? "true" : "false",
            static_cast<unsigned>(modem.retry_in_s), modem.csq, modem.reg_stat, modem.oper,
            modem.module, modem.ccid, modem.apn, modem.ppp_up ? "true" : "false",
            static_cast<unsigned>(modem.tries), static_cast<unsigned>(modem.onlines),
            static_cast<unsigned>(modem.drops), static_cast<unsigned>(modem.fails),
            static_cast<unsigned>(modem.boot_ms), static_cast<unsigned>(modem.net_ms),
            static_cast<unsigned>(modem.dial_ms));
    out.add("\"mem_off\":%u,\"mem_on\":%u,\"mem_ppp\":%u,\"mem_tls\":%u,\"mem_min\":%u,"
            "\"tls_done\":%s,\"tls\":%s,\"tls_ms\":%u,\"stack_free\":%d,"
            "\"cclk\":\"%s\",\"clock_reads\":%u,\"clock_valid\":%u}",
            static_cast<unsigned>(modem.mem_off_b), static_cast<unsigned>(modem.mem_on_b),
            static_cast<unsigned>(modem.mem_ppp_b), static_cast<unsigned>(modem.mem_tls_b),
            static_cast<unsigned>(modem.mem_min_b), modem.tls_done ? "true" : "false",
            modem.tls_ok ? "true" : "false", static_cast<unsigned>(modem.tls_ms), modem.stack_free, modem.cclk,
            static_cast<unsigned>(modem.clock_reads), static_cast<unsigned>(modem.clock_valid));
  }

  const TbClientStatus tb = tbClientStatus();
  out.add(",\"tb\":{\"state\":\"%s\",\"token\":%s,\"secrets\":%s,\"retry\":%u,\"requests\":%u,"
          "\"connects\":%u,\"disconnects\":%u,\"refused\":%u,\"refusal_code\":%d,\"sent\":%u,"
          "\"failed\":%u,\"too_long\":%u,\"config_sent\":%u,\"rpc\":%u,\"rpc_dropped\":%u,"
          "\"rpc_answered\":%u,\"stack_free\":%d,\"path\":\"%s\",\"connects_2g\":%u,\"sent_2g\":%u,\"open_ms\":%u}",
          tbClientStateName(tb.state), tb.has_token ? "true" : "false",
          tb.secrets_built_in ? "true" : "false", tb.provision_retry,
          static_cast<unsigned>(tb.provision_requests), static_cast<unsigned>(tb.connects),
          static_cast<unsigned>(tb.disconnects), static_cast<unsigned>(tb.refused), tb.last_refusal_code,
          static_cast<unsigned>(tb.telemetry_sent), static_cast<unsigned>(tb.telemetry_failed),
          static_cast<unsigned>(tb.telemetry_too_long), static_cast<unsigned>(tb.config_sent),
          static_cast<unsigned>(tb.rpc_received), static_cast<unsigned>(tb.rpc_dropped),
          static_cast<unsigned>(tb.rpc_answered), tb.stack_free, tbPathName(tb.path),
          static_cast<unsigned>(tb.connects_2g), static_cast<unsigned>(tb.telemetry_sent_2g),
          static_cast<unsigned>(tb.open_ms));

  const TbOtaStatus ota = tbOtaStatus();
  out.add(",\"tb_ota\":{\"state\":\"%s\",\"assigned\":\"%s\",\"chunk\":%u,\"chunks\":%u,"
          "\"downloads\":%u,\"failures\":%u,\"last_error\":\"%s\",\"dropped\":%u}",
          ota.state != nullptr ? ota.state : "off", ota.version, static_cast<unsigned>(ota.chunk),
          static_cast<unsigned>(ota.chunks), static_cast<unsigned>(ota.downloads),
          static_cast<unsigned>(ota.failures), ota.last_error, static_cast<unsigned>(ota.dropped));

  const PpgSnapshotStatus ppg = ppgSnapshotStatus();
  out.add(",\"ppg_snapshot\":{\"state\":\"%s\",\"samples\":%u,\"captures\":%u,\"sent\":%u,\"not_ready\":%u}",
          ppg.state, static_cast<unsigned>(ppg.samples), static_cast<unsigned>(ppg.captures),
          static_cast<unsigned>(ppg.sent), static_cast<unsigned>(ppg.not_ready));

  const CrashReportStatus crash = crashReportStatus();
  out.add(",\"crash\":{\"pending\":%s,\"sent\":%s,\"reason\":\"%s\",\"reboots\":%u,\"task\":\"%s\",\"wdt\":\"%s\",\"tail\":\"%s\"}",
          crash.pending ? "true" : "false", crash.sent ? "true" : "false", crash.reason,
          static_cast<unsigned>(crash.reboots), crash.task, crash.wdt, crash.tail);

  {
    char hw[700];
    if (hwTestJson(hw, sizeof(hw)) > 0) {
      out.add(",\"hw_test\":%s", hw);
    }
  }

  const HmiLinkStatus hmi = CommunicationHost_Status();
  out.add(",\"hmi\":{\"seen\":%s,\"alive\":%s,\"silence_ms\":%u,\"lines\":%u,\"commands\":%u,"
          "\"malformed\":%u,\"unhandled\":%u,\"noise\":%u,\"injected\":%u,\"last_unhandled\":\"%s\","
          "\"display_boots\":%d,\"display_last_reset\":%d,\"wifi_lines\":%u,\"wifi_refused\":%u,"
          "\"max_turn_ms\":%u",
          hmi.ever_seen ? "true" : "false", hmi.alive ? "true" : "false",
          static_cast<unsigned>(hmi.silence_ms), static_cast<unsigned>(hmi.rx_lines),
          static_cast<unsigned>(hmi.rx_commands), static_cast<unsigned>(hmi.rx_malformed),
          static_cast<unsigned>(hmi.rx_unhandled), static_cast<unsigned>(hmi.rx_noise),
          static_cast<unsigned>(hmi.rx_injected), hmi.last_unhandled, hmi.display_boots,
          hmi.display_last_reset, static_cast<unsigned>(hmi.wifi_lines),
          static_cast<unsigned>(hmi.wifi_refused), static_cast<unsigned>(hmi.max_turn_ms));
  if (hmi.has_cmd) {
    out.add(",\"cmd\":{\"act\":%d,\"mode\":%d,\"skin_mode\":%d,\"air_set\":%.2f,\"skin_set\":%.2f,"
            "\"hum_set\":%.0f,\"photo\":%d,\"photo_min\":%d,\"mute\":%d,\"lang\":%d}",
            hmi.last_cmd.actuation, hmi.last_cmd.controlMode, hmi.last_cmd.skinModeEnabled,
            hmi.last_cmd.desiredAirTemperature, hmi.last_cmd.desiredSkinTemperature,
            hmi.last_cmd.desiredHumidity, hmi.last_cmd.phototherapyMode,
            hmi.last_cmd.photoMinutesRemaining, hmi.last_cmd.muteAlarm, hmi.last_cmd.language);
  } else {
    out.add(",\"cmd\":null");
  }
  // What the board would apply (nothing is applied in block A of E1.2).
  out.add(",\"would_apply\":{\"act\":%d,\"mode\":%d,\"temperature\":%s,\"set_c\":%.2f,"
          "\"humidity\":%s,\"set_pct\":%d,\"photo\":%s,\"photo_timer\":%s,\"photo_left_s\":%u,"
          "\"lang\":%d}}",
          hmi.actuation, hmi.control_mode, hmi.temperature_control ? "true" : "false",
          static_cast<double>(hmi.desired_temperature), hmi.humidity_control ? "true" : "false",
          hmi.desired_humidity, hmi.phototherapy_requested ? "true" : "false",
          hmi.photo_timer_active ? "true" : "false", static_cast<unsigned>(hmi.photo_left_s),
          hmi.language);
  out.add(",\"usage_h\":{\"standby\":%.3f,\"ctrl\":%.3f,\"heater\":%.3f,\"fan\":%.3f,"
          "\"hum\":%.3f,\"photo\":%.3f,\"saves\":%u,\"save_errors\":%u}",
          static_cast<double>(hmi.usage_h[0]), static_cast<double>(hmi.usage_h[1]),
          static_cast<double>(hmi.usage_h[2]), static_cast<double>(hmi.usage_h[3]),
          static_cast<double>(hmi.usage_h[4]), static_cast<double>(hmi.usage_h[5]),
          static_cast<unsigned>(hmi.usage_saves), static_cast<unsigned>(hmi.usage_save_errors));
  out.add(",\"clock\":{\"epoch\":%lu,\"src\":%d,\"tzq\":%d,\"tzsrc\":%d,\"kept\":\"%s\",\"kept_age_ms\":%lu}",
          static_cast<unsigned long>(systemClockNowEpoch()), static_cast<int>(systemClockSource()),
          static_cast<int>(tz_source_quarters()), static_cast<int>(tz_source_origin()),
          systemClockKeepResult(), static_cast<unsigned long>(systemClockKeepAgeMs()));
  out.add(",\"alarms\":");
  const size_t alarms_len = (out.used < out.len) ? alarmsJson(out.buf + out.used, out.len - out.used) : 0;
  if (alarms_len > 0) {
    out.used += alarms_len;
  } else {
    out.add("null"); // did not fit
  }
  out.add(",\"baby\":");
  const size_t baby_len = (out.used < out.len) ? babyModuleJson(out.buf + out.used, out.len - out.used) : 0;
  if (baby_len > 0) {
    out.used += baby_len;
  } else {
    out.add("null"); // did not fit
  }
  out.add(",\"spo2\":");
  const size_t spo2_len = (out.used < out.len) ? spo2Json(out.buf + out.used, out.len - out.used) : 0;
  if (spo2_len > 0) {
    out.used += spo2_len;
  } else {
    out.add("null"); // did not fit
  }
  out.add(",\"settings\":");
  const size_t settings_len =
      (out.used < out.len) ? storedSettingsJson(out.buf + out.used, out.len - out.used) : 0;
  if (settings_len > 0) {
    out.used += settings_len;
  } else {
    out.add("null"); // did not fit
  }

  out.add("}");
  return (out.used < len) ? out.used : 0;
}

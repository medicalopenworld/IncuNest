/*
 * What the display keeps in its own NVS (stage D6).
 *
 * Pure logic over KvStore, tested on a PC (test_dc_disp_settings). Namespace,
 * keys and types are those of the current display (Arduino Preferences,
 * Firmware/Display_HMI/include/config/EEPROM_defines.h), so that a display can
 * go from one firmware to the other and back without losing its settings:
 *
 *   hmi_cfg:lang        u8   language, 0..NUM_LANGUAGES-1 of control_types.h
 *   hmi_cfg:hum_en      u8   the humidity panel is shown
 *   hmi_cfg:hum_en_frc  u8   mark: hum_en was forced to 1 once (see below)
 *   hmi_cfg:svc_en      u8   the service reminder opens by itself
 *   hmi_cfg:rtc_tz      u32  disp_rtc.h
 *
 * Decision A7 of the plan of the display: nothing else. Set points, mode and
 * actuation belong to the board; the name of the baby stays in RAM; no boot
 * counter. dark_mode, serial, disp_freq and the rest are left as they are.
 *
 * The current display erases the whole of hmi_cfg (and the WiFi credentials)
 * at start when the key lang is missing. So the first thing this display
 * writes, once, is lang.
 */
#pragma once

#include <cstdint>

#include "kv_store.h"

constexpr char kDispNsCfg[]          = "hmi_cfg";
constexpr char kDispKeyLang[]        = "lang";
constexpr char kDispKeyHumEn[]       = "hum_en";
constexpr char kDispKeyHumEnForced[] = "hum_en_frc";
constexpr char kDispKeySvcEn[]       = "svc_en";
constexpr char kDispKeyRtcTz[]       = "rtc_tz";

constexpr uint8_t kDispLangDefault  = 1; // ENGLISH, the fallback of the catalogue
constexpr uint8_t kDispHumEnDefault = 1;
constexpr uint8_t kDispSvcEnDefault = 1;

struct DispSettings {
  uint8_t language;      // always valid
  bool humidity_enabled; // the HUMIDITY CONTROL switch
  bool service_reminder; // the SERVICE REMINDER switch
};

// What hum_en is at this start, as hum_en_on_boot() of the current display:
// a unit without the mark gets hum_en = 1 once (and the mark); with the mark,
// what is stored, or the default when the key is missing.
struct DispHumEnBoot {
  uint8_t value;
  bool write; // store value in hum_en and set the mark
};
DispHumEnBoot dispHumEnOnBoot(bool forced, bool has_key, uint8_t stored);

struct DispSettingsLoad {
  DispSettings settings;
  int writes;       // keys written by this load (0 on a normal start)
  int write_errors; // of those, the ones the store refused
};

// Reads the settings at start. Writes only what the rules above ask for:
// lang when it is missing, hum_en and its mark the first time. A value that
// cannot be read or is out of range gives the default and is left alone.
DispSettingsLoad dispSettingsLoad(KvStore &kv);

enum class DispSettingKey : uint8_t { Language, HumidityEnabled, ServiceReminder };

// Stores one setting. Error for a language out of range (nothing is written).
KvStatus dispSettingsStore(KvStore &kv, DispSettingKey key, uint8_t value);

// The humidity panel is shown when the control is enabled, and always while
// the board reports the humidity control on: a running humidifier is never
// off the screen (the current display hides it, DIF of stage D6).
bool dispHumidityPanelVisible(bool enabled, bool state_known, bool humidity_on);

// Whether the HUMIDITY CONTROL switch may change. Enabling is always fine.
// Disabling is refused while the humidity control is on, and without a
// current state (it cannot be known): the current display switches the
// humidity off from this switch, with no confirmation.
enum class DispHumEnChange : uint8_t { Ok, HumidityRunning, NoState };
DispHumEnChange dispHumEnChangeAllowed(bool want_enabled, bool state_live, bool humidity_on);

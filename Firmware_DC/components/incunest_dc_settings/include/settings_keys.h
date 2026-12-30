/*
 * NVS namespaces and keys of the motherBoard settings. Same strings as the
 * current firmware (Firmware/motherBoard/include/config/preferences_keys.h and
 * the literals of src/system/EEPROM.cpp), so both firmwares share the data of
 * a unit. Only what incunest_dc_settings reads or writes.
 */
#pragma once

namespace settings_keys {

// Namespaces
constexpr char NS_CFG[]    = "mb_cfg";
constexpr char NS_CAL[]    = "mb_cal";
constexpr char NS_WIFI[]   = "mb_wifi";
constexpr char NS_GPRS[]   = "mb_gprs";
constexpr char NS_RT[]     = "mb_rt";
constexpr char NS_STATE[]  = "mb_state";
constexpr char NS_PHOTO[]  = "photo";
constexpr char NS_EEPROM[] = "eeprom"; // legacy layout, migrated once

// mb_cfg
constexpr char KEY_LANG[]               = "lang";            // u8
constexpr char KEY_SERIAL[]             = "serial";          // i32
constexpr char KEY_CTRL_MODE[]          = "ctrl_mode";       // u8
constexpr char KEY_CTRL_TEMP[]          = "ctrl_temp";       // float
constexpr char KEY_CTRL_HUM[]           = "ctrl_hum";        // u8
constexpr char KEY_FAN_PWR_SUPPLY_PWM[] = "fan_pwr_sup_pwm"; // i32
constexpr char KEY_HEAT_MAX_A[]         = "heat_max_A";      // float
constexpr char KEY_SKIN_T_MAX[]         = "skin_t_max";      // float
// Not in the current firmware: which default skin_t_max was checked against
// (settings_defaults::kSkinCutoutRev), so that the old one is raised once.
constexpr char KEY_SKIN_T_MAX_REV[]     = "skin_t_max_rev";  // u8
constexpr char KEY_AIR_T_MAX[]          = "air_t_max";       // float
constexpr char KEY_FAN_CTL_PWM[]        = "fan_ctl_pwm";     // i32
constexpr char KEY_FAN_RPM_FEEDBACK[]   = "fan_rpm_fb";      // u8
constexpr char KEY_FAN_PID_EN[]         = "fan_pid_en";      // u8

// mb_cal (all float)
constexpr char KEY_CAL_SK_LOW[]  = "cal_sk_low";
constexpr char KEY_CAL_SK_RNG[]  = "cal_sk_rng";
constexpr char KEY_CAL_REF_RNG[] = "cal_ref_rng";
constexpr char KEY_CAL_REF_LOW[] = "cal_ref_low";
constexpr char KEY_FT_SKIN[]     = "ft_skin";
constexpr char KEY_FT_AIR[]      = "ft_air";

// mb_wifi (str): only cleared and written empty on the first boot
constexpr char KEY_SSID[]     = "ssid";
constexpr char KEY_PASSWORD[] = "password";

// mb_gprs
constexpr char KEY_PROVISIONED[]  = "provisioned";  // u8
constexpr char KEY_TOKEN[]        = "token";        // str
constexpr char KEY_ACT_PERIOD[]   = "act_period";   // i32
constexpr char KEY_PHOTO_PERIOD[] = "photo_period"; // i32
constexpr char KEY_STBY_PERIOD[]  = "stby_period";  // i32

// mb_rt: lifetime counters and service bases (float) and service epochs (u32)
constexpr char KEY_RT_STANDBY[]        = "standby";
constexpr char KEY_RT_CTRL[]           = "ctrl_time";
constexpr char KEY_RT_HEATER[]         = "heater_t";
constexpr char KEY_RT_FAN[]            = "fan_t";
constexpr char KEY_RT_PHOTO[]          = "photo_t";
constexpr char KEY_RT_HUM[]            = "hum_t";
constexpr char KEY_SVC_BASE_HEATER[]   = "svc_b_heater";
constexpr char KEY_SVC_BASE_FAN[]      = "svc_b_fan";
constexpr char KEY_SVC_BASE_HUM[]      = "svc_b_hum";
constexpr char KEY_SVC_BASE_PHOTO[]    = "svc_b_photo";
constexpr char KEY_SVC_EPOCH_HEATER[]  = "svc_e_heater";
constexpr char KEY_SVC_EPOCH_FAN[]     = "svc_e_fan";
constexpr char KEY_SVC_EPOCH_HUM[]     = "svc_e_hum";
constexpr char KEY_SVC_EPOCH_PHOTO[]   = "svc_e_photo";

// mb_state
constexpr char KEY_PHOTO_ACTIVE[]  = "photo_active";  // u8
constexpr char KEY_ACTUATION[]     = "actuation";     // u8
constexpr char KEY_PHOTO_PWM[]     = "photo_pwm";     // u8
constexpr char KEY_PHOTO_PWM_TGT[] = "photo_pwm_tgt"; // u16, mA
// Faults of the heater that outlive a restart (heater_lock.h, findings PRB-42
// and PRB-88). A key the current firmware does not have.
constexpr char KEY_HEATER_LOCK[]   = "heater_lock";   // u8, bits
// The lamp was switched off for too much current and has not been ordered off
// since (phototherapy_control.h, finding PRB-133). A key the current firmware
// does not have.
constexpr char KEY_PHOTO_OVER[]    = "photo_over";    // u8, 0/1

// photo: phototherapy timer
constexpr char KEY_PHOTO_TIMER_ACTIVE[] = "active"; // u8 (putBool)
constexpr char KEY_PHOTO_TIMER_MINS[]   = "mins";   // i32

// eeprom
constexpr char KEY_EEPROM_DATA[] = "data"; // blob of 512 bytes

} // namespace settings_keys

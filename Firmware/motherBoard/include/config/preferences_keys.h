#pragma once
// NVS (Preferences) namespace and key names

// --------------- Preferences namespaces ---------------
constexpr char NS_CFG[]   = "mb_cfg";
constexpr char NS_CAL[]   = "mb_cal";
constexpr char NS_WIFI[]  = "mb_wifi";
constexpr char NS_GPRS[]  = "mb_gprs";
constexpr char NS_RT[]    = "mb_rt";
constexpr char NS_STATE[] = "mb_state";
constexpr char NS_FTEST[]  = "mb_ftest";
// Estado por clave de la configuracion remota (modules/config/runtime_config):
// un blob "k0".."k8" por parametro con el ultimo valor remoto visto, si hay
// cambio local que lo gana, y origen y epoch del ultimo cambio.
constexpr char NS_RCFG[]  = "mb_rcfg";

// --------------- Key names: mb_cfg ---------------
constexpr char KEY_LANG[]        = "lang";
constexpr char KEY_SERIAL[]      = "serial";
constexpr char KEY_CTRL_MODE[]   = "ctrl_mode";
constexpr char KEY_CTRL_TEMP[]   = "ctrl_temp";
constexpr char KEY_CTRL_HUM[]    = "ctrl_hum";
constexpr char KEY_FAN_PWR_SUPPLY_PWM[] = "fan_pwr_sup_pwm";
constexpr char KEY_HEAT_MAX_A[]  = "heat_max_A";
constexpr char KEY_SKIN_T_MAX[]  = "skin_t_max";
constexpr char KEY_AIR_T_MAX[]   = "air_t_max";
constexpr char KEY_HEATER_TEST[] = "heater_test";
constexpr char KEY_FAN_CTL_PWM[] = "fan_ctl_pwm";
constexpr char KEY_FAN_RPM_FEEDBACK[] = "fan_rpm_fb";
constexpr char KEY_FAN_PID_EN[] = "fan_pid_en";

// --------------- Key names: mb_cal ---------------
constexpr char KEY_CAL_SK_LOW[]  = "cal_sk_low";
constexpr char KEY_CAL_SK_RNG[]  = "cal_sk_rng";
constexpr char KEY_CAL_REF_RNG[] = "cal_ref_rng";
constexpr char KEY_CAL_REF_LOW[] = "cal_ref_low";
constexpr char KEY_FT_SKIN[]     = "ft_skin";
constexpr char KEY_FT_AIR[]      = "ft_air";

// --------------- Key names: mb_wifi ---------------
constexpr char KEY_SSID[]     = "ssid";
constexpr char KEY_PASSWORD[] = "password";
// Permanencia en la red WiFi (modules/util/wifi_dwell.h). Se escribe SOLO
// cuando wifi_dwell_update() dice que el estado ha cambiado: como maximo una
// vez por dia UTC y red, mas una por cambio de red. Un enlace que parpadea no
// produce ninguna escritura.
constexpr char KEY_DWELL_SSID[]  = "dw_ssid";
constexpr char KEY_DWELL_FIRST[] = "dw_first";
constexpr char KEY_DWELL_DAY[]   = "dw_day";
constexpr char KEY_DWELL_DAYS[]  = "dw_days";

// --------------- Key names: mb_gprs ---------------
constexpr char KEY_PROVISIONED[]  = "provisioned";
constexpr char KEY_TOKEN[]        = "token";
constexpr char KEY_ACT_PERIOD[]   = "act_period";
constexpr char KEY_PHOTO_PERIOD[] = "photo_period";
constexpr char KEY_STBY_PERIOD[]  = "stby_period";

// --------------- Key names: mb_rt ---------------
constexpr char KEY_RT_STANDBY[]  = "standby";
constexpr char KEY_RT_CTRL[]     = "ctrl_time";
constexpr char KEY_RT_HEATER[]   = "heater_t";
constexpr char KEY_RT_FAN[]      = "fan_t";
constexpr char KEY_RT_PHOTO[]    = "photo_t";
constexpr char KEY_RT_HUM[]      = "hum_t";

// Servicio por horas (modules/service/service_hours.cpp). La BASE es el valor
// del contador de vida (KEY_RT_*) en el ultimo servicio registrado; el EPOCH es
// cuando se registro (UTC, 0 = sin hora valida o nunca). Los contadores de vida
// no se reinician al registrar un servicio. Max 15 caracteres por clave.
constexpr char KEY_SVC_BASE_HEATER[] = "svc_b_heater";
constexpr char KEY_SVC_BASE_FAN[]    = "svc_b_fan";
constexpr char KEY_SVC_BASE_HUM[]    = "svc_b_hum";
constexpr char KEY_SVC_BASE_PHOTO[]  = "svc_b_photo";
constexpr char KEY_SVC_EPOCH_HEATER[] = "svc_e_heater";
constexpr char KEY_SVC_EPOCH_FAN[]    = "svc_e_fan";
constexpr char KEY_SVC_EPOCH_HUM[]    = "svc_e_hum";
constexpr char KEY_SVC_EPOCH_PHOTO[]  = "svc_e_photo";

// --------------- Key names: mb_state ---------------
constexpr char KEY_PHOTO_ACTIVE[] = "photo_active";
constexpr char KEY_ACTUATION[]    = "actuation";
// PWM de fototerapia extrapolado por actuatorsTest() para la corriente
// objetivo. Se guarda porque en un arranque con restoreState (caida) el
// autotest NO corre, y sin esto la semilla caia en un 40 % fijo que no apunta
// a ningun objetivo y depende de la unidad. Ver known_issues.md #17.
constexpr char KEY_PHOTO_PWM[]    = "photo_pwm";
// Objetivo de corriente (en mA) para el que se calibro KEY_PHOTO_PWM. Si
// PHOTO_TARGET_CURRENT cambia por firmware, la semilla guardada corresponde a
// OTRO punto de trabajo y se descarta. Sin esto, al pasar de 0.27 a 0.45 A la
// lampara arrancaba en el PWM convergido para 0.27 y subia despacio.
constexpr char KEY_PHOTO_PWM_TGT[] = "photo_pwm_tgt";

// --------------- Key names: mb_ftest ---------------
constexpr char KEY_FTEST_EPOCH[] = "epoch";
constexpr char KEY_FTEST_PASS[]  = "pass";
constexpr char KEY_FTEST_FAIL[]  = "fail";
constexpr char KEY_FTEST_WARN[]  = "warn";
constexpr char KEY_FTEST_RUN[]   = "run";
constexpr char KEY_FTEST_FW[]    = "fw";
constexpr char KEY_FTEST_SB_FW[] = "sb_fw";
constexpr char KEY_FTEST_PROBE[] = "probe";
// ICCID de la SIM que consta activada (modules/factory_test/sim_active_store.h).
constexpr char KEY_FTEST_SIM_OK[] = "sim_ok";

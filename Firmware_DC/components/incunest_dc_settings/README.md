# incunest_dc_settings

Settings of the motherBoard kept in NVS (step A2 of E1.2): a port of
`Firmware/motherBoard/src/system/EEPROM.cpp` (`initEEPROM`, `loaddefaultValues`,
`migrateFromEeprom`, `recapVariables`) at commit `3ffb643a`.

A unit moves between the current firmware and IncuNest-DC without losing its
settings: same namespaces, keys and NVS types (`settings_keys.h`), same
defaults, same clamps on read, same first-boot behaviour.

- `kv_store.h`: the store, abstract. On the board, `NvsKvStore`
  (`components/incunest_dc_nvs_kv`); on the PC, `FakeKvStore`
  (`host_tests/support`).
- `settings.h`: `DeviceSettings`, `settingsLoad()` and its report.

## Types

Arduino Preferences stores `putFloat` as a 4-byte blob, `putInt` as i32,
`putUChar`/`putBool` as u8, `putUShort` as u16, `putUInt`/`putULong` as u32.
NVS types are strict: a value read with another type is not found and takes its
default. Checked against the NVS of the bench V19 under firmware 18.65.0.

## Behaviour kept on purpose

- First boot = `mb_cfg:lang` missing. It migrates the legacy `eeprom/data`
  blob if there is one, otherwise clears `mb_cfg`, `mb_cal`, `mb_wifi`,
  `mb_gprs`, `mb_rt`, `mb_state` and `photo`, writes the defaults and puts back
  the serial number the flasher may have left.
- The defaults write `act_period`, `photo_period`, `stby_period` in `mb_cfg`
  while they are read from `mb_gprs`: finding PRB-34. Both end up on 60/180/3600.
- A thermal cutout above 40 °C is clamped; an air cutout below the 39 °C
  setpoint ceiling is only reported (not migrated, as in the current firmware).
- Values corrected on read are corrected in memory only: a normal boot writes
  nothing.

## Changed on purpose

- The default skin cutout is 38 °C, not 37.5 °C, which is the highest skin
  setpoint itself (finding PRB-12). A unit that stored 37.5 °C is raised to 38 °C
  once, on its first boot with this firmware: two writes, the value and
  `mb_cfg:skin_t_max_rev`, a key the current firmware does not have (the other
  ones are `mb_state:heater_lock` and `mb_state:photo_over`, which the control
  writes: `heater_lock.h` and `phototherapy_control.h`). Any
  other stored value stays; one that is not above 37.5 °C is reported.
- The stored setpoint is checked against the window of the stored mode
  (findings PRB-03 and PRB-57): 30 to 39 °C in air, 35 to 37.5 °C in skin, with 32
  and 36.5 °C as fallbacks. The current firmware checks the air window in
  both modes.
- What a reset restores (therapy, phototherapy and its timer) follows the
  current firmware: nothing after power-on or brownout. `settingsLoad()`
  decides it; applying it is block B.

## Written at run time

- Setpoint, mode, actuation and phototherapy changes from the display (A3,
  through `incunest_dc_hmi_link`): same keys, types and conditions as the
  current firmware.
- Service bases and dates (`ServiceStore`, `svc_b_*` and `svc_e_*` in
  `mb_rt`), on `HMI,SERVICE_DONE`.
- Hours of use (`UsageHours`, the counters `standby`, `ctrl_time`,
  `heater_t`, `fan_t`, `hum_t` and `photo_t` of `mb_rt`): a port of
  `timeTrackHandler()` (`src/system/updateData.cpp`). Same keys, types, units
  (hours) and write period (15 min), and the same rules for what counts.
  Different on purpose:
  - time is counted continuously; the current firmware restarts its 15 min
    count on every change of state, so a therapy shorter than 15 min never
    counted and up to 14 min were lost at each change;
  - phototherapy counts only real exposure (lamp lit by its control, no bench
    order, no lamp fault), the rule of the minutes of each baby; the current
    firmware counts the order except a bench test;
  - only the counters that grew are written.

## Not here yet

Written at run time by the current firmware and ported with the step that
uses them: `mb_state` and `photo` (B4), `alm_hist` (A5), `batt`
(B5), `mb_baby` (C2), `mb_rcfg` and `mb_gprs` tokens (E1.3/E1.4), `mb_ftest`
and `diag` (E1.5).

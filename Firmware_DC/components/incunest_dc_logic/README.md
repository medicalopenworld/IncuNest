# incunest_dc_logic

Pure logic of the motherBoard, ported from the current firmware: alarms
(state machine, window, history, alarm test, policy, texts, audio pattern),
control decisions (fan guard, heater supply limit, phototherapy override,
slew, fault and expiry latch, PID wrapper), power (mains detector, battery
gauge, charge policy, modem power cycle), time (civil time, time and time-zone
source, time protocol), runtime configuration rules, baby profile, family
notice, service hours, factory-test summary and small utilities.

None of it touches hardware or the RTOS, so it builds both as an ESP-IDF
component and on a PC, where `Firmware_DC/host_tests` tests it (step A1 of
E1.2).

## Origin

Copied on 2026-12-12 from `Firmware/` at commit `3ffb643a` (branch `dev`),
the base of the `incunest-dc-e1-1` branch:

| Here | There |
| --- | --- |
| `modules/` | `Firmware/motherBoard/src/modules/` |
| `include/config/` | `Firmware/motherBoard/include/config/` |
| `shared/include/`, `shared/src/` | `Firmware/shared/include/`, `Firmware/shared/src/` |
| `../../host_tests/test_*/` | `Firmware/motherBoard/test/test_*/` |

The set of files is exactly what the host tests of the current firmware build
(`[env:native]` of `Firmware/motherBoard/platformio.ini`) plus the headers they
include, except:

- The SensorBoard modules (`modules/sensorboard_comm/`) and their 8 test
  suites: the SensorBoard is outside E1 until Alex and Pablo decide on it.
- `shared/include/protocol.h`: IncuNest-DC keeps its own, in the
  `incunest_dc_protocol` component.

The files are copied as they were, Spanish comments included, so that they can
be compared with their origin. Changes, all of them on purpose:

| File | Change | Why |
| --- | --- | --- |
| `modules/util/tz_source.h` | `TzSource` is no longer defined here; the header includes `protocol.h` | `TzSource` is the `tzsrc` field of `CTRL,TIME` and `incunest_dc_protocol` already defines it, with the same values. Two definitions do not compile together. |
| `modules/config/runtime_config_rules.cpp` | Four literal NUL bytes written as `'\0'` | Finding PRB-32 of the findings register. |

## Rules

- No hardware, no RTOS, no ESP-IDF headers: anything that needs them belongs
  in `motherBoard/main`. A module that breaks this stops building in
  `host_tests`.
- A change to a file here comes with its test in `host_tests`.
- `sources.cmake` is the single list of sources, for the component and for the
  host tests.

## Use by the firmware

The motherBoard requires this component since step A2 of E1.2, through
`incunest_dc_settings` (alarm cutout clamps and configuration sanitizers). Each
other part enters the motherBoard when the E1.2 step that needs it does.
`runtime_config_rules` and `ppg_snapshot_plan` used the ArduinoJson library in
the current firmware. Here they do not: the JSON is read with
`modules/util/json_reader` and the numbers are written with
`modules/util/json_number_text`, which gives the same text as that library
(6.21.5) character by character. The component has no third-party dependency.

`modules/control/pid_wrapper` of the current firmware is NOT here: it is tested
there, but its four loops regulate with Arduino-PID-Library (`PID_v1`), finding
PRB-33. IncuNest-DC regulates with `PidV1` (`components/incunest_dc_control`),
which reproduces the arithmetic of that library and is the one under test.

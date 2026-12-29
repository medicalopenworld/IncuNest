# incunest_dc_alarms

Alarm system of the motherBoard, step A5 of E1.2. Pure logic (no hardware, no
RTOS) on top of the alarm modules of `incunest_dc_logic`, which are the ones
of the current firmware unchanged: `alarm_machine`, `alarm_policy`,
`alarm_test`, `alarm_history`, `alarm_window`, `alarm_audio_pattern`.

| File | What it is | In the current firmware |
|---|---|---|
| `alarm_detectors` | The checks that declare each condition | `security.cpp`: `checkThermalCutOuts`, `checkAlarms`, `sensorHealthMonitor`, `powerSupplyCheck`, `checkHmiLink` |
| `alarm_buzzer` | PWM duty of the buzzer at each instant | `Buzzer.cpp`: `buzzerAlarmUpdate` |
| `alarm_engine` | One cycle, requests of the operator, forced conditions | `security.cpp`: `securityCheck`, `publishAlarmChanges`, `driveAlarmBuzzer`; handlers of `CommTask.cpp` |
| `alarm_bench` | Bench orders: made-up measurements for the alarm checks, forced conditions | nothing (the current firmware has `/debug/alarm`) |

Host tests: `test_dc_alarm_detectors`, `test_dc_alarm_buzzer`,
`test_dc_alarm_engine`, `test_dc_alarm_bench`.

The lines the alarms exchange with the display (`CTRL,ALM`, `HMI,ALM_SILENCE`…)
are in `incunest_dc_hmi_link` (`hmi_alarms.h`). The task, the history in NVS
and the buzzer are in `motherBoard/main/modules/alarms` and
`motherBoard/main/drivers/buzzer.*`.

## One owner

`alarm_machine`, `alarm_test` and `alarm_history` keep their state in globals
with no lock. Only the task that owns the `AlarmEngine` calls them; the rest
of the firmware sends it requests and reads the `AlarmOutputs` it publishes.
In the current firmware four tasks write that state (finding PRB-40).

## Conditions

Declared by `AlarmDetectors`, with the thresholds and times of the current
firmware:

| Id | Condition | Declared when |
|---|---|---|
| 1 | Air thermal cut-out | air above the cut-out; withdrawn 0.5 °C below |
| 2 | Skin thermal cut-out | skin above the cut-out; withdrawn 0.2 °C below |
| 3 | Air sensor fault | no good reading for 5 s |
| 4 | Skin probe fault, skin mode | control on, skin mode, no good reading for 5 s |
| 15 | Skin probe fault, air mode | control on, air mode, a probe that read and stopped for 5 s |
| 8, 10 | Temperature above the set point | control on, more than 1 °C above; announced after the stabilisation window |
| 9, 11 | Temperature below the set point | control on, more than 1 °C below, after the stabilisation window (30 min) |
| 16 | Humidity deviation | humidity control on, more than 10 %RH away, after its own window: 30 min from every switch-on of the humidity control (finding PRB-81) |
| 13 | Supply undervoltage | system rail between 0 and 8 V, looked at every 2 s. Once found it ends only after the rail has been at 10 V or more for 60 s without a break (finding PRB-47) |
| 14 | Link with the display lost | 5 s without a line; 15 s after start-up if never seen |
| 20 | Phototherapy lamp fault | the control of the lamp says so (`phototherapy_control.h`): lit, past its 3 s of settling, and below 0.05 A or without a new reading for 5 checks a second apart; withdrawn at 0.08 A. Also while the control has switched the lamp off for too much current (above 2.0 A in 3 readings in a row, finding PRB-71), until the phototherapy is ordered off. Medium priority, not latching, cuts nothing |
| 7 | Mains interruption | the mains detector of the current firmware (`mains_detector.h`), one sample for every reading of the mains (200 ms apart): two in a row without mains declare it, ten in a row with mains withdraw it, and never before the mains have been seen twice since start-up. A reading that is not valid changes nothing. Medium priority, not latching, cuts nothing |
| 17 | Heater current monitor fault | the sensors task says the monitor of the heater current is lost (10 failed readings in a row, 2 s). It ends by itself once the monitor has answered for 60 s without one failed reading (finding PRB-41). Medium priority, not latching, cuts the heater |
| 21 | Low battery | the battery gauge says discharging and at 10 % or less. Switched off with `PROTO_BATT_ENABLED 0`, as in the current firmware |
| 24 | Charger fault | the sensors task says the charger (BQ25730) has given no valid reading of the mains for 30 s, or its configuration is failing (finding PRB-07). Low priority, cuts nothing, ends by itself. The mains alarm stays as it was meanwhile, as in the current firmware |
| 25 | Humidifier overload | the humidity control has stopped the humidifier for an overload of its connector (finding PRB-66), until the humidity is switched off at the display. Low priority, cuts nothing: the control has already stopped it |
| 26 | Therapy interrupted | a cold start (power-on or brown-out) found a control or the phototherapy stored as running (finding PRB-78). Declared once by the link task; it latches. Medium priority, cuts nothing. It ends with the manual reset of the display, or by itself when a therapy is ordered on. |
| 27 | Control off with a baby | the temperature control has been off for 15 minutes (provisional) for a baby that had it on, is still registered and has not been noted as out with the mother or discharged (decision of 2026-12-22). The session of the baby (`BabySession::controlOffDue()`) says when; the link task declares it once per switching off; it latches. Medium priority, cuts nothing. It ends when the control goes on again, when the exit of the baby is noted, or with the manual reset of the display. |

Not declared here: fan failure at start-up, heater fault and stuck heater
(the start-up tests and the control declare them, B1 and B2),
SensorBoard and noise (outside E1.2). The bench can force any condition
(`AlarmEngine::force`).

## Differences with the current firmware

- **Rhythm of the buzzer.** Bursts are one period apart counted from the start
  of each burst (10 s, 25 s, 30 s), which is what the documents say and what
  the display does with its own buzzer. The motherBoard of the current
  firmware waits one period plus one gap after the end of each burst (12.8 s,
  26.05 s, 30.35 s between starts): finding PRB-43.
- **A failed sensor stays failed** until a new good reading, whatever the
  32-bit clock does. In the current firmware a sensor dead for 49.7 days looks
  alive for 5 s when the clock wraps.
- **A reading that fails is not a cold reading** (finding PRB-87). The checks
  judge the last good reading of the air sensor and of the skin probe, however
  old; a thermal cut-out or a high deviation goes only with a good reading
  under its limit. The current firmware, and this one until 2026-12-26, passed
  0 °C while the reading failed: the cut-out went and the heater came back.
  The humidity is held 5 s and reads 0 after that.
- **The fault of the current monitor of the heater ends by itself** (finding
  PRB-41). The heater stays cut while the monitor does not answer, and the
  alarm goes once it has answered for 60 s without one failed reading. In the
  current firmware, and here until 2026-12-26, it was declared once and
  lasted until the unit was switched off.
- **One owner** of the alarm state (see above).

- **Whatever cuts the fan cuts the heater** (undervoltage, or a heater fault
  without tachometer), as IEC 60601-2-19, 201.12.3.101 asks: no heat without
  air moving. The current firmware cuts the fan on undervoltage and leaves the
  heater on (PRB-01); with the fan cut on purpose the fan-failure alarm does not
  come either. Found by the second review of PR #62, approved by Alex on
  2026-12-13.

## Bench orders

`POST /debug/sim` of the motherBoard takes one line of words separated by
spaces (`alarm_bench.h`). A line with one wrong word is not applied at all.

| Word | Effect |
|---|---|
| `air=41.5` `skin=38` `hum=20` `volt=7.5` | The alarm checks see that value instead of the measurement |
| `air=fail` `skin=fail` | The alarm checks see a sensor that read once and stopped reading. It keeps its last good reading (finding PRB-87): the made-up value if one was in force (`air=41.5`, then `air=fail`), otherwise the real one |
| `mains=1` `mains=0` `mains=fail` | What the detector of the mains samples: mains present, absent, or no valid reading. Its counts still apply (two readings to declare, ten to withdraw, mains seen first) |
| `hmon=fail` `hmon=1` | What the check of the current monitor of the heater is given: lost, or answering. Its minute still applies after `hmon=1` or the end of `hmon=fail` (finding PRB-41) |
| `air=real` `mains=real` … | That measurement is the real one again |
| `for=<seconds>` | How long the made-up values of this line last (default 600, at most 3600) |
| `clear` | Every measurement is the real one again |
| `force=<id>` `release=<id>` `release=all` | Declares a condition as its detector would, and stops declaring it |
| `window=<minutes>` | Restarts the stabilisation window, and the one of the humidity, with that much left (0 closes them). Switching the humidity control on afterwards opens its window again |

Only the alarm checks see a made-up value: the display, the telemetry and (in
block B) the control loops keep the real measurement. A made-up value can hide
a real alarm, so it always expires by itself.
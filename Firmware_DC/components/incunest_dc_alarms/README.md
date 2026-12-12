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

Host tests: `test_dc_alarm_detectors`, `test_dc_alarm_buzzer`,
`test_dc_alarm_engine`.

## One owner

`alarm_machine`, `alarm_test` and `alarm_history` keep their state in globals
with no lock. Only the task that owns the `AlarmEngine` calls them; the rest
of the firmware sends it requests and reads the `AlarmOutputs` it publishes.
In the current firmware four tasks write that state (finding H-40).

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
| 16 | Humidity deviation | humidity control on, more than 10 %RH away, after the window |
| 13 | Supply undervoltage | system rail between 0 and 8 V, looked at every 2 s |
| 14 | Link with the display lost | 5 s without a line; 15 s after start-up if never seen |

Not declared yet, each waits for the step that brings what detects it: fan
failure and blocked air outlet (B1), heater fault and heater sensor fault
(B2), phototherapy lamp (B4), mains interruption and low battery (B5),
SensorBoard and noise (outside E1.2). The bench can force any of them
(`AlarmEngine::force`).

## Differences with the current firmware

- **Rhythm of the buzzer.** Bursts are one period apart counted from the start
  of each burst (10 s, 25 s, 30 s), which is what the documents say and what
  the display does with its own buzzer. The motherBoard of the current
  firmware waits one period plus one gap after the end of each burst (12.8 s,
  26.05 s, 30.35 s between starts): finding H-43.
- **A failed sensor stays failed** until a new good reading, whatever the
  32-bit clock does. In the current firmware a sensor dead for 49.7 days looks
  alive for 5 s when the clock wraps.
- **One owner** of the alarm state (see above).

Kept as it is, although it is in the register: undervoltage cuts the fan and
not the heater (H-01); what DC does with the heater is decided in block B.

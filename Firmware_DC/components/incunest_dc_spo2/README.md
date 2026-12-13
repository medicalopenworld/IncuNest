# incunest_dc_spo2

Pulse oximetry of the motherBoard, step C1 of E1.2: the part with no hardware.

The measurement is not here. It is the library `incunest_afe4490`, in its own
repository, which the motherBoard project takes at the commit of its tag
`v0.124b` (`motherBoard/main/idf_component.yml`) and compiles as it is, with
the build for ESP-IDF the library itself carries. The current firmware uses
`v0.124`; `v0.124b` is the same code with a build fix for ESP-IDF 6.

## What is here

`spo2_link`: what the motherBoard tells the display and when. Three lines, as
in the current firmware (`Firmware/PROTOCOL.md`):

| Line | When |
|---|---|
| `CTRL,PROBE,<0..4>` | At once on every change of the state of the probe and when the display asks (`HMI,UI_READY`, `HMI,REQ,STATE`); every 2 s while the probe is not applied |
| `CTRL,VIT,<hr>,<spo2>,<pi>` | Once a second, only with the probe applied. `0` and `0.00` mean "no value" |
| `CTRL,PPG,<0..255>` | One line for each new sample (50 a second), only with the probe applied |

It works on `Spo2Reading`, five fields of a sample of the library, so that it
builds and is tested on a PC without the library (`host_tests/test_dc_spo2_link`).

## On the motherBoard

`motherBoard/main/modules/spo2`: the reset of the AFE by its PDN pin, the SPI
bus, the three settings of the current firmware (HGAC on, waveform in
`NORM_PI`, band-pass 0.5-20 Hz) and a task that takes one sample every 20 ms
and publishes it whole. A sample older than a second is replaced by "no
reading" (probe disconnected, no values): the numbers of an AFE that stopped
are never shown as live. After 10 s without samples the log says so, once for
each stall. The library is not restarted, on purpose (`afe_watchdog.h`).

The priorities of the tasks of the library are the ones of the current
firmware (`motherBoard/CMakeLists.txt`).

## Decisions (Alex, 2026-12-13)

- The library comes from its repository, pinned; no copy of its code here.
- No alarm of SpO2 or of pulse rate, as today.
- The values are shown and hidden as today: the library decides (its `*_disp`
  quantities are a number or NaN) and this only carries them.

## Not as in the current firmware

- The first `CTRL,PROBE` without a probe goes out with the first second of the
  link, not 2 s after the start of the board.
- The GPIO interrupt service is installed so that its handlers also run while
  the flash is being written (the tachometer needs it); the handler of the
  library is in IRAM and `tools/check_isr_iram.py` checks it at every build.
- `/debug/state` carries a `spo2` object: the reading, the raw quantities of
  the library, samples per second, stalls and lines sent.

Left for later stages: the telemetry of the vitals and the PPG snapshot
(E1.3, E1.4) and the factory test of the AFE.

## Against ISO 80601-2-61:2026

- 201.12.4.101 (a value that is not current must be told apart): a sample
  older than 1 s is withdrawn, so the display draws dashes well inside the
  30 s of the standard.
- 201.12.4.102 (signal inadequacy): no value is published when the library
  has none; the display draws dashes.
- 201.13.101 (probe faults): the state of the probe travels at once; with no
  physiological alarms, a blank reading is what the standard asks for.

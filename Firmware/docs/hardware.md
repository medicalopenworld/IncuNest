# IncuNest System Hardware

This document details the main physical components, sensors, and actuators managed by the IncuNest system firmware. The system is built on standard components and medical-grade sensors, coordinated by two main boards.

> How each board's flash is divided up (app slots, filesystem, core dump) lives in [`partitions.md`](partitions.md).

## 1. Processing Modules

### Motherboard (Main Control Board)
The control brain runs on a System-on-Chip (SoC) ranging from standard ESP32 to the newer **ESP32-S3** family, which offers a robust combination of Wi-Fi, Bluetooth connectivity, and multiple integrated peripherals on dedicated pins.

**Hardware Revisions:**
*   **v14 and older**: Uses ESP32 (FireBeetle32 board).
*   **v15 and newer**: Uses ESP32-S3 @ 240 MHz.

**Features in the system:**
*   Uses a real-time operating system (FreeRTOS) with task division between its two main cores (Core 0 for radio/network, Core 1 mainly for RTOS rigid loops and operations).
*   Has secondary GPRS/GSM connectivity embedded via the SIM800 module.
*   Connects to the Display and bridges communication using the intermediate **CH340C** chip configured with UART/USB.
*   Uses an ADC with integrated and pre-processed filters for conditioning thermistors (NTC) connected to isolated millivolt voltage inputs.
*   Monitors main supply voltages and currents (12V and 5V) using INA3221 I2C shunts and converters.

### Display HMI (Elecrow CrowPanel Advance 7.0)
The user interface operates on specialized Elecrow hardware, also based on the **ESP32-S3**. Its main mission and focus are audiovisual peripherals.

**Hardware Specifications & Pinouts:**
*   **MCU**: ESP32-S3 (240 MHz, 16 MB Flash QIO, 8 MB PSRAM OPI).
*   **RGB LCD Timings**: 800x480 px resolution. PCLK at 12 MHz (Negative edge). HSYNC/VSYNC pulses (Front: 8, Pulse: 4, Back: 8).
*   **RGB Pins**: DE=41, VSYNC=40, HSYNC=39, PCLK=42.
*   **Touch Interface**: GT911 Capacitive. Pins I2C (SDA=15, SCL=16).
*   **Audio I2S Pins**: BCLK=5, LRCK=6, DOUT=4.
*   **Backlight Output**: PWM on GPIO 2 (driven via STC8H1K28 controller at I2C 0x30).

**Features in the system:**
*   7-inch full-color capacitive touch panel (800x480 resolution).
*   Heavy payload via a parallel RGB bus/high-speed DMA interface to achieve refresh rates around 25-30 frames per second in the LVGL v8+ environment.
*   Has its own dedicated I2S amplifier hardware.
*   Houses a dedicated IO expander processor (usually PCA9557) managing VSYNC, HSYNC signals, and backlight enables, at fixed I2C addresses.

## 2. Sensors (Redundant and Telemetry)

The project relies on reliable, stable, and accurate collection of the crib environment and patient biometric variables, implemented across different buses and standards.

### SHT4x (Ambient or External Temperature and Humidity)
*   **Interconnection**: Primary I2C bus (standard 0x44 address).
*   **Purpose**: Ambient sensing to compensate for external room/chamber variables. Used in non-critical logic.

### Sensirion STS3x and SHTC3 (Cabin Temperature and Humidity / Air Control)
*   **Interconnection**: Main machine I2C bus (commonly managed at addresses 0x4A and 0x4B).
*   **Purpose**: Read at constant intervals (approx. 5 Hz to 1 Hz, and filtered at a simulated ~ 1000 Hz) using fault-tolerant algorithms. A **MAIN** and a **REDUNDANT** sensor are managed.
*   If the routine discovers a sudden disparity, protection logic and "Air Sensor Issue" alarms are routed.

### Blood Oxygen and Pulse Infrared Sensor (SPO2)
*   Integrated into the ecosystem, it uses high-speed buses that publish biometric data.

### NTC Sensor for Patient Skin (Skin Sensor)
*   **Interconnection**: External connector and channel routed to native ADC conversion.
*   **Purpose**: Resistive reading of negative temperature coefficient for intimate measurement of the neonatal dermis. Relying on the ESP32S3 SoC, it uses extensive calculation (Beta factor equations) smoothed with noise via Butterworth filters in the `measureNTCTemperature()` routine.

## 3. Actuators

The physical mechanisms that alter the energy parameters of the incubator upon orders from the `PID` commands dispatched in the firmware.

1.  **Heating Block (Heater)**
    *   **Control**: Linear Pulse Width Modulation (PWM) output with hardware-based upper limit routines to prevent melting (HEATER_MAX_PWM). Base modulation according to the PID algorithm.
    *   **Monitoring**: Its internal consumption (current drawn) is audited, again using I2C to dedicated INA3221 channels to confirm thermal wire faults ("Heater Issue Alarm").
2.  **Humidifier System (Evaporative or Rapid)**
    *   Has a dedicated API (`in3ator_humidifier.cpp`) that coordinates heating duty cycles or release of relative value (%RH) to respond to the outputs of the `humidityControlPIDOutput` module.
3.  **Main Fan (Air Fan)**
    *   In charge of continuous flow and passive internal convection of the machine. Incorporates actual RPM measurement (via derived *Encoder/Pulse* wire), allowing the machine to detect a drop or jam in the rotor and compulsorily stop the heater dissipation, invoking the "FAN_ISSUE_ALARM" alert as a critical safety factor.
4.  **Therapeutic Light Matrix (Phototherapy)**
    *   Asynchronous triggering ordered from the Motherboard with a "Timer Mode" or "Continuous" freely willed by the doctor from the local UI, which emits medical UV peaks using peripheral hardware without interfering with direct temperature.

## 4. Physical and Diagnostic Connectivity

Most real-time buses are operated discretely:

*   **General I2C Bus**: Routes typical addresses for TCA9555 expanders, Backlight at 0x30, INA3221 Voltage Sensors (0x40 and 0x41), and capacitive interface.
*   **CH34x Chip**: This special controller manages a key USB-to-Serial transition acting as an umbilical cord from the Motherboard to the HMI Display on the 115200 8N1 interface. To deal with intrinsic communication hangs, DTR/RTS pins are used precisely.
*   **Flash and OTA:** Physical firmware update is enabled as well as via GPRS or WiFi, partitioning the hardware to host full banks of fail-safe copies.
*   **Flashing over the native USB without BOOT (motherBoard 18.74.0, not yet tested on a board):** IO19/IO20 are the chip's USB and also the I2C2 / SensorBoard bus, so the firmware used to take them at boot and the PC lost the board. After a power-on, `initGPIO()` now looks for USB SOF frames (only a PC sends them) before `initI2C()`:
    *   with a PC, it leaves the port free for up to 30 s, with the actuators off, so the flasher can reset the chip into download mode;
    *   without a PC, it boots at most 1 s after the firmware starts;
    *   after any other reset it does not wait, so a board that has just been flashed does not come back as a new one.

    The flasher must be open before the cable goes in. A board with older firmware still needs BOOT the first time. See `src/modules/comm/usb_flash_window.h`.

## 5. Factory Test Coverage (motherBoard)

Besides the boot self-test in `initHardware()` (standby current, buzzer,
sensors, actuators), the motherBoard runs a 30-step factory battery on request
from the display (`HMI,FTEST,START`, see `Firmware/PROTOCOL.md` § 3). It lives
in `src/modules/factory_test/` and reuses `actuatorsTest()` and
`testStandByCurrent()` inside an explicit safe state (alarms inhibited, PIDs
in MANUAL, `PIDHandler()`/`turnFans()` gated by `g_factoryTestActive`, all PWM
at 0), restored unconditionally afterwards. It refuses to start while thermal
control or phototherapy is active.

| Area | Tests | Evidence |
|---|---|---|
| Power | INA3221 ×2 presence, standby current, BQ25730 answering (cached `g_bq_status_valid`, with or without mains), mains/battery | presence flags, `HW_error` bits, state refreshed every 5 s by `sensors_Task`, checked with a freshness stamp |
| Skin probe | ADS1110 + skin NTC | `skinProbeLastReading()` and the freshness stamp kept by `sensors_Task` |
| Ambient sensor | one fresh, valid reading by **any** of the three paths: SensorBoard over USB (`usb`), STS35/SHTC3 over I2C2 (`i2c`) or external SHT4x (`sht4x`). A unit carries a SensorBoard **or** an SHT4x, never both | `sensorSourceGet()`, `sensorboard_comm` snapshot, `in3.temperature[]` + freshness stamps |
| SensorBoard (USB) | `status` availability of sht0/1/2 and Hall (ALS and camera are reported in the detail but no longer required); 3×SHT40 coherence (≤ 1.0 °C spread; ≤ 3.0 °C vs external only if an SHT4x exists). Door, light and JPEG capture are **omitted** (SKIP) | `sensorboard_comm` snapshot and `status` request; skipped (hidden) when the ambient reading did not come over USB |
| Actuators | heater, phototherapy, fan currents; fan RPM. The humidifier USB switch test is **omitted for now** (SKIP) until the jig can measure the humidifier | `actuatorsTest()`, INA3221 channels |
| Buzzer | the motherBoard turns the buzzer on and sends `CONFIRM`; the **display** measures it with its own PDM microphone (LMD3526B261, IO19 clock / IO20 data, always on) as energy at 400 Hz and its 3rd/5th harmonics, 1.1 s before vs 1 s after the `CONFIRM`, and answers by itself (PASS if ≥ +6 dB). Not heard, or no answer in 60 s, is a **WARNING**. A display whose microphone gives no signal (or an older display) asks the operator instead | `HMI,FTEST,CONFIRM,15,<0\|1>`; bench: +20 dB with the test fans running, where the broadband level only rose 3 dB |
| SpO2 | AFE4490 timing registers read back over SPI; probe attached (optional) | `getTimingConfig()`, `runAfeDiagnostics()`, `probe_state` |
| Communications | HMI link; GSM modem answering AT, SIM `+CPIN: READY`, CSQ, network attach; WiFi to the default AP; ThingsBoard session with provisioned token; wall clock | state already collected by `GPRS_Task` and the WiFi task, read passively. Only "modem answers" and "SIM ready" can fail; signal, attach, WiFi, ThingsBoard and clock end as **WARNING** (amber, not a board fault) when the environment is missing. CSQ is **skipped while WiFi is up**. `sim_act` activates the Onomondo SIM through its HTTPS API over WiFi (PASS if already active), retrying for up to 60 s |
| Storage | NVS write/read, LittleFS mount | `Preferences`, `LittleFS.begin()` |

**Execution order.** The battery runs in the single `FTEST` task with
cooperative overlap: every *passive* test (it only watches cached state or an
asynchronous request: connectivity, charger, ambient sensor, SensorBoard
status and camera, and the instantaneous checks) starts at once when the
battery begins and is polled every 250 ms, including inside the wait loops of
the *active* tests (standby current, actuators, fan RPM, buzzer, AFE, SHT40
coherence), which stay strictly sequential and never
overlap each other. Worst case in a factory with no coverage and no AP drops
from four or five minutes to about 45 s, and the GSM/WiFi checks get the whole
battery to connect. Results reach the display out of id order; the display
follows the test that most recently reported RUNNING.

Two rules came out of the bench: **test bodies issue no I2C of their own**
(the motherBoard has no bus mutex and `sensors_Task` owns the bus, including
the 5 s refresh of the BQ25730 status; the only exceptions are
`actuatorsTest()` and `testStandByCurrent()`), and **every test has a
cooperative 90 s timeout** (FAIL `timeout`, battery continues); a body blocked
in a non-cooperative call is only covered by the task WDT.

**Omitted for now, to be re-enabled** (bench 2026-09-06, battery-only rig):
`power_src` and a real `charger` check need the jig to power the unit over
VBUS (the BQ25730 is unpowered on battery; `charger` reports a WARNING
instead); `sb_door` needs the door mounted on the jig; `humid_usb` needs a
way to measure the humidifier; `sb_light` and `sb_camera` were dropped on the
bench 2026-10-06; the display's own buzzer and speaker tests were removed.

**SRAM on the motherBoard.** The board has **no PSRAM** and mbedTLS allocates
from internal SRAM (16 KB in + 16 KB out per connection). Before 2026-10-07 the
`sim_act` TLS handshake left less than 1 KB free and the WiFi ran out of
buffers (`errno 11` on every socket, `BEACON_TIMEOUT`), which looked like a bad
access point. Task stacks were trimmed to ~2.5× their measured high-water mark
(`task_config.h`), which gives about 96 KB free at rest and 17 KB at the
handshake peak. A bench build (`-DFTEST_BENCH_DEBUG`) adds `MEM` and `SIMACT`
to the debug console to measure this again.

Deliberately **not** tested: the TCA9535 expander and the rotary encoder
(vestigial code with no hardware behind it on this board), buzzer current
(only measurable on HW ≤ 16), `HW_NUM` and the ON/OFF latch (if the board
booted and runs the test, both worked), and the display backlight cycle.

Results are persisted in NVS namespace `mb_ftest` (epoch, PASS/FAIL/RUN
masks, firmware versions of the motherBoard and the SensorBoard).

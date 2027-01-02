# Known Issues & Edge Cases

Throughout the development, redesign, and intensive testing of the dual firmware of IncuNest (Motherboard + HMI), various anomalous scenarios of communication, asynchrony, and hardware were fenced and handled. This list compiles typical failures, how they were architecturally mitigated, and exotic resolved case scenarios.

## 1. Auditory Desync / Alarm "Visual Glitch" ("The Phantom Alarms")

*   **Problem Description**: Generally occurred when the Motherboard turned off an alarm (`CTRL,ALM,ID,Title,Desc,0`) but exactly at that microsecond an EMI microcut (Electromagnetic Interference) occurred on the RX/TX cables. The HMI screen never received the "Turn off alarm X" command, maintaining it visually on causing unfounded panic to the user.
*   **Mitigation (Implemented)**: The hex variable flag `alarmBitmask` was embedded within the regular 1Hz telemetry heartbeat (`CTRL,STATE`). By packaging the pure binary truth every second (e.g. `0x02` indicates that *only* ID 2 is alive), the HMI sweeps and purges via a function (`Display_ApplyCtrlState`) all remaining graphic slots not figured within the imposed mask, eradicating "phantoms" automatically.

## 2. Cyclic UART Flooding (UART Flooding Overflow)

*   **Problem Description**: During rapid pre-heating, actuators caused probes to rise in value at dizzying speeds, triggering very long queues of `CTRL,TEL` towards the HMI's LVGL controller. The HMI's DMA got saturated redrawing numeric labels 30 times a second, collapsing the RX buffer.
*   **Mitigation (Implemented)**: The HMI introduces a "Differences Filter". The graphic label only invokes the heavy `lv_label_set_text()` function if the conversion from double `airTempValueDetected` to its numeric format (truncated to 1 decimal) is logically higher/lower than the previously printed string.

## 3. Language Dissociation (Broken Bilingual HMI)

*   **Problem Description**: The nurse selected "English" in the Screen Menu. The screen switched to English. Half an hour later a fan alarm triggered and, to the crew's astonishment, the red text crossed the screen in "Spanish".
*   **Reason**: Alarms are spawned, decided, and sent text-preformatted *from* the Motherboard board (`alarmIDtoString()`). If the Motherboard did not keep memory that the HMI commanded to switch the Set to English, it would use its default.
*   **Mitigation (Implemented)**: The incoming HMI payload (`HMI,...lang...`) now explicitly overwrites `in3.language` on the Motherboard. Additionally, when the HMI reconnects its USB or asks for `HMI,REQ,STATE`, it verifies the lang aligns.

## 4. Astray Phototherapy Timer (Continuous vs Timed Clash)

*   **Problem Description**: If phototherapy was turned on by the HMI setting 15 minutes, and after 5 minutes someone violently restarted **only** the HMI. Upon powering back and redrawing the view, who governed the time?
*   **Architectural Solution (Current Base)**: The Motherboard (`CommTask.cpp` on Motherboard) is the mathematical owner (Source of Truth) for `photoTimerStartMs`. It continually broadcasts in its `STATE` the purged `photoTimeRem` variable formatted `Minutes.Seconds`. The HMI powering from 0, receives that floating value, rebuilds its cache memory mathematically pushing back its zero instant so that it suits the received Delta and both proceed peeling off the remainder peacefully.

## 5. Bootload "Pile-Up" (CH340 Critical Startup Sequence)

*   **Classic ESP32 Problem Description**: Because both boards communicate via a Virtual COM Port converter (USB-Host to USB-Device), it critically depended on the voltages on the Transmission lines (TX/RX) and RTS/DTR physical states for the Host to recognize the sub-device profile without muting and injecting spurious voltage hanging the *First-Stage* bootloader and leaving the Motherboard catatonic in "Waiting Download Mode".
*   **Robust Solution**: The `VCP_CH34x` Driver on Motherboard is modified to be "Pacing-Oriented". It uses precise Mutexes (`vcp_mux`) and inserts lazy retries (`vTaskDelay`) after a false `set_control_line_state()` so any transient line instability thermally quiets down before the "115200 8N1" handshake. Meanwhile, the Display suppresses its massive LVGL debug `print`s to not trample the Motherboard's attention as soon as it boots.

## 6. AUDIO PAUSED indicator not shown after silencing (OPEN)

*   **Symptom**: silencing an alarm works — the buzzer stops and the motherBoard
    logs `estado=3` (SILENCED). But on the display the row button stays amber
    `SILENCIAR` instead of turning green `REANUDAR`, the bell-with-dashed-X
    symbol (IEC 60417-5576) is not drawn, and the countdown next to it never
    decrements. The symbol *is* drawn when the HMI boots with an alarm that was
    already silenced, which is the clue: the state is painted once and never
    refreshed.
*   **Status**: **open**. Everything below has been ruled out with evidence, so
    do not repeat it.

**Ruled out — do not re-investigate:**

| Hypothesis | How it was eliminated |
|---|---|
| motherBoard does not silence | Bench log: `[ALARM] ALM_SILENCE id=3 on=1 -> estado=3 bitmask=0x8` |
| Wrong `CTRL,STATE` format or field count | The display's exact `sscanf` was compiled and run on the host against a real 21-field line: `result=21`, `silencedBitmask=0x20` |
| Line truncated by a buffer | The line is 97 bytes; the motherBoard buffer is 192 |
| `%c`/`%s` argument mismatch | `HW_REVISION` is `'A'` (char), `FWversion` is `"18.2"` (4-char literal) |
| Wrong bit index on the display | `processReceivedAlarm()` stores `alarmList[id].id = id`; the row tests `1u << id` |
| Something overwriting the struct | Only one writer of `ctrl_state_msg` in the whole display |
| Symbol clipped by the image transform | Fixed: `lv_img_set_zoom()` transforms around the *source* image centre, which fell outside a smaller object box. Now drawn at native 48 px |
| `CTRL,STATE` not periodic | Fixed: it was request-only and the display stops requesting after sync, so every field froze at boot values. Now 1 Hz |

**Where to look next.** The two fixes above were necessary but not sufficient —
the symptom survived both. The remaining suspects, in order:

1.  Confirm on the bench whether `CTRL,STATE` now actually arrives at 1 Hz. The
    cheapest probe is the countdown: if it still does not decrement, the line is
    still not reaching the display and the problem is in transport, not in the UI.
2.  The display's only UART is the protocol link, so `COMM_LOG` output travels
    down the same wire the motherBoard parses. Any HMI-side tracing has to be
    painted on screen or routed elsewhere — budget for that before starting.
3.  `AlarmCenter_Poll()` repaints the row from a signature comparison
    (`viewSignature()`). A previous XOR collision there was already fixed, but
    the repaint path is still the least directly observed part of the chain.

**Verify the flashed build first.** Two rounds of this investigation were spent
on a board that had not been reflashed. The HMI's information screen now shows
the compiler's `__DATE__`/`__TIME__` next to its version — check it matches the
build before trusting any observation.

## 7. Wrong board's firmware pushed over WiFi OTA (violet screen, link lost)

*   **Symptom** (2026-09-08): a Display HMI flashed over USB with the flasher
    tool works. The same unit flashed over **WiFi** comes back with a violet
    screen, no touch, no protocol link — and the motherBoard raising its
    display-link alarm. Only a USB reflash recovers it.
*   **Cause**: the flasher's WiFi tab derived the board type from the mDNS
    hostname. The HMI advertises `IncuNest-Display-<sn>` (`WIFI_NAME` in
    `Display_HMI/include/main.h`), but the parser only knew the underscore
    spelling `IncuNest_Display`, so every HMI fell through to the generic
    `IncuNest` branch and was labelled — and flashed — as a motherBoard.
    Nothing downstream objected: both boards are ESP32-S3, the motherBoard
    image (1.5 MB) fits in the HMI's 5 MB app slot, and `esp_ota` only checks
    the chip and the size. The HMI then boots motherBoard firmware, which never
    creates the RGB panel.
*   **Why the app descriptor cannot catch it**: in Arduino/PlatformIO builds
    `esp_app_desc_t.project_name` is `arduino-lib-builder` on *both* boards
    (inherited from the precompiled core), so it distinguishes nothing.
*   **Mitigation (implemented)**, in three layers:
    1.  *Tool*: the board type now comes from the device itself
        (`"board"` in `/get_fw_version`), not from its hostname; the hostname
        is only a fallback when the device cannot be reached.
    2.  *Declared intent*: the tool sends `X-IncuNest-Board` (and `?board=`)
        with every `/update`. The device compares it with its own identity and
        refuses before opening `Update` — nothing is written to flash.
    3.  *Content check (the one that survives a stale tool)*: every image
        carries a board marker in `.rodata`
        (`IncuNestFW:display_hmi` / `IncuNestFW:motherboard`, see
        `shared/include/fw_image_tag.h`). Both the HTTP `/update` handler and
        the ThingsBoard updater (`shared/include/fw_guarded_updater.h`, used on
        the HMI's WiFi OTA and on the motherBoard's WiFi *and* GPRS OTA) scan
        the incoming stream and abort the write if the image carries another
        board's marker. `otadata` is left untouched, so the unit keeps running
        the firmware it already had.
*   **Deliberate gap**: an image with **no** marker is accepted. Every build
    before this change is unmarked, and rejecting them would leave the fleet
    with no way back over the air. Both sides therefore only protect each other
    once both carry a marked build — until then, the tool fix is the only
    barrier.
*   **Recovery**: reflash over USB. A unit running the wrong firmware will not
    reconnect to WiFi with the other board's credential layout, so there is no
    over-the-air way back.


## 8. Phantom `BOARD LINK LOST` when the WiFi signal drops

*   **Problem Description**: occasionally — and always correlated with losing
    WiFi coverage — the HMI painted the `BOARD LINK LOST` banner, blanked every
    reading and sounded the link-lost pattern, for a few seconds, then
    recovered on its own. The motherBoard had never stopped talking. The same
    window also produced phantom `ALARM_HMI_LINK_LOST` entries in the
    motherBoard's alarm log, because the HMI's 1 Hz keepalive stopped too.
*   **Reason**: a priority inversion, not a communication fault.
    `Display_IsBoardLinkLost()` measures *when the Comm task last saw a line*,
    not when the board last spoke, and the Comm task was the lowest-priority of
    the three tasks pinned to core 1 (UI 5, OTA/WiFi 4, **Comm 3**).
    PubSubClient waits for bytes with **busy loops**: `readByte()` spins on
    `while(!available()) yield();` and `connect()` spins without yielding at
    all, both for up to `MQTT_SOCKET_TIMEOUT` (15 s by default). `yield()` on
    Arduino-ESP32 is `taskYIELD()`, which does **not** yield to lower-priority
    tasks, and `WiFiClient::available()` is a non-blocking `ioctl`, so there is
    no real blocking point where the CPU is released. A radio drop leaves the
    TCP socket half-open with a half-received MQTT packet — exactly the input
    that makes those loops spin — so the OTA task (called every 50 ms from
    `WifiOTAHandler()`) starved the Comm task for seconds at a time. UART0's
    1 KB RX ring fills in ~1.5 s, so whole protocol lines were lost as well,
    alarm lines included (same sink as the factory-test lines, but with a new
    trigger). No reset **on the HMI**: `CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1`
    is off in the framework's sdkconfig, so a long core-1 stall is benign for
    the TWDT *there*.
*   **The same conclusion does NOT transfer to the motherBoard — there the
    identical stall reboots the board.** The asymmetry is that the HMI
    subscribes no task to the TWDT and therefore inherits the framework's
    configuration, while the motherBoard installs its own:
    `initHardware()` ends in `watchdogInit(WDT_TIMEOUT)`
    (`system/initHardware.cpp`), i.e. `esp_task_wdt_init(75, true)` plus
    `esp_task_wdt_add(NULL)` called from `setup()` — which subscribes
    Arduino's **`loopTask`** to a 75 s TWDT with panic, fed once a second by
    `watchdogReload()` in `loop()`. That `loopTask` runs at **priority 1 on
    core 1** (`CONFIG_ARDUINO_RUNNING_CORE=1`), the lowest of every motherBoard
    task on that core (OTA 4, GPRS 5, buzzer 6, comm 7, sensors 8, security 9),
    so the very busy-loops described above starve it. Five consecutive waits of
    the library's default `MQTT_SOCKET_TIMEOUT` (15 s) are exactly the 75 s
    budget. Observed on the bench on 2026-09-10: IncuNest-353_1 lost WiFi at
    16:54 and reset with `RST_reason = 6` (`TASK_WDT`) about 50 minutes later,
    having stopped publishing at 17:46. `-D MQTT_SOCKET_TIMEOUT=2` is now in
    the motherBoard's `IncuNest_V18`/`IncuNest_V17` blocks too (the `_factory`
    variants inherit it); with 2 s it would take 38 consecutive waits.
    Still a strong hypothesis rather than a closed case: the CrashReporter
    dump naming the starved task is what would confirm it.
*   **Mitigation (implemented)**, in three layers:
    1.  *Order of priorities*: `OTA_TASK_PRIORITY` 4 -> **2**, below
        `COMM_TASK_PRIORITY` (3). The link with the board cannot yield to
        network housekeeping; this is the order the motherBoard already used
        (its `Communication_Task` at 7, its OTA at 4). Cost: a web OTA upload
        is somewhat slower while the UI is busy.
    2.  *Bounded busy-wait*: `-D MQTT_SOCKET_TIMEOUT=2` in the three
        `build_flags` blocks, so a single wait can no longer outlast the 5 s
        `BOARD_LINK_TIMEOUT_MS` window even if the ordering regresses.
    3.  *Honest detector*: `Display_IsBoardLinkLost()` now **discounts** the
        time in which the Comm task did not run at all — nobody was reading the
        UART then, so that silence belongs to the display, not to the board.
        The Comm task stamps every pass, and after a stall longer than
        `COMM_RX_TIMEOUT_MS` it pushes `g_lastCtrlLineMs` forward by the gap
        (the residue case, where the ring overflowed and no complete line is
        left to stamp). The discount **stops at `BOARD_LINK_TIMEOUT_MS`**: past
        that the readings are equally dead whoever is to blame, and forgiving it
        would leave a blind display swearing everything is fine — the very
        danger the detector exists to prevent. So a hung or dead Comm task
        still raises the banner; what no longer does is a half-second hiccup,
        and a real silence with a healthy Comm task is still declared at
        `BOARD_LINK_TIMEOUT_MS` exactly as before.
*   **Bench verification**: with the board connected, power the AP off. Before
    the fix: `[COMM] anillo RX 7xx/1024 B: la tarea Comm no esta drenando`, a
    gap of >5 s with no lines, the banner, and an entry in the board's alarm
    log. After: only the `wifiInit()` retries with their backoff, and at most
    the new `[COMM] N ms sin drenar el cable` line. `-e wifi_off_test` builds
    without the WiFi/OTA task at all, as the A/B control.
*   **Measured (bench, 2026-09-08, 13 min)**: the instrument is the HMI's own
    1 Hz keepalive, which the same Comm task emits — its cadence *is* the
    measurement, and it comes out of the HMI's USB port. 850 keepalives, median
    **1000 ms**, p99 1191 ms, worst **1239 ms**, **zero** gaps >= 1500 ms and
    zero >= the 5 s window. The decisive stretch is 23:20-23:24, associated
    with an IP but unable to reach ThingsBoard: seven consecutive
    `TB disconnected, reconnecting...`, i.e. seven runs of the busy-wait in
    `PubSubClient::connect()`, with no effect on the cadence at all. The link
    was verifiably alive throughout: `HMI,REQ,STATE` appears 3 times in the
    first 2 s and never again, so `Display_StateSync_Service()` got its answer
    from the board. Residual jitter is ~200 ms and correlates with `wifiInit()`
    and the 5 s telemetry publish, not with the OTA task (which can no longer
    preempt Comm) — the LVGL mutex and the `arduino_events` task at priority 19
    on core 1 are the remaining coupling, 4x under the alarm window.

## 9. Phantom `BOARD LINK LOST` of a few ms on every unlock (regression of #8)

*   **Problem Description**: on the bench (2026-09-10), **every** screen unlock
    produced the same sequence: the maintenance pop-up opened, the link-lost
    banner appeared with its audible pattern for a few milliseconds, the pop-up
    closed itself, and everything went back to normal. The motherBoard's alarm
    log held **no** `ALARM_HMI_LINK_LOST` entry, so unlike #8 the HMI's
    keepalive never stopped: the board could still hear the display, and the
    display was the only one claiming the link was gone.
*   **Reason**: an unsigned underflow in the very discount added as layer 3 of
    #8's mitigation. The accounting block at the top of `Comm_Task()` measures
    `gap` from the **header of the previous pass**, but incoming lines are
    stamped into `g_lastCtrlLineMs` **inside** that pass, by
    `ReceiveMessageFromOtherESP()`. When the UI task (priority 5) preempts Comm
    (priority 3) mid-pass and does not hand the CPU back for hundreds of ms,
    the stamp ends up *later* than the header it will be compared against, so
    `g_lastCtrlLineMs += gap` double-counts a window already contained in the
    stamp and pushes it into the **future**. The old code asserted the opposite
    in a comment ("gap se mide contra la pasada anterior, `g_lastCtrlLineMs`
    nunca adelanta a `nowPass`"), which is true only if nothing is stamped
    during the pass. With a future stamp, `now - g_lastCtrlLineMs` wraps around
    in `Display_IsBoardLinkLost()` and reads as ~49 days of silence, so the
    detector fires instantly — and clears again as soon as the next `CTRL,TEL`
    or `CTRL,STATE` (1 Hz each) re-stamps a sane value. Hence "a few ms".
    The unlock is what makes it reproducible rather than random: repainting the
    screen and then building the maintenance pop-up (QR render included) are
    two long UI passes back to back, which is exactly the preemption shape
    required. The pop-up then closed itself correctly — `mustYield()` in
    `MaintenanceDialog.cpp` cedes to any active alarm or to a lost link — so
    the closing pop-up was a symptom, never a second bug.
*   **Mitigation (implemented)**, in two layers:
    1.  *Root cause*: the shifted stamp is clamped to `nowPass`, so
        `g_lastCtrlLineMs` can never move ahead of the pass doing the shifting.
        The discount still forgives blindness shorter than
        `BOARD_LINK_TIMEOUT_MS`, exactly as #8 intended.
    2.  *Defence in depth*: `Display_IsBoardLinkLost()` computes both ages with
        **signed** arithmetic saturated at 0, so a stamp ahead of `millis()`
        reads as "just seen" rather than as a wrap-around silence. This
        detector decides whether a medical device declares its readings dead;
        it must not depend on every other site in the file being right to the
        millisecond.
*   **What did NOT change**: a genuinely silent board is still declared at
    `BOARD_LINK_TIMEOUT_MS`, and a hung or dead Comm task still raises the
    banner through the `unheard > BOARD_LINK_TIMEOUT_MS` branch, which the
    clamp does not touch.
*   **Bench verification**: with the reminder due (or `Maintenance_SetEnabled`
    left on with the daily level overdue), lock and unlock the screen several
    times. Expected after the fix: the pop-up opens and **stays** open, no
    banner, no beep, no blanked readings. `[COMM] N ms sin drenar el cable` may
    still appear with N between `COMM_RX_TIMEOUT_MS` and `BOARD_LINK_TIMEOUT_MS`
    — that line reports the UI stall, which is real and unchanged; what it must
    no longer do is trigger the alarm.

## 10. Temperature control (or phototherapy) switches itself back OFF right after the baby wizard

*   **Symptom**: select a baby, enter the weight, press APLICAR on the proposed
    air temperature. Temperature control goes ON and, a second or two later,
    goes back OFF on its own. The same shape was reported for phototherapy.
*   **Why it is a regression of the phototherapy echo race (`a77bd1b`)**: the
    HMI is the only place that can turn these switches off spontaneously.
    `Display_ApplyCtrlState()` resyncs `actuation` / `controlMode` /
    `phototherapyMode` / `muteAlarm` / `skinModeEnabled` from the
    motherBoard's echoed `CTRL,STATE` on every frame — needed so a rebooted
    HMI inherits the board's real state (#4). A frame that was already in
    flight still carries the value from *before* the board processed the
    command; adopting it does not just repaint the switch, it writes
    `hmi_msg`, and the HMI's next 1 Hz heartbeat then genuinely commands the
    board OFF.
*   **Why the old fix was not enough**: `a77bd1b` protected a just-changed
    field for a fixed 2.5 s grace window. That is a bet that the round trip
    fits inside it, and this link does not guarantee that — the HMI Comm task
    can lose the CPU for whole seconds (#7, #9) and the UART RX ring drops the
    *newest* bytes when it fills, so what gets parsed after a stall is
    precisely the stale line. Once the window expires without confirmation the
    stale echo wins, and the resulting OFF is irreversible. The baby wizard
    makes the shape easy to hit: activation now happens at the end of a long
    modal, in a single heavy UI pass, right after a burst of `HMI,PROFILE_*`
    traffic.
*   **Fix (implemented)**: the guard is no longer a timer but a
    **confirmation**. A locally changed field stays authoritative until the
    board echoes back that same value; the 1 Hz heartbeat keeps resending the
    intent meanwhile, so lost frames and multi-second stalls no longer matter.
    `LOCAL_CMD_CONFIRM_TIMEOUT_MS` (10 s) survives only as a safety net for a
    board that never confirms, and logs `<campo> sin confirmar en N ms` when it
    fires — that log line is the discriminator between "stale echo" and "the
    board is refusing the command".
*   **Also fixed here**: the setpoints (`desiredAirTemperature`,
    `desiredSkinTemperature`) had **no** guard at all — they were overwritten
    from every echo. Applying the wizard's proposed temperature could therefore
    be silently undone by the next `CTRL,STATE`, which still carried the
    previous setpoint. They now use the same confirmation guard.
*   **What did NOT change**: recovery after an HMI reboot (#4). No guard arms
    before the first `CTRL,STATE` has been applied (`g_stateSynced`), nor on
    the first value observed for a field, so a freshly booted display never
    imposes its start-up "everything off" on a board that is actually
    regulating.
*   **Bench verification**: select a baby, enter a weight, press APLICAR.
    Expected: temperature control stays ON and the target temperature stays at
    the proposed value (not the previous setpoint) for at least 30 s. Repeat
    for SKIN and for phototherapy. Unplug the HMI↔MB cable for ~5 s while
    control is ON and reconnect: control must still be ON afterwards.

## 11. Control (or phototherapy) switches itself OFF milliseconds after being turned on (residual race of #10)

*   **Symptom**: flip temperature control or phototherapy ON and a few
    *milliseconds* later it goes back OFF on its own, as if OFF had been
    pressed. Intermittent — it depends on the exact instant of the tap.
*   **How it differs from #10**: #10 is the *baby wizard* shape and takes a
    second or two (the command's round trip). This one is immediate and hits a
    plain switch tap. The confirmation guard from #10 is present and correct;
    what failed is *when* it gets armed.
*   **Root cause**: the guard was armed only by `Comm_Task`'s 10 ms poll
    (`CommTask.cpp`, `trackLocalCmdGuard`), while the decision is taken by
    `UITask` inside `Display_ApplyCtrlState()`. Between the operator's tap
    (UITask writes `hmi_msg`) and the next poll there is a window of up to
    10 ms:

    ```
    t=0      Comm_Task parses a CTRL,STATE that predates the command
    t=+1ms   operator taps  -> UITask writes hmi_msg.actuation = 1
    t=+2ms   UITask reaches Display_ApplyCtrlState -> `pending` is still false
             -> the stale echo wins, hmi_msg is rewritten, switch paints OFF
    t=+10ms  Comm_Task polls -> sees 0, equal to lastSeen -> "no change"
             -> the guard is NEVER armed
    ```

    Because the guard never armed, the `<field> sin confirmar en N ms` line
    never fires either: the defect leaves **no trace in the log**, which is why
    it survived the #10 work.
*   **Fix (implemented)**: `Display_ApplyCtrlState()` now arms all seven guards
    itself, immediately before consulting them. Arming and deciding happen in
    the same task and the same instant, so the window is gone. `Comm_Task`'s
    poll stays: it is idempotent, and it is what leaves `changedAtMs` at the
    real instant of the change, which the `LOCAL_CMD_CONFIRM_TIMEOUT_MS` safety
    net hangs from.
*   **What did NOT change**: recovery after an HMI reboot (#4). `g_stateSynced`
    is set *after* `Display_ApplyCtrlState()` returns, so on the first frame the
    new arming call takes the `!g_stateSynced` branch and arms nothing — a
    freshly booted display still inherits the board's real state instead of
    imposing its start-up "everything off".
*   **Bench verification**: flip temperature control ON and OFF ~20 times in a
    row at a normal pace, then the same for phototherapy. Expected: every ON
    stays ON. If one still drops, capture both serial ports and check whether
    `sin confirmar en 10000 ms` appears — with the line it is the board
    refusing the command (a different defect); without it, the race is not
    fully closed.
*   **Bench result (2026-09-19, SN 353, HW18)**: verified working by the user
    on the fixed build — control and phototherapy no longer switch themselves
    back OFF. This issue is **closed**; #10's own bench verification, which had
    been left pending since 2026-09-11, is covered by the same run.

## 12. Re-flashing with the flasher tool erases the unit's identity (no ThingsBoard) — FIXED

*   **Symptom (2026-09-20)**: a unit re-flashed with `IncuNest_Flasher.exe`
    stopped connecting to ThingsBoard. Nothing in the flashing log looked
    wrong, the board booted normally, and no new device appeared in the
    server.
*   **Root cause**: `flasher_config.json` sets `force_serial_number: true`, so
    the tool asks for a serial on *every* motherBoard, including boards that
    already have firmware. Supplying a serial makes `flash_board()` write the
    image from `nvs_gen.generate_serial_nvs()`, which is the size of the whole
    NVS partition and carries a single key (`mb_cfg/serial`). Writing it wipes
    everything else in NVS: the ThingsBoard token and the `provisioned` flag
    (`mb_gprs`) and the WiFi credentials (`mb_wifi`).
*   **Why it looks like a server problem**: with no stored WiFi the unit falls
    back to the SSID compiled into `Credentials.h`, which usually does not
    exist outside the bench, so it never reaches the network. If it does reach
    it, the `IncuNest` device profile provisions with
    `ALLOW_CREATE_NEW_DEVICES`, which refuses a name that already exists; the
    firmware retries as `IncuNest-<n>_1`..`_3` (`PROVISION_MAX_RETRIES = 3`)
    and then gives up for good. On the server, serial 1 already has all four
    names taken, and 325, 327, 328, 331, 333, 334, 336, 337 and 353 have burnt
    at least one retry — each of those is a unit that was re-flashed and came
    back as a different device, losing its history.
*   **Fix (flasher)**: the tool now reads the serial already stored on the
    board (`flasher.read_device_serial()`, using the `parse_nvs_serial()` that
    was already there) and pre-fills the dialog with it. Accepting it unchanged
    writes no NVS at all, so the unit keeps its identity
    (`flasher.serial_to_write()`); changing it rewrites NVS and the dialog says
    so in red. Covered by `tests/test_serial_preserva_nvs.py`.
*   **Still open on the server side**: the duplicate `IncuNest-<n>_k` devices
    are not cleaned up, and serial 1 cannot provision again until somebody
    deletes them. Worth considering `CHECK_PRE_PROVISIONED_DEVICES` for the
    `IncuNest` profile so a re-provisioning unit recovers its own credentials
    instead of creating a twin.

## 13. `Reset due to task watchdog` a los 2-3 min de encender (TinyGSM) — FIXED

*   **Symptom (production, 2026-09-20)**: units 352, 358 and 359 reset with
    `RST_reason = 6` (`ESP_RST_TASK_WDT`) two to three minutes after power-on,
    once each, and then ran for hours without another reset. The operator had
    just switched phototherapy on, so phototherapy looked like the trigger.
*   **Phototherapy is not the trigger.** Its regulation loop
    (`sensors_module.cpp`) is rate-limited and never blocks, and the three
    units kept phototherapy on for 4.5 h afterwards with no further resets.
    What lines up with the timing is the **modem bring-up**.
*   **Root cause**: `TINY_GSM_YIELD()` is `delay(TINY_GSM_YIELD_MS)` and the
    library's default is `0`. In arduino-esp32 `delay(0)` is `vTaskDelay(0)`,
    which yields **only to tasks of equal or higher priority**. `loopTask`
    runs at priority 1 and is the only thing that feeds the 75 s task
    watchdog (`watchdogInit(WDT_TIMEOUT)`, `initHardware.cpp`), so while the
    GPRS task — priority 5 — sits inside a TinyGSM wait, the watchdog is
    never fed. And the waits are long: `modem.gprsConnect()` blocks for the
    whole attach handshake, which `GPRS.cpp:727` already warned "can by
    itself exceed GPRS_TIMEOUT on slow networks". Over 75 s on a slow 2G
    network and the board resets.
*   **Same family as #8**: that one was PubSubClient's 15 s active waits
    starving the same `loopTask`, fixed with `MQTT_SOCKET_TIMEOUT=2`. The
    project had already paid for this lesson once in another library.
*   **Fix**: `-DTINY_GSM_YIELD_MS=1` on both motherBoard environments. One
    tick of real `vTaskDelay` does yield to lower priorities. Costs at most
    1 ms per poll of the modem UART.
*   **Not verified on hardware yet**: the bench unit attaches quickly, so it
    does not reproduce the slow-attach case on demand. What can be checked is
    the absence of the reset; reproducing it needs a slow or marginal 2G
    network.

## 14. Every OTA ends in `PANIC`: the server re-triggers an update that can never succeed

*   **Symptom (production, 2026-09-21)**: the seven units of the batch (352,
    354-359) all reached 18.30 **and** all reported
    `RST_reason = 4` (`ESP_RST_PANIC`). Reproduced on the bench on 2026-09-22
    with 18.32 and again with 18.33.
*   **Why it looked like the update "worked"**: it applies on reboot, and the
    panic *is* the reboot. `updatedCallback()` (`GPRS.cpp`) and
    `WIFI_UpdatedCallback()` (`Wifi_OTA.cpp`) deliberately leave
    `esp_restart()` commented out — you do not reboot an incubator with a baby
    inside, the image is meant to boot at the next power-up. So a unit that
    updated *and* rebooted by itself had, by definition, crashed.
*   **Captured live** (`ota2_bucle_fantasma.log`, bench, 18.33). Right after
    `Progress 100.00%` and `[GPRS] -> Done, OTA will be implemented on next
    boot`, the port fills at ~7 lines/s with:

    ```
    [TB] Failed to initalize flash updater, ensure that the partition scheme has two app sections
    ```

    That message is `ERROR_UPDATE_BEGIN`, and it is only reachable while
    processing **chunk 0**. The finished download had been restarted from
    scratch, on an updater that was already closed. Control and the HMI link
    stayed alive throughout: it is not a CPU lock-up, it is a retry storm that
    keeps asking the server for chunks forever.
*   **Root cause — a clash of models, not a coding slip.** ThingsBoard
    considers an update finished when the device **reports** the new version.
    This device deliberately does not reboot, so it keeps reporting the old
    one. The server therefore still sees `target != current`, re-triggers the
    update, and `Start_Firmware_Update()` runs again on a partition that is
    already written and finalized — so Arduino's `Update.begin()` refuses,
    which is the `ERROR_UPDATE_BEGIN` above.

    From there the SDK never gives up: `Handle_Failure(RETRY_UPDATE)` calls
    `Request_First_Firmware_Packet()`, which **re-reads
    `m_retries = m_fw_callback->Get_Chunk_Retries()` on every lap**. The retry
    count never reaches zero, so the loop is unbounded by construction.
*   **Proof it is server-driven** (bench, 18.35, 00:05:45): unassigning the
    firmware package in ThingsBoard stopped the storm instantly — 488
    occurrences before, 488 thirty seconds later, zero new — and the unit
    logged `[TB] No new firmware assigned on the given device`. Nothing was
    changed on the device to achieve that.
*   **Fix** (`GPRS.cpp`, `Wifi_OTA.cpp`): a `g_otaPendingReboot` latch, set by
    the shared `updatedCallback()` on success and checked at both
    `Start_Firmware_Update()` call sites. It lives in RAM on purpose: the only
    thing that clears it is the reboot that actually applies the image. Both
    transports share `updatedCallback()`, so one flag covers 2G and WiFi.
*   **A false trail worth recording.** The first diagnosis was that the
    per-chunk timeout timer (`OTA_Handler::m_watchdog`) outlived the download
    and resurrected it, and the first patch was
    `if (m_fw_callback == nullptr) { return; }` in `Handle_Request_Timeout()`.
    That guard **can never fire**: on success `Firmware_OTA_Unsubscribe()` does
    `m_fw_callback = OTA_Update_Callback();`, which rebuilds
    *ThingsBoardSized's own member* rather than `OTA_Handler`'s pointer to it,
    and the only thing that nulls that pointer — `Stop_Firmware_Update()` —
    hangs off `Cleanup_Subscriptions()`, which this firmware never calls. The
    patch shipped inside 18.32 and the unit panicked anyway. What settled it
    was the serial capture: the loop starts **one second after** `Done` with no
    `Progress` line at all, so it is a *new* update being started, not a
    download being resumed.
*   **Still worth knowing** (not the cause, not patched): after
    `Firmware_OTA_Unsubscribe()` that pointer aims at a default-constructed
    object, and both `OTA_Update_Callback()` and `Callback()` are `= default`
    with no member initializers, so `m_message`, `m_fwTitel`, `m_updater`,
    `m_retries` and `m_timeout` are **indeterminate**. Anything that reaches
    `Handle_Request_Timeout()` after an update ends reads garbage, and
    `Logger::println(m_message)` in `Callback.h` would print from a wild
    `char *`. `patch_libdeps.py` patches 2 to 4 stop the timer and null the
    pointer at the three exits of the update so that patch 1's guard becomes
    reachable — defensive, and **not** verified to fix anything observed.
*   **Do not "fix" this by raising the timeout or the retry count.** The retry
    count is reset every lap; the defect is that the update is restarted at
    all.

## 15. Phototherapy timer lost or resurrected across a crash

Found by audit on 2026-09-23, not by a field report. Both faults need a reset
to show up, and both change how long a baby is irradiated, so they are written
down in full.

**What already worked.** State restore is sound: the rule is "restore on every
reset except `POWERON` and `BROWNOUT`" (`initHardware.cpp`), both boards use
it, and control state is written to NVS *at the moment it changes*
(`main.cpp:474` and `546`), so a crash does not lose it. `in3.phototherapy` is
part of that, which means **after a crash the lamp always comes back on**. The
only thing that decides whether it also comes back with its countdown is the
`"photo"` NVS namespace — and that is where both faults were.

**A — a crash in the first 60 s turned a timed session into an endless one.**
The remaining minutes were only persisted by a periodic save every 60 s
(`CommTask.cpp`). Before the first save the namespace is empty, so
`initEEPROM()` read `active=false`, `g_restore_photo_minutes` stayed 0 and the
timer was never re-armed. The lamp came back on with **no countdown and no
auto-off**. Over-treatment, with nothing on screen to suggest it.

**B — a cancelled timer could resurrect on top of a continuous session.** Only
natural expiry cleared the namespace. Stopping a timed session by hand left
`active=true, mins=N` behind. Start a **continuous** session afterwards, crash,
and the restore read those leftovers and re-armed the cancelled timer: the lamp
switched itself off N minutes later with nobody asking. Under-treatment, silent.

**Fix.** `photoTimerPersist()` / `photoTimerForget()` in `CommTask.cpp`, called
on *every* transition rather than some of them: persist when the session starts
(A) and on each periodic save, forget on operator stop, on natural expiry, and
on the edge that starts a continuous session (B). `photoTimerForget()` probes
before clearing, because it runs on every HMI command (~1 Hz) and an
unconditional `clear()` would be a flash write per second.

**The trap in this code — do not "simplify" the three branches into two.** The
HMI sends `photoMin=0` *with* `photo=1` during the **last minute** of a timed
session, because the seconds travel in their own field
(`Display_HMI/src/tasks/CommTask.cpp:1571`, and `photoMinutesRemaining` is
`(int)photoTimeRemaining` over an `MM.SS` value). So `mode=1, mins=0` is
ambiguous: it is either a continuous session or the final minute of a timed
one. Treating it as "continuous" stops a live timer and leaves the lamp on
forever — the exact fault A was meant to remove. The third branch tells them
apart by looking at `photoTimerActive`. The original two-branch shape was
deliberate; it just did not persist or clear enough.

**Verification.** The five transitions were modelled on the host and run
against the old and the new logic: the old one fails A and B (2 failures), the
new one passes all of them, and the last-minute case is unaffected by both.
That model is *not* in the repo: the logic lives inside `CommTask.cpp`, which
needs Arduino, FreeRTOS and Preferences and does not build in `[env:native]`,
so a copy of it kept as a unit test would drift from production in silence.
Making this properly testable means extracting the timer into
`modules/control/`, like `fan_guard` — worth doing, not done here.

**C — the fix for A uncovered a third fault: the HMI echo ratcheted the
countdown.** Verified on the bench (2026-09-23, 18.39): after a restored timer,
15 minutes were consumed in **26 seconds**. The board broadcasts the remaining
time as `MM.SS`, which just under a whole minute reads `14.59`; the HMI
truncates that to `14` and sends it back; the board compared it against
`photoTimerMinutes` — the duration it was *armed* with — saw `14 != 15`, took it
for a new duration and restarted the count from 14. Every round trip ate a
whole minute.

This was pre-existing and unreachable in production: it needs a *restored*
timer, and until A was fixed the timer was never restored. Left alone it would
have traded "the lamp never switches off" for "the lamp switches off in 30
seconds", which is not an improvement.

The fix compares against the **remaining** time, not the armed duration, and
only re-arms on a genuine change: a new session, or a difference of more than
one minute. One minute is exactly the truncation margin, so the steady-state
echo — always exactly one step below — is ignored, while a real operator change
(15 → 30, 15 → 5) still re-arms.

*Residual limitation:* the protocol has no way to distinguish "the operator set
a new duration" from "the HMI is echoing what we just sent", so the rule is a
heuristic on the size of the jump. An echo that arrived two or more minutes
stale would still be read as a change and would lose a minute. It would not
ratchet, and it has not been observed.

**Verified on hardware** (bench, 18.39 and 18.40, `/debug/inject` +
`/debug/crash?kind=null`):

| check | evidence |
|---|---|
| A: crash 1 s into a timed session | `reset=PANIC (4) restoreState=1` then `[RESTORE] photo timer resumed: 15 min` |
| C: single-step echo (`15` then `14`) | no second `timer started` line — no re-arm |
| C: two-step jump (`15` then `13`) | re-arms, as a real operator change should |

B was verified on the host model only: reproducing it on hardware needs the HMI
to hold a continuous session, and the HMI overwrites the injected command about
once a second.

## 16. Web endpoints leaked patient data and unit identifiers without a password

Found by audit on 2026-09-23. Every endpoint that **writes** was already
authenticated — `/config` POST, `/update`, all of `/debug/*` (the last with a
second gate on debug mode). The reads were not.

*   `/get_config` returned `skin_temp_val` — **the baby's current skin
    temperature** — plus the serial number, `heater_amps` and the `air_tmax` /
    `skin_tmax` thermal cutoffs. Anyone on the hospital LAN could read it with
    no credentials, while the POST that writes those same parameters asked for
    them.
*   `/get_ccid` returned the unit's SIM CCID.
*   Both are now authenticated. Neither user flow changes: they are fetched by
    AJAX from `/config` and `/serverIndex`, which are themselves authenticated,
    so the browser sends the credentials it has already cached.

**Left open on purpose, do not "fix" these:** `/get_fw_version` (both boards)
and `/get_freq` (HMI) are the flasher's discovery path — it sweeps the subnet
with 50 threads before it has any credential, and uses `/get_freq` returning
200 vs 404 to tell an HMI from a motherBoard. They publish only version, serial,
board type and the LCD write frequency. Adding a field to either of them
publishes it to the whole network unauthenticated.

**Still open — the transport.** All of this is HTTP Basic over plain HTTP, so
the credentials travel base64 on the wire, and that same password is the only
thing guarding `/update`, which accepts an arbitrary binary. Capturing one
authenticated request is enough to flash anything onto the unit. Fixing it
means TLS on a board with ~11 KB of free internal heap (see the OOM notes), so
it is a design decision, not a patch.

## 17. Phototherapy intensity was never regulated, so the 40 % cut did nothing

Reported from the bench on 2026-09-23 as "during the current test the light
uses a low PWM (correct), but sometimes it comes back on for a second at a
higher intensity". Chasing that turned up two separate faults, the second much
larger than the report.

### 17a — a one-second irradiation burst on every cold boot after a session

`in3.actuation` is read from NVS unconditionally but only **applied** under
`if (in3.restoreState)` (`EEPROM.cpp`), so a cold power-up does not resume
temperature control. `in3.phototherapy` had no such filter: it was read *and*
applied, in `initHardware.cpp`:

```c
if (in3.phototherapy) { ...; ledcWrite(PHOTOTHERAPY_PWM_CHANNEL, ...); }
```

Sequence: switch the unit off with phototherapy running (NVS keeps
`photo_active=1`), power it up cold (`restoreState=false`), the autotest drives
the lamp at 10 % PWM — correct — and immediately afterwards that line drives it
at the *operating* intensity, brighter than the test, until the HMI's first
command arrives about a second later with `photo=0` and switches it off.

Intermittent because it needs the unit to have been switched off mid-session.
It also left the two boards disagreeing on exactly the point
`security_check_reboot_cause()` says was unified: the HMI uses the same
`restoreState` rule, which is why the `photo=0` that ended the burst came from
the HMI. Fixed by clearing `in3.phototherapy` when `!in3.restoreState`.

### 17b — the regulation loop never ran, and the current is 2.2x the target

`PHOTO_TARGET_CURRENT` is read in exactly one place: the intensity loop in
`currentMonitor()` (`sensors_module.cpp`), which is gated on

```c
millis() - in3.photoTurnOnTime > PHOTO_SETTLE_MS   // 3000 ms
```

`main.cpp` refreshed `in3.photoTurnOnTime` on **every** HMI command, and that
command is a keepalive — `CommTask.cpp` sets `newCommand = true` on every frame
received, about once a second. The gate therefore never opened and the loop
never executed once. `PHOTO_TARGET_CURRENT` was dead code, and the lamp simply
sat at its open-loop seed.

Fixed by re-arming `photoTurnOnTime` only on the off→on edge instead of on
every keepalive.

**Retracted claim — the extrapolation is *not* broken.** This entry first said
the open-loop seed was wrong by 2.2x, from a bench reading of 0.59-0.60 A that
was attributed to PWM 102. That attribution was wrong: the `PH_PWM` sample used
was published *before* the session started, so the PWM during that measurement
is simply unknown. Fleet telemetry says the model is accurate — for each unit,
the current at its working PWM matches `I ∝ (PWM + 20)` extrapolated from its
own 10 % reading:

| unit | 10 % PWM | working PWM | measured | model |
|---|---|---|---|---|
| 301 | 0.13 A | 138 | 0.45 A | 0.456 A |
| 329 | 0.13 A | 138 | 0.46 A | 0.456 A |
| 345 | 0.14 A | 129 | 0.46 A | 0.463 A |
| 346 | 0.14 A | 121 | 0.46 A | 0.439 A |

Those working PWMs are themselves the extrapolation for the **old** 0.45 A
target (`0.45·45/0.13 − 20 ≈ 136`), which is what confirms the mechanism: the
extrapolation is what sets the operating point, and it lands accurately. The
0.59-0.60 A measured on the bench is left recorded as **unexplained**, not as
evidence of anything.

### 17c — the seed was a fixed 40 % on any boot that skips the autotest

Consequence of the above, and what makes the lamp start near its target rather
than converging to it. `actuatorsTest()` extrapolates a PWM for
`PHOTOTHERAPY_CONSUMPTION_DEFAULT` and that lands accurately — but it is
skipped on a `restoreState` boot, exactly the boot after a crash. The
`photoFirstRun` fallback then seeded a fixed `PHOTOTHERAPY_INITIAL_PWM_PCT`
(40 %, PWM 102), which targets no particular current and gives a different one
on every unit.

The extrapolated value is now persisted (`KEY_PHOTO_PWM`, `mb_state`) when the
autotest commits it, and reloaded at boot when present, so a unit that skips
the autotest still starts at its own calibrated operating point instead of a
fixed duty.

**This changes delivered irradiance and must be validated before it reaches a
patient.** Enabling the loop drops the current from ~0.60 A to 0.27 A, more
than halving it. Current is not calibrated against irradiance — the LED's
radiant flux is roughly linear with current, so this is of the order of -55 %
in uW/cm2/nm, but only a radiometer on the unit gives the real figure, and only
that says whether the dose still meets the clinical protocol.

**Credentials fallback is no longer silent.** `Credentials_public.h` fell back
to the repository's public dummy values with no diagnostic; the only thing that
caught it was the factory test failing to provision. It now emits a `#warning`
always, and `-DREQUIRE_REAL_CREDENTIALS` turns it into an `#error` — that flag
belongs in any build destined for a real unit.

## 18. `/debug/coredump` can serve the dump of a *previous* crash (OPEN)

Found running the bench battery on 2026-09-23 (18.45). Two crashes provoked in
a row through `/debug/crash`:

| kind | reset reason | dump downloaded afterwards |
|---|---|---|
| `null` | `PANIC (4)` | 45 220 B, decodes to `debug_crash_task+117`, `StoreProhibited` |
| `wdt` | `INT_WDT (5)` | 45 220 B, **byte-identical** (same SHA-256) — the `null` dump again |

The watchdog reset wrote no new dump, and `/debug/coredump` served the old one
with nothing to say it belongs to a different reset. `CrashReporter.cpp` keeps a
valid dump **on purpose** ("se conserva para sacarlo entero con esptool") and
only erases *unreadable* ones, so this is by construction: after any reset that
does not write a dump, the partition still holds the last one that did.

**Impact.** Not on ThingsBoard: `Crash_reason` was correctly `INT_WDT`, and
`Crash_task` / `Crash_backtrace` are not being published at all. The damage is
to the diagnostic workflow documented next to the archived symbols
(`curl /debug/coredump` → `esp_coredump info_corefile`): after such a reset it
hands you the backtrace of a different, older crash. That is the exact trap
this project fell into on 2026-09-22, decoding the wrong image's dump.

**Fix, not applied yet:** tie the dump to the reset that produced it — e.g.
persist a checksum of the last dump already reported and, at boot, treat an
unchanged dump as "no dump for this reset" (and have `/debug/coredump` say so),
while still keeping it in flash for esptool.

**Also seen in the same run:** the debug `wdt` kind is meant to fire the *task*
watchdog (`DEBUG_CRASH_TASK_WDT`, "lo dispara el TWDT"), but the board reported
`INT_WDT`. It does not reproduce the production failure it is named after
(`TASK_WDT`, units 352/358/359, #13).

## 19. The 40 °C air cutout is a bench shortcut shipping on the production line (DECIDED: kept)

**Decision, 2026-09-23 (Pablo Sánchez):** keep the setpoint ceiling at 39 °C
and the cutout at 40 °C in production. The deviation from 201.15.4.2.1 aa)
stays on record as in `68a0369e` and `alarms_normative_analysis.md` §2.4, and
conformance with that clause still cannot be claimed while it stands.

Applied to the bench unit the same day: `air_tmax` 38 → 40 through `POST
/config` (only that field; `heater_amps` and `skin_tmax` untouched), persisted
across a reboot (the boot warning disappeared), and `frontera-corte-termico`
now passes — the bench battery is 17/17. Units already in the field whose NVS
predates `68a0369e` still hold 38 °C, and the firmware deliberately does not
migrate a safety threshold silently: each needs `air_tmax` set in `/config` to
follow this decision.

**Update (`mb-remote-config`, revised 2026-10-25): remote correction exists
in code but is OFF for the cut-outs.** The air and skin cut-outs can be set from
ThingsBoard by writing the shared attribute of the same name, but only if
`RCFG_REMOTE_SAFETY_PARAMS` (`modules/config/runtime_config_policy.h`) is set to
1, and **it ships at 0**: the MQTT link is unencrypted (port 1883, no TLS), so
anyone on the path can publish to `v1/devices/me/attributes`, and a cut-out is
an order to a device heating a newborn. Until there is TLS with certificate
verification (and a risk review), **remotely only the three GPRS reporting
periods can be changed**; `air_tmax` / `skin_tmax` on units in the field still
need the local route (`POST /config` or the USB console, `air_tmax = 40`). The
boot warning in `recapVariables()` is still the signal that a unit holds the old
38, and the firmware still does not migrate it on its own. The decision to stay
local is the coordinator's and the user can reverse it. When the flag is set to
1 the remote path can only lower or keep a cut-out relative to the compiled
factory value (it cannot raise it), rejects values outside 34-40 °C instead of
clamping, and defers changes made with therapy active until standby. See
`thingsboard_dashboards.md` §11.

What follows is the analysis that led to it.

**Correction.** The first version of this entry said the bench unit was wrong
to cut at 38 °C and suggested checking the fleet for "old" 38 °C units. That was
backwards. `68a0369e`, the commit that introduced the 40 °C default, says so in
its own message: *"El corte a 40 C ES UNA DESVIACION NORMATIVA CONSCIENTE de
201.15.4.2.1 aa), que fija 38 C: no se puede reclamar conformidad mientras esto
este puesto"*, and records it as a shortcut to test 39 °C setpoints on the
bench. `docs/alarms_normative_analysis.md` §2.4 says the same.

So the facts are:

| | value | meaning |
|---|---|---|
| IEC 60601-2-19 201.15.4.2.1 aa) | **38 °C** | the requirement |
| bench unit NVS `air_tmax` | 38.00 | initialised before `68a0369e`: **conforming** |
| `AIR_THERMAL_CUTOUT_DEFAULT_C` | 40 | the deviation, as default for new NVS |
| `ALARM_AIR_CUTOUT_MAX_C` | 40 | ceiling of the clamp |
| `ALARM_AIR_SETPOINT_MAX_C` | 39 | setpoint ceiling, must stay below the cutout |

The consequence that matters: this is on `dev-pio`, the production line. **Any
unit whose NVS is initialised by firmware at or after `68a0369e` gets a 40 °C
cutout** — which is likely the manufacturing batch of 2026-09-17 — and the
bench test `frontera-corte-termico` encodes the deviation as the expected value.
The standard's own route above 37 °C is an override gesture plus a second,
independent cutout at 40 °C (OpenSpec `mb-air-overtemp-override`, not
implemented), and the cutout still reads the same sensor as the PID (§2.4).

The bench unit's 38 is the correct value and has been left alone. Deciding the
production value is a product/regulatory call, not a firmware fix.

## 20. The board echoes the display's phototherapy order instead of reporting the lamp — FIXED (2026-10-25, pending bench check)

Seen while testing the UART `PHOTO,1` command on 2026-09-23 (18.46): with the
lamp on at 0.46 A, `CTRL,STATE` field 8 said `0`. `send_state_to_hmi()` sends
`g_last_cmd.phototherapyMode` — the last thing the *display* asked for — not
`in3.phototherapy`. Same class of fault as the audio field already fixed in
that function ("devolvia g_last_cmd.muteAlarm... no aportaba nada y ademas
mentia"); actuation, control mode and setpoints are echoes too.

Certain consequence: during a debug phototherapy session **the screen shows
phototherapy OFF while the lamp is ON**. Not yet established: whether any
*non*-debug path (a crash restore, a timer expiry on the board) leaves the lamp
and the screen disagreeing. The debug override does not depend on it — its
release window is defensive and verified to leave the lamp off.

*   **Fix (change `mb-photo-current-check`)**: `send_state_to_hmi()` now sends
    `in3.phototherapy` (what is applied) in field 8. Actuation, control mode
    and setpoints are **still echoes, on purpose**: `in3.actuation` /
    `in3.controlMode` are assigned verbatim from the command (so the "real"
    value is the same), and the board keeps a single setpoint per mode, so
    there is no one-line real value for the other one.
*   **One exception, and why (change `mb-photo-override-simplify`)**: during a
    debug phototherapy session (`PHOTO,1`) field 8 carries the *display's own
    order*, not the forced ON. The display ADOPTS field 8 and returns it in its
    keepalive, so emitting the forced ON meant neutralising a stale 1 on
    release. A fixed 5 s window and then a confirmation scheme (value == real,
    min 2 s, 60 s backstop) both failed review: with the phototherapy timer
    expiring during the release the ON confirmed itself and was persisted as a
    continuous session; an OFF from the operator in that window was lost; and a
    stale `CTRL,STATE` processed late by the display's RX ring still slipped
    through (#7, #11). Removing the root (never emit the forced ON) leaves
    nothing to neutralise. The debug ON is visible in `/debug/state`
    (`ctl.photo_dbg`) and in the log, which is where whoever runs the test looks.
*   **Release is immediate**: `PHOTO,0` (or leaving debug mode) applies the
    *last display order* — operator orders and the timer expiry are recorded
    during the test — on the board's periodic tick, with no frame needed (so a
    stuck display Comm task cannot leave the lamp ON). The forced ON is never
    persisted; display orders are persisted always (they are never
    contaminated now, since field 8 carries the display order during the
    test), and on release the applied value is persisted too. Re-arming
    (`PHOTO,1`,`PHOTO,0`,`PHOTO,1` in one console pass, before the tick) does
    not capture the contaminated `in3.phototherapy` as the display order.
*   **Timer expiry vs a late frame** (also outside the test, a pre-existing
    race): after the phototherapy timer expires the board ignores a
    `photo=1` with no minutes until it sees a `photo=0` (a frame in flight, or
    held up to 10 s by `localCmdHoldsLocal`, would otherwise re-light the lamp
    that just expired). A timed session (`photo=1`, minutes>0) is always
    accepted. `photo_expiry_latch.h`.
*   **Side effects / limits**: (1) `CommTask`'s per-baby therapy accounting
    does not count the session (lamp applied, no debug override active, no
    `ALARM_PHOTO_LAMP_FAULT`). (2) **Echo window**: between the operator's tap
    and the board applying it, one `CTRL,STATE` can go out with the old value;
    the display's local confirmation guard (`localCmdHoldsLocal`, 10 s) covers
    it, but a display *without* that guard would see the switch bounce.
    (3) The lamp PWM is written through `photoPwmRefresh()` under one spinlock
    by both the intensity loop (`currentMonitor`) and `applyPhotoState()`: a
    late loop write could otherwise re-light the lamp after the Comm task had
    turned it off, leaving it ON with `in3.phototherapy=false` and no alarm.
    **No LEDC fade may ever be installed on `PHOTOTHERAPY_PWM_CHANNEL`**:
    `ledcWrite` takes a semaphore only when fade is installed, and that would
    be a semaphore inside a critical section (kernel assert). `board.h` and
    `photoPwmRefresh()` say so; there is deliberately no runtime check
    (installing/uninstalling the fade service just to look would allocate and
    register its ISR globally, and break a legitimate fade user). (4) The minutes of a *real* therapy already ON when the test starts
    are not counted per baby. (5) `timeTrackHandler` excludes the test from
    the phototherapy hours, but the `Phototherapy_active` telemetry key
    publishes it as active (it is the real lamp state). (6) While the test is
    active, a lamp fault (`ALARM_PHOTO_LAMP_FAULT`) can show while field 8
    says OFF.
*   **Verify on the bench BEFORE manufacturing**: the lamp-fault alarm
    (`ALARM_PHOTO_LAMP_FAULT`) also fires when the main INA3221 gives no
    sample with the lamp ON. On HW17 with the channel-2 shunt **not populated**
    this would be a false positive on every session. Check it on the real
    units of each hardware revision first.
*   **Still open from the original text**: whether any *non*-debug path (crash
    restore, timer expiry) left lamp and screen disagreeing. With the real
    state emitted, a restore from NVS now reaches a rebooted display, which is
    the intent of #4.
*   **Verification**: host-testable parts (`test_photo_override`,
    `test_photo_fault`) are green; the screen behaviour is **manual, on the
    bench**.

## 21. The first session after a setpoint change can start at twice the target — FIXED

Measured on the bench unit (18.46, target 0.45 A, seed discarded because it was
calibrated for another target): the autotest's extrapolated seed was PWM 175,
the lamp started at **1.06 A**, and the loop took **95 s** to reach 0.46 A
because it moves 1 PWM count per second (`PHOTO_MAX_STEP`). On this unit the
10 %-PWM reading sits below the linear model, so extrapolation overshoots; on
fleet units it is accurate (#17).

It happens once per unit per target: after convergence the seed is saved with
its target and the next session starts at PWM 75 / 0.46 A from the first
second (verified, 18.47). Two things were fixed along the way: the seed is now
saved **only inside the tolerance band** (the first version saved the PWM-175
overshoot as a seed), and a seed calibrated for another target is discarded.

**Resolved 2026-10-25.** The slew is now asymmetric: `PHOTO_MAX_STEP` was
replaced by `PHOTO_MAX_STEP_UP 1` (raising current is the clinically risky
direction, still 1 count/s) and `PHOTO_MAX_STEP_DOWN 20` (lowering is always
safe). The next-PWM computation moved to the pure function
`photo_slew_next_pwm()` (`modules/control/photo_slew.cpp`, host-tested in
`test/test_photo_slew`). The step never crosses the proportional model's own
estimate, so the descent cannot undershoot beyond what the model predicts.
Expected convergence for the case above (seed 175, 1.06 A, target 0.45 A): the
simulated loop goes 175 → 174 → 154 → 134 → 114 → 94 → 74 (the first high reading drops only 1 count, a second consecutive one allows the 20-count step, which filters a spurious reading), about 6 control cycles
(~6 s) instead of 95 s. Not yet measured on the bench unit.

## 22. `ventilador-se-retira` fails intermittently — and not because of the new library — FIXED (motherBoard 18.68.1)

Surfaced while benching the move to incunest_afe4490 v0.94 (2026-09-23). The
bench test fails in one of two timing steps, never the same one twice in a row:

- `plazo agotado (40 s) esperando ALARM_FAN_FAILURE con el ventilador simulado parado`
- `plazo agotado (10 s) esperando que la actuacion inyectada ordene el ventilador`

Suspecting the heavier library (more decimation chains, HR1 buffer 64 → 160),
the same test was run ten times per firmware on the same bench, with the same
display (4.3.0, compatible with both), changing **only** the library:

| board | library | passes |
|---|---|---|
| 18.49.0 | v0.94 | 6/10 |
| 18.48.0 | v0.81 | 8/10 (one of the two failures was a network timeout) |

It fails on v0.81 too, and in the same step, so it predates the library change;
the four clean 17/17 battery runs earlier the same day were luck. With ten
runs per side the difference is not conclusive either way, so a small
worsening from v0.94 is not ruled out.

**The part that matters is not the test.** "ALARM_FAN_FAILURE did not fire in
40 s with the fan simulated stopped" may be the alarm, not the harness. Until
it is known which, do not read a green `ventilador-se-retira` as proof that fan
failure is always detected in time.

**Cause (2026-11-26): the harness, not the alarm.** `fanSpeedHandler()` wrote
the real rpm at the top of every `sensors_Task` pass and
`debug_sensors_apply()` overwrote it with the simulated value at the bottom.
`checkFanSpeed()` runs in another task every 1 ms and could read the real
value in between, so the simulated failure flapped. Once the failure had to be
sustained for 5 s (#31) a single real read restarted the count and
the simulated alarm never fired at all. A fan that is really stopped is not
affected: with no edges nothing rewrites the reading. Fix: while `fan_rpm` is
overridden, `fanSpeedHandler()` does not write `in3.fan_rpm` (it keeps feeding
the filter). Benched on 353 with 18.68.1: `ventilador-se-retira` 10/10, alarm
5.6-5.9 s after the simulated stop.

## 23. Restarting the HMI was read as a patient discharge — FIXED (not yet benched)

Found while persisting the baby identity (`hmi-patient-identity`), by reading
the code, not from a bench failure.

*   **Cause**: the HMI kept "which baby is in charge" only in RAM
    (`BabyWizard.cpp`, `s_sessionSeq`). `Maintenance_Tick()` compares
    `BabyWizard_GetActiveSeq()` with the last seq it persisted (`mnt_seq`). After
    any HMI restart the first became 0 while the second was still the baby's, so
    the transition `seq -> 0` was taken for a discharge and left a **terminal
    clean pending** (`mnt_tpend`), asking for a disinfection nobody needed.
*   **Second effect**: the screen had no idea whose therapy was running after a
    restart, although the motherBoard keeps the active baby and resumes the
    therapies by itself.
*   **Fix**: the identity is persisted (`pat_id`) and restored with
    `PatientState_Restore()` **before** `Maintenance_Init()`, so the seq does not
    go through 0. The restored identity is **not trusted**: it is born
    unconfirmed and shown only once the board confirms it with `activeSeq`
    (field 24 of `CTRL,STATE`), with the same `sn` stored in `pat_id` v2. If the
    board says another baby is in charge (`activeSeq` other than 0 and than the
    stored `seq`), has nobody while a therapy runs, is another board (`sn`), or
    — with an old board that does not send the field — lacks the baby in
    `PROFILE_LIST`, the identity is dropped (the board wins). That is
    NOT a discharge: it leaves no terminal clean pending (see #24). Restoring without validating (the first
    version of this fix) could show **another baby**: `seq` collide between
    boards. A rejected `PROFILE_NEW` (`PROFILE_ACK` 0) no longer erases the
    identity of the baby still inside; only a rejected `PROFILE_SELECT` does.
*   **To verify on the bench**: restart the HMI with a therapy running and check
    that `mnt_tpend` stays clear and the name comes back. Units that already
    had a spurious `mnt_tpend` set keep it until a terminal clean is recorded.

## 24. Residual risks of confirming a restored baby identity against the board

`hmi-patient-identity` restores the baby identity from the HMI's NVS and only
treats it as true once the motherBoard confirms it (`activeSeq`, field 24 of
`CTRL,STATE`; see `hmi.md` §9). What the design **cannot** close, by
construction:

*   **`seq` reuse after `babyStore_wipeAll()`.** The wipe resets the counter to
    1, so a restored `seq 3` can be another baby on the same board with
    `activeSeq == 3`. After confirming by `activeSeq`, the HMI contrasts name
    and weeks with the next `CTRL,PROFILE_LIST` (its own single request, or any
    list that goes by) and drops the identity if they do not match. Until that
    list arrives (seconds), the baby is shown as confirmed; two different babies
    with the **same name and weeks** on the same board after a wipe are
    indistinguishable.
*   **`sn == 0`.** A board with no serial number cannot be told apart from
    another board. `activeSeq` alone does not confirm then: the list contrast
    is mandatory, and the baby stays hidden until it arrives. Same limit as
    above for identical name and weeks.
*   **No checksum.** The protocol is ASCII CSV with no CRC, and `activeSeq` is the
    LAST field. A line that loses bytes in the middle but keeps its newline can
    leave a prefix of the number (`%u` reads `7` out of `70`), which would
    confirm (`== seq`) or contradict (`!= seq`) wrongly. The consequence of a false
    confirmation is bounded by the list contrast above; a false contradiction
    drops a valid identity (the operator picks the baby again). No second
    consecutive message is required before acting; adding it would be cheap if
    this shows up on the bench.
*   **Dropping is not a discharge.** Discarding an identity the board never
    confirmed does not leave a terminal clean pending
    (`Maintenance_NoteSeqDropped()`); a baby that left by another route while this
    HMI was off is therefore not reminded either.
## 25. No technical alarm when the BQ25730 charger stops answering (OPEN)

Found in the safety review of `shared-mains-detector` (2026-10-25). The mains
interruption alarm (`ALARM_MAINS_INTERRUPTION`) is fed by the BQ25730 AC_STAT
bit, read every 5 s. If the charger stops giving valid readings, the detector
cannot know whether mains is present: it freezes (a declared alarm stays, the
safe side; no alarm is raised if there was none).

What exists today: with the charger detected at boot, more than 30 s without a
valid reading (or a failing re-configuration when mains returns) logs an error
(`logE`) and publishes `charger_comm_fault` (DIAG group, GPRS only; WiFi has no
DIAG group). **What is missing is an alarm**: `shared/include/alarm_ids.h` has
no technical-fault id for it, and none was added because another open branch
adds id 20 and a second new id would collide with it. Until the branches are
integrated, a unit with a mute charger is only visible from the log and from
ThingsBoard, **not on the incubator's own screen**.

Also fixed in the same review: the charger re-configuration on mains return
used to lower `chargerPresent`; one failing I2C operation left it false for
good (the charger was never read again, so mains was never watched), and even a
successful one made `securityCheck()` retire and re-raise the alarm. See
`openspec/changes/archive/*-shared-mains-detector-fixes`.

### 25, addendum (second safety review, 2026-10-25)

- **Expected charger.** `CHARGER_EXPECTED` (`config/board.h`) is 1 from HW 17 on
  (the V16_A schematic has no BQ25730; V17_A does). On those boards a charger
  that does not answer at boot is **not** "no charger": it is blindness (`logE`
  and `charger_comm_fault` after 30 s), and the configuration is retried with a
  progressive wait (5 s to 5 min). The silent "no charger" case is only for HW
  without a BQ25730. Before this, a mute chip at boot left `chargerDetected`
  false and the board stopped watching mains for good, with nothing on screen.
- **Debt: a declared alarm with a blind charger stays HIGH with no end.** If the
  mains alarm is declared and the charger then stops answering, the detector
  freezes and the alarm keeps sounding as HIGH, not silenceable, until the
  charger answers again or the unit is restarted. The correct behaviour is a
  *technical*, pausable alarm (the mains alarm retired or demoted, and a
  separate "charger fault" alarm the operator can pause). It needs a new
  `AlarmId`, which waits for the integration of the open branches (one adds
  id 20). Until then: log and `charger_comm_fault` only.
- **`charger_comm_fault` and WiFi.** It is published only through the DIAG
  group, which is on for GPRS and off for WiFi. Nothing is done about it on
  this branch: `feat/mb-diag-wifi` turns DIAG on for WiFi, and after the merge
  the key goes out over both transports. Re-run
  `python tools/check_transport_matrix.py` then (GPRS worst case is 93 of 112
  fields today).
## 26. Restarting the AFE4490 library from the consumer is unsafe (OPEN — needs a change in `incunest_afe4490`)

Found in review of `feat/mb-hw19` (2026-10-25). The first V19 cut restarted the
AFE when `SPO2_Task` saw no sample for 10 s: `afe.stop()`, a PDN pulse, then
`afe.begin()`. **Do not reintroduce it.**

`afe.stop()` calls `vTaskDelete()` on the library's four tasks at an arbitrary
point. In exactly the scenario that triggers the restart, the AFE task is
writing `"DRDY timeout"` with `ESP_LOGW`, which takes `log_mutex` with
`portMAX_DELAY`. Deleting it while it holds that mutex hangs **every** task that
logs afterwards, the security task included, with the heater's LEDC output still
on. It can also leave `_diag_active = true` for ever (the data task then skips
every read), leak ~15 KB of internal SRAM (4 task stacks plus queues) and trip a
`configASSERT`. The library lives in another repo (pinned at v0.124, which
still has no soft re-init) and is not touched from here.

**What the firmware does instead** (all revisions): no restart. After 10 s
without a sample it logs once per episode (`logE`, so it reaches the CrashReporter
ring) and counts `AFE_stalls`. After 1 s without a sample it marks the data stale
by synthesising `probe_state = PROBE_DISCONNECTED`, so vitals are no longer sent
frozen (see `PROTOCOL.md`, `CTRL,PROBE`). Since motherBoard 18.58.0 the whole
sample is replaced, not only `probe_state`: SpO2, PI and the three HR become NaN
too, so a consumer that only tests whether a value is finite is also covered.

**Design required in the library** (a soft re-init that destroys nothing):

1. A method such as `softReinit()` that takes `_spi_mutex` **with a timeout**,
   pulses PDN (the caller passes the pin or a callback), runs `_chip_init()` and
   releases the mutex. No `vTaskDelete`, no deleting queues or semaphores.
2. Reset `_diag_active = false`, `_diag_holdoff_samples = 0` and the algorithm
   state (`_reset_algorithms()`).
3. Rate-limit the `"DRDY timeout"` log (at most once per second or per episode)
   and never hold the log mutex across a wait.
4. Expose a DRDY-timeout counter so the firmware does not have to infer the
   fault from missing samples.

See `docs/hw19.md`.

## 27. Repeated `PANIC` in the TCP/IP thread while ThingsBoard provisioning cannot resolve its host — FIXED (not yet benched)

Found on the V18 bench board on 2026-11-17 (18.57.0 and 18.58.0, built without
`Credentials.h`, so `THINGSBOARD_SERVER` is the placeholder `"myURL"`). Five
crash reports, all `PANIC (4)`, all ending in
`[WiFi] no se pudo abrir la conexion de provisioning` every ~1.3 s. Uptime
before the crash: ~39 385 s once on 18.57.0, then ~1 117, ~3 054, ~1 995 and
~6 230 s on 18.58.0.

*   **What the core dump says** (the last of the five; the other four were not
    decoded): task `tiT` (lwIP's TCP/IP thread), `LoadProhibited` reading
    address 0x15, in `tcpip_thread → sys_check_timeouts → dns_timeout_cb →
    dns_tmr → dns_check_entry → dns_send → udp_sendto`. The `pcb` passed to
    `udp_sendto` is the value 1, which is what `dns_pcbs[DNS_MAX_SOURCE_PORTS]`
    reads: index 4 is lwIP's "this entry has no pcb" mark and the variable right
    after the array is `is_tmr_start`. The DNS timer sent an entry that was
    marked active while its `pcb_idx` still held that mark. The addresses were
    translated with the ELF of 18.59.0, not the exact one: lwIP is precompiled,
    so its code is the same and only displaced (by 0x1d0, the one shift that
    puts all six return addresses right after a call instruction).
*   **Cause**: arduino-esp32 2.0.14's `WiFiGenericClass::hostByName()` calls
    lwIP's raw `dns_gethostbyname()` from the calling task, here the OTA/WiFi
    task on core 1, with no TCP/IP core lock (`CONFIG_LWIP_TCPIP_CORE_LOCKING`
    is not set) while the TCP/IP thread runs on core 0. `dns_enqueue()` sets
    the entry to `DNS_STATE_NEW` before it assigns `pcb_idx`; a DNS timer tick
    in that gap sends the entry with the stale index. A name that does not
    resolve is never cached, so every attempt is a fresh enqueue, and the
    unprovisioned branch of `WIFI_TB_OTA()` called `WIFITBProvision()` on every
    pass of the OTA task with no wait: ~2 800 lookups an hour (the provisioned
    branch does 120).
*   **Confirmed with a sixth core dump** (2026-11-18, 18.60.0, this time with
    its exact ELF): at the instant of the fault `tiT` is in
    `dns_tmr → dns_check_entry(0) → dns_send → udp_sendto(pcb=0x1)` and the OTA
    task is in `WIFITBProvision → … → hostByName("myURL") → dns_gethostbyname →
    dns_enqueue → dns_alloc_pcb → dns_alloc_random_port → udp_bind`, that is,
    inside the gap. The gap is not a few instructions: it spans `udp_new()` and
    `udp_bind()`, and the OTA task (priority 4) can be preempted inside it,
    which fits a crash about once an hour better than the first estimate did
    (that fit is reasoning, not a measurement).
*   **Impact**: not limited to the placeholder credentials. An unprovisioned
    unit on a WiFi network whose DNS fails (no uplink, captive portal, filtered
    network) ran the same loop. A provisioned unit only looks the host up once
    every 30 s while its ThingsBoard link is down, so it was exposed far less.
    While it looped, the OTA task was inside `hostByName()` almost all the time.
*   **Fix (18.64.0)**, two parts:
    1.  Every DNS lookup runs inside the TCP/IP thread. The link wraps
        `dns_gethostbyname` (`-Wl,--wrap`, `platformio.ini`) and
        `src/system/lwip_dns_guard.cpp` forwards the call with
        `tcpip_api_call()`. This removes the cause, whatever the interleaving
        was, and covers every caller (the core, the libraries), not only
        provisioning. The flag and the file go together.
    2.  Provisioning attempts that fail before the request is out wait 5 s,
        10 s ... up to 5 min (`modules/util/retry_backoff`), and start again at
        once when the WiFi reconnects. Not a cure by itself: it stops the
        hammering and the log line every 1.3 s.
*   **Bench so far** (2026-11-18, V18, unprovisioned, no `Credentials.h`):
    81 min without a restart. The attempts show from outside as a ~1.3 s stall
    of the web server (same task): after the first ones they came 80 s, 160 s
    and then 300 s apart, every time, where there used to be one every 1.3 s;
    `/debug/state` answers in 0.2 s instead of ~1.6 s. Each lookup returns as
    before, so the wrapper does not hang the resolver.
*   **Still to verify**: a night without restarts (81 min is not proof: the
    board used to last 56 min on average, with one run of 11 h). A faster check
    is a temporary console command that looks up a name that does not resolve
    in a tight loop, with and without the linker flag.
*   **Still there, not touched**: `hostByName()` gives up after 15 s but lwIP
    keeps the pointer to its result, which can be gone when a late answer
    arrives. The HMI uses the same core and was not reviewed for this. The 3.x
    core resolves through `lwip_getaddrinfo()` and has none of it.

## 28. Bursts of spikes in the pleth trace after a cold power-on, V18 (OPEN — hardware, no firmware mitigation)

Seen on the bench for weeks at least, measured on 2026-11-18. Number 27 is the DNS
panic of `fix/dns-provisioning-panic`, not merged when this was written.

**Symptom.** On a V18 the pleth trace of the display shows bursts of sharp,
isolated spikes. A burst lasts between 1 and 5 s on screen and they come about
every 66 s (65 to 67 s between most of them, 98 s once).

**It depends on how the board was started, not on the firmware.** With the same
binary (motherBoard 18.60.0), ten minutes with the probe on a simulator:

| Start | Spikes on the display |
|---|---|
| Restart after an OTA update | 0 |
| Cold power-on | 25, in bursts about 66 s apart |

Bench rule that follows: to compare two firmwares on pulse oximetry on a V18,
start both the same way. A cold start against a restart compares the start, not
the firmware.

**Where it comes from.** The raw codes of the AFE4490 are already wrong, before
any processing. After a cold power-on, with a diagnostic build that watched every
sample of the library (not in the repository):

- A continuous background in the two LED channels: about 120 samples per second
  that jump more than 1500 counts away from their neighbours (59 069 in 8 min).
  The two ambient channels stay almost clean.
- On top of it, every ~66 s, 4 to 9 s with jumps of up to 298 115 counts on a
  signal of about 1.1 million. These are the bursts seen on the display.
- After a restart by OTA, same build: none of either in 9 min.

**Ruled out with measurements:**

- The UART link to the display: 0 UART errors and whole, well-formed `CTRL,PPG`
  lines during the bursts. The spikes arrive in the values, not in the transport.
- The display's WiFi: with its radio off the bursts go on.
- The gain changes of the library (HGAC): 11 changes without a spike, and no
  change during the bursts.

Ruled out without a measurement: reading the library at 50 Hz (18.59.0; the
bursts were seen before that change), the priority of the sample task (reading
the code, it is the highest of the board) and the SPI bus (the AFE is alone on
it).

**Suspected cause, not confirmed: the 2G modem.** The hardware designer points
at it and says it is fixed in the V19. What supports it: in a capture of another
V18 the instants of the drops keep a period of 15.0 ms, which is the alias, at
the 500 Hz of the AFE, of the 4.615 ms frame of GSM. The direct test, a cold
start with the modem without supply, has not been done: the V18 has no line to
cut it (`GSM_PWR_EN` exists from the V19 on). How it gets in (the LED supply or
the radio field) is not known, nor why a restart without a power cycle leaves
the signal clean.

**Effect on the readings: not measured on IncuNest.** One data point only, from
another firmware on a V18 with library v0.122 and a simulator at 85 bpm and
SpO2 99 %, for a single burst of 5 s:

| Quantity | Effect |
|---|---|
| SpO2 | no value for 9.4 s (the library withholds it; it does not publish a wrong one) |
| HR1 | no value for 3.9 s, then up to 88.5 bpm before returning to 85 |
| HR2, HR3 | none (the pulse rate on screen comes from these two) |
| PI | +12 % (4.60 to 5.17) |
| Probe state | applied all the time |

IncuNest carries v0.124 and its bursts repeat, so this is a first reference, not
a measurement of the product.

**What is pending.**

1. Measure, on IncuNest after a cold power-on, which algorithms are affected and
   for how long.
2. Decide with that whether the library should process this interference. It
   competes with artefacts that no hardware redesign will remove (motion), which
   come first.
3. Check a V19 when there is one.

Every unit in the field starts cold, so on a V18 this is the normal case, not a
corner case.

## 29. HMI boot loop on units with saved WiFi credentials (the "OTA server that was never there")

*   **Problem Description**: a deployed Display comes up with a blank screen and
    reboots roughly every 1.2 s (49 reboots/min measured over serial on unit
    sn 317). WiFi appears intermittent and the OTA web server is unreachable.
    Reported from the field; never reproduced on the bench.
*   **Reason**: startup order. `setup()` used to create the OTA/WiFi task
    before the UI. With an SSID stored in NVS, WiFi associates at ~300 ms and
    the WiFi/lwIP stack fragments internal RAM. When `UI_Task` then calls
    `esp_lcd_new_rgb_panel()` at ~340 ms there is no longer a contiguous
    internal DMA block for the bounce buffers (two of 38.4 KB), so it returns
    `ESP_ERR_NO_MEM`, `ESP_ERROR_CHECK` aborts, and the unit loops.
    Log line: `lcd_rgb_panel_alloc_frame_buffers(185): no mem for bounce buffer`.
    The largest contiguous internal DMA block drops from ~164 KB at the top of
    `setup()` to ~86 KB once WiFi is up; the 76.8 KB the panel needs fit by
    9 KB, so any new static buffer tipped it over. **Free total says nothing
    here** — there were 133 KB free on a unit that would not boot. Always read
    `heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)`.
*   **Why the bench never saw it**: with no WiFi configured, `GOT_IP` does not
    arrive before the panel is created and the unit boots fine. It only fires
    on Displays with saved credentials — that is, on deployed units.
*   **This is what the Display's "OTA failures" since June 2026 actually were**
    (diagnosis by @acuesta-mow on PR #28). The update server was not at fault:
    the Display died before it could serve anything. Any future report of "the
    Display does not answer over the network" should check the boot loop
    first — the symptom looks like a connectivity problem and is not one.
*   **Fix** (`50293a0`, on `dev` since 2026-09-07): `setup()` creates
    `CreateUITask()` first, then `CreateCommTask()` (its rings are static, so
    it asks for no large blocks, and starting it early avoids losing the
    `CTRL,*` lines the board emits while the panel is built), then waits on
    `UI_IsLcdPanelReady()` up to `LCD_READY_TIMEOUT_MS` (3000 ms; worst real
    case before the panel is ~740 ms because of the STC8 backlight I2C
    retries) before `CreateOTATask()`. The timeout is a safety net: a panel
    that never initialises must not leave the unit without communication to
    the board. `TelemetryHistory` also moved to PSRAM (-17.3 KB of internal
    `.bss`), and panel creation stopped aborting outright — it now walks a
    ladder of 24 -> 16 -> 12 -> 8 -> 0 bounce lines. Margin: 9 KB -> ~87 KB.
*   **What is verified, and what is not**: on COM62, `50293a0` boots with the
    full 24 bounce lines, `LCD_DIAG` steady at 43.5 fps and touch working —
    that is the PSRAM move and the ladder doing the work. The `setup()`
    barrier itself was **compiled but never flashed**; its own commit message
    records that the port was absent at the time. The field figures (49
    reboots/min before, 0 reboots and panel ready at 240 ms after, on
    CrowPanel 7.0 sn 317) come from @acuesta-mow's equivalent variant on the
    branch of PR #28, **not** from the build now on `dev`.
*   **Still open**:
    *   `dev`'s ordering barrier is pending a flash on a unit with saved
        credentials, which is the only configuration that reproduces the loop.
        @acuesta-mow has that unit (sn 317) and is verifying it.
    *   The bounce ladder is only visible over UART
        (`RGB panel initialized OK bounce=N lineas`). `g_lcd_bounce_lines` is
        exposed neither in Settings nor in the factory test, so a deployed
        unit running with degraded bounce buffers goes unnoticed.

## 30. GSM buzz in the audio every few seconds while idle on GPRS — FIXED (motherBoard 18.66.0)

Heard on the V19 bench on 2026-11-22 (motherBoard 18.65.0, `IncuNest_V19_bench`):
with no WiFi in range the board was on ThingsBoard over GPRS, in standby
(one publication per hour), and the speaker buzzed loudly from the modem's
transmissions every 5-10 s.

*   **What the log said**: 90 s captured on both boards with modem logging on.
    `CTRL,STATE` carried `serverCommStatus=2` (GPRS + server) and there was no
    `Posting`, `Connecting`, `Attach FAIL` or `ForceReset` line: no
    publication, reconnection or attach retry in that window.
*   **Cause**: the ThingsBoard MQTT connection stays open between
    publications and `GPRS_Handler()` calls `tb.loop()` on every pass.
    TBPubSubClient sends a `PINGREQ` whenever the connection has been quiet
    for `MQTT_KEEPALIVE` seconds, and its default is 15 s (`PubSubClient.h`,
    `#ifndef`). Nothing overrode it and `Arduino_MQTT_Client` does not expose
    `setKeepAlive()`. Each ping is an uplink burst plus the ACK of the
    `PINGRESP` a moment later: two bursts every 15 s, ~240 pings an hour
    against one publication, heard as a near-constant buzz and paid for as
    cellular data.
*   **Fix**: `-D MQTT_KEEPALIVE=120` in the build flags of every motherBoard
    environment (PubSubClient is a library, so only a build flag reaches it),
    and a `static_assert` in `GPRS.cpp` that fails the build if the flag is
    dropped. ThingsBoard closes a connection after 1.5 x keepalive with no
    traffic, so 120 s holds.
*   **Benched** on 2026-11-22 with 18.65.0 plus the flag (V19): the board
    reconnected to ThingsBoard over GPRS, was still connected after 4 min, and
    the buzz dropped to one burst every ~2 min. The 18.66.0 build of this
    change was compiled but not flashed.
*   **Still open**: the loudness itself is hardware — the modem's bursts
    couple into the audio path. Which transducer picks it up (HMI speaker or
    motherBoard buzzer) has not been identified, and a longer keepalive only
    makes it rarer.

## 31. Fan alarm cycling when the heater turns on — mitigated (motherBoard 18.68.2, not yet verified on 363)

> **Version numbers.** This fix was developed as 18.67.0 / 18.68.0 / 18.68.1
> on branch `fix/fan-pid-calefactor` while dev used 18.67.0 for the clock fix
> (#55). Unit 363 was OTA'd with the *branch* 18.67.0 (ThingsBoard package
> `IncuNest` 18.67.0 uploaded 2026-11-26 12:3x), which is NOT the dev 18.67.0.
> The merged result is motherBoard 18.68.2 / Display_HMI 4.13.1.

Reported from the field on 2026-11-26 (motherBoard 18.52): when the heater
turned on, the fan speed would not hold, `ALARM_FAN_FAILURE` fired and
temperature regulation stopped; the fan recovered, the alarm cleared,
regulation came back and the whole thing started again.

*   **Root cause (electrical)**: the heater pulls the supply voltage down, so
    the fan loses speed until its PID raises the duty (bench, 2026-09-14: duty
    137 with the heater off, 187 with the heater at 255 to hold 4000 rpm).
*   **Why the firmware turned it into a loop**:
    1.  `fan_guard` declared `ALARM_FAN_FAILURE` on a single sample below
        `FAN_MIN_RPM` (3000). A transient dip during the sag was enough.
    2.  `ALARM_FAN_FAILURE` cuts the heater (`alarm_cuts_heater()`), which
        removes the sag, the fan recovers past 3300 rpm and the alarm clears.
    3.  The heater gate in `PIDHandler()` multiplies the output by 0/1, so on
        release the heater stepped from 0 to whatever the PID asked for
        (often the maximum) in one millisecond: the largest possible sag, and
        the dip that re-fires the alarm.
*   **Fix**:
    *   `fan_guard` only declares the failure after the rpm stays below
        `FAN_MIN_RPM` for `FAN_FAILURE_SUSTAIN_MS` (5 s) in a row, counted
        after the spin-up grace. Any sample at or above the threshold, or a
        power cut, restarts the count. Clearing is unchanged (3300 rpm). A
        stopped fan is still declared, 5 s later. Regression tests in
        `test/test_fan_guard`.
    *   When a heater-cutting alarm clears, `PIDHandler()` restarts the same
        current-based ramp `startPID()` uses (`heaterSafeMAXPWM` from
        `HEATER_START_PWM`), so the sag builds up gradually and the fan PID can
        follow it.
*   **Not verified on hardware**: the 5 s figure comes from a first-order
    simulation of the fan loop with `KP_FAN`/`KI_FAN` (a sag worth 100 duty
    counts, twice the bench one, dips below 3000 rpm for ~0.6 s). Bench with
    the heater cycling, and on a field unit with a weak supply, before closing.
*   **The first build of this fix on unit 363 showed the sag was not the whole
    story.** With the heater switching, `fan_rpm` jumped between 0 and 7041
    while the fan PID drove the duty to 0-6 and `Fan_current` fell from
    0.07 A to 0.04 A: the fan was *slower* than at rest while the reading said
    faster. The tach on GPIO38 has only the ESP32 internal pull-up and the ISR
    took every edge, so spurious pulses from the heater switching were read as
    half-periods of microseconds. That build stopped the alarm cycle but left the
    fan nearly stopped with the heater on. Other V18 units heating in the same
    month (358, 359, 361, 353) keep 3936-4103 rpm, so 363 picks up much more
    noise (cable, connector or routing to check on site).
*   **18.68.0**: `modules/control/fan_tach.h` (ISR waits 10 us and reads the
    pin; an edge that does not change the level is dropped; only full
    rising-to-rising periods above the 10000 rpm minimum count), fan PID duty
    floor `FAN_PID_MIN_DUTY` = 100 (fleet working points 113-174), and
    `/debug/state` exposes `tach_glitches` / `tach_period_us`. Benched on 353
    (no tach noise): 3 min heating at duty 119-132, 3953-4083 rpm, 0 edges
    dropped, no alarms, same as 18.66. Still to verify on a noisy unit (363).
*   **18.68.1 benched on 353 with simulated readings** (`/debug/sensor`):
    fake 7000 rpm (what 363 reported) holds the duty at the floor of 100
    instead of 0; a 3 s dip to 2500 rpm raises no alarm; a simulated stop
    raises `ALARM_FAN_FAILURE` after 5.6-5.9 s and cuts the heater; when the
    cut lifts the heater comes back on the ramp (`max_pwm` 13 -> 130 in 15 s,
    supply 13.6 -> 12.3 V) with the fan at 3914-4087 rpm. `bench_tests.py`
    against the motherBoard: 12 OK, 0 failed, 5 skipped (display tests).

## 32. A deliberate restart (`restart` RPC, WiFi upload, low heap) leaves the unit without 2G until a power cycle — FIXED (motherBoard 18.68.3, shipped in 18.70.0; benched on 353, V18)

Field, unit 353 (V18, ThingsBoard device `IncuNest-353_1`): on 2026-11-27 it
downloaded 18.68.2 over 2G and was sent the `restart` RPC to apply it. It
rebooted into 18.68.2 and did not come back online for three days. After a
manual power cycle on 2026-11-30 (`boot_count` 270 -> 271) it reported
`gprs_kill_count` 53, one more than the 52 it had before the restart.

*   **Cause**: since 2845601e (2025-04, "Fixed reset behaviour") `initGPRS()`
    deleted its own task (`vTaskDelete(NULL)`) and bumped the NVS counter
    `diag/gprs_kill` whenever `esp_reset_reason()` was `ESP_RST_SW`,
    `ESP_RST_PANIC` or one of the three watchdogs. The intent was probably to
    stop a crash loop caused by the GPRS task itself. But `ESP_RST_SW` is not
    a crash: every deliberate `ESP.restart()`/`esp_restart()` produces it:
    *   the ThingsBoard `restart` RPC (`rpc_restart_cb`, `GPRS.cpp`), which is
        how a ThingsBoard OTA is applied, because the image only takes effect
        on the next boot (see #14);
    *   the restart after a local WiFi upload (`Wifi_OTA.cpp`);
    *   the low-heap restart in `DriveUpload.cpp`.
    So a `restart` sent over 2G cut the unit's only link. WiFi was not
    affected, which is why it went unnoticed on bench units.
*   **Side effect**: the same check ran again when `GPRSMonitorTask` recreated a
    hung GPRS task, because `esp_reset_reason()` still reports the boot's
    reason. After any deliberate restart, the `mon_kill` recovery therefore
    deleted the new task straight away instead of recovering 2G.
*   **Fix**: the decision moved to `modules/comm/gprs_boot_policy.*` (host
    tests in `test/test_gprs_boot_policy`). Only `PANIC`, `INT_WDT`,
    `TASK_WDT` and `WDT` disable 2G for the session (unchanged); `SW` no
    longer does. `GPRS.cpp` checks with `static_assert` that the module's copy
    of the reset-reason values still matches `esp_reset_reason_t`.
    `gprs_kill_count` now counts only crash boots.
*   **What the modem looks like after a soft reset** (code review, not
    benched):
    *   **V18**: `GPRS_PWRKEY` is `FAKE_PIN` and nothing switches the modem's
        supply, so the SIM800 stays powered, and possibly attached with an
        open MQTT socket, across `ESP.restart()`. The UART runs at a fixed
        115200, which the modem's autobaud has already latched. `GPRSPowerUp()`
        polls `AT+CPIN?` every second, so a modem that is still up answers
        `+CPIN: READY` at once. `modem.gprsConnect()` (TinyGSM SIM800) starts
        with `gprsDisconnect()` (`AT+CIPSHUT`, `AT+CGATT=0`) and re-attaches
        from a clean state, and ThingsBoard drops the stale session on its own.
        If the modem does not answer, `GPRSStatusHandler()` calls
        `GPRSForceReset()` after `GPRS_TIMEOUT` (30 s). That is `AT+CPOWD=1`,
        the same V18 path used today after a lost attach or a timeout; this
        change does not alter it.
    *   **V19**: `GSM_PWR_EN` (IO39) has a pull-down. While the ESP32 resets,
        the pin floats, the buck turns off and the modem loses VBAT until
        `setup()` calls `gsmPowerSet(true)`. A soft reset is therefore a short
        modem power cycle (like the 5 V rail, see `hw19.md`), and the SIM800C
        boots fresh. That off time is shorter than the ≥ 2 s
        `MODEM_PC_OFF_MIN_MS`. If the modem comes back confused, the normal
        path recovers it: timeout, `AT+CFUN=1,1`, and after 3 failed soft
        resets a real VBAT cut (`modem_power_cycle`).
*   **Benched on the 353 (V18), 2026-11-30, 18.70.0**:
    *   with the PC hotspot off (no WiFi), `restart` was sent over 2G at
        15:13:17 UTC. The reply arrived in 2.2 s and the board reported
        `boot_count` 274 and `RST_reason` 3 over 2G at 15:14:05, 48 s later.
        `gprs_kill_count` stayed at 53. That is the field case that used to
        leave the unit offline;
    *   the software restarts after the OTA (boot 272) and after a `restart`
        over WiFi (boot 273) did not raise `gprs_kill_count` either.
    *   **Not checked on a V19 yet.**
*   **Still open**: a single crash (for example a one-off `PANIC` in another
    task) still leaves the unit without 2G until a power cycle. Narrowing the
    kill to *repeated* crashes needs a persisted crash streak and a rule for
    when to clear it. That was left out of this fix.

## 33. The `restart` RPC never answered, existed only over 2G, rebooted only the motherBoard and ignored running treatment — FIXED (motherBoard 18.70.0, Display_HMI 4.15.0, benched on 353, V18)

*   **No reply, ever**: `rpc_restart_cb` wrote `{"status":"restarting"}` and
    called `ESP.restart()` inside the callback. The ThingsBoard SDK publishes
    the reply only after the callback returns (`ThingsBoard.h`, call at line
    1602, `Send_Json` at 1618), so the reply never left. The 200 ms
    `vTaskDelay` before the restart did not help, and the dashboard reported
    the RPC as timed out even when the unit did restart.
*   **2G only**: the WiFi ThingsBoard client never subscribed to it
    (`transport_matrix.md` §4).
*   **Motherboard only**: there was no command to reboot the display.
*   **No guard**: it restarted the board with heating, humidity or
    phototherapy running.
*   **Now** (requested 2026-11-30; design approved by the user):
    *   `restart` is subscribed on both transports.
    *   The decision is in `modules/control/remote_restart_policy.*` (host
        tests in `test/test_remote_restart_policy`). It refuses when
        temperature control, humidity control, phototherapy or a factory test
        is active, or a restart is already under way. The reply then names the
        reason, e.g. `{"status":"refused","reason":"temperature_control_active"}`.
        Otherwise the reply is `{"status":"restarting"}`.
    *   The callback returns at once and `system/remote_restart.cpp` runs the
        sequence in its own task:
        1.  waits 3 s for the reply to go out, then checks again;
        2.  sends `CTRL,RESTART` to the display and waits up to 3 s for
            `HMI,RESTART_ACK`;
        3.  on V19, if the display did not answer, cuts `PWR_5V_EN` for 2 s.
            The guard has already made sure the humidifier on that rail is
            off;
        4.  checks a last time, writes "nothing active" to NVS and runs
            `ESP.restart()`.
    *   The display is restarted first because once the board is gone nobody
        is left to tell it.
*   **What the next boot restores**: a remote restart is `ESP_RST_SW`, so both
    boards boot with `restoreState` = true.
    *   The motherBoard skips the actuator self-test and restores
        `KEY_ACTUATION` / `KEY_PHOTO_ACTIVE` from NVS. The guard checked that
        nothing was active, and the sequence writes 0 to both keys just
        before restarting, so nothing resumes.
    *   The display skips the splash and opens on the lock screen.
    *   A cold boot would run the actuator self-test (heater, fan, lamp)
        unattended. That is why a remote restart keeps the restore path.
*   **On V19**, the board's own restart also drops the 5 V rail briefly
    (`hw19.md`), so a display that has just rebooted may reboot a second time.
    That is harmless.
*   **Benched on the 353 (V18), 2026-11-30**:
    *   **over WiFi**, the reply `{"status":"restarting"}` arrived in 239 ms.
        Both boards rebooted together and came back with nothing active;
    *   **over 2G with no WiFi**, the reply arrived in 2.2 s. Both boards
        booted about 6 s after the RPC (the 3 s grace, then the display's
        ACK), and the board came back on ThingsBoard over 2G;
    *   **with temperature control on**, the reply was
        `{"status":"refused","reason":"temperature_control_active"}`, and with
        phototherapy on it was `phototherapy_active`. Neither board
        rebooted. Treatment was switched on with `/debug/inject`.
*   **Not verified on hardware**: on a V19 with an old display firmware (no
    ACK), the `PWR_5V_EN` rail-cut fallback.

## 34. The humidifier stays off after a WiFi update, a crash or a remote restart, until a power cycle — FIXED (motherBoard 18.72.1, benched on a V19)

*   **Symptom**: after updating the motherBoard over WiFi the humidifier did
    not turn on. Humidity control looked active and no alarm was raised.
    Switching the unit off and on brought it back.
*   **Cause**: `in3_hum.begin(HUMIDIFIER_BINARY, USB_EN)` was called only from
    `initActuators()`, and `initHardware()` skips `initActuators()` when
    `restoreState` is set. The driver then kept its zero-initialized
    `controlPin`, so `turn()` switched IO0 instead of `USB_EN` (IO5).
*   **Which boots**: every one with `restoreState` = true, i.e. any reset
    reason except POWERON and BROWNOUT. Since `02985c77` (2026-09-20) that
    includes every `ESP.restart()`; before it, only crashes and watchdogs
    (`f0c8fd9a`). Flashing over the serial port ends in an EN reset, which
    reads as POWERON, so it never showed the fault. The code is shared by V17,
    V18 and V19.
*   **Fix**: `begin()` is called in `initHardware()` on every boot, before the
    self-test decision.
*   **Benched on a V19.A, 2026-12-24**, with test 14 (`HUMID_USB`):

    | Boot | Firmware | IO5 while commanded on | Humidifier current |
    |---|---|---|---|
    | `ESP.restart()` | before the fix | 0 | not measured (none connected) |
    | EN reset | with the fix | 1 | 266 mA |
    | `ESP.restart()` | with the fix | 1 | 267 mA |

*   **Real WiFi update, same V19.A, 2026-12-25**: `POST /update` to the running
    board, with no power cycle between updates. The two images are the same
    bench build and differ only in this fix. Both booted with `reset=SW`,
    `restoreState=1`.

    | Image sent over WiFi | Test 14 (`HUMID_USB`) | Humidity control on (output 83-92 %) |
    |---|---|---|
    | without the fix | FAIL, 0 mA | 0 mA |
    | with the fix | PASS, 280 mA | 181-272 mA, off again on command |

*   **V17 and V18**: not tested, and not needed: no V17 or V18 unit carries a
    humidifier (confirmed by Pablo, 2026-12-25).

## 35. A unit registered over WiFi registers again as `IncuNest-<sn>_1` when it falls back to the SIM — FIXED (motherBoard 18.72.3, not yet benched)

*   **Symptom (field, 2026-12-31, IncuNest-392, V19, 18.72.1)**: the unit
    registered in ThingsBoard over WiFi at 11:08:48. It lost the WiFi for a
    moment while changing network and at 11:31:40 `IncuNest-392_1` appeared,
    created over GPRS. It had not restarted: `boot_count` was 13 in both
    devices.
*   **Cause**: `GPRS_TB_Init()` and `WIFI_TB_Init()` read `provisioned` and the
    token from the same NVS keys (`mb_gprs`) at boot, each into its own copy in
    RAM (`GPRS`, `Wifi_TB`). A token obtained later was written to NVS and to
    the copy of the link that asked for it, never to the other one. When the
    other link took over it asked again, the server refused the existing name
    and the retry registered `_1`. That second token then overwrote the good
    one in NVS, so after a restart everything went to `_1`.
*   **Both directions**: registering over GPRS and then getting WiFi had the
    same fault. A third path led to the same twin: with WiFi up,
    `GPRS_Handler()` did not run `tb.loop()`, so the answer to a request sent
    over GPRS just before the WiFi came back was never read.
*   **Fix**: the board has one identity, in `modules/comm/tb_identity.*` (pure
    logic, host tests in `test/test_tb_identity`) with the lock and the NVS in
    `modules/comm/tb_credentials.*`.
    *   Each link looks for an existing token before asking for one, on every
        pass, and uses it.
    *   Only one link can have a request in flight. The other waits up to 60 s
        (`TB_IDENTITY_CLAIM_TIMEOUT_MS`) in case the answer was lost.
    *   The first token wins and is never overwritten.
    *   With WiFi up, the GPRS task still reads the answer to its own pending
        request.
*   **What it does not cover**:
    *   if the server creates the device and the answer is lost with the link,
        the next request still ends in `_1`. The board never received the
        token; only the server can solve that (see #12,
        `CHECK_PRE_PROVISIONED_DEVICES`);
    *   units that already have the `_1` token in NVS keep using it.
*   **Not verified on hardware**: the cause comes from the field timestamps and
    from reading the code, and the fix is covered by host tests only. Bench
    check: with `mb_gprs` erased, let the unit register over WiFi, type
    `WIFI_EN,0` on the console without restarting, and confirm that data over
    GPRS reaches the same device and that no `_1` is created.

## 36. Display tearing and flicker on every screen change — FIXED (Display_HMI 4.16.1 and 4.16.2, benched); network bursts and flash writes still disturb the panel

Two different faults were reported as "tear / flicker". Both were measured on
the bench display (COM62, panel at 48.6 fps) on 2026-12-31 with
`env:lcd_probe`.

### Tearing — fixed

*   **Symptom**: opening or leaving Settings, the menu, the alarm centre or the
    lock screen shows the new picture wiping over the old one.
*   **Cause**: the panel had one framebuffer (`num_fbs = 1`) and LVGL copied
    each 30-line strip into it while the panel was reading it. A full repaint
    takes 200-700 ms, and up to 31 consecutive frames mixed old and new rows.
*   **`LCD_DIAG` cannot see it**: it counts frames and late refills, and those
    were normal. It logged `ok` throughout.
*   **Fix**: two framebuffers. LVGL paints the back one, the panel switches at
    the end of a frame, and `lcd_render_start()` waits for that switch and then
    copies over what the previous repaint changed (`drivers/lcd_fb_sync`).
*   **Cost**: 768 KB of PSRAM (6.5 MB stay free) and up to one frame (~21 ms)
    of waiting per repaint.
*   **Before and after**, same script. The pattern alternates a white and a
    black screen, and the interrupt reads what is actually sent to the panel:

    | | One framebuffer | Two |
    |---|---|---|
    | Pattern frames with both colours | 281 of 374 | 0 of 371 |
    | Writes into the framebuffer being read | 1039 | 0 |

*   **With treatment running** (heater and phototherapy on, lock screen with
    changing readings, 2027-01-02): no stale line in 4.5 minutes, apart from
    the script's own requests.
*   **With three alarms active** (simulated on the display, one per priority):
    no stale line in 3 tours of the screens (2027-01-02). To repeat it, send
    `POST /debug/ui?hold=1` before `/debug/inject`, or the board clears them
    within a second.
*   **Not verified**: with the PPG trace, and with `DISPLAY_ROTATE_180 = 1` (it only compiles).

### Slow response and flash of both screens — fixed in 4.16.2

*   **Symptom** (4.16.1, seen on the bench unit): the display felt slower than
    4.16.0, and a screen change still flickered once and recovered.
*   **Cause of the slowness**: with two framebuffers nothing is shown until the
    repaint is complete. The repaint takes the same time, but the first visible
    change went from 20-60 ms after the touch to 170-470 ms.
*   **Cause of the flicker**: screens changed with a 500 ms fade, and each step
    of the fade repaints both screens in 150-690 ms. Only three steps fitted:
    the old screen again, one mixture of the two, and the new one. It was the
    same in 4.16.0. The alarm centre also opened as an empty card for ~0.7 s,
    until the board sent the log.
*   **Fix**:
    *   screens change with no animation, in one repaint. Touches are ignored
        for 400 ms after a change, which LVGL did during the fade, so a double
        tap does not press the new screen;
    *   the alarm centre opens with the active alarms, and only the log section
        waits for the board;
    *   the menu background is opaque and its tiles have no shadow, so the main
        screen is not drawn underneath.
*   **Touch to first visible change / to finished screen**, in ms, same tour of
    the screens:

    | | 4.16.0 | 4.16.1 | 4.16.2 |
    |---|---|---|---|
    | Open menu | 45 / 465 | 470 / 470 | 230 / 230 |
    | Menu to Settings | 20 / 975 | 60 / 980 | 200 / 200 |
    | Settings to main | 40 / 840 | 245 / 860 | 195 / 195 |
    | Open alarms | 55 / 1000 | 335 / 1115 | 415 / 1195 |
    | Close alarms | 35 / 180 | 195 / 195 | 190 / 190 |
    | Lock | 55 / 800 | 250-410 / 840-1000 | 195 / 195 |

    For the alarm centre, 4.16.2 shows the active alarms at 415 ms; the two
    earlier versions showed them only at the end.
*   **Same with one or two framebuffers**: scrolling the alarm log (3.4 steps/s,
    slow in both) and the unlock ring (14-15 steps/s).
*   **Tried and dropped**: LVGL with `-O2` (the menu went from 460 to 590 ms)
    and LVGL's drawing code in internal RAM (free internal RAM fell to 9 KB).

### Network bursts — open

*   While the WiFi and TCP/IP tasks are busy, copying from PSRAM becomes about
    three times slower for 3-5 ms. Refilling a bounce buffer then takes 1.6 ms
    out of the 0.98 available, the driver loses one DMA interrupt and the rest
    of that frame is wrong. The next VSYNC repairs it.
*   It happened with one and with two framebuffers, and only when the bench
    script sent an HTTP request. There were none in 4 minutes at rest and none
    in 15 tours of the screens (over 5 minutes) without requests. Again none in
    4.5 minutes with treatment running (2027-01-02).
*   **When measuring**: drive the display with `POST /debug/ui?auto=<rounds>`.
    One HTTP request per touch produced 27-70 bad refills per run by itself.

### Flash writes — open

*   A flash operation suspends the PSRAM cache, the bounce buffers are not
    refilled and the DMA repeats old lines. `lcd_recover.h` puts the picture
    back in place afterwards but does not prevent the disturbed frame.
*   **Measured during a WiFi update**: 9.4 ms without data for each 4 KB write
    (almost half a frame) and ~150 ms for each 64 KB erase.
*   **Small writes caused no gap**: NVS values and appends to the trend
    journal.
*   **The full trend snapshot does**: 26 erases of 34-48 ms in ~3 s. It can
    also lose a line of the link; see #37.
*   **Since 4.16.5 it is no longer part of normal use** (`hmi.md`, trend
    storage). Before, it came back 20-30 min after switching on a unit that had
    been off for about an hour, after about an hour in alarm, and every 24 h.
    Measured on the bench (COM62, 2027-01-02) with `env:lcd_probe` and
    `POST /debug/ui?save=<n>`:

    | Save | Erases | DMA gaps of 30 ms or more |
    |---|---|---|
    | Full snapshot (before; now only on a time correction or a fault) | 26 | 20 or more |
    | Journal rotation (every 24 h) | 2 | 2 |
    | One chunk of 340 records (backlog, one per minute) | 2-3 | 2-3 |
    | A few records | 0-1 | 0-1 |
    | Nothing (control) | 0 | 0 |

    The usual 30 min save (180 records) should cost about two (not measured): an
    isolated jump.
*   **What would remove it**: running the code from PSRAM
    (`CONFIG_SPIRAM_FETCH_INSTRUCTIONS` and `CONFIG_SPIRAM_RODATA`), so the
    cache stays on. It needs the ESP-IDF libraries rebuilt; see the note in
    `Display_HMI/platformio.ini`.

## 37. The display loses whole lines from the motherBoard; the alarm log sometimes stays "not read" — FIXED (Display_HMI 4.16.4, benched); flash erases can still lose one

*   **Symptom**: opening the alarm centre, the log sometimes needs the second
    request (2 s later) or ends in "not read". Any other line of the link can be
    lost the same way, silently.
*   **Cause**: the UART has a 128-byte hardware FIFO and Arduino asks the CPU to
    empty it at 120 bytes, which leaves 8 bytes: 0.7 ms at 115200 baud.
    Refilling the panel's bounce buffer takes 0.7 ms on average and up to
    1.7 ms. When both meet, the FIFO overflows, the driver clears it and the
    line is gone.
*   **It was not the 1024-byte receive ring**, the first suspect: it never held
    more than 741 bytes and never overflowed.
*   **Fix**: the CPU is called at 32 bytes (`COMM_RX_FIFO_FULL_BYTES`), which
    leaves 8 ms. No extra RAM.
*   **Measured** on the bench (COM62, 2027-01-02) with `env:lcd_probe`, opening
    the alarm centre 8 to 10 times per run while the PC downloads screenshots:

    | Threshold (bytes) | Margin | FIFO overflows per run | Log read at the first try |
    |---|---|---|---|
    | 127 | 0.1 ms | 21 | 3 of 9 |
    | 124 | 0.35 ms | 3 | 7 of 9 |
    | 120 (Arduino) | 0.7 ms | 0, 0 and 4 | 22 of 25 |
    | 32 | 8 ms | 0, 0 and 0 | 28 of 28 |

    In the run with 4 overflows the probe did not yet tell the FIFO from the
    ring; the ring peaked at 592 bytes.
*   **What is left**: a flash erase stops the CPU for ~35 ms, more than any
    threshold can cover. There was 1 FIFO overflow in 20 minutes at 32 bytes,
    and that run included a trend snapshot (#36), the likely cause. The link
    repeats its state and the alarm log is requested twice.
*   **Not explained**: one "LINK LOST" on the bench at 00:57 (2027-01-02), at the
    old threshold, while screenshots were being downloaded. It cleared by
    itself and did not come back.
*   **To repeat it**: `POST /debug/ui?alarms=<n>` opens the alarm centre n
    times and `?fifo=<bytes>` changes the threshold. The last `U` line of
    `GET /debug/lcd` has the overflows and the `C` line the log reads.

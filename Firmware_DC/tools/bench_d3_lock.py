#!/usr/bin/env python3
"""Bench run of stage D3 of the DC display: the lock screen and the pulse
oximeter, with simulated touches and the made-up pulse oximeter of the
display (POST /debug/act "vitsim"). Nothing is switched on and no alarm is
forced (the buzzer stays quiet).

Checks, on the bench board and display (tools/bench.py finds them):
  1. 20 s without a touch: the screen locks (not before 19 s);
  2. a touch opens the prompt; it closes by itself after 5 s;
  3. a hold of 1.5 s does not unlock; a hold of 2.3 s does;
  4. the padlock of the main screen locks at once;
  5. the alarm list open keeps the lock away; closed, 20 s more lock;
  6. with the probe on the baby the chart and the readings show, no sample
     is lost and about 50 samples a second arrive;
  7. the probe removed: chart and readings go.
Screenshots go to the folder given (default: the current one).

    python bench_d3_lock.py [out_dir]
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench  # noqa: E402

PADLOCK = (400, 28)
BELL = (680, 27)
CLOSE = (716, 34)   # CLOSE of the alarm centre, no band
CHART = (12, 370, 655, 470)   # inside the frame of the waveform
CYAN = (0x3C, 0xC8, 0xE0)
UNLOCKED, LOCKED, PROMPT = 0, 1, 2


def cyan_pixels(img):
    x0, y0, x1, y1 = CHART
    n = 0
    for y in range(y0, y1, 2):
        for x in range(x0, x1, 2):
            r, g, b = img.getpixel((x, y))
            if abs(r - CYAN[0]) < 40 and abs(g - CYAN[1]) < 40 and abs(b - CYAN[2]) < 40:
                n += 1
    return n


def lock_screen_shown(img):
    """The dark background of the lock screen, not the light one of main."""
    r, g, bb = img.getpixel((790, 250))
    return r < 80 and g < 80 and bb < 80


def main(out):
    b = bench.Bench()
    if not (b.board and b.display):
        print(f"devices not found: board {b.board} display {b.display}")
        return 2
    failures = []

    def check(ok, what):
        print(("PASS " if ok else "FAIL ") + what)
        if not ok:
            failures.append(what)

    def mode():
        return b.hmi()["ui"]["lock"]

    def shot(name):
        b.shot(os.path.join(out, name))

    def unlock():
        if mode() == UNLOCKED:
            return
        if mode() == LOCKED:
            b.touch(400, 440, 100)
        b.touch(400, 240, 2300)
        b.wait(lambda: mode() == UNLOCKED, timeout=3)

    # 1. Auto-lock after 20 s.
    unlock()
    b.touch(560, 400, 100)  # a touch on an empty part of the main screen
    t0 = time.time()
    b.wait(lambda: mode() != UNLOCKED, timeout=30, every=0.2)
    dt = time.time() - t0
    check(mode() == LOCKED and 19.0 <= dt <= 22.0, f"auto-lock after {dt:.1f} s (20 s)")
    check(lock_screen_shown(b.image()), "the lock screen is shown")
    shot("d3_1_locked.png")

    # 2. The prompt and its 5 s.
    b.touch(400, 440, 100)
    check(mode() == PROMPT, "a touch opens the prompt")
    t0 = time.time()
    b.wait(lambda: mode() == LOCKED, timeout=10, every=0.2)
    dt = time.time() - t0
    check(mode() == LOCKED and 4.0 <= dt <= 6.5, f"the prompt closes by itself after {dt:.1f} s (5 s)")

    # 3. Holds.
    b.touch(400, 440, 100)
    b.touch(400, 240, 1500)
    check(mode() == PROMPT, "a hold of 1.5 s does not unlock")
    b.press(400, 240, 2300)
    time.sleep(1.0)
    shot("d3_3_holding.png")
    time.sleep(1.8)
    check(mode() == UNLOCKED, "a hold of 2.3 s unlocks")

    # 4. Padlock.
    b.touch(*PADLOCK)
    check(mode() == LOCKED, "the padlock locks at once")
    check(lock_screen_shown(b.image()), "the padlock shows the lock screen")
    unlock()
    check(mode() == UNLOCKED and not lock_screen_shown(b.image()), "unlocked again, main screen")

    # 5. The alarm list keeps the lock away.
    b.touch(*BELL)
    time.sleep(25)
    check(mode() == UNLOCKED, "no lock while the alarm list is open (25 s)")
    shot("d3_5_list_open.png")
    b.touch(*CLOSE)
    t0 = time.time()
    b.wait(lambda: mode() != UNLOCKED, timeout=30, every=0.2)
    dt = time.time() - t0
    check(mode() == LOCKED and 19.0 <= dt <= 22.0, f"list closed: locks after {dt:.1f} s")

    # 6. Pulse oximeter, on the lock screen.
    b.touch(*PADLOCK)
    b.vitsim(25)
    time.sleep(3)
    s0 = b.hmi()["spo2"]
    time.sleep(10)
    h = b.hmi()
    s1 = h["spo2"]
    rate = (s1["rx_ppg"] - s0["rx_ppg"]) / 10.0
    check(s1["probe"] == 2 and s1["vit_known"], "probe on the baby, vitals arriving")
    check(45 <= rate <= 55, f"{rate:.1f} samples a second (50)")
    check(s1["ppg_dropped"] == 0, f"no sample lost ({s1['ppg_dropped']})")
    refr = h["ui"]["refr"]
    print(f"     repaints: last {refr['last_ms']} ms, max {refr['max_ms']} ms")
    img = b.image()
    img.save(os.path.join(out, "d3_6_vitals.png"))
    check(cyan_pixels(img) > 200, f"the waveform is drawn ({cyan_pixels(img)} px)")

    # 7. The probe removed (end of the simulation).
    b.wait(lambda: b.hmi()["spo2"]["probe"] != 2, timeout=20)
    time.sleep(1)
    img = b.image()
    img.save(os.path.join(out, "d3_7_no_probe.png"))
    check(cyan_pixels(img) == 0, "probe removed: no waveform")

    print(f"{'ALL PASS' if not failures else str(len(failures)) + ' FAIL'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))

#!/usr/bin/env python3
"""Bench run of the net that keeps the picture of the DC display in its place
(drivers/lcd_panel.cpp, disp_lcd_sync.h). NOTHING IS SWITCHED ON and nothing
is touched, but THE PICTURE OF THE PANEL IS SHIFTED ON PURPOSE several times,
for a second or two each: do not run it on a device in use. It reads the
counters of the net (GET /debug/state, section "lcd") idle, around
screenshots (750 kB of PSRAM copied and sent over WiFi), after the picture
has been shifted behind the back of the net (order "lcdshift") and after
whole copies of the frame buffer in a row (order "lcdhog", what left the
picture shifted for good before the net).

Checks:
  1. idle, the frames are sent whole, the reference of the net is kept and
     the picture is measured in its place (the gap between the end of a
     frame and its VSYNC is the one found after a restart);
  2. every screenshot asks for a restart of the transfer, and within 3 s
     after it no restart is left to be done; the transfer is never started
     from scratch for a screenshot;
  3. VSYNC interrupts did come late during the screenshots (else the run
     proves nothing) and the net restarted the transfer after them;
  4. every picture shifted on purpose is back in its place within 12 s, by a
     restart in time or, when no VSYNC interrupt comes in time any more, by
     starting the transfer from scratch. At least one of them was measured
     shifted (else the run proves nothing). With cache lines of 32 bytes
     most needed the start from scratch; with 64, none did on the bench;
  5. the same after the whole copies in a row.
Not covered: what the panel shows. The measure says whether the picture is in
its place; whether a restart or a start from scratch is seen is for somebody
at the bench to say.

    python bench_lcd_sync.py [shots]
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench  # noqa: E402

KEYS = ("frames", "done", "late", "restarts", "requests", "mismatches", "skipped", "ref_resets",
        "shifted", "hards")
SHIFTS_US = (300, 400, 600, 1000, 2000, 5000)  # how late the restart, 30 frames in a row


def main(shots):
    b = bench.Bench()
    if not b.display:
        print("display not found")
        return 2
    failures = []

    def check(ok, what):
        print(("PASS " if ok else "FAIL ") + what)
        if not ok:
            failures.append(what)

    def lcd():
        return b.hmi()["lcd"]

    def diff(a, c):
        return {k: c[k] - a[k] for k in KEYS}

    def settled(timeout=3.0):
        end = time.time() + timeout
        while time.time() < end:
            if not lcd()["pending"]:
                return True
            time.sleep(0.2)
        return False

    def in_place(j=None):
        j = j or lcd()
        return j["gap_ref_us"] != 0 and abs(j["gap_us"] - j["gap_ref_us"]) <= 4

    def back_in_place(timeout=12.0):
        """Seconds until the picture is measured in its place, and stays so."""
        t0 = time.time()
        while time.time() - t0 < timeout:
            if in_place():
                took = time.time() - t0
                time.sleep(1.5)
                if in_place():
                    return took
            time.sleep(0.4)
        return None

    def act(order):
        b._req(b.display, "/debug/act", order.encode())

    # The reference of the net is found in the first 4 s after a start, and
    # the gap right after it.
    end = time.time() + 20
    while time.time() < end and lcd()["gap_ref_us"] == 0:
        time.sleep(0.5)
    check(lcd()["gap_ref_us"] != 0, "the gap with the picture in its place is known")

    start = lcd()
    time.sleep(20)
    idle = diff(start, lcd())
    print("idle 20 s:", idle)
    check(abs(idle["frames"] - idle["done"]) <= 2, "idle: the frames are sent whole")
    check(idle["mismatches"] == 0 and idle["skipped"] == 0, "idle: no VSYNC without its interrupt")
    check(idle["ref_resets"] == 0, "idle: the reference of the net is kept")
    check(settled(), "idle: no restart left to be done")
    check(idle["shifted"] == 0 and idle["hards"] == 0 and in_place(),
          "idle: the picture is measured in its place")

    before = lcd()
    left = 0
    for i in range(shots):
        a = lcd()
        b.image()
        ok = settled()
        d = diff(a, lcd())
        print(f"shot {i}: late {d['late']} restarts {d['restarts']} "
              f"cut short {d['frames'] - d['done']} settled {ok}")
        left += 0 if ok else 1
        check(d["requests"] == 1, f"shot {i}: the screenshot asked for a restart")
        check(d["restarts"] >= 1, f"shot {i}: the transfer was restarted in a VSYNC in time")
        time.sleep(1.0)
    total = diff(before, lcd())
    print("all shots:", total, "worst", lcd()["worst_late_us"], "us")
    check(left == 0, "after every screenshot, no restart was left to be done within 3 s")
    check(total["late"] > 0, "VSYNC interrupts came late during the screenshots")
    check(total["ref_resets"] == 0, "the reference of the net was kept through the screenshots")
    check(total["hards"] == 0, "no start from scratch for a screenshot")
    check(back_in_place() is not None, "after the screenshots the picture is in its place")

    before = lcd()
    for us in SHIFTS_US:
        a = lcd()
        act(f"lcdshift {us} 30")
        time.sleep(0.7)  # the 30 frames
        took = back_in_place()
        d = diff(a, lcd())
        print(f"restart {us} us late for 30 frames: shifted {d['shifted']} restarts {d['restarts']} "
              f"from scratch {d['hards']}, back in place in "
              + ("%.1f s" % took if took is not None else "-"))
        check(took is not None, f"shifted on purpose ({us} us): the picture came back to its place")
    total = diff(before, lcd())
    check(total["shifted"] > 0, "the pictures shifted on purpose were measured shifted")
    print("starts from scratch for them:", total["hards"])

    a = lcd()
    for _ in range(5):
        act("lcdhog 1")
        time.sleep(2.5)
    took = back_in_place()
    d = diff(a, lcd())
    print(f"5 whole copies in a row: late {d['late']} shifted {d['shifted']} restarts {d['restarts']} "
          f"from scratch {d['hards']}")
    check(took is not None, "after whole copies in a row the picture is in its place")

    print(f"\n{len(failures)} failure(s)")
    for f in failures:
        print("  -", f)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(int(sys.argv[1]) if len(sys.argv) > 1 else 10))

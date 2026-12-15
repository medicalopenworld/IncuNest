#!/usr/bin/env python3
"""Bench run of the service reminder of the DC display (stage D6): SETTINGS >
MAINTENANCE, the ACTUATOR SERVICE view and the reminder that opens by itself
after an unlock, with simulated touches. NOTHING IS SWITCHED ON, and CONFIRM
is NEVER touched: no service is recorded on the board (DONE is only armed
and cancelled). The script refuses to run with a therapy on or an alarm
present, and leaves SERVICE REMINDER as it found it.

The hours of the bench board are far from any threshold, so an actuator due
is made up on the display only (POST /debug/act "svcsim <id> <hours> <thr>");
the view asks the board for a fresh report when it opens, which puts the
real hours back.

Checks:
  1. the display knows the hours and thresholds of the four actuators;
  2. SETTINGS > MAINTENANCE > SERVICE opens the view; DONE arms, CANCEL
     disarms, nothing is sent; CLOSE closes;
  3. with an actuator due, the reminder opens by itself after an unlock, and
     its opening brings the real hours back;
  4. LATER: the next unlock does not open it; another actuator due does;
  5. SERVICE REMINDER off: no reminder; on again: it comes back (an old LATER
     is not carried over);
  6. nothing recorded on the board, nothing switched on.
Screenshots go to the folder given (default: the current one).

    python bench_d6_service.py [out_dir]
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench  # noqa: E402

MENU = (756, 27)
MENU_SETTINGS = (497, 235)
CARD_CLOSE = (758, 42)
ROW_MAINTENANCE = (140, 309)
SVC_SWITCH = (727, 125)
SVC_OPEN = (528, 213)
PADLOCK = (400, 27)
VIEW_BOTTOM = (695, 437)       # LATER or CLOSE
FAN_DONE = (713, 168)          # DONE of the fan; CONFIRM takes its place: NEVER touched twice
FAN_CANCEL = (556, 168)
SVC_FAN, SVC_PHOTO = 1, 3


class Stop(Exception):
    pass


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

    def shot(name):
        b.shot(os.path.join(out, name))

    def svc():
        return b.hmi()["service"]

    def locked():
        return b.hmi()["ui"]["lock"] != 0

    def unlock():
        if locked():
            b.touch(400, 440, 100)
            b.touch(400, 240, 2300)
            time.sleep(1.0)

    def lock():
        if svc()["open"] or locked():
            raise Stop("lock() with the view open or already locked")
        b.touch(*PADLOCK, settle=0.8)
        if not locked():  # the padlock did not take it: the automatic lock will
            b.wait(locked, timeout=30, every=1.0)
        if not locked():
            raise Stop("the screen did not lock")

    def tap(xy, settle=0.6):
        if locked():
            raise Stop("the screen locked in the middle of a step")
        b.touch(*xy, settle=settle)

    def sim(actuator, hours, threshold):
        b._req(b.display, "/debug/act", f"svcsim {actuator} {hours} {threshold}".encode())
        time.sleep(0.5)

    def open_maintenance():
        unlock()
        tap(MENU, 0.8)
        tap(MENU_SETTINGS, 1.0)
        tap(ROW_MAINTENANCE, 0.6)

    def nothing_on():
        st = b.hmi()["state"]
        return st["actuation"] == 0 and st["photo"] == 0

    h = b.hmi()
    link, st = h["link"], h["state"]
    if not (link["alive"] and link["state_known"]):
        print("no current state of the board: not run")
        return 2
    if st["alarm_mask"] != 0 or st["latched_mask"] != 0:
        print("alarms present: the view gives way to them. Not run")
        return 2
    if not nothing_on():
        print("a therapy is on: not run")
        return 2
    if h["store"]["svc_en"] != 1:
        print("SERVICE REMINDER is off on this display: switch it on first")
        return 2
    saves0 = b.board_state()["usage_h"]["saves"]

    try:
        # A known start: everything closed, the real hours.
        b._req(b.display, "/restart", b"1")
        time.sleep(6)
        b.wait_link(60)
        check(b.wait(lambda: -1 not in svc()["hours"], timeout=15),
              "the display knows the hours of the four actuators")
        s = svc()
        print(f"     hours {s['hours']} thresholds {s['thr']}")
        if s["due"] != 0:
            print("an actuator is really due on this board: the script assumes none. Stopped")
            return 2
        real = list(s["hours"])

        # 2. The view from the settings.
        unlock()
        check(svc()["open"] == 0, "nothing due: no reminder after the unlock")
        tap(MENU, 0.8)
        tap(MENU_SETTINGS, 1.0)
        tap(ROW_MAINTENANCE, 0.6)
        shot("d6s_1_maintenance.png")
        tap(SVC_OPEN, 0.8)
        check(svc()["open"] == 1, "SETTINGS > MAINTENANCE > SERVICE opens the view")
        tap(FAN_DONE, 0.6)
        shot("d6s_2_armed.png")
        tap(FAN_CANCEL, 0.6)
        s = svc()
        check(s["done"] == 0 and s["hours"] == real, "DONE armed and cancelled: nothing sent")
        tap(VIEW_BOTTOM, 0.8)
        check(svc()["open"] == 0, "CLOSE closes the view")

        # 3. The reminder, with the fan made up as due.
        lock()
        sim(SVC_FAN, 10001, 10000)
        check(svc()["due"] == 1 << SVC_FAN, "the fan is due (made up on the display)")
        unlock()
        check(svc()["open"] == 1, "the reminder opens by itself after the unlock")
        check(b.wait(lambda: svc()["hours"] == real, timeout=4),
              "its opening brought the real hours back")

        # 4. LATER.
        sim(SVC_FAN, 10001, 10000)
        shot("d6s_3_due.png")
        tap(VIEW_BOTTOM, 0.8)  # LATER
        check(svc()["open"] == 0 and svc()["due"] != 0, "LATER closes the view")
        lock()
        unlock()
        check(svc()["open"] == 0, "after LATER the next unlock does not open it")
        lock()
        sim(SVC_PHOTO, 10000, 10000)
        unlock()
        check(svc()["open"] == 1, "another actuator due opens it again")
        sim(SVC_FAN, 10001, 10000)   # the opening put the real hours back
        tap(VIEW_BOTTOM, 0.8)        # LATER again, about the fan

        # 5. The switch.
        tap(MENU, 0.8)
        tap(MENU_SETTINGS, 1.0)
        tap(ROW_MAINTENANCE, 0.6)
        tap(SVC_SWITCH, 0.8)
        s = b.hmi()["store"]
        check(s["svc_en"] == 0 and s["nvs"]["svc_en"] == ["u8", 0], "SERVICE REMINDER off, kept in NVS")
        tap(CARD_CLOSE, 0.6)
        lock()
        sim(SVC_FAN, 10001, 10000)
        unlock()
        check(svc()["open"] == 0 and svc()["due"] != 0, "reminder off: due but not opened")
        tap(MENU, 0.8)
        tap(MENU_SETTINGS, 1.0)
        tap(ROW_MAINTENANCE, 0.6)
        shot("d6s_4_due_in_settings.png")
        tap(SVC_SWITCH, 0.8)
        s = b.hmi()["store"]
        check(s["svc_en"] == 1 and s["nvs"]["svc_en"] == ["u8", 1], "SERVICE REMINDER on again")
        tap(CARD_CLOSE, 0.6)
        lock()
        unlock()
        check(svc()["open"] == 1, "on again: the reminder comes back, the old LATER is gone")
        check(b.wait(lambda: svc()["hours"] == real and svc()["due"] == 0, timeout=4),
              "the real hours are back")
        tap(VIEW_BOTTOM, 0.8)  # CLOSE
        check(svc()["open"] == 0, "closed")
    except Stop as e:
        check(False, str(e))

    # 6. Nothing recorded, nothing on.
    s = b.hmi()
    check(s["service"]["done"] == 0 and s["store"]["failures"] == 0, "no DONE sent, no write failed")
    check(s["store"]["svc_en"] == 1, "SERVICE REMINDER as found")
    # A DONE makes the board save its hours counted before the service record.
    check(b.board_state()["usage_h"]["saves"] == saves0, "the board saved nothing: no DONE reached it")
    check(nothing_on(), "nothing was switched on")
    print(f"{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))

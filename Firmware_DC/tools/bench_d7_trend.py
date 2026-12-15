#!/usr/bin/env python3
"""Bench run of the 24 h trend of the DC display (stage D7), with simulated
touches. NOTHING IS SWITCHED ON and no alarm is forced (the buzzer stays
quiet). The script refuses to run with a therapy on or an alarm present. It
restarts the board once and the display twice: the trend lives in RAM, so
the made-up curves it draws are gone when it ends.

A day of curves is made up on the display only (POST /debug/act "trendsim
<hours>"): real samples go on after it.

Checks:
  1. after a restart of the display the trend is empty and takes one sample
     every 10 s, the one the telemetry shows;
  2. ALARMS > TREND opens the view; open, it holds the automatic lock; the X
     closes it and the screen locks by itself again;
  3. with a made-up day: 8640 slots and its alarm marks; the 12 h and 24 h
     windows are chosen in the list;
  4. the board restarts with the view open: the day recorded is kept (same
     baby in charge) and the samples go on. The board is back before the
     link is given up for lost, so the view usually stays open; whether it
     did is printed, not checked;
  5. nothing switched on, no line of the link refused, memory as it was.
Not covered here (they need somebody at the bench): the mark of a real alarm
and the view closing for it or for a lost link (the buzzer sounds), the set
point lines with a therapy on, and the trend emptied when another baby
takes charge and kept when the same one comes back (a baby takes charge
only when a therapy is started).
Screenshots go to the folder given (default: the current one).

    python bench_d7_trend.py [out_dir]
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench  # noqa: E402

ALARMS = (680, 27)
LIST_TREND = (467, 32)
VIEW_CLOSE = (748, 47)
WINDOW_LIST = (661, 46)
WINDOW_ROW = [(640, 98), (640, 130), (640, 162)]  # 4 h, 12 h, 24 h
NO_DATA = -32768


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

    def trend():
        return b.hmi()["trend"]

    def locked():
        return b.hmi()["ui"]["lock"] != 0

    def unlock():
        if locked():
            b.touch(400, 440, 100)
            b.touch(400, 240, 2300)
            time.sleep(1.0)

    def tap(xy, settle=0.6):
        if locked():
            raise Stop("the screen locked in the middle of a step")
        b.touch(*xy, settle=settle)

    def quiet():
        """The view redraws its three charts when the slot of 10 s changes,
        and a touch during that redraw is not read: wait for the change, so
        that the touches that follow have some seconds to themselves."""
        s0 = trend()["newest_slot"]
        b.wait(lambda: trend()["newest_slot"] != s0, timeout=15, every=0.3)
        time.sleep(1.2)

    def open_view():
        for _ in range(3):
            unlock()
            quiet()
            tap(ALARMS, 0.8)
            tap(LIST_TREND, 1.0)
            if trend()["open"]:
                return True
        return False

    def choose(window):
        for _ in range(4):
            quiet()
            tap(WINDOW_LIST, 0.8)
            tap(WINDOW_ROW[window], 1.0)
            if trend()["window"] == window:
                return True
        return False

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

    try:
        # 1. A known start: empty, then one sample every 10 s.
        b._req(b.display, "/restart", b"1")
        time.sleep(6)
        b.wait_link(60)
        t = trend()
        check(t["model"], "the model has its memory")
        check(t["count"] <= 3 and t["events"] == 0 and t["clears"] == 0,
              f"after a restart of the display the trend starts empty ({t['count']} slots)")
        h0 = b.hmi()
        malformed0, free0 = h0["link"]["rx_malformed"], h0["sys"]["internal_free"]
        time.sleep(31)
        h1 = b.hmi()
        t1, tel = h1["trend"], h1["tel"]
        grown = t1["count"] - t["count"]
        check(t1["synced"], "the clock of the trend follows the one of the board")
        check(2 <= grown <= 4, f"one sample every 10 s ({grown} more in 31 s)")
        want = [round(tel["air"] * 10), round(tel["skin"] * 10), tel["hum"] * 10]
        check(all(abs(a - w) <= 2 for a, w in zip(t1["last"][:3], want)),
              f"the newest sample is the telemetry: {t1['last'][:3]} against {want}")
        check(t1["last"][3:] == [NO_DATA] * 3, "no set point recorded with everything off")

        # 2. The view, and the lock.
        check(open_view(), "ALARMS > TREND opens the view")
        shot("d7_1_real.png")
        time.sleep(26)
        h2 = b.hmi()
        check(h2["ui"]["lock"] == 0 and h2["trend"]["open"],
              "open for 26 s without a touch: still open, the screen not locked")
        quiet()
        tap(VIEW_CLOSE, 0.8)
        check(not trend()["open"], "the X closes it")
        check(b.wait(locked, timeout=30, every=1.0), "closed, the screen locks by itself again")

        # 3. A made-up day and the three windows.
        check(open_view(), "it opens again after an unlock")
        b._req(b.display, "/debug/act", b"trendsim 24")
        time.sleep(1.5)
        t = trend()
        check(t["count"] == 8640 and t["events"] == 4,
              f"a made-up day: {t['count']} slots, {t['events']} alarm marks")
        shot("d7_2_4h.png")
        check(choose(1), "12 h chosen in the list")
        shot("d7_3_12h.png")
        check(choose(2), "24 h chosen in the list")
        shot("d7_4_24h.png")
        t = trend()
        print(f"     preparing a redraw: last {t['redraw_us']} us, longest {t['redraw_max_us']} us")
        check(t["redraw_max_us"] < 100000, "preparing a redraw takes less than 100 ms")

        # 4. The board restarts: the day is kept.
        b._req(b.board, "/restart", b"1")
        gone = b.wait(lambda: not trend()["open"], timeout=12, every=0.3)
        print("     the view " + ("gave way to the lost link" if gone else
                                  "stayed open: the board was back before the link timeout"))
        b.wait_link(60)
        b.wait(lambda: b.hmi()["link"]["state_known"] and b.hmi()["link"]["tel_known"], timeout=30, every=1.0)
        s0 = trend()["newest_slot"]
        time.sleep(21)
        t = trend()
        check(t["count"] == 8640 and t["events"] == 4 and t["clears"] == 0,
              f"the day is kept through the restart of the board ({t['count']} slots, {t['clears']} clears)")
        check(t["newest_slot"] - s0 >= 1 and t["last"][0] != NO_DATA,
              "the samples go on after it")
        check(trend()["open"] or open_view(), "the view is open with the board back")
        shot("d7_5_after_board_restart.png")
        quiet()
        tap(VIEW_CLOSE, 0.8)
        check(not trend()["open"], "closed")
    except Stop as e:
        check(False, str(e))

    # 5. As found.
    h = b.hmi()
    check(nothing_on(), "nothing was switched on")
    check(h["state"]["alarm_mask"] == 0 and h["state"]["latched_mask"] == 0, "no alarm")
    check(h["link"]["rx_malformed"] == malformed0, "no line of the link refused")
    print(f"     internal RAM free: {free0} before, {h['sys']['internal_free']} now")
    check(h["sys"]["internal_free"] > free0 - 4096, "internal RAM as it was")
    # The made-up day must not stay in a trend somebody may look at.
    b._req(b.display, "/restart", b"1")
    time.sleep(6)
    b.wait_link(60)
    check(trend()["count"] <= 3, "the made-up day is gone with a restart of the display")
    print(f"{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))

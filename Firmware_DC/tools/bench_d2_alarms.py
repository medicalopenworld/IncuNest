#!/usr/bin/env python3
"""Bench run of stage D2 of the DC display: the alarm centre, with forced
alarms only (nothing is switched on: no heater, lamp or humidifier).

Checks, on the bench board and display (tools/bench.py finds them):
  1. two forced alarms: the band shows the head one, the centre lists both;
  2. TEST is refused while an alarm is present (the board starts no test);
  3. SILENCE on the band: the pause countdown of the display follows the
     board's (within 2 s);
  4. the alarms released: the log shows them resolved;
  5. TEST with no alarm: the board runs it;
  6. a frozen display interface: the board raises link lost (id 14) within
     8 s and clears it when the interface runs again.
Screenshots of each step go to the folder given (default: the current one).
The buzzer of the board sounds during the run.

    python bench_d2_alarms.py [out_dir]
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench  # noqa: E402

# Places on the screen (800 x 480), as drawn by Display_HMI/main/ui.
BELL = (680, 27)          # alarm button of the main screen, no band shown
BAND_BUTTON = (690, 26)   # button of the head alarm on the band
CENTRE_TOP_BANDED = 56    # the centre starts under the band
TEST_X, CLOSE_X = 564, 716
LINK_LOST = 14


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

    def alarms():
        return b.board_state()["alarms"]

    b.sim("release=all")
    time.sleep(3)

    # 1. Two forced alarms.
    b.sim("force=16")
    b.sim("force=8")
    time.sleep(3)
    b.touch(300, 26)  # the band opens the centre
    time.sleep(1.5)
    shot("d2_1_centre_two.png")
    check(int(alarms()["mask"], 16) == (1 << 16) | (1 << 8), "two alarms present on the board")

    # 2. TEST refused while they are present.
    b.touch(TEST_X, CENTRE_TOP_BANDED + 30)
    time.sleep(4.5)
    shot("d2_2_test_refused.png")
    check(alarms()["test"] == 255, "TEST refused with alarms present")

    # 3. Pause: close the centre, silence the head alarm from the band.
    b.touch(CLOSE_X, CENTRE_TOP_BANDED + 30)
    b.touch(*BAND_BUTTON)
    time.sleep(2.5)
    board_left = alarms()["silence_left_s"]
    disp_left = b.hmi()["state"].get("silence_left_s", b.hmi()["state"].get("silenceLeftS"))
    shot("d2_3_paused.png")
    check(board_left > 0, f"pause running on the board ({board_left} s)")
    if disp_left is not None:
        check(abs(board_left - disp_left) <= 2, f"display pause {disp_left} s vs board {board_left} s")

    # 4. Released: the log shows them resolved.
    b.sim("release=all")
    time.sleep(3)
    b.touch(*BELL)
    time.sleep(2)
    shot("d2_4_log_resolved.png")
    hist = alarms()["history"][:2]
    check(all(h["resolved"] for h in hist) and {h["id"] for h in hist} == {8, 16},
          "the two newest log entries are the released alarms, resolved")

    # 5. TEST with no alarm.
    b.touch(TEST_X, 34, 100, 0)
    ran = b.wait(lambda: alarms()["test"] != 255, timeout=4, every=0.2)
    time.sleep(1.5)
    shot("d2_5_test_running.png")
    check(ran, "TEST runs with no alarm present")
    time.sleep(6)
    b.touch(CLOSE_X, 34)

    # 6. Frozen interface.
    b.freeze(10000)
    raised = b.wait(lambda: int(alarms()["mask"], 16) & (1 << LINK_LOST), timeout=8, every=0.5)
    check(bool(raised), "frozen display: link lost raised by the board")
    cleared = b.wait(lambda: not int(alarms()["mask"], 16) & (1 << LINK_LOST), timeout=12, every=0.5)
    check(bool(cleared), "interface back: link lost cleared")

    print(f"\n{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out_dir, exist_ok=True)
    sys.exit(main(out_dir))

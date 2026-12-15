#!/usr/bin/env python3
"""Bench run of stage D4 of the DC display: the Babies screen, with simulated
touches (POST /debug/act "touch" and "drag"). Nothing is switched on and no
alarm is forced. It registers a test baby PRUEBA and discharges it again, so
the board ends with the active babies it had (one more in the history).

Checks, on the bench board and display (tools/bench.py finds them):
  1. MENU -> REGISTERED BABIES opens the list (the board answers it);
  2. a new baby in four steps: a name, GIRL, 45 weeks refused, 34 weeks,
     1850 g; the board holds one more active baby and its seq;
  3. its weight chart shows the point;
  4. its discharge as deceased (sepsis): the board frees the slot;
  5. the history pages: the next page answers and shows "<" enabled;
  6. the X closes the screen.
Needs at most two active babies on the board. Screenshots go to the folder
given (default: the current one).

    python bench_d4_profiles.py [out_dir]
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench  # noqa: E402

MENU = (756, 27)
MENU_BABIES = (303, 235)
CLOSE = (698, 57)
CONTINUE = (664, 169)
BACK_CHART = (140, 57)
GIRL = (399, 220)
LETTERS = {"P": (720, 247), "R": (289, 247), "U": (504, 247), "E": (218, 247),
           "B": (442, 355), "A": (78, 301)}
DIGITS = {"1": (268, 247), "2": (397, 247), "3": (527, 247), "4": (268, 301),
          "5": (397, 301), "6": (527, 301), "7": (268, 355), "8": (397, 355),
          "9": (527, 355), "0": (494, 410)}
BACKSPACE = (300, 410)
DID_NOT_SURVIVE = (400, 177)
SEPSIS = (400, 196)
NEXT_PAGE = (645, 393)
PREV_PAGE = (135, 393)
BLUE = (0x00, 0x75, 0xEE)


def near(px, ref, tol=40):
    return all(abs(a - b) < tol for a, b in zip(px[:3], ref))


def card_y(i):
    """Centre of the i-th active card, list scrolled to the top."""
    return 155 + 108 * i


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

    def baby():
        return b.board_state()["baby"]

    def type_keys(keys, table):
        for k in keys:
            b.touch(*table[k], ms=80, settle=0.25)

    if b.hmi()["ui"]["lock"] != 0:
        b.touch(400, 440, 100)
        b.touch(400, 240, 2300)
        time.sleep(0.5)
    st = baby()
    n0, seq0 = st["slots_used"], st["next_seq"]
    if n0 > 2:
        print(f"{n0} active babies on the board: needs at most 2")
        return 2

    # 1. The list.
    b.touch(*MENU)
    b.touch(*MENU_BABIES)
    time.sleep(2.5)
    shot("d4_1_list.png")
    img = b.image()
    check(near(img.getpixel((640, card_y(0))), (0xE0, 0x88, 0x00)) if n0 else True,
          "list shows the DISCHARGE of the first active baby")

    # 2. New baby.
    new_y = 346 - 108 * (2 - n0) if n0 else 157
    # Each new step redraws the whole card (~300 ms): a touch of 80 ms during
    # that redraw is never read, so wait for it after every step change.
    b.touch(390, new_y, settle=1.0)
    type_keys("PRUEBA", LETTERS)
    b.touch(*CONTINUE, settle=1.0)
    b.touch(*GIRL, settle=1.0)
    type_keys("45", DIGITS)
    b.touch(*CONTINUE, settle=0.3)
    shot("d4_2_weeks_refused.png")
    check(baby()["next_seq"] == seq0, "45 weeks refused: nothing sent")
    b.touch(*BACKSPACE, ms=80, settle=0.25)
    b.touch(*BACKSPACE, ms=80, settle=0.25)
    type_keys("34", DIGITS)
    b.touch(*CONTINUE, settle=1.0)
    type_keys("1850", DIGITS)
    b.touch(*CONTINUE, settle=3.0)  # REGISTER, same place
    st = baby()
    check(st["slots_used"] == n0 + 1 and st["next_seq"] == seq0 + 1,
          f"registered: {st['slots_used']} active, next seq {st['next_seq']}")
    shot("d4_2_registered.png")  # the third card must read PRUEBA - GA 34 - 1850 g

    # 3. Its chart.
    b.touch(300, card_y(n0), settle=2.0)
    shot("d4_3_chart.png")
    img = b.image()
    dots = sum(1 for y in range(160, 360, 2) for x in range(140, 700, 2)
               if near(img.getpixel((x, y)), BLUE, 30))
    check(dots > 0, f"chart shows the weight point ({dots} px)")
    b.touch(*BACK_CHART, settle=2.5)

    # 4. Discharge it.
    b.touch(589, card_y(n0), settle=0.4)
    b.touch(*DID_NOT_SURVIVE, settle=0.4)
    b.touch(*SEPSIS, settle=3.0)
    st = baby()
    check(st["slots_used"] == n0 and st["next_seq"] == seq0 + 1,
          f"discharged: {st['slots_used']} active")
    shot("d4_4_discharged.png")

    # 5. Paging.
    for _ in range(12):
        b.drag(400, 390, 400, 90, 500, 0.3)
    time.sleep(0.6)
    img = b.image()
    if near(img.getpixel(NEXT_PAGE), BLUE):
        b.touch(*NEXT_PAGE, settle=2.0)
        for _ in range(12):
            b.drag(400, 390, 400, 90, 500, 0.3)
        time.sleep(0.6)
        shot("d4_5_page2.png")
        check(near(b.image().getpixel(PREV_PAGE), BLUE), "page 2 shown, '<' enabled")
    else:
        print("SKIP paging: one page of history")

    # 6. Close.
    b.touch(*CLOSE, settle=0.6)
    img = b.image()
    r, g, bb = img.getpixel((400, 240))[:3]
    check(r > 150 and g > 150 and bb > 150, "the X closes the screen")
    shot("d4_6_closed.png")

    print(f"{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))

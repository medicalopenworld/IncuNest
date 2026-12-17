#!/usr/bin/env python3
"""Bench run of stage D5 of the DC display: the baby wizard, with simulated
touches (POST /debug/act "touch"). NOTHING IS SWITCHED ON: the wizard is taken
to its summary and cancelled, and the script stops before its first touch if
the bench is not safe for that (see below). It registers a test baby PRUEBA
through the wizard and discharges it again from the Babies screen, so the
board ends with the active babies it had (one more in the history).

TEMPERATURE TURN ON opens the wizard only with no HIGH alarm on screen: with
one, the display starts the therapy at once (decision of 2026-12-15). So the
script refuses to run with any alarm present, with any therapy on, or without
a current state, and after the touch it checks that the wizard did open; if
not, it stops and says what the board reports.

Checks, on the bench board and display (tools/bench.py finds them):
  1. TEMPERATURE TURN ON opens the wizard on the choice of baby; nothing on;
  2. NEW BABY: a name, GIRL, 34 weeks; the board makes the baby and holds it
     as the choice of the wizard;
  3. 1850 g: the summary, with a proposed set point;
  4. CANCEL: the wizard closes, the board holds nobody as its choice, nobody
     is in charge and nothing is on;
  5. SETTINGS > MODES shows the SKIN MODE row; without a valid skin probe the switch
     is refused, with one it goes on and off again;
  6. the test baby is discharged from the Babies screen.
Needs at most two active babies on the board. Screenshots go to the folder
given (default: the current one).

    python bench_d5_wizard.py [out_dir]
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench  # noqa: E402

TEMP_TURN_ON = (110, 88)
MENU = (756, 27)
MENU_BABIES = (303, 235)
MENU_SETTINGS = (497, 235)
BABIES_CLOSE = (698, 57)
SETTINGS_CLOSE = (758, 42)
SETTINGS_MODES = (140, 245)  # the MODES row of the settings card (stage D6)
SKIN_SWITCH = (727, 125)
# Wizard, small card (640 x 420).
WIZ_NEW_BABY = (550, 402)
WIZ_GIRL = (399, 220)
# Wizard, big card (780 x 460): the keypad of the Babies screen.
WIZ_CONTINUE = (679, 169)
WIZ_CANCEL = (110, 436)
LETTERS = {"P": (720, 247), "R": (289, 247), "U": (504, 247), "E": (218, 247),
           "B": (442, 355), "A": (78, 301)}
DIGITS = {"1": (268, 247), "2": (397, 247), "3": (527, 247), "4": (268, 301),
          "5": (397, 301), "6": (527, 301), "7": (268, 355), "8": (397, 355),
          "9": (527, 355), "0": (494, 410)}
DID_NOT_SURVIVE = (400, 177)
SEPSIS = (400, 196)
# DispWizard::Step.
CLOSED, CHOOSE, WEIGHT, SUMMARY = 0, 2, 8, 12
SKIN_PROBE_VALID = 2


def card_y(i):
    """Centre of the i-th active card of the Babies screen."""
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

    def state():
        return b.hmi()["state"]

    def wizard():
        return b.hmi()["ui"]["wizard"]

    def nothing_on():
        st = state()
        return st["actuation"] == 0 and st["photo"] == 0

    def type_keys(keys, table):
        for k in keys:
            b.touch(*table[k], ms=80, settle=0.25)

    def wait_step(step, seconds=5.0):
        end = time.time() + seconds
        while time.time() < end:
            if wizard() == step:
                return True
            time.sleep(0.3)
        return False

    # --- Is the bench safe for a touch on TURN ON? ---------------------------
    h = b.hmi()
    link, st = h["link"], h["state"]
    if not (link["alive"] and link["state_known"]):
        print("no current state of the board: not run")
        return 2
    if st["alarm_mask"] != 0 or st["latched_mask"] != 0:
        print(f"alarms present (active {st['alarm_mask']:#x}, latched "
              f"{st['latched_mask']:#x}): TURN ON could start the therapy. Not run")
        return 2
    if not nothing_on():
        print("a therapy is on: not run")
        return 2
    bs = baby()
    n0, seq0 = bs["slots_used"], bs["next_seq"]
    if n0 > 2:
        print(f"{n0} active babies on the board: needs at most 2")
        return 2
    if h["ui"]["lock"] != 0:
        b.touch(400, 440, 100)
        b.touch(400, 240, 2300)
        time.sleep(0.5)

    # 1. The wizard opens.
    b.touch(*TEMP_TURN_ON, settle=0.6)
    if not wait_step(CHOOSE):
        print(f"the wizard did not open (step {wizard()}); board: {state()}")
        return 1
    check(nothing_on(), "the wizard opens on the choice of baby, nothing on")
    shot("d5_1_choose.png")

    # 2. New baby. Each new step redraws the whole card (~300 ms): wait for it.
    b.touch(*WIZ_NEW_BABY, settle=1.0)
    type_keys("PRUEBA", LETTERS)
    b.touch(*WIZ_CONTINUE, settle=1.0)
    b.touch(*WIZ_GIRL, settle=1.0)
    check(baby()["next_seq"] == seq0, "nothing sent before the weeks")
    type_keys("34", DIGITS)
    b.touch(*WIZ_CONTINUE, settle=0.5)
    check(wait_step(WEIGHT), "the board made the baby: the wizard asks the weight")
    bs = baby()
    check(bs["slots_used"] == n0 + 1 and bs["next_seq"] == seq0 + 1 and bs["wizard_seq"] == seq0,
          f"the board holds the new baby as the choice (wizard_seq {bs['wizard_seq']})")
    shot("d5_2_weight.png")

    # 3. Weight -> summary.
    type_keys("1850", DIGITS)
    b.touch(*WIZ_CONTINUE, settle=0.5)
    check(wait_step(SUMMARY), "the summary, after the range of the board")
    time.sleep(0.6)
    shot("d5_3_summary.png")
    check(nothing_on(), "still nothing on")

    # 4. CANCEL.
    b.touch(*WIZ_CANCEL, settle=1.5)
    bs = baby()
    check(wizard() == CLOSED, "CANCEL closes the wizard")
    check(bs["wizard_seq"] == 0 and bs["active_seq"] == 0,
          f"the board holds nobody (wizard_seq {bs['wizard_seq']}, active {bs['active_seq']})")
    check(nothing_on(), "nothing was switched on")
    shot("d5_4_cancelled.png")

    # 5. Settings: the SKIN MODE row.
    b.touch(*MENU, settle=0.8)
    b.touch(*MENU_SETTINGS, settle=1.0)
    b.touch(*SETTINGS_MODES, settle=0.8)
    shot("d5_5_settings.png")
    st = state()
    if st["skin_probe"] == SKIN_PROBE_VALID:
        b.touch(*SKIN_SWITCH, settle=2.5)
        check(state()["skin_en"] == 1, "skin mode on with a valid probe")
        b.touch(*SKIN_SWITCH, settle=2.5)
        check(state()["skin_en"] == 0, "and off again")
    elif st["skin_en"] == 0:
        img = b.image()
        r, g, bb = img.getpixel(SKIN_SWITCH)[:3]
        # No probe and the mode off: the row says so and has no switch.
        check(abs(r - 0xED) < 30 and abs(g - 0xF3) < 30, "no skin probe: no switch on the row")
    check(nothing_on(), "nothing on after the settings")
    b.touch(*SETTINGS_CLOSE, settle=0.8)

    # 6. The test baby is discharged from the Babies screen.
    b.touch(*MENU, settle=0.8)
    b.touch(*MENU_BABIES)
    time.sleep(2.5)
    shot("d5_6_babies.png")
    b.touch(589, card_y(n0), settle=0.4)
    b.touch(*DID_NOT_SURVIVE, settle=0.4)
    b.touch(*SEPSIS, settle=3.0)
    bs = baby()
    check(bs["slots_used"] == n0, f"test baby discharged: {bs['slots_used']} active")
    b.touch(*BABIES_CLOSE, settle=0.6)
    check(nothing_on(), "nothing on at the end")
    shot("d5_7_end.png")

    print(f"{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))

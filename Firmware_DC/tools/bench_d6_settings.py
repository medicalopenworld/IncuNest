#!/usr/bin/env python3
"""Bench run of stage D6 of the DC display: the settings card, the language,
HUMIDITY CONTROL, the time set by hand and the settings kept in NVS, with
simulated touches (POST /debug/act "touch"). NOTHING IS SWITCHED ON, and the
script refuses to run with a therapy on or an alarm present. It restarts the
display twice and the board once, and leaves the language and HUMIDITY
CONTROL as it found them.

It does change one thing: the time of the board becomes the time of this
computer typed by hand (rank "manual", time zone 0), as an operator would
leave it.

Checks, on the bench board and display (tools/bench.py finds them):
  1. the display starts with its settings read from NVS, without errors;
  2. DATE AND TIME: an impossible date is refused and nothing is sent; the
     time of this computer is accepted by the board, broadcast at once and
     written to the RTC of the display;
  3. LANGUAGE: every language is kept in NVS and the board follows;
  4. the language survives a restart of the display, and a restarted board
     is told it again;
  5. HUMIDITY CONTROL off hides the humidity panel of the main screen, on
     shows it again; kept in NVS;
  6. no write failed, and how long the longest one took.
Screenshots go to the folder given (default: the current one).

    python bench_d6_settings.py [out_dir]
"""

import calendar
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench  # noqa: E402

MENU = (756, 27)
MENU_TIME = (109, 235)
MENU_SETTINGS = (497, 235)
CARD_CLOSE = (758, 42)
ROW_LANGUAGE = (140, 181)
ROW_MODES = (140, 245)
HUM_SWITCH = (727, 207)
TIME_CLEAR = (101, 169)
TIME_APPLY = (679, 169)
TIME_TZ_UP = (740, 296)         # "+1 h" of the time zone (DIF-211)
DIGITS = {"1": (268, 247), "2": (397, 247), "3": (527, 247), "4": (268, 301),
          "5": (397, 301), "6": (527, 301), "7": (268, 355), "8": (397, 355),
          "9": (527, 355), "0": (494, 410)}
# TURN ON of the humidity panel: only looked at, NEVER touched.
HUM_PANEL_PIXEL = (676, 253)
NUM_LANGUAGES = 4
TIME_SOURCE_MANUAL = 4


def language_button(i):
    return (528, 130 + 76 * i)


class Locked(Exception):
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

    def store():
        return b.hmi()["store"]

    def state():
        return b.hmi()["state"]

    def nothing_on():
        st = state()
        return st["actuation"] == 0 and st["photo"] == 0

    def unlock():
        if b.hmi()["ui"]["lock"] != 0:
            b.touch(400, 440, 100)
            b.touch(400, 240, 2300)
            time.sleep(0.5)

    def tap(xy, settle=0.5, ms=120):
        # Never a touch on a screen that is not the one expected.
        if b.hmi()["ui"]["lock"] != 0:
            raise Locked()
        b.touch(*xy, ms=ms, settle=settle)

    def open_settings(row):
        unlock()
        tap(MENU, 0.8)
        tap(MENU_SETTINGS, 1.0)
        tap(row, 0.6)

    def set_language(lang):
        open_settings(ROW_LANGUAGE)
        tap(language_button(lang), 0.3)
        ok = b.wait(lambda: state()["language"] == lang, timeout=4)
        tap(CARD_CLOSE, 0.6)
        return ok

    def restart(ip):
        b._req(ip, "/restart", b"1")
        time.sleep(6)
        b.wait_link(60)
        b.wait(lambda: b.hmi()["link"]["state_known"], timeout=20)

    # --- Is the bench safe? ---------------------------------------------------
    h = b.hmi()
    link, st = h["link"], h["state"]
    if not (link["alive"] and link["state_known"]):
        print("no current state of the board: not run")
        return 2
    if st["alarm_mask"] != 0 or st["latched_mask"] != 0:
        print("alarms present: not run")
        return 2
    if not nothing_on():
        print("a therapy is on: not run")
        return 2
    lang0, hum0 = h["store"]["lang"], h["store"]["hum_en"]
    if hum0 != 1:
        print("HUMIDITY CONTROL is disabled on this display: enable it first")
        return 2

    try:
        # 1. A known start: the display restarted, everything closed.
        restart(b.display)
        s = store()
        check(s["nvs_ok"] and s["load_errors"] == 0, "settings read from NVS without errors")
        check(s["lang"] == lang0 and s["hum_en"] == hum0,
              f"settings kept across the restart (lang {s['lang']}, hum_en {s['hum_en']})")
        check(s["nvs"]["lang"][0] == "u8", "the key lang exists (the current display wipes hmi_cfg without it)")
        check(b.wait(lambda: state()["language"] == lang0, timeout=5),
              "the board has the language of the display")

        # 2. The time by hand.
        unlock()
        tap(MENU, 0.8)
        tap(MENU_TIME, 0.8)
        for k in "3102261000":  # the 31st of February
            tap(DIGITS[k], 0.25, 80)
        tx0 = b.hmi()["link"]["tx_commands"]
        tap(TIME_APPLY, 0.6)
        shot("d6_1_bad_date.png")
        h = b.hmi()
        check(h["store"]["time_req"] == 0 and h["link"]["tx_commands"] == tx0,
              "an impossible date is refused, nothing sent")
        time.sleep(2.6)  # the toast covers part of the keypad
        tap(TIME_CLEAR, 0.4)
        now = time.localtime()
        for k in time.strftime("%d%m%y%H%M", now):
            tap(DIGITS[k], 0.25, 80)
        want = calendar.timegm((now.tm_year, now.tm_mon, now.tm_mday, now.tm_hour, now.tm_min, 0))
        # No time zone is proposed (DIF-211): without one nothing goes.
        tx0 = b.hmi()["link"]["tx_commands"]
        tap(TIME_APPLY, 0.6)
        h = b.hmi()
        check(h["store"]["time_req"] == 0 and h["link"]["tx_commands"] == tx0,
              "without a time zone picked nothing is sent")
        time.sleep(2.6)  # the toast
        tap(TIME_TZ_UP, 0.4)  # the first touch picks UTC+00:00: the time typed is the UTC instant
        rtc0 = store()["rtc_writes"]
        tap(TIME_APPLY, 0.2)
        ok = b.wait(lambda: b.hmi()["clock"]["board_src"] == TIME_SOURCE_MANUAL
                    and abs(b.hmi()["clock"]["board_epoch"] - want) < 30, timeout=3)
        check(ok, "the board took the time typed and broadcast it within 3 s")
        c = b.hmi()["clock"]
        check(c["tzq"] == 0 and c["tzsrc"] == 3, "with the zone picked, UTC+00:00 and MANUAL")
        check(b.wait(lambda: store()["rtc_writes"] > rtc0 or store()["rtc_errors"] > 0, timeout=4)
              and store()["rtc_errors"] == 0, "the display wrote its RTC")
        shot("d6_2_time_set.png")
        check(store()["time_req"] == 0, "the request is closed")

        # 3. Every language, the one found last.
        order = [i for i in range(NUM_LANGUAGES) if i != lang0] + [lang0]
        for lang in order[:-1]:
            followed = set_language(lang)
            s = store()
            check(followed and s["lang"] == lang and s["nvs"]["lang"][1] == lang,
                  f"language {lang}: kept in NVS and the board follows")
        shot("d6_3_language.png")

        # 4. It survives the display, and a restarted board is told again.
        other = order[-2]
        restart(b.display)
        check(store()["lang"] == other, "the language survives a restart of the display")
        tx0 = store()["tx_language"]
        restart(b.board)
        check(b.wait(lambda: state()["language"] == other, timeout=8),
              "a restarted board is told the language again")
        print(f"     language lines sent: {store()['tx_language'] - tx0}")
        check(set_language(lang0) and store()["nvs"]["lang"][1] == lang0, "language put back")

        # 5. HUMIDITY CONTROL.
        def panel_shown():
            r, g, bl = b.image().getpixel(HUM_PANEL_PIXEL)[:3]
            return bl > 200 and r < 150  # the light blue of TURN ON

        check(panel_shown(), "the humidity panel is on the main screen")
        open_settings(ROW_MODES)
        tap(HUM_SWITCH, 0.8)
        tap(CARD_CLOSE, 0.8)
        s = store()
        check(s["hum_en"] == 0 and s["nvs"]["hum_en"][1] == 0, "HUMIDITY CONTROL off, kept in NVS")
        check(not panel_shown(), "the humidity panel is hidden")
        shot("d6_4_humidity_off.png")
        open_settings(ROW_MODES)
        tap(HUM_SWITCH, 0.8)
        tap(CARD_CLOSE, 0.8)
        s = store()
        check(s["hum_en"] == 1 and s["nvs"]["hum_en"][1] == 1, "HUMIDITY CONTROL on again")
        check(panel_shown(), "the humidity panel is back")
        shot("d6_5_end.png")
    except Locked:
        check(False, "the screen locked in the middle of a step: stopped")

    # 6. The writes.
    s = store()
    check(s["failures"] == 0 and s["rtc_errors"] == 0, "no write failed")
    print(f"     longest NVS write {s['max_write_ms']} ms; store task stack free "
          f"{b.hmi()['sys']['stack_free_store']} bytes")
    check(s["lang"] == lang0 and s["hum_en"] == hum0, "language and HUMIDITY CONTROL as found")
    check(nothing_on(), "nothing was switched on")

    print(f"{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))

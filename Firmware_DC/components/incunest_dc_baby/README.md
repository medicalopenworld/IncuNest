# incunest_dc_baby

Baby profiles of the motherBoard: step C2 of E1.2. Pure logic on two
interfaces (`KvStore`, `BabyFs`): it builds for the board and for a PC, where
its tests run (`host_tests/test_dc_baby_store`, `host_tests/test_dc_baby_session`).

| File | What it is |
|---|---|
| `include/baby_fs.h` | The files as the store sees them. On the board, LittleFS (`motherBoard/main/modules/baby/baby_files.cpp`); in the tests, memory |
| `baby_store.cpp` | What is kept and where: three active profiles in NVS, the history and the weight curves in files |
| `baby_session.cpp` | The messages of the baby assistant of the display, the baby in charge (`activeSeq`) and the minutes of therapy of each baby |

The decisions themselves (which slot, what to evict, when a weight is a
repeat, how a curve is thinned, the text of every line) are in
`incunest_dc_logic/modules/baby_profile`, copied unchanged from the current
firmware with their tests.

## Same data, same places

A unit must keep its babies when it changes firmware, in either direction, so
nothing of the layout is new:

- NVS, namespace `mb_baby`: `nextSeq` and `activeSeq` (u32), and one blob of
  `sizeof(BabyProfile)` (64 bytes) per active slot, `slot0`..`slot2`. A free
  slot has no key.
- LittleFS in the partition labelled `spiffs`: `/baby_history.log`,
  `/weight_active/<seq>.bin`, `/weight_archive/<seq>.bin`, each with an
  8-byte header (`writeIndex`, `count`) and fixed-size records, circular.
- The filesystem is the same `esp_littlefs` the Arduino core of the current
  firmware carries (1.10.0 there, 1.23.4 here), with the same options (names
  of 64, modification time in seconds) and the same on-disk version of
  littlefs, 2.1, which `sdkconfig.defaults` fixes so that an upgrade of the
  component cannot change it unnoticed.

## What is not as in the current firmware

- **Failures are counted and logged.** A write to NVS or to a file that fails
  is only logged, if at all, by the current firmware. Here the store counts
  it (`BabyStoreStats`), the board logs each change at error level and
  `/debug/state` shows the counts (`board.baby.errors`). What the display is
  answered does not change: a profile whose write failed is still
  acknowledged, as today.
- **The minutes of temperature and humidity count while the control is on**,
  not while the display orders it: a temperature control that a wiring alarm
  did not let start adds no minutes. The current firmware counts the order.
  The phototherapy counts real exposure in both.
- **The minutes are counted once a second by the board itself**, not with
  each command of the display: they go on, and are written every 10 minutes,
  while the display is silent.
- **A wipe also forgets the assistant in progress** (`BabySession::forget`):
  in the current firmware the seq it had chosen stays in memory and can be
  made the baby in charge after the wipe.
- **A seq is never handed out twice after a failed write of `nextSeq`.** If
  that write fails and the one of the slot does not, the current firmware
  reads the old `nextSeq` after a restart and gives the next new baby the seq
  of one that is kept. Here `init()` raises `nextSeq` above every seq in a
  slot. A curve already archived under such a seq is not protected.
- **Wiping a directory takes all its files**, by batches of 16; the current
  firmware stops at 64.
- **The family notice** that a discharge ends (`family_state`) belongs to the
  cloud: stage E1.3.
- **The events for the cloud** are queued as today, and nothing takes them
  out until E1.3 (the queue holds 8 and drops the oldest).

## Kept as it is, and worth knowing

- **The choice of the assistant lives in memory.** After a restart of the
  board with a therapy running, the baby in charge is kept (it is stored).
  But if the therapy is then switched off and on without the display going
  through its assistant again, nobody is in charge until a baby is chosen
  again. `test_the_baby_in_charge_after_a_restart_of_the_board` fixes this
  behaviour; whether the display ever does that is checked on the bench
  (row E12-C2-06 of the list).
- **Minutes not written yet are lost in a restart**: up to 10 minutes of each
  therapy. And stretches under a minute never add up.
- **A profile is acknowledged even if it could not be stored.**
- **The minutes of a baby discharged with its therapy still on** are not
  written (the profile has left its slot). Counted as lost and logged.

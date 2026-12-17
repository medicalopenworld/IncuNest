/*
 * GT911 capacitive touch controller: first touch point only.
 *
 * Replaces the TAMC_GT911 Arduino library. Unlike it, this driver only reads:
 * the configuration stored in the controller (resolution included) is left as
 * it is. Reset and interrupt lines are not wired to the ESP32 on this board,
 * so a controller that hangs cannot be reset: its read failures are counted
 * for the bench (gt911Stats()).
 *
 * Release filter (stage D1, as the current display, UITask.cpp of
 * Firmware/Display_HMI): a report without finger now and then while the
 * finger is still down would turn one press into several clicks, or cut a
 * long press. A finger is taken as lifted only after kReleaseReads
 * consecutive reports without it (or failed reads: a bus that stops answering
 * must not leave a press stuck).
 */
#pragma once

#include <cstdint>

struct Gt911Point {
  bool touched;
  uint16_t x;
  uint16_t y;
};

struct Gt911Stats {
  uint32_t read_failures;  // I2C reads that failed
  uint32_t press_events;   // times a finger came down (after the filter)
  uint16_t last_x;
  uint16_t last_y;
  uint32_t release_glitches; // reports without finger the filter hid (finger back in time)
  uint32_t max_fail_streak;  // longest run of consecutive failed reads
};

// Consecutive reads without finger before a press ends.
constexpr int kGt911ReleaseReads = 3;

// Finds the controller at either of its two addresses and checks its product
// identifier. false if it is not there.
bool gt911Init(void);

// Reads the controller and applies the release filter. Between two reports of
// the controller the previous point is returned. false on an I2C error (out is
// then what the filter says: still touched for at most kGt911ReleaseReads - 1
// reads, then released).
bool gt911Read(Gt911Point *out);

Gt911Stats gt911Stats(void);

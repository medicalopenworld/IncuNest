/*
 * GT911 capacitive touch controller: first touch point only.
 *
 * Replaces the TAMC_GT911 Arduino library. Unlike it, this driver only reads:
 * the configuration stored in the controller (resolution included) is left as
 * it is. Reset and interrupt lines are not wired to the ESP32 on this board.
 */
#pragma once

#include <cstdint>

struct Gt911Point {
  bool touched;
  uint16_t x;
  uint16_t y;
};

struct Gt911Stats {
  uint32_t read_failures; // I2C reads that failed
  uint32_t press_events;  // times a finger came down
  uint16_t last_x;
  uint16_t last_y;
};

// Finds the controller at either of its two addresses and checks its product
// identifier. false if it is not there.
bool gt911Init(void);

// Reads the controller. Between two reports of the controller the previous
// point is returned. false on an I2C error (out is then "not touched").
bool gt911Read(Gt911Point *out);

Gt911Stats gt911Stats(void);

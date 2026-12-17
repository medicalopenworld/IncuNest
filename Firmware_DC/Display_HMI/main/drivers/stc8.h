/*
 * The microcontroller of the display board (an STC8 at I2C_ADDR_BACKLIGHT)
 * that drives the backlight and the buzzer. Its protocol is one command byte
 * per write (config/display_config.h), deduced from the current firmware,
 * not documented.
 *
 * Shared by the user-interface task (backlight) and the link task (buzzer):
 * every call takes a mutex of its own, never the LVGL lock, and gives up after
 * a bounded number of retries (the microcontroller may need up to ~740 ms
 * after power-up: 5 attempts as in the current firmware).
 */
#pragma once

// Creates the mutex, waits for the microcontroller, silences the buzzer and
// switches the backlight on. false if it does not answer (the panel then
// stays dark). Call once, before any other function here.
bool stc8Init(void);

bool stc8Backlight(bool on);

// Buzzer on or off. Cheap when the level does not change: the last level
// written is remembered and not written again.
bool stc8Buzzer(bool on);

// Writes that failed after every retry, since start.
unsigned stc8Failures(void);

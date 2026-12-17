/*
 * Backlight and buzzer of the display board, both behind its microcontroller.
 */
#pragma once

// Silences the buzzer and switches the backlight on. false if the
// microcontroller does not answer (the panel then stays dark).
bool backlightInit(void);

bool backlightSet(bool on);

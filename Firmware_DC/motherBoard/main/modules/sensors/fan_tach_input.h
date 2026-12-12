/*
 * Fan tachometer input, GPIO38 (pull-up already set by initGPIO()).
 *
 * The same acquisition as fanEncoderISR() of the current firmware, the one
 * that fixed the field incident of unit 363: an interrupt on every edge, a
 * settling wait of FAN_TACH_SETTLE_US, a read of the pin, and fan_tach_edge()
 * (incunest_dc_logic) to keep only real full periods. The periods go to a
 * queue that the control task drains, so every one of them is filtered.
 */
#pragma once

#include <cstdint>

// Installs the interrupt. false if it could not.
bool fanTachStart(void);

// Next full period in microseconds, 0 when there is none left.
uint32_t fanTachNextPeriod(void);

// Edges dropped as glitches since start-up.
uint32_t fanTachGlitches(void);

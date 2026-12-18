/*
 * IncuNest-DC motherBoard, pulse oximetry (step C1 of E1.2): the AFE4490
 * through the library incunest_afe4490, and its latest sample for whoever
 * needs it.
 *
 * As in the current firmware (motherBoard/src/drivers/SPO2.cpp there): the
 * library measures on its own tasks, 500 samples a second; one task here takes
 * one sample every 20 ms and publishes it whole. A sample older than a second
 * is not current: it is replaced by "no reading" (probe disconnected, no
 * values), so that nobody shows the last numbers of an AFE that stopped.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "spo2_link.h"

// Resets the AFE by its PDN pin, starts the SPI bus and the library, and
// starts the task. After the 5 V rail is up (the LEDs of the probe hang from
// it). Blocks about 200 ms. False if something could not be started: the
// reading then stays at "no reading" for ever.
bool spo2Start(void);

// The latest reading, whole. `seq` (may be null) is one more for every sample
// published.
Spo2Reading spo2Reading(uint32_t *seq);

// The probe is applied and the library calls the raw signal valid (rsqi 1):
// the gate of the waveform snapshot, as in the current firmware.
bool spo2SignalValid(void);

// What the link sent, for /debug/state. Called by the communication task.
void spo2NoteLink(const Spo2LinkCounters &counters);

// The "spo2" object of /debug/state. Returns the length written, 0 if it did
// not fit.
size_t spo2Json(char *buf, size_t len);

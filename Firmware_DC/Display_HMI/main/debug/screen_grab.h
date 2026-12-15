/*
 * Copy of what the panel shows, for GET /debug/screenshot of the bench
 * network (development aid, only with CONFIG_INCUNEST_DC_BENCH_NET). It lets
 * a stage be checked on the bench without asking someone to look at the
 * glass.
 *
 * The copy is the frame buffer of the RGB panel, so it holds every layer
 * (alarm and link-lost layers, dialogs) exactly as drawn. Later stages show
 * a baby's name on screen: a screenshot then carries personal data and must
 * be handled as such.
 */
#pragma once

#include <cstdint>

// Copies the frame buffer into a buffer of its own in PSRAM (allocated at the
// first call, 750 kB) and returns it, RGB565, top row first. NULL if the panel
// or the memory is not available. The copy is taken under the LVGL lock, so it
// never holds half a redraw; it holds the lock for the time of one copy
// (tens of milliseconds), and nothing else.
const uint16_t *hmiScreenGrab(int *width, int *height);

// Bench aid: copies the whole frame buffer that many times in a row, with no
// pause and no restart asked for: what left the picture shifted for good
// before the net of the panel (the refills of the panel fall behind).
bool hmiScreenBenchHog(unsigned copies);

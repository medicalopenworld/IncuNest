/*
 * RGB panel of the display board on the esp_lcd driver of ESP-IDF, as in the
 * current firmware: one frame buffer in PSRAM and bounce buffers in internal
 * RAM between it and the panel.
 */
#pragma once

#include <cstdint>

#include "esp_err.h"
#include "esp_lcd_types.h"

// Creates and starts the panel. Call it before anything else takes much
// internal RAM (WiFi): the bounce buffers need two contiguous blocks of it.
esp_err_t lcdPanelInit(void);

esp_lcd_panel_handle_t lcdPanelHandle(void);

// Lines of bounce buffer the panel got: BOUNCE_BUF_LINES, or fewer if there
// was not enough contiguous internal RAM (0: none).
int lcdPanelBounceLines(void);

// The net that keeps the picture in its place (disp_lcd_sync.h): the
// transfer to the panel is restarted after a VSYNC interrupt that came late,
// when frames were cut short, or on request, and always in a VSYNC interrupt
// that came in time.
//
// Every pass of the UI task, outside the LVGL lock.
void lcdPanelPoll(uint32_t now_ms);
// Any task: restart the transfer. Never esp_lcd_rgb_panel_restart() straight:
// done in a late interrupt it leaves the picture shifted for good.
void lcdPanelRequestRestart(void);

struct LcdSyncStatus {
  uint32_t frames;
  uint32_t done;
  uint32_t late;
  uint32_t worst_late_us;
  uint32_t restarts;
  uint32_t requests;
  uint32_t mismatches;
  uint32_t skipped;
  uint32_t ref_resets;
  bool pending;
};
LcdSyncStatus lcdPanelSyncStatus(void);

// Bench aids, to tell at the bench what is seen on the panel from what:
//  - the net off: a restart asked for is handed to the driver as it was
//    before the net (done at the next VSYNC, late or not) and a late VSYNC
//    asks for nothing. On again, it restarts once;
//  - `count` restarts asked for, one every `period_ms`.
void lcdPanelBenchNet(bool on);
void lcdPanelBenchRestarts(uint32_t count, uint32_t period_ms);

// Bench aid: the time between the last VSYNC interrupts, oldest first, each
// as its difference from one frame in microseconds (clipped to +-30000); 1 is
// added to `restarted` bit i when the transfer was restarted in interrupt i.
// Returns how many were written (up to `max`, up to kLcdTraceLen).
inline constexpr int kLcdTraceLen = 128;
int lcdPanelTrace(int16_t *delta_us, uint8_t *restarted, int max);

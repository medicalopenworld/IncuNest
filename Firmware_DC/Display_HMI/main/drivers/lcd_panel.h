/*
 * RGB panel of the display board on the esp_lcd driver of ESP-IDF, as in the
 * current firmware: one frame buffer in PSRAM and bounce buffers in internal
 * RAM between it and the panel.
 */
#pragma once

#include "esp_err.h"
#include "esp_lcd_types.h"

// Creates and starts the panel. Call it before anything else takes much
// internal RAM (WiFi): the bounce buffers need two contiguous blocks of it.
esp_err_t lcdPanelInit(void);

esp_lcd_panel_handle_t lcdPanelHandle(void);

// Lines of bounce buffer the panel got: BOUNCE_BUF_LINES, or fewer if there
// was not enough contiguous internal RAM (0: none).
int lcdPanelBounceLines(void);

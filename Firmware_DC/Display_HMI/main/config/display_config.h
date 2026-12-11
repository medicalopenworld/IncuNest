/*
 * Display board of IncuNest: Elecrow CrowPanel Advance 7.0 (ESP32-S3,
 * 800x480 RGB panel, GT911 touch). Values of
 * Firmware/Display_HMI/include/config/display_config.h.
 *
 * The board carries a small microcontroller (STC8H1K28) on the I2C bus that
 * drives the backlight, the buzzer and the speaker amplifier: one command
 * byte written to its address.
 */
#pragma once

#include <cstdint>

#include "soc/gpio_num.h"

// --- RGB panel, 16 bits (RGB565) ---
inline constexpr gpio_num_t DISPLAY_PIN_B0 = GPIO_NUM_21;
inline constexpr gpio_num_t DISPLAY_PIN_B1 = GPIO_NUM_47;
inline constexpr gpio_num_t DISPLAY_PIN_B2 = GPIO_NUM_48;
inline constexpr gpio_num_t DISPLAY_PIN_B3 = GPIO_NUM_45;
inline constexpr gpio_num_t DISPLAY_PIN_B4 = GPIO_NUM_38;
inline constexpr gpio_num_t DISPLAY_PIN_G0 = GPIO_NUM_9;
inline constexpr gpio_num_t DISPLAY_PIN_G1 = GPIO_NUM_10;
inline constexpr gpio_num_t DISPLAY_PIN_G2 = GPIO_NUM_11;
inline constexpr gpio_num_t DISPLAY_PIN_G3 = GPIO_NUM_12;
inline constexpr gpio_num_t DISPLAY_PIN_G4 = GPIO_NUM_13;
inline constexpr gpio_num_t DISPLAY_PIN_G5 = GPIO_NUM_14;
inline constexpr gpio_num_t DISPLAY_PIN_R0 = GPIO_NUM_7;
inline constexpr gpio_num_t DISPLAY_PIN_R1 = GPIO_NUM_17;
inline constexpr gpio_num_t DISPLAY_PIN_R2 = GPIO_NUM_18;
inline constexpr gpio_num_t DISPLAY_PIN_R3 = GPIO_NUM_3;
inline constexpr gpio_num_t DISPLAY_PIN_R4 = GPIO_NUM_46;

inline constexpr gpio_num_t DISPLAY_PIN_DE    = GPIO_NUM_42;
inline constexpr gpio_num_t DISPLAY_PIN_VSYNC = GPIO_NUM_41;
inline constexpr gpio_num_t DISPLAY_PIN_HSYNC = GPIO_NUM_40;
inline constexpr gpio_num_t DISPLAY_PIN_PCLK  = GPIO_NUM_39;

inline constexpr int DISPLAY_WIDTH  = 800;
inline constexpr int DISPLAY_HEIGHT = 480;

// 20 MHz: some panel batches need a pixel clock of 20 MHz or more to keep the
// gate rows apart (at 18 MHz the top of the image bled into the bottom).
inline constexpr uint32_t DISPLAY_FREQ_WRITE = 20000000;

inline constexpr int DISPLAY_HSYNC_POLARITY    = 0;
inline constexpr int DISPLAY_HSYNC_FRONT_PORCH = 8;
inline constexpr int DISPLAY_HSYNC_PULSE_WIDTH = 4;
inline constexpr int DISPLAY_HSYNC_BACK_PORCH  = 8;
inline constexpr int DISPLAY_VSYNC_POLARITY    = 0;
inline constexpr int DISPLAY_VSYNC_FRONT_PORCH = 8;
inline constexpr int DISPLAY_VSYNC_PULSE_WIDTH = 4;
inline constexpr int DISPLAY_VSYNC_BACK_PORCH  = 8;
inline constexpr int DISPLAY_PCLK_ACTIVE_NEG   = 1; // pixels latched on the falling edge
inline constexpr int DISPLAY_DE_IDLE_HIGH      = 0;
inline constexpr int DISPLAY_PCLK_IDLE_HIGH    = 1;

// Lines kept in internal RAM between the frame buffer (in PSRAM) and the
// panel. 24 divides the 480 lines exactly; 800 * 24 * 2 bytes, twice.
inline constexpr int BOUNCE_BUF_LINES = 24;

// --- I2C bus: touch controller, board microcontroller, RTC ---
inline constexpr gpio_num_t DISPLAY_TOUCH_SDA  = GPIO_NUM_15;
inline constexpr gpio_num_t DISPLAY_TOUCH_SCL  = GPIO_NUM_16;
inline constexpr uint32_t DISPLAY_I2C_FREQ_TOUCH = 400000;

inline constexpr uint8_t DISPLAY_I2C_ADDR_TOUCH     = 0x14; // GT911; 0x5D on some units
inline constexpr uint8_t DISPLAY_I2C_ADDR_TOUCH_ALT = 0x5D;
inline constexpr uint8_t I2C_ADDR_BACKLIGHT         = 0x30; // board microcontroller

// Commands of the board microcontroller.
inline constexpr uint8_t DISPLAY_BL_ON_VALUE  = 10;
inline constexpr uint8_t DISPLAY_BL_OFF_VALUE = 245;
inline constexpr uint8_t I2C_CMD_BUZZER_ON    = 246;
inline constexpr uint8_t I2C_CMD_BUZZER_OFF   = 247;
inline constexpr uint8_t I2C_CMD_SPEAKER_ON   = 248;
inline constexpr uint8_t I2C_CMD_SPEAKER_OFF  = 249;

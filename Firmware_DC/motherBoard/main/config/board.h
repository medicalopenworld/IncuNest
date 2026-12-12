/*
 * motherBoard V19 pin map (ESP32-S3-WROOM-1-N8R2).
 *
 * Single source of the pin numbers of the IncuNest-DC motherBoard. The values
 * and the names come from Firmware/motherBoard/include/config/board.h
 * (HW_NUM >= 19) and Firmware/docs/hw19.md; the names are kept so that the
 * modules brought over from the current firmware read the same.
 * IncuNest-DC phase DC1 supports the V19 only: there is no HW_NUM switch.
 *
 * Every actuator output is active high: LOW is the safe (off) state.
 */
#pragma once

#include <cstdint>

#include "soc/gpio_num.h"

// --- Power -----------------------------------------------------------------
inline constexpr gpio_num_t PWR_EN        = GPIO_NUM_2;  // power latch, HIGH keeps the board on
inline constexpr gpio_num_t ON_OFF_SWITCH = GPIO_NUM_4;  // push button S1, pressed = HIGH
inline constexpr gpio_num_t PWR_5V_EN     = GPIO_NUM_40; // EN of the 5 V buck; board pull-down = off
inline constexpr gpio_num_t GSM_PWR_EN    = GPIO_NUM_39; // EN of the modem VBAT buck; board pull-down = off
inline constexpr gpio_num_t MAINS_OK_PIN  = GPIO_NUM_42; // CHRG_OK of the BQ25730, 10k pull-up; HIGH = valid input source
inline constexpr gpio_num_t EXT_WDT_WDI   = GPIO_NUM_41; // external watchdog input; the TPS3431 is not fitted on the V19

// --- Actuators (all active high) ---------------------------------------------
inline constexpr gpio_num_t ACTUATORS_EN       = GPIO_NUM_14; // common enable of heater, fan and phototherapy
inline constexpr gpio_num_t HEATER             = GPIO_NUM_45;
inline constexpr gpio_num_t FAN                = GPIO_NUM_12; // fan supply
inline constexpr gpio_num_t FAN_CTL            = GPIO_NUM_11; // fan PWM input (J5), open drain
inline constexpr gpio_num_t FAN_SPEED_FEEDBACK = GPIO_NUM_38; // fan tachometer
inline constexpr gpio_num_t PHOTOTHERAPY       = GPIO_NUM_13;
inline constexpr gpio_num_t USB_EN             = GPIO_NUM_5;  // humidifier supply switch (TPS2553)
inline constexpr gpio_num_t USB_FAULT          = GPIO_NUM_6;  // TPS2553 fault, open drain, active low
inline constexpr gpio_num_t BUZZER             = GPIO_NUM_1;  // LEDC timer 0, channel 1 (drivers/buzzer.cpp)

// --- Skin temperature probe ----------------------------------------------------
inline constexpr gpio_num_t BABY_NTC_PIN = GPIO_NUM_8;
inline constexpr gpio_num_t BABY_TEMP_EN = GPIO_NUM_18; // LM4040 reference enable

// --- I2C ---------------------------------------------------------------------
inline constexpr gpio_num_t I2C_SDA = GPIO_NUM_47; // primary bus: SHT4x, INA3221, BQ25730
inline constexpr gpio_num_t I2C_SCL = GPIO_NUM_48;
// Connector J14 carries either the second I2C bus (older air-sensor board) or
// USB towards the SensorBoard, on the same two pads.
inline constexpr gpio_num_t I2C2_SDA    = GPIO_NUM_20;
inline constexpr gpio_num_t I2C2_SCL    = GPIO_NUM_19;
inline constexpr gpio_num_t USB_D_MINUS = GPIO_NUM_19;
inline constexpr gpio_num_t USB_D_PLUS  = GPIO_NUM_20;

// 7-bit addresses on the primary bus.
inline constexpr uint8_t SECUNDARY_DIGITAL_CURRENT_SENSOR_I2C_ADDRESS = 0x40; // INA3221
inline constexpr uint8_t MAIN_DIGITAL_CURRENT_SENSOR_I2C_ADDRESS      = 0x41; // INA3221
inline constexpr uint8_t AMBIENT_SENSOR_I2C_ADDRESS                   = 0x44; // SHT4x, external
inline constexpr uint8_t ADS1110_I2C_ADDRESS                          = 0x48; // ADC of the skin probe, on 3v3_ANA
inline constexpr uint8_t BQ25730_ADDR                                 = 0x6B; // charger; silent without 12 V or battery

// 7-bit addresses on the air-sensor bus (J14).
inline constexpr uint8_t ROOM_SENSOR_SHTC3_I2C_ADDRESS           = 0x70;
inline constexpr uint8_t ROOM_SENSOR_STS35_I2C_ADDRESS_MAIN      = 0x4A;
inline constexpr uint8_t ROOM_SENSOR_STS35_I2C_ADDRESS_REDUNDANT = 0x4B;

// Shunt resistors of the two INA3221, in milliohms.
inline constexpr uint16_t SYSTEM_SHUNT       = 2;   // R49, main monitor channel 1
inline constexpr uint16_t PHOTOTHERAPY_SHUNT = 5;   // R17, main monitor channel 2
inline constexpr uint16_t FAN_SHUNT          = 100; // R13, main monitor channel 3
inline constexpr uint16_t HEATER_SHUNT       = 2;   // R46, secondary monitor channel 1
inline constexpr uint16_t USB_SHUNT          = 100; // R19 (humidifier), secondary monitor channel 2

// --- UARTs -------------------------------------------------------------------
inline constexpr gpio_num_t UART_MB_TX_PIN    = GPIO_NUM_15; // link with the Display_HMI
inline constexpr gpio_num_t UART_MB_RX_PIN    = GPIO_NUM_16;
inline constexpr gpio_num_t GSM_UART_TX_PIN   = GPIO_NUM_9;  // named from the modem side, as in the current firmware
inline constexpr gpio_num_t GSM_UART_RX_PIN   = GPIO_NUM_10;
inline constexpr gpio_num_t DEBUG_UART_TX_PIN = GPIO_NUM_43; // UART0, connector J1
inline constexpr gpio_num_t DEBUG_UART_RX_PIN = GPIO_NUM_44;

// --- AFE4490 (pulse oximetry) --------------------------------------------------
inline constexpr gpio_num_t AFE_MISO         = GPIO_NUM_37;
inline constexpr gpio_num_t AFE_MOSI         = GPIO_NUM_35;
inline constexpr gpio_num_t AFE_SCK          = GPIO_NUM_36;
inline constexpr gpio_num_t AFE44XX_CS       = GPIO_NUM_21;
inline constexpr gpio_num_t AFE_ADC_READY    = GPIO_NUM_17;
inline constexpr gpio_num_t AFE44XX_PWDN_PIN = GPIO_NUM_7; // LOW = AFE powered down

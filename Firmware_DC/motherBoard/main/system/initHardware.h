/*
 * Board start-up of the motherBoard V19.
 * Function names follow Firmware/motherBoard/src/system/initHardware.cpp where
 * the function does the same job.
 */
#pragma once

// Keeps the board powered: raises PWR_EN. The push button only powers the
// board while it is pressed, so this is the first thing app_main() does.
void powerLatch(void);

// Puts every actuator output in its safe state (off) and configures the plain
// inputs. Stage E1.1 configures no PWM: no actuator can be switched on.
void initGPIO(void);

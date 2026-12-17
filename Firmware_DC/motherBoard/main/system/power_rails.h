/*
 * Power rails of the motherBoard V19 that the firmware switches.
 * Same function names as Firmware/motherBoard/src/system/power_rails.h.
 * The modem power-cycle logic arrives with the 2G stage (E1.4).
 */
#pragma once

// Configures CHRG_OK (mains present) as an input. Call once at start-up.
void powerRailsInit(void);

// 5 V rail: humidifier, AFE4490 LEDs, connector J14 (air sensors) and the
// Display_HMI. Off by board pull-down until the firmware raises it.
void pwr5vSet(bool on);

// VBAT of the SIM800C modem. Off by board pull-down until the firmware raises it.
void gsmPowerSet(bool on);

// true while the BQ25730 reports a valid input source (mains adapter on J11).
bool mainsPresentPin(void);

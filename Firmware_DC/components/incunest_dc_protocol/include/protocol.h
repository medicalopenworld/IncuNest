/*
 * Serial protocol between the motherBoard and the Display_HMI: what both
 * firmwares must agree on. The protocol itself is the one of the current
 * firmware, described in Firmware/PROTOCOL.md (v2.6.0): text lines ending in
 * '\n', fields separated by commas, UART at 115200 8N1.
 *
 * Only what Firmware_DC uses so far. Names and values as in
 * Firmware/shared/include/protocol.h.
 */
#pragma once

#define PROTO_UART_BAUD 115200

/* CTRL,TEL: value sent when there is no valid measurement, instead of 0,
 * which is a plausible reading. The display shows "--". */
#define PROTO_TEL_TEMP_UNAVAILABLE (-999.0)
#define PROTO_TEL_HUM_UNAVAILABLE  (-1)
#define PROTO_TEL_TEMP_IS_UNAVAILABLE(v) ((v) < -900.0)

/* A measurement older than this is not sent as valid. */
#define PROTO_TEL_SENSOR_STALE_MS 5000u

/* The display sends a line at least once a second; after this silence the
 * link is taken as lost. */
#define PROTO_HMI_LINK_TIMEOUT_MS 5000u

/* The board sends several lines a second; after this silence the display
 * takes the link as lost and stops showing its figures. */
#define PROTO_BOARD_LINK_TIMEOUT_MS 5000u

/* CTRL,BATT,<state>,<bars>,<percent>: the battery gauge, and with it the low
 * battery alarm. Switched off, as in the current firmware (PROTO_BATT_ENABLED
 * of its shared/include/protocol.h): there are units fed with a 12 V adapter
 * on the battery terminals, where the charger sees a "battery" without mains
 * that would be drawn discharging and could raise LOW BATTERY in false. With
 * 0 the board sends no CTRL,BATT and never declares the alarm, and the
 * display does not create its indicator; the gauge keeps running. */
#define PROTO_BATT_ENABLED 0
#define PROTO_BATT_STATE_UNKNOWN 0
#define PROTO_BATT_PERIOD_MS 5000u
/* "CTRL,BATT,3,4,100" without the end of line. */
#define PROTO_BATT_LINE_MAX 24

/* CTRL,STATE, field probeState. */
#define SKIN_PROBE_NOT_CONNECTED 0
#define SKIN_PROBE_VALID         2

/* CTRL,STATE, field commStatus. */
#define COMM_STATUS_NONE        0
#define COMM_STATUS_GPRS        1
#define COMM_STATUS_GPRS_SERVER 2
#define COMM_STATUS_WIFI        3
#define COMM_STATUS_WIFI_SERVER 4

/* CTRL,NET,<modem>: the 2G link as the display shows it, sent with each
 * CTRL,STATE (DC, E1.4). A display that does not know the line ignores it.
 * Same numbers as ModemShown of modem_link.h. */
#define NET_MODEM_OFF        0
#define NET_MODEM_STARTING   1
#define NET_MODEM_ONLINE     2
#define NET_MODEM_NO_ANSWER  3
#define NET_MODEM_NO_SIM     4
#define NET_MODEM_PIN_NEEDED 5
#define NET_MODEM_DENIED     6
#define NET_MODEM_NO_NETWORK 7
#define NET_MODEM_NO_DATA    8

/* CTRL,STATE, field almTest: no alarm test running. */
#define ALARM_TEST_IDLE 255

/* CTRL,TIME, field src: what set the clock. The higher one wins. */
typedef enum {
  PROTO_TIME_SOURCE_NONE   = 0,
  PROTO_TIME_SOURCE_NITZ   = 1,
  PROTO_TIME_SOURCE_RTC    = 2, /* the RTC of the display */
  PROTO_TIME_SOURCE_NTP    = 3,
  PROTO_TIME_SOURCE_MANUAL = 4,
} Proto_TimeSource;

/* CTRL,TIME, field tzsrc: where the time-zone offset comes from. */
typedef enum {
  TZ_SOURCE_NONE   = 0,
  TZ_SOURCE_NITZ   = 1,
  TZ_SOURCE_IP     = 2,
  TZ_SOURCE_MANUAL = 3,
} TzSource;

/* Time-zone offset in quarters of an hour: UTC-12:00 .. UTC+14:00. */
#define PROTO_TZ_QUARTERS_MIN (-48)
#define PROTO_TZ_QUARTERS_MAX 56

/* An epoch outside [2021-01-01, 2100-01-01) is not a date of this device. */
#define PROTO_EPOCH_MIN 1609459200u
#define PROTO_EPOCH_MAX 4102444800u

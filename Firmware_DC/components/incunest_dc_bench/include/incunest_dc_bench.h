/*
 * Bench network: a development aid, not part of the product.
 *
 * With CONFIG_INCUNEST_DC_BENCH_NET the board joins the WiFi network stored in
 * the NVS (or uses the one the product brought up) and serves, behind HTTP
 * basic authentication:
 *
 *   POST /update       new firmware image as the raw request body; restarts
 *   GET  /debug/state  JSON: version, memory, WiFi, plus what the board adds
 *   GET  /debug/log    the latest log text; ?from=<n> continues from the
 *                      position given by the X-Log-Next response header
 *   POST /restart      software restart
 *   POST /debug/inject one line handed to the board (if it offers it), e.g.
 *                      a line "of the display" to test malformed input
 *   POST /debug/sim    one line of bench commands handed to the board (if it
 *                      offers it), e.g. a made-up measurement or a forced alarm
 *   POST /debug/act    one line of bench orders for the actuators (if the
 *                      board offers it), e.g. the fan on for a minute
 *   GET  /debug/screenshot  what the screen shows, as a 16-bit BMP (if the
 *                      board has a screen and offers it)
 *
 * Without that option both functions do nothing.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  /* DHCP host name; the last two bytes of the MAC are appended ("-7450").
   * Not used without wifi_nvs_namespace. */
  const char *hostname_prefix;
  /* NVS namespace holding the strings "ssid" and "password". It is only read.
   * NULL when the product brings up the WiFi itself: then the bench only
   * serves HTTP on that network, and the product checks a new image. */
  const char *wifi_nvs_namespace;
  /* Optional. Appends members to the /debug/state object, each one starting
   * with a comma (,"key":value), and returns the number of characters written. */
  size_t (*state_extra)(char *buf, size_t len);
  /* Optional. POST /debug/inject: the body (one line, no '\n', at most 255
   * characters) is handed to this function, which returns whether it took it.
   * The motherBoard handles it as a line of the display. */
  bool (*inject_line)(const char *line);
  /* Optional. POST /debug/sim: the same, for the bench commands of the board
   * (on the motherBoard, alarm_bench.h). */
  bool (*sim_line)(const char *line);
  /* Optional. POST /debug/act: the same, for the bench orders of the actuators
   * (on the motherBoard, actuator_bench.h). */
  bool (*act_line)(const char *line);
  /* Optional. GET /debug/screenshot: returns a copy of the screen as RGB565
   * pixels, top row first, and writes its size; NULL if not available. The
   * copy belongs to the board and stays valid until the next call (the HTTP
   * server handles one request at a time). */
  const uint16_t *(*screen_grab)(int *width, int *height);
  /* true: /debug/state does not measure the largest free blocks (it says -1):
   * for a board with an RGB panel, see incunest_dc_mem.h. */
  bool mem_counters_only;
} incunest_dc_bench_config_t;

/* Starts keeping the log in memory. Call it as early as possible. */
void incunest_dc_bench_log_start(void);

/* Starts WiFi and the HTTP server. Returns at once; the work goes on in the
 * background. The strings of the configuration must stay valid. */
void incunest_dc_bench_start(const incunest_dc_bench_config_t *config);

#ifdef __cplusplus
}
#endif

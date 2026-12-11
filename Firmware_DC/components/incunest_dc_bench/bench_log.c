/* Keeps the latest log text in a ring buffer, to be read over HTTP. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#include "bench_internal.h"

#define RING_BYTES ((size_t)CONFIG_INCUNEST_DC_BENCH_LOG_BYTES)
#define LINE_BYTES 192 /* longer pieces of log are cut in the copy, not on the console */

static char *s_ring;
static uint64_t s_total;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t s_console;

static void ring_write(const char *data, size_t len)
{
  portENTER_CRITICAL_SAFE(&s_mux);
  size_t pos = (size_t)(s_total % RING_BYTES);
  size_t first = RING_BYTES - pos;
  if (first > len) {
    first = len;
  }
  memcpy(s_ring + pos, data, first);
  memcpy(s_ring, data + first, len - first);
  s_total += len;
  portEXIT_CRITICAL_SAFE(&s_mux);
}

static int log_hook(const char *fmt, va_list args)
{
  char line[LINE_BYTES];
  va_list copy;
  va_copy(copy, args);
  int n = vsnprintf(line, sizeof(line), fmt, copy);
  va_end(copy);
  if (n > 0) {
    ring_write(line, (n < (int)sizeof(line)) ? (size_t)n : sizeof(line) - 1);
  }
  return s_console(fmt, args);
}

void incunest_dc_bench_log_start(void)
{
  if (s_ring != NULL) {
    return;
  }
  s_ring = heap_caps_malloc_prefer(RING_BYTES, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                   MALLOC_CAP_DEFAULT);
  if (s_ring == NULL) {
    return;
  }
  s_console = esp_log_set_vprintf(log_hook);
}

uint64_t bench_log_total(void)
{
  portENTER_CRITICAL_SAFE(&s_mux);
  uint64_t total = s_total;
  portEXIT_CRITICAL_SAFE(&s_mux);
  return total;
}

size_t bench_log_read(uint64_t *from, char *out, size_t max)
{
  if (s_ring == NULL) {
    return 0;
  }
  portENTER_CRITICAL_SAFE(&s_mux);
  uint64_t oldest = (s_total > RING_BYTES) ? s_total - RING_BYTES : 0;
  if (*from < oldest || *from > s_total) {
    *from = oldest;
  }
  size_t n = (size_t)(s_total - *from);
  if (n > max) {
    n = max;
  }
  size_t pos = (size_t)(*from % RING_BYTES);
  size_t first = RING_BYTES - pos;
  if (first > n) {
    first = n;
  }
  memcpy(out, s_ring + pos, first);
  memcpy(out + first, s_ring, n - first);
  *from += n;
  portEXIT_CRITICAL_SAFE(&s_mux);
  return n;
}

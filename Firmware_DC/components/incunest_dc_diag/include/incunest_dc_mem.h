/*
 * incunest_dc_mem — free heap figures, internal RAM and PSRAM kept apart.
 *
 * Internal RAM is the scarce resource of both boards: the September 2026
 * ESP-IDF port was frozen because the motherBoard ran out of it with WiFi,
 * PPP and MQTT up at once. A total that adds PSRAM hides that problem, so
 * every figure here is reported per region and never summed.
 *
 * "Internal" means MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT: byte-addressable
 * RAM inside the chip, which is what malloc() serves for small blocks and what
 * WiFi, lwIP, DMA descriptors and task stacks need.
 */
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  size_t internal_free;        /* bytes free now */
  size_t internal_largest;     /* largest contiguous free block now */
  size_t internal_min_free;    /* lowest free figure since boot */
  size_t psram_total;          /* 0 when the board has no PSRAM */
  size_t psram_free;
  size_t psram_largest;
  size_t psram_min_free;
} incunest_dc_mem_t;

/* Fills *out with the current figures. out must not be NULL. */
void incunest_dc_mem_read(incunest_dc_mem_t *out);

/* Logs one line (tag "MEM", level INFO) with the current figures.
 * label names the moment of the reading, e.g. "boot" or "idle". */
void incunest_dc_mem_log(const char *label);

#ifdef __cplusplus
}
#endif

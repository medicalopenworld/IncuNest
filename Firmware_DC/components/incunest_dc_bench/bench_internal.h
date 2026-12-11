#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "incunest_dc_bench.h"

/* Total number of log bytes written since start-up. */
uint64_t bench_log_total(void);

/* Copies up to max bytes of log starting at position *from (a byte count since
 * start-up). Moves *from forward past what was copied, and first up to the
 * oldest byte still kept if it was older. Returns the number of bytes copied. */
size_t bench_log_read(uint64_t *from, char *out, size_t max);

/* Starts the HTTP server. Returns false if it could not be started. */
bool bench_http_start(const incunest_dc_bench_config_t *config);

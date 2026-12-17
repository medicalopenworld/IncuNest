#include "incunest_dc_mem.h"

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "MEM";

#define INCUNEST_DC_CAPS_INTERNAL (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define INCUNEST_DC_CAPS_PSRAM    (MALLOC_CAP_SPIRAM)

void incunest_dc_mem_read(incunest_dc_mem_t *out)
{
  out->internal_free     = heap_caps_get_free_size(INCUNEST_DC_CAPS_INTERNAL);
  out->internal_largest  = heap_caps_get_largest_free_block(INCUNEST_DC_CAPS_INTERNAL);
  out->internal_min_free = heap_caps_get_minimum_free_size(INCUNEST_DC_CAPS_INTERNAL);
  out->psram_total       = heap_caps_get_total_size(INCUNEST_DC_CAPS_PSRAM);
  out->psram_free        = heap_caps_get_free_size(INCUNEST_DC_CAPS_PSRAM);
  out->psram_largest     = heap_caps_get_largest_free_block(INCUNEST_DC_CAPS_PSRAM);
  out->psram_min_free    = heap_caps_get_minimum_free_size(INCUNEST_DC_CAPS_PSRAM);
  out->largest_measured  = true;
}

void incunest_dc_mem_read_counters(incunest_dc_mem_t *out)
{
  out->internal_free     = heap_caps_get_free_size(INCUNEST_DC_CAPS_INTERNAL);
  out->internal_largest  = 0;
  out->internal_min_free = heap_caps_get_minimum_free_size(INCUNEST_DC_CAPS_INTERNAL);
  out->psram_total       = heap_caps_get_total_size(INCUNEST_DC_CAPS_PSRAM);
  out->psram_free        = heap_caps_get_free_size(INCUNEST_DC_CAPS_PSRAM);
  out->psram_largest     = 0;
  out->psram_min_free    = heap_caps_get_minimum_free_size(INCUNEST_DC_CAPS_PSRAM);
  out->largest_measured  = false;
}

void incunest_dc_mem_log_counters(const char *label)
{
  incunest_dc_mem_t m;
  incunest_dc_mem_read_counters(&m);
  ESP_LOGI(TAG, "%s: internal free=%u min=%u | psram total=%u free=%u min=%u", label ? label : "-",
           (unsigned)m.internal_free, (unsigned)m.internal_min_free, (unsigned)m.psram_total,
           (unsigned)m.psram_free, (unsigned)m.psram_min_free);
}

void incunest_dc_mem_log(const char *label)
{
  incunest_dc_mem_t m;
  incunest_dc_mem_read(&m);
  ESP_LOGI(TAG,
           "%s: internal free=%u largest=%u min=%u | psram total=%u free=%u largest=%u min=%u",
           label ? label : "-",
           (unsigned)m.internal_free, (unsigned)m.internal_largest, (unsigned)m.internal_min_free,
           (unsigned)m.psram_total, (unsigned)m.psram_free, (unsigned)m.psram_largest,
           (unsigned)m.psram_min_free);
}

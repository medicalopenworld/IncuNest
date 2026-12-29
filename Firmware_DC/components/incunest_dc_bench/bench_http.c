/* Bench network: HTTP server (state, log, firmware update, restart). */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_core_dump.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "bench_internal.h"
#include "incunest_dc_mem.h"

#define CHUNK_BYTES 4096
#define STATE_BYTES 12288
/* An application image starts with its header, the header of the first
 * segment and, right after them, the application description. */
#define APP_DESC_OFFSET (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t))
#define APP_DESC_END (APP_DESC_OFFSET + sizeof(esp_app_desc_t))
#define RECV_RETRIES 5

static const char *TAG = "BENCH";

static incunest_dc_bench_config_t s_config;
static char s_authorization[200]; /* "Basic " + base64(user:password) */

static void base64_encode(const char *in, char *out, size_t out_size)
{
  static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t len = strlen(in);
  size_t o = 0;
  for (size_t i = 0; i < len && o + 5 <= out_size; i += 3) {
    uint32_t v = (uint32_t)(unsigned char)in[i] << 16;
    if (i + 1 < len) {
      v |= (uint32_t)(unsigned char)in[i + 1] << 8;
    }
    if (i + 2 < len) {
      v |= (uint32_t)(unsigned char)in[i + 2];
    }
    out[o++] = table[(v >> 18) & 0x3F];
    out[o++] = table[(v >> 12) & 0x3F];
    out[o++] = (i + 1 < len) ? table[(v >> 6) & 0x3F] : '=';
    out[o++] = (i + 2 < len) ? table[v & 0x3F] : '=';
  }
  out[o] = '\0';
}

static bool authorized(httpd_req_t *req)
{
  char header[sizeof(s_authorization)];
  if (httpd_req_get_hdr_value_str(req, "Authorization", header, sizeof(header)) == ESP_OK &&
      strcmp(header, s_authorization) == 0) {
    return true;
  }
  httpd_resp_set_status(req, "401 Unauthorized");
  httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"IncuNest-DC bench\"");
  httpd_resp_sendstr(req, "unauthorized\n");
  return false;
}

static esp_err_t reply(httpd_req_t *req, const char *status, const char *text)
{
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "text/plain");
  return httpd_resp_sendstr(req, text);
}

static void restart_soon(void)
{
  vTaskDelay(pdMS_TO_TICKS(1000)); /* let the reply leave */
  esp_restart();
}

/* --- GET /debug/state ------------------------------------------------------ */

static size_t append(char *buf, size_t size, size_t used, const char *fmt, ...)
{
  if (used >= size) {
    return used;
  }
  va_list args;
  va_start(args, fmt);
  int n = vsnprintf(buf + used, size - used, fmt, args);
  va_end(args);
  if (n < 0) {
    return used;
  }
  return (used + (size_t)n < size) ? used + (size_t)n : size - 1;
}

static esp_err_t state_get(httpd_req_t *req)
{
  if (!authorized(req)) {
    return ESP_OK;
  }
  char *buf = heap_caps_malloc_prefer(STATE_BYTES, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
  if (buf == NULL) {
    return reply(req, "500 Internal Server Error", "out of memory\n");
  }

  const esp_app_desc_t *app = esp_app_get_description();
  const esp_partition_t *running = esp_ota_get_running_partition();
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  incunest_dc_mem_t mem;
  if (s_config.mem_counters_only) {
    incunest_dc_mem_read_counters(&mem);
  } else {
    incunest_dc_mem_read(&mem);
  }
  const long internal_largest = mem.largest_measured ? (long)mem.internal_largest : -1L;
  const long psram_largest    = mem.largest_measured ? (long)mem.psram_largest : -1L;
  wifi_ap_record_t ap = {0};
  int rssi = (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) ? ap.rssi : 0;
  esp_netif_ip_info_t ip = {0};
  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (netif != NULL) {
    esp_netif_get_ip_info(netif, &ip);
  }

  size_t n = 0;
  n = append(buf, STATE_BYTES, n,
             "{\"project\":\"%s\",\"version\":\"%s\",\"built\":\"%s %s\",\"idf\":\"%s\","
             "\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\",\"partition\":\"%s\","
             "\"uptime_s\":%" PRId64 ",\"reset_reason\":%d",
             app->project_name, app->version, app->date, app->time, esp_get_idf_version(), mac[0],
             mac[1], mac[2], mac[3], mac[4], mac[5], running ? running->label : "?",
             esp_timer_get_time() / 1000000, (int)esp_reset_reason());
  n = append(buf, STATE_BYTES, n,
             ",\"mem\":{\"internal_free\":%u,\"internal_largest\":%ld,\"internal_min_free\":%u,"
             "\"psram_total\":%u,\"psram_free\":%u,\"psram_largest\":%ld,\"psram_min_free\":%u}",
             (unsigned)mem.internal_free, internal_largest, (unsigned)mem.internal_min_free,
             (unsigned)mem.psram_total, (unsigned)mem.psram_free, psram_largest,
             (unsigned)mem.psram_min_free);
  n = append(buf, STATE_BYTES, n, ",\"wifi\":{\"rssi\":%d,\"ip\":\"" IPSTR "\"}", rssi,
             IP2STR(&ip.ip));
  if (s_config.state_extra != NULL && n + 3 < STATE_BYTES) {
    /* Room is kept for the closing brace and the line feed. */
    size_t extra = s_config.state_extra(buf + n, STATE_BYTES - n - 3);
    if (extra < STATE_BYTES - n - 3) {
      n += extra;
    }
    buf[n] = '\0';
  }
  n = append(buf, STATE_BYTES, n, "}\n");

  httpd_resp_set_type(req, "application/json");
  esp_err_t err = httpd_resp_send(req, buf, (ssize_t)n);
  free(buf);
  return err;
}

/* --- GET /debug/log -------------------------------------------------------- */

static esp_err_t log_get(httpd_req_t *req)
{
  if (!authorized(req)) {
    return ESP_OK;
  }
  uint64_t from = 0;
  char query[48];
  char value[24];
  if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
      httpd_query_key_value(query, "from", value, sizeof(value)) == ESP_OK) {
    from = strtoull(value, NULL, 10);
  }
  char *buf = malloc(CHUNK_BYTES);
  if (buf == NULL) {
    return reply(req, "500 Internal Server Error", "out of memory\n");
  }

  const uint64_t end = bench_log_total();
  char next[24];
  snprintf(next, sizeof(next), "%" PRIu64, end);
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_hdr(req, "X-Log-Next", next);

  esp_err_t err = ESP_OK;
  while (err == ESP_OK && from < end) {
    size_t want = (end - from < CHUNK_BYTES) ? (size_t)(end - from) : CHUNK_BYTES;
    size_t n = bench_log_read(&from, buf, want);
    if (n == 0) {
      break;
    }
    err = httpd_resp_send_chunk(req, buf, (ssize_t)n);
  }
  if (err == ESP_OK) {
    err = httpd_resp_send_chunk(req, NULL, 0);
  }
  free(buf);
  return err;
}

/* --- GET /debug/coredump --------------------------------------------------- */

/* The core dump that the last panic left in flash, as it is stored, to be
   decoded on the PC with the ELF of the firmware that crashed
   (esp-coredump info_corefile). 404 when there is none. */
static esp_err_t coredump_get(httpd_req_t *req)
{
  if (!authorized(req)) {
    return ESP_OK;
  }
  size_t addr = 0;
  size_t size = 0;
  const esp_err_t found = esp_core_dump_image_get(&addr, &size);
  const esp_partition_t *part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
  if (found != ESP_OK || part == NULL || addr < part->address ||
      size > part->size) {
    char text[64];
    snprintf(text, sizeof(text), "no core dump (%s)\n", esp_err_to_name(found));
    return reply(req, "404 Not Found", text);
  }
  char *buf = malloc(CHUNK_BYTES);
  if (buf == NULL) {
    return reply(req, "500 Internal Server Error", "out of memory\n");
  }
  httpd_resp_set_type(req, "application/octet-stream");
  size_t offset = addr - part->address;
  esp_err_t err = ESP_OK;
  while (err == ESP_OK && size > 0) {
    const size_t n = (size < CHUNK_BYTES) ? size : CHUNK_BYTES;
    err = esp_partition_read(part, offset, buf, n);
    if (err == ESP_OK) {
      err = httpd_resp_send_chunk(req, buf, (ssize_t)n);
    }
    offset += n;
    size -= n;
  }
  if (err == ESP_OK) {
    err = httpd_resp_send_chunk(req, NULL, 0);
  }
  free(buf);
  return err;
}

/* --- POST /update ---------------------------------------------------------- */

/* Receives up to want bytes; returns what arrived, or 0 on a broken connection. */
static size_t receive(httpd_req_t *req, char *buf, size_t want)
{
  for (int attempt = 0; attempt < RECV_RETRIES; attempt++) {
    int n = httpd_req_recv(req, buf, want);
    if (n > 0) {
      return (size_t)n;
    }
    if (n != HTTPD_SOCK_ERR_TIMEOUT) {
      break;
    }
  }
  return 0;
}

/*
 * Every flash operation stops both cores of the ESP32-S3, and an image that
 * arrives as fast as the network gives it keeps this task writing for some
 * 20 s without ever waiting: the link with the display was declared lost and
 * the task watchdog restarted the board (finding PRB-137; read in the code,
 * not yet measured: the idle task of the core of this task never runs).
 * After each block the task waits as long as the block took to write: the
 * flash never takes more than half of the time, whatever the pace of the
 * sender.
 */
#define UPDATE_REST_MIN_MS 20
#define UPDATE_REST_MAX_MS 500

static void rest_after_write(int64_t began_us)
{
  int64_t ms = (esp_timer_get_time() - began_us) / 1000;
  if (ms < UPDATE_REST_MIN_MS) {
    ms = UPDATE_REST_MIN_MS;
  } else if (ms > UPDATE_REST_MAX_MS) {
    ms = UPDATE_REST_MAX_MS;
  }
  vTaskDelay(pdMS_TO_TICKS((uint32_t)ms));
}

/* The project name every Arduino build of the current firmware carries. */
#define CURRENT_FW_PROJECT "arduino-lib-builder"

/*
 * true if the request asks, on purpose, to go back to the current firmware:
 * POST /update?image=current. Without it only this project is taken.
 */
static bool asks_current_firmware(httpd_req_t *req)
{
  char query[32];
  char value[12];
  return httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
         httpd_query_key_value(query, "image", value, sizeof(value)) == ESP_OK &&
         strcmp(value, "current") == 0;
}

/*
 * true if the start of the image is an application of this same project or,
 * when asked for, of the current firmware. The two boards of the current
 * firmware share the project name, so the flash size the image was built for
 * must be the one of this board (motherBoard 8 MB, display 16 MB).
 */
static bool image_accepted(const char *image, size_t len, bool current_firmware)
{
  if (len < APP_DESC_END || (uint8_t)image[0] != ESP_IMAGE_HEADER_MAGIC) {
    return false;
  }
  esp_app_desc_t desc;
  memcpy(&desc, image + APP_DESC_OFFSET, sizeof(desc));
  if (desc.magic_word != ESP_APP_DESC_MAGIC_WORD) {
    return false;
  }
  if (current_firmware) {
    esp_image_header_t mine;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running == NULL || esp_partition_read(running, 0, &mine, sizeof(mine)) != ESP_OK) {
      return false;
    }
    esp_image_header_t theirs;
    memcpy(&theirs, image, sizeof(theirs));
    return theirs.spi_size == mine.spi_size &&
           strncmp(desc.project_name, CURRENT_FW_PROJECT, sizeof(desc.project_name)) == 0;
  }
  return strncmp(desc.project_name, esp_app_get_description()->project_name,
                 sizeof(desc.project_name)) == 0;
}

static esp_err_t update_post(httpd_req_t *req)
{
  if (!authorized(req)) {
    return ESP_OK;
  }
  const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
  const size_t total = req->content_len;
  if (target == NULL) {
    return reply(req, "500 Internal Server Error", "no partition to update\n");
  }
  if (total < APP_DESC_END || total > target->size) {
    return reply(req, "400 Bad Request", "the body must be one firmware image (.bin)\n");
  }
  char *buf = malloc(CHUNK_BYTES);
  if (buf == NULL) {
    return reply(req, "500 Internal Server Error", "out of memory\n");
  }

  const char *failure = NULL;
  const char *status = "500 Internal Server Error";
  esp_ota_handle_t ota = 0;
  bool begun = false;
  size_t done = 0;

  /* The first block must hold the application description, to check it. */
  size_t have = 0;
  while (have < APP_DESC_END) {
    size_t n = receive(req, buf + have, CHUNK_BYTES - have);
    if (n == 0) {
      failure = "connection lost\n";
      break;
    }
    have += n;
  }
  if (failure == NULL && !image_accepted(buf, have, asks_current_firmware(req))) {
    failure = "not a firmware image of this board\n";
    status = "400 Bad Request";
  }
  if (failure == NULL) {
    ESP_LOGW(TAG, "update: %u bytes into partition %s", (unsigned)total, target->label);
    if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &ota) == ESP_OK) {
      begun = true;
    } else {
      failure = "could not start the update\n";
    }
  }
  while (failure == NULL) {
    const int64_t began_us = esp_timer_get_time();
    if (esp_ota_write(ota, buf, have) != ESP_OK) {
      failure = "flash write failed\n";
      break;
    }
    rest_after_write(began_us);
    done += have;
    if (done >= total) {
      break;
    }
    size_t want = (total - done < CHUNK_BYTES) ? total - done : CHUNK_BYTES;
    have = receive(req, buf, want);
    if (have == 0) {
      failure = "connection lost\n";
    }
  }
  free(buf);

  if (failure == NULL) {
    begun = false; /* esp_ota_end() releases the handle whatever it returns */
    if (esp_ota_end(ota) != ESP_OK) {
      failure = "the image did not pass its integrity check\n";
    } else if (esp_ota_set_boot_partition(target) != ESP_OK) {
      failure = "could not select the new image\n";
    }
  }
  if (failure != NULL) {
    if (begun) {
      esp_ota_abort(ota);
    }
    ESP_LOGE(TAG, "update failed: %s", failure);
    return reply(req, status, failure);
  }

  ESP_LOGW(TAG, "update written, restarting");
  reply(req, "200 OK", "OK, restarting\n");
  restart_soon();
  return ESP_OK;
}

/* --- POST /restart --------------------------------------------------------- */

static esp_err_t restart_post(httpd_req_t *req)
{
  if (!authorized(req)) {
    return ESP_OK;
  }
  ESP_LOGW(TAG, "restart asked over HTTP");
  reply(req, "200 OK", "OK, restarting\n");
  restart_soon();
  return ESP_OK;
}

/* --- POST /debug/inject, /debug/sim and /debug/act -------------------------- */

#define INJECT_MAX 255

/* Hands the body, one line, to `take`. */
static esp_err_t line_post(httpd_req_t *req, bool (*take)(const char *line))
{
  if (!authorized(req)) {
    return ESP_OK;
  }
  if (take == NULL) {
    return reply(req, "404 Not Found", "this board does not take that\n");
  }
  if (req->content_len == 0 || req->content_len > INJECT_MAX) {
    return reply(req, "400 Bad Request", "the body must be one line of 1 to 255 characters\n");
  }
  char line[INJECT_MAX + 1];
  size_t have = 0;
  while (have < req->content_len) {
    size_t n = receive(req, line + have, req->content_len - have);
    if (n == 0) {
      return reply(req, "400 Bad Request", "connection lost\n");
    }
    have += n;
  }
  line[have] = '\0';
  /* A trailing line feed, as curl --data-binary @file leaves it, is not part
   * of the line. */
  while (have > 0 && (line[have - 1] == '\n' || line[have - 1] == '\r')) {
    line[--have] = '\0';
  }
  if (have == 0 || !take(line)) {
    return reply(req, "400 Bad Request", "line not taken\n");
  }
  return reply(req, "200 OK", "OK\n");
}

static esp_err_t inject_post(httpd_req_t *req)
{
  return line_post(req, s_config.inject_line);
}

static esp_err_t sim_post(httpd_req_t *req)
{
  return line_post(req, s_config.sim_line);
}

static esp_err_t act_post(httpd_req_t *req)
{
  return line_post(req, s_config.act_line);
}

static void put_le16(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}

static void put_le32(uint8_t *p, uint32_t v)
{
  put_le16(p, v);
  put_le16(p + 2, v >> 16);
}

/* GET /debug/screenshot: the copy of the screen the board hands over, sent
 * as a top-down 16-bit BMP with RGB565 bit fields, rows in chunks straight
 * from the copy (no second buffer). */
static esp_err_t screenshot_get(httpd_req_t *req)
{
  if (!authorized(req)) {
    return ESP_OK;
  }
  if (s_config.screen_grab == NULL) {
    return reply(req, "404 Not Found", "this board has no screen\n");
  }
  int w = 0;
  int h = 0;
  const uint16_t *px = s_config.screen_grab(&w, &h);
  if (px == NULL || w <= 0 || h <= 0 || (w % 2) != 0) {
    return reply(req, "503 Service Unavailable", "screen not available\n");
  }
  enum { HEADER_BYTES = 14 + 40 + 12 };
  const uint32_t row_bytes = (uint32_t)w * 2u; /* w even: rows already 4-byte aligned */
  const uint32_t image_bytes = row_bytes * (uint32_t)h;
  uint8_t hdr[HEADER_BYTES] = {0};
  hdr[0] = 'B';
  hdr[1] = 'M';
  put_le32(hdr + 2, HEADER_BYTES + image_bytes);
  put_le32(hdr + 10, HEADER_BYTES);
  put_le32(hdr + 14, 40);
  put_le32(hdr + 18, (uint32_t)w);
  put_le32(hdr + 22, (uint32_t)(-h)); /* negative height: top row first */
  put_le16(hdr + 26, 1);
  put_le16(hdr + 28, 16);
  put_le32(hdr + 30, 3); /* BI_BITFIELDS */
  put_le32(hdr + 34, image_bytes);
  put_le32(hdr + 54, 0xF800); /* red */
  put_le32(hdr + 58, 0x07E0); /* green */
  put_le32(hdr + 62, 0x001F); /* blue */

  httpd_resp_set_type(req, "image/bmp");
  esp_err_t err = httpd_resp_send_chunk(req, (const char *)hdr, sizeof(hdr));
  const int rows_per_chunk = 8;
  for (int y = 0; err == ESP_OK && y < h; y += rows_per_chunk) {
    const int rows = (h - y < rows_per_chunk) ? h - y : rows_per_chunk;
    err = httpd_resp_send_chunk(req, (const char *)(px + (size_t)y * (size_t)w),
                                (ssize_t)(row_bytes * (uint32_t)rows));
  }
  if (err == ESP_OK) {
    err = httpd_resp_send_chunk(req, NULL, 0);
  }
  return err;
}

bool bench_http_start(const incunest_dc_bench_config_t *config)
{
  s_config = *config;

  /* The committed tree carries no password: without one set in the local
   * sdkconfig, the server would hand firmware update and actuator orders to
   * anyone on the network who knows the public default. */
  if (CONFIG_INCUNEST_DC_BENCH_HTTP_PASSWORD[0] == '\0' ||
      strcmp(CONFIG_INCUNEST_DC_BENCH_HTTP_PASSWORD, "changeme") == 0) {
    ESP_LOGE(TAG, "no bench HTTP password set (CONFIG_INCUNEST_DC_BENCH_HTTP_PASSWORD in the "
                  "local sdkconfig): HTTP server off");
    return false;
  }

  char plain[sizeof(CONFIG_INCUNEST_DC_BENCH_HTTP_USER) +
             sizeof(CONFIG_INCUNEST_DC_BENCH_HTTP_PASSWORD)];
  snprintf(plain, sizeof(plain), "%s:%s", CONFIG_INCUNEST_DC_BENCH_HTTP_USER,
           CONFIG_INCUNEST_DC_BENCH_HTTP_PASSWORD);
  strcpy(s_authorization, "Basic ");
  base64_encode(plain, s_authorization + 6, sizeof(s_authorization) - 6);

  httpd_config_t http = HTTPD_DEFAULT_CONFIG();
  http.stack_size = 6144; /* the update handler writes to flash and logs */
  http.lru_purge_enable = true;
  http.max_uri_handlers = 12; /* 9 routes today; the default (8) is already full */
  http.recv_wait_timeout = 10;
  httpd_handle_t server = NULL;
  if (httpd_start(&server, &http) != ESP_OK) {
    return false;
  }

  static const httpd_uri_t routes[] = {
      {.uri = "/debug/state", .method = HTTP_GET, .handler = state_get},
      {.uri = "/debug/log", .method = HTTP_GET, .handler = log_get},
      {.uri = "/debug/coredump", .method = HTTP_GET, .handler = coredump_get},
      {.uri = "/update", .method = HTTP_POST, .handler = update_post},
      {.uri = "/restart", .method = HTTP_POST, .handler = restart_post},
      {.uri = "/debug/inject", .method = HTTP_POST, .handler = inject_post},
      {.uri = "/debug/sim", .method = HTTP_POST, .handler = sim_post},
      {.uri = "/debug/act", .method = HTTP_POST, .handler = act_post},
      {.uri = "/debug/screenshot", .method = HTTP_GET, .handler = screenshot_get},
  };
  for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
    httpd_register_uri_handler(server, &routes[i]);
  }
  return true;
}

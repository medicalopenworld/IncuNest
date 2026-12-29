#pragma once
/*
 * Firmware update over ThingsBoard (E1.3 step 5), the part with ESP-IDF:
 * MQTT topics, the OTA partition and the SHA-256 of the image. The protocol
 * and its decisions are tb_ota.h (incunest_dc_net), tested on a PC.
 *
 * Every image is checked three times before it is set to boot: the first
 * chunk must be an image of this project, the SHA-256 must be the one
 * ThingsBoard gives, and esp_ota_end() checks the image and, with
 * CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT, its signature (decision 8 of the
 * E1.3 plan). As the current firmware, the unit does not restart: the image
 * starts on the next start-up, or with the remote restart, which refuses
 * while a therapy is on.
 *
 * All calls but tbOtaOnMqttData() come from the ThingsBoard client task.
 */
#include <stdint.h>

#include "mqtt_client.h"

struct TbOtaStatus {
  const char *state;        // idle, waits_wifi, waits_therapy, downloading, written (waits for a
                            // start-up), failed
  char version[40];         // the image assigned, if any
  uint32_t chunk;           // next chunk
  uint32_t chunks;
  uint32_t downloads;       // downloads begun
  uint32_t failures;
  char last_error[32];
  uint32_t dropped;         // messages lost: in pieces, too long, or the queue full
};

bool tbOtaInit(void);
// From the MQTT event handler: true if the message was for the update.
bool tbOtaOnMqttData(const esp_mqtt_event_t *e);
void tbOtaConnected(esp_mqtt_client_handle_t c);
void tbOtaDisconnected(void);
// may_download false (over the 2G): an image assigned is noted, state
// "waits_wifi", and downloaded on the next connection over WiFi.
// therapy_ordered (finding PRB-129): the display orders a control or the
// phototherapy on. Nothing is downloaded or written to the flash meanwhile:
// an image assigned is noted, state "waits_therapy", a download in course is
// dropped, and it is all asked for again when the therapy ends. An image
// already written still starts on the next start-up, whatever its cause.
void tbOtaStep(esp_mqtt_client_handle_t c, uint32_t now_ms, bool may_download, bool therapy_ordered);
// RPC checkOta: ask for the fw_* attributes again.
void tbOtaCheckNow(void);
TbOtaStatus tbOtaStatus(void);
// The title of this board in ThingsBoard, as the current firmware
// (CURRENT_FIRMWARE_TITLE), and the version it reports ("DC-<version>").
const char *tbOtaTitle(void);
const char *tbOtaVersion(void);

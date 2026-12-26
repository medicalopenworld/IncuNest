#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Cuándo capturar un snapshot PPG y cómo trocear su envío a ThingsBoard.
//
// Por qué trocear: el snapshot son 400 muestras, ~23 KB de JSON. Mandado de
// una vez, en banco (2026-09-23, WiFi) el envío se atascó dos de tres veces:
// WiFiClient::write() devolvía EAGAIN una vez por segundo durante ~30 s, se
// caía el enlace (BEACON_TIMEOUT) y no llegaba ni un punto. En trozos, uno
// por vuelta de la tarea, tb_wifi.loop() sigue corriendo entre medias y el
// TCP tiene tiempo de vaciarse.
//
// Lógica pura a propósito, como wifi_dwell, para que se pruebe en el PC con
// Unity. El que publica es system/ppg_snapshot.cpp de la placa.
//
// The JSON of a chunk is written here, character by character, as the
// ArduinoJson library wrote it until it was taken out of IncuNest-DC
// (json_number_text.h): ThingsBoard receives the same text as before.

// Muestras por trozo. Lo que manda es que el JSON del trozo quepa ENTERO en el
// buffer del cliente MQTT (MAX_MESSAGE_SIZE, 1024 B, con topic y cabecera).
// Si no cabe, la librería lo manda en streaming por un BufferingPrint de 64 B
// (ThingsBoard.h, Serialize_Json): una escritura TLS y un segmento TCP por
// cada 64 B. Así salía el snapshot de una pieza (~360 escrituras seguidas),
// y eso es lo que llenaba la cola de envío de lwIP (EAGAIN) y lo hacía ir a
// ~400 B/s. Con 25 muestras (~1,5 KB) seguía pasando. Con 12 (~800 B, cada
// punto ~65 B: {"ts":1790199201020,"values":{"PPG_snapshot_v1":-1.2345679e-05}})
// va de una vez. 34 trozos por snapshot.
#define PPG_SNAPSHOT_CHUNK_SAMPLES 12

// Tope del JSON de un trozo: MAX_MESSAGE_SIZE (1024) menos topic
// ("v1/devices/me/telemetry", 23 B) y cabecera MQTT, con margen. Lo comprueba
// un test de host con el peor caso, y un static_assert contra MAX_MESSAGE_SIZE
// en PpgSnapshotPublish.cpp.
#define PPG_SNAPSHOT_CHUNK_JSON_BUDGET 900

// Pausa mínima entre trozos por WiFi. La tarea da vuelta cada 50 ms
// (OTA_TASK_PERIOD_MS); sin esto los trozos saldrían casi seguidos.
#define PPG_SNAPSHOT_CHUNK_GAP_MS 250

// Un envío que no termina en este tiempo se abandona y suelta el snapshot. El
// caso real: se cae el WiFi a mitad y entra el GPRS, que no puede continuar
// un envío que no es suyo. Sin esto el slot quedaría reclamado para siempre y
// no se volvería a capturar nunca.
#define PPG_SNAPSHOT_PUBLISH_TIMEOUT_MS (2UL * 60UL * 1000UL)

// Captura automática: una cada intervalo mientras haya señal, y si no la hay
// (sin sonda o rsqi == 0), reintento corto en vez de esperar otro intervalo
// entero. Si no, poner el dedo justo después de un intento fallido costaba
// esperar el intervalo completo.
#define PPG_SNAPSHOT_AUTO_RETRY_MS (10UL * 1000UL)

// Fin (exclusivo) del trozo que empieza en `next`, sin pasarse de `n`.
uint16_t ppg_chunk_end(uint16_t next, uint16_t n, uint16_t chunk);

// Timestamp de la muestra i de n: la última es `lastMs` y el resto retrocede
// en pasos de stepMs — el orden temporal real de la captura.
uint64_t ppg_sample_ts_ms(uint64_t lastMs, uint16_t n, uint16_t i,
                          uint32_t stepMs);

// Writes into `out` the JSON of the chunk that starts at `next`: an array of
// at most PPG_SNAPSHOT_CHUNK_SAMPLES points
// {"ts":..,"values":{"PPG_snapshot_v1":..}}, with its end. `samples` are the
// n samples of the snapshot; `*end` receives where the chunk ends. Returns
// the length of the text, or 0 if it does not fit in `len` (`out` then holds
// an empty string; `*end` is set all the same). A sample that is not a finite
// number is written as null.
size_t ppg_chunk_to_json(char *out, size_t len, const float *samples,
                         uint16_t next, uint16_t n, uint64_t lastMs,
                         uint32_t stepMs, uint16_t *end);

// true si han pasado al menos `interval` ms desde `since`. Correcto al dar la
// vuelta millis() (uint32_t, ~49 días).
bool ppg_elapsed(uint32_t now, uint32_t since, uint32_t interval);

struct PpgAutoCapture {
  uint32_t lastTryMs;
  uint32_t lastStartMs;
  bool everTried;
  bool everStarted;
};

// ¿Toca intentar una captura automática? El primer intento es inmediato (no
// se espera un intervalo desde el arranque); tras una captura, `intervalMs`;
// tras un intento sin señal, `retryMs`.
bool ppg_autocapture_due(const PpgAutoCapture *st, uint32_t now,
                         uint32_t intervalMs, uint32_t retryMs);

// Anota un intento. `started` = la captura arrancó (o ya había una en curso).
void ppg_autocapture_record(PpgAutoCapture *st, uint32_t now, bool started);

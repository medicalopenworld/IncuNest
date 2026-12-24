#pragma once

// Decide, al arrancar la tarea GPRS, si esta sesion se queda sin 2G segun el
// motivo del ultimo reinicio. Separado del hardware para poder probarlo en host.
//
// Historia. Desde 2845601e (2025-04, "Fixed reset behaviour") initGPRS() se
// borraba a si misma (vTaskDelete) tras ESP_RST_SW, ESP_RST_PANIC y los tres
// watchdogs, y sumaba uno al contador NVS diag/gprs_kill. La intencion probable
// era cortar un bucle de caidas provocado por la propia tarea GPRS: si el codigo
// del modem tumba la placa, que el siguiente arranque no lo vuelva a ejecutar.
//
// Pero ESP_RST_SW no es una caida: es lo que deja CUALQUIER reinicio
// deliberado (ESP.restart()/esp_restart()):
//   - el RPC `restart` de ThingsBoard (rpc_restart_cb, GPRS.cpp), que es el
//     paso que aplica una OTA ya descargada, porque la imagen solo entra en el
//     siguiente arranque;
//   - el reinicio tras una subida local por WiFi (Wifi_OTA.cpp);
//   - el reinicio por heap critico (DriveUpload.cpp).
// Con eso, un `restart` enviado POR 2G cortaba el unico enlace de la unidad
// hasta que alguien la apagaba a mano. Campo, unidad 353 (V18), 2026-11-27:
// descargo 18.68.2 por 2G, recibio `restart`, arranco 18.68.2 y no volvio a
// conectar en tres dias; gprs_kill 52 -> 53 solo se vio tras el apagado manual
// del 2026-11-30 (boot_count 270 -> 271).
//
// Politica ahora: solo las caidas (PANIC y los watchdogs) apagan el 2G durante
// la sesion. Un reinicio por software, encendido, reset externo, brownout o
// motivo desconocido arranca el modem con normalidad.
//
// Test de regresion: motherBoard/test/test_gprs_boot_policy.

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Mismos valores que esp_reset_reason_t (esp_system.h). Copia propia para que
// el host compile sin el IDF; GPRS.cpp comprueba con static_assert que siguen
// coincidiendo.
typedef enum {
  GPRS_BOOT_RST_UNKNOWN = 0,
  GPRS_BOOT_RST_POWERON = 1,
  GPRS_BOOT_RST_EXT = 2,
  GPRS_BOOT_RST_SW = 3,
  GPRS_BOOT_RST_PANIC = 4,
  GPRS_BOOT_RST_INT_WDT = 5,
  GPRS_BOOT_RST_TASK_WDT = 6,
  GPRS_BOOT_RST_WDT = 7,
  GPRS_BOOT_RST_DEEPSLEEP = 8,
  GPRS_BOOT_RST_BROWNOUT = 9,
  GPRS_BOOT_RST_SDIO = 10,
} GprsBootResetReason;

// true = no arrancar la tarea GPRS en esta sesion (se borra y suma gprs_kill).
// `reset_reason` es el valor de esp_reset_reason().
bool gprs_boot_policy_disable_gprs(int reset_reason);

#ifdef __cplusplus
} // extern "C"
#endif

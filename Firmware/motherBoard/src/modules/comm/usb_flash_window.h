#pragma once

// Ventana de grabacion por USB nativo sin pulsar BOOT.
//
// IO19/IO20 son el USB nativo del chip, pero el firmware los reclama al
// arrancar: primero como I2C2 (initI2C()) y luego, si no hay sensores en ese
// bus, como host USB de la SensorBoard. Desde ese momento el PC deja de ver la
// placa y esptool no puede pasarla a modo descarga: habia que pulsar BOOT.
//
// Antes de reclamar los pines se mira si al otro lado hay un PC. Un host USB
// manda una trama SOF cada 1 ms y el periferico USB-Serial/JTAG las numera; la
// SensorBoard es un dispositivo y la placa de sensores es I2C: ninguna de las
// dos las manda. Si hay host, el arranque espera un tiempo LIMITADO con el
// puerto libre, y el flasher reinicia el chip en modo descarga. Si nadie lo
// hace, el equipo arranca como siempre.
//
// Solo tras un encendido (ESP_RST_POWERON). Con cualquier otro reinicio no se
// espera: tras grabar, el flasher reinicia la placa con el cable puesto, y si
// el puerto reapareciera la tomaria por una placa nueva y la grabaria otra
// vez. Tampoco se retrasa la recuperacion tras una caida con paciente.
//
// Logica pura: la prueban los tests de host (test/test_usb_flash_window).

#include <stdbool.h>
#include <stdint.h>

// Plazo para ver al PC, en ms desde el arranque (millis()). Windows tarda unas
// decimas en reconocer el cable. Es lo maximo que se alarga un encendido sin PC.
#define USB_FLASH_DETECT_UNTIL_MS 1000u
// Cambios del numero de trama que confirman el host.
#define USB_FLASH_MIN_FRAME_CHANGES 3u
// Tope de la espera con PC: da tiempo a que Windows instale el puerto.
#define USB_FLASH_HOLD_MS 30000u
// Sin tramas durante este tiempo: cable retirado o PC suspendido.
#define USB_FLASH_HOST_LOST_MS 2000u

typedef struct {
  uint16_t lastFrame;
  uint8_t changes;
  bool host;
  uint32_t hostSinceMs;
  uint32_t lastChangeMs;
} UsbFlashWindow;

static inline void usb_flash_window_init(UsbFlashWindow *w, uint32_t nowMs,
                                         uint16_t frame) {
  w->lastFrame = frame;
  w->changes = 0;
  w->host = false;
  w->hostSinceMs = nowMs;
  w->lastChangeMs = nowMs;
}

// Devuelve true mientras haya que seguir esperando con el puerto libre.
static inline bool usb_flash_window_wait(UsbFlashWindow *w, uint32_t nowMs,
                                         uint16_t frame) {
  if (frame != w->lastFrame) {
    w->lastFrame = frame;
    w->lastChangeMs = nowMs;
    if (!w->host && ++w->changes >= USB_FLASH_MIN_FRAME_CHANGES) {
      w->host = true;
      w->hostSinceMs = nowMs;
    }
  }
  if (!w->host)
    return nowMs < USB_FLASH_DETECT_UNTIL_MS;
  return (nowMs - w->hostSinceMs) < USB_FLASH_HOLD_MS &&
         (nowMs - w->lastChangeMs) < USB_FLASH_HOST_LOST_MS;
}

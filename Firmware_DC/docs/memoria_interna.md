# Memoria interna libre — medidas

La memoria interna del ESP32-S3 es el recurso escaso de este firmware: el
intento anterior de quitar Arduino se paró con unos 11 KB libres con WiFi, 2G y
MQTT con TLS a la vez, en una placa sin PSRAM. Aquí se anota la medida en cada
paso, desde el primer arranque.

Cómo se mide: `incunest_dc_mem_log()` (componente `incunest_dc_diag`) escribe
una línea `MEM` al arrancar y cada 10 s. «Interna» es
`MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`; la PSRAM se da aparte. «Mínimo» es el
valor más bajo visto desde el arranque. Todo en bytes.

Placa: V19 `10:BD:A3:53:74:50` (ESP32-S3-WROOM-1-N8R2, 2 MB de PSRAM),
alimentada solo por USB (J14).

| Fecha | Firmware | Estado | Interna libre | Bloque mayor | Mínimo | PSRAM libre |
|---|---|---|---:|---:|---:|---:|
| 2026-12-11 | bb2d64cc (175 KB) | Arranque de la placa, sin WiFi en el binario | 389 083 | 294 912 | 389 083 | 2 095 116 |
| 2026-12-11 | WiFi de banco (845 KB) | Al entrar en `app_main`, WiFi sin iniciar | 330 131 | 233 472 | 330 131 | 2 078 576 |
| 2026-12-11 | WiFi de banco (845 KB) | WiFi conectado y servidor HTTP en marcha, en reposo | 241 595 | 163 840 | 236 911 | 2 012 180 |

Lectura:

- Enlazar la pila WiFi cuesta unos 59 KB de memoria interna antes de usarla
  (datos estáticos y código en RAM).
- Iniciar el WiFi y el servidor HTTP cuesta otros 89 KB, con
  `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y` (los búferes de WiFi y lwIP van
  primero a la PSRAM: 66 KB de PSRAM en uso).
- Quedan unos 240 KB internos con WiFi. Faltan por sumar el 2G (PPP), MQTT con
  TLS y toda la función clínica: es la medida del entregable E3.

Sin medir todavía: el efecto de `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP` (con y
sin), y la memoria durante una actualización por WiFi.

## Otras medidas del primer arranque (2026-12-11)

- **Tiempo hasta enclavar la alimentación** (`PWR_EN` en alto, primera línea de
  `app_main`), contado desde el cargador: 715 ms con el binario de 175 KB y
  832-849 ms con el de 845 KB. De ese tiempo, unos 420 ms son la prueba de la
  PSRAM que hace ESP-IDF antes de `app_main` (medido en el registro). El
  aumento con el tamaño del binario encaja con la comprobación de la imagen
  que hace el cargador, pero no está verificado. Mientras tanto la placa solo
  sigue encendida si el pulsador sigue apretado. Pendiente de decidir si se enclava antes (desde el cargador).
- **Unirse al hotspot:** 2,2 s desde el reinicio hasta tener dirección IP.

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
| 2026-12-13 | 7c17604f (976 704 bytes) | E1.2 hasta B1: sensores, enlace con la pantalla, alarmas y control del ventilador, con el WiFi de banco, en reposo 2 min después de un arranque en frío | 191 531 | 118 784 | 191 455 | 2 006 092 |
| 2026-12-14 | 09488085 (985 984 bytes) | E1.2 hasta B2: lo anterior más el calefactor (lazos, rampa, prueba de arranque), con el WiFi de banco, en reposo 10 min después de un reinicio en caliente | 193 415 | 116 736 | 188 891 | 2 006 196 |
| 2026-12-13 | B3 con la confirmación de humedad (989 120 bytes) | E1.2 hasta B3: lo anterior más el humidificador, con el WiFi de banco, 4 min después de grabar y tras regular la humedad desde la pantalla | 192 923 | 116 736 | 188 747 | 1 999 952 |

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
- **Unirse al hotspot:** 2,2 s desde el reinicio hasta tener dirección IP. En
  dos de los reinicios por software con 12 V tardó 15 s (primer intento
  rechazado con motivo 2 y después 205); sin investigar.
- **Arranque con 12 V:** la placa arranca sola al conectar la fuente, sin
  pulsador (motivo de reinicio 1). En ese arranque en frío el ADS1110 no
  respondió al sondeo hecho unos 16 ms después de encender el raíl de 5 V; en
  los reinicios por software responde al instante. El arranque espera ahora a
  que responda (hasta 500 ms) y escribe el tiempo: **55 ms en frío** (el
  firmware actual espera 10 ms fijos en ese punto).
- **Valores con 12 V por J9, sin actuadores:** 12,08 V y 0,24-0,26 A en el
  raíl de sistema; 4,99 V en el raíl de 5 V; calefactor, ventilador y
  fototerapia a 0 V; cargador identificado (0x40, 0xD5), sin fuente en J11.
- **Sonda de piel y sensor de aire (12 V, todo enchufado):** sonda de piel
  1378 mV, 2777 Ω, 20,7 °C sin calibrar; sensor de aire 19,3 °C y 54,8 % de
  humedad. En el bus de J14 solo responde el SHTC3 (0x70): la placa de
  sensores del banco no lleva STS35, así que no hay temperatura redundante.
- **Memoria con todo lo anterior en marcha:** 237 KB internos libres
  (mínimo 235 KB).
- **Con el enlace de la pantalla y la tarea de sensores** (dos tareas de
  4 KB de pila y la UART con 2 KB de recepción): 225 KB internos libres.
- **Enlace con la pantalla (HMI 4.15.2, firmware actual):** la pantalla se oye
  desde el primer segundo, adopta la hora de su reloj (fuente 2) y su estado
  de depuración muestra aire 19,4 °C, piel 20,9 °C, humedad 54 %, enlace sin
  pérdida y versión de placa `DC-0.1.0`.

## Pantalla (CrowPanel 7.0, 98:88:E0:11:CC:64), 2026-12-11

Primera grabación del firmware de `Firmware_DC/Display_HMI` (commit d0eb09e9),
alimentada por USB y sin el cable de la placa base. Cargador y tabla de
particiones: los que ya llevaba (firmware actual, ESP-IDF 5.3.2).

| Momento | Interna libre | Bloque mayor | PSRAM libre |
|---|---|---|---|
| Al entrar en `app_main` | 273 KB | 172 KB | 8,37 MB |
| Con el panel creado (bounce buffers de 24 líneas) | 186 KB | 98 KB | 7,60 MB |
| En reposo: LVGL, táctil, enlace y WiFi de banco | 93 KB (mínimo 88 KB) | 31 KB | 7,52 MB |

- **El panel cuesta 87 KB de RAM interna** (dos bounce buffers de 38 KB y el
  resto del driver) y 0,77 MB de PSRAM (el framebuffer).
- **El WiFi cuesta otros 93 KB de RAM interna**, con
  `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP` activado. Sin medir todavía con la
  opción quitada.
- **Referencia:** el firmware actual deja entre 24 y 45 KB libres en esta
  misma placa. No son comparables todavía: aquí falta la interfaz de usuario
  real, el reloj, el servidor web completo y el almacenamiento.
- **Tiempos:** panel creado a 1,08 s del reinicio, interfaz en marcha a
  1,21 s, dirección IP a 2,58 s.
- **Táctil:** GT911 en 0x5D, sin fallos de lectura en reposo.
- **Aviso en el arranque:** `esp_core_dump_flash: Core dump data check failed`.
  La partición `coredump` contiene datos del firmware actual, que no son un
  volcado de ESP-IDF 6. Sin consecuencias; se sobrescribe con el primer
  volcado.
- **Con el enlace en marcha** (las dos placas con el firmware de
  `Firmware_DC`, cable puesto, pantalla alimentada por la placa base): 90 KB
  internos libres en la pantalla (mínimo 90 KB) y 225 KB en la placa base. En
  minuto y medio, 33 líneas cada 15 s recibidas en la pantalla y ninguna mal
  formada en ningún sentido; la pantalla muestra aire 20,0 °C, piel 19,9 °C
  (sin calibrar) y humedad 53 %, los mismos valores que da la placa base.
  17 toques contados, sin fallos de lectura del táctil. La placa base cuenta
  como ruido una línea cada 10 s: es el informe de memoria de la pantalla,
  que sale por la misma UART.
- **Actualización por WiFi de la pantalla:** 20 s para 1,31 MB. Mínimo de RAM
  interna libre durante la actualización: 85 KB.
- **Hora:** el reloj de la pantalla marcaba 2 s menos que el PC. Tras
  reiniciar solo la placa base, esta recupera la hora del reloj de la
  pantalla 1 s después de arrancar (fuente 2, huso de 4 cuartos de hora).


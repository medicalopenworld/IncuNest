# E1.3: lista de comprobaciones de banco (borrador)

Lista de la etapa E1.3 «Conectividad por WiFi» de IncuNest-DC, con el mismo
formato que `e1_2_lista_de_comprobaciones.md`. Borrador escrito el
2026-12-14 a partir del plan aprobado (`e1_3_plan_wifi.md`, en la carpeta de
notas compartidas) y de lo probado en la V19 del banco; pendiente de revisión.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad
llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un
peligro (*hazard*; antes P-nn), SWR-nn un requisito de seguridad del software
(*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*;
antes H-nnn). El historial de git, los PR ya fusionados y los documentos
anteriores a esa fecha usan las siglas antiguas.

Columnas: **ID**, **qué se comprueba**, **cómo**, **esperado**, **fuente**
(código o documento que lo fija), **necesita** (lo que hace falta en el
banco) y **estado** (✅ probado, 🟡 en parte, ⬜ sin hacer).

## W. Gestor de WiFi (paso 1)

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|----|------------------|------|----------|--------|----------|--------|
| E13-W-01 | Se une a la red guardada al arrancar | Reiniciar la placa | Unida en pocos segundos, `net.up`, barras en `CTRL,STATE` | `wifi_manager.cpp`, `wifi_policy.h` | Zona WiFi del PC | ✅ 2026-12-13: 1,3 s, 4 barras. 2026-12-14: cinco reinicios, unida a los 3 s |
| E13-W-02 | Primer intento fallido tras un reinicio | Reiniciar hasta ver el motivo 2 | Segundo intento a los 2 s del fallo, no a los 30 s | `WifiRetry` (reintentos rápidos) | — | ✅ 2026-12-14: motivo 2 en el primer intento, unida a los 8 s del arranque |
| E13-W-03 | Red de la pantalla que no existe | `POST /debug/inject` con `HMI,WIFI` de una red inventada | Tres intentos (0, 2 y 5 s tras cada fallo), luego vuelve a la guardada; la guardada no se toca | `WifiCredSelector`, `WifiRetry` | — | ✅ 2026-12-14: vuelve en 43 s (88-91 s antes de los reintentos rápidos) |
| E13-W-04 | Red desde el teclado de la pantalla | Escribir la red en la pantalla y pulsar Connect | La placa la recibe, se une, la guarda en `mb_wifi`; la contraseña no sale en el log | `CommTask.cpp` (`HMI,WIFI`), PRB-84 | Alex delante | ✅ 2026-12-13, con Alex (el botón Connect solo se ve 5 s tras Disconnect: PRB-84) |
| E13-W-05 | Red de la pantalla sin red guardada | Placa sin `mb_wifi`, red de la pantalla que aún no existe | Se sigue intentando cada 30 s, no se descarta | `WifiCredSelector::next()` | Placa sin red guardada | 🟡 probado en el PC; sin probar en la placa |
| E13-W-06 | Una dirección tardía de la red que se deja no guarda la red nueva | — | Solo se guarda la red cuyo SSID es el del punto de acceso unido | `WifiCredSelector::joined()` | — | 🟡 probado en el PC (la carrera es muy estrecha para provocarla) |
| E13-W-07 | Caída larga de la zona WiFi | Apagar la zona WiFi unos 5 min y encenderla | Sin reinicios; reintenta cada 30 s tras dos rápidos y vuelve sola | `WifiRetry` | Alex (apagar la zona) | ⬜ |
| E13-W-08 | Tormenta de rechazos | — | Se asienta en un intento cada 30 s | `WifiRetry` | — | 🟡 probado en el PC |
| E13-W-09 | Memoria interna y pila | `/debug/state` → `net.stack_free`, memoria libre | Pila de la tarea de red con margen; memoria interna anotada | `docs/memoria_interna.md` | — | ✅ 2026-12-13: unos 4 kB de pila libres, 121,6 kB internos libres |

## T. Hora y huso (paso 2)

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|----|------------------|------|----------|--------|----------|--------|
| E13-T-01 | Hora por SNTP | Arrancar con red | Hora NTP (rango 3) en la placa y en la pantalla; el SNTP no fija el reloj por su cuenta | `wifi_manager.cpp` (`sntp_sync_time`), `time_source` | — | ✅ 2026-12-13: a los 2,5 s |
| E13-T-02 | Huso por IP por HTTPS | Arrancar con red | UTC+1 en Madrid; certificado del servidor comprobado; la IP pública no va al log | `tz_by_ip.h`, `askTimeZone()` | — | ✅ 2026-12-13 y 2026-12-14: 4 cuartos, 1 de 1 |
| E13-T-03 | Respuesta del huso cortada | — | Una respuesta incompleta o un número cortado no se toma | `tzParseWorldTimeOffset`, `esp_http_client_is_complete_data_received` | — | 🟡 probado en el PC |
| E13-T-04 | Memoria del TLS | `tls_internal_peak` en `/debug/state` | mbedTLS en PSRAM; poca RAM interna | `sdkconfig.defaults` | — | ✅ 2026-12-13: 4,5-7,8 kB internos (41 kB sin PSRAM) |
| E13-T-05 | Prioridad de fuentes de hora | Hora manual, NITZ y NTP | MANUAL > NITZ > IP para el huso; NTP por encima del reloj de la pantalla | `tz_source`, `time_source`, PRB-83 | — | 🟡 en el PC; NITZ llega con E1.4 |
| E13-T-06 | Servicio del huso definitivo | — | Decidido y documentado | Plan, decisión 7 | Decisión de Alex | ⬜ (provisional: time.now) |

## U. Imagen nueva y actualización (pasos 1 y 5)

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|----|------------------|------|----------|--------|----------|--------|
| E13-U-01 | Imagen nueva aceptada al llegar a la red | `POST /update` | «new image accepted» en el log | `verifyTask` | — | ✅ 2026-12-14, varias grabaciones |
| E13-U-02 | Imagen nueva sin red | Grabar y apagar la zona WiFi | Vuelve a la imagen anterior a los 120 s | `verifyTask` | Alex (apagar la zona) | ⬜ |
| E13-U-03 | Imagen nueva sin red con terapia | Grabar con el control encendido y sin red | No reinicia mientras una salida pueda estar alimentada; decide al apagarse | `verifyTask`, `outputsMayBeEnergised()` | Alex delante | ⬜ |
| E13-U-04 | Actualización por ThingsBoard con firma | Paquete asignado sólo al equipo de pruebas; imagen firmada, sin firmar y con otra clave | La firmada se escribe y arranca (`fw_state` UPDATED); las otras se rechazan | Plan, paso 5 y decisión 8 | Servidor (sin cifrar por PRB-109) y clave de desarrollo | 🟡 (probado sin cifrar el 2026-12-18) |

## S. Lo que espera a Pablo (pasos 3 a 6)

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|----|------------------|------|----------|--------|----------|--------|
| E13-S-01 | Alta en ThingsBoard | Número de serie de pruebas | El equipo aparece con el nombre de siempre | Plan, paso 3 | Servidor, claves de alta y S/N de pruebas | ⬜ |
| E13-S-02 | MQTT con TLS | Puerto 8883 | Certificado del servidor comprobado; memoria medida | Plan, decisiones 1 y 7 | CA del servidor | ⬜ |
| E13-S-03 | Telemetría, alarmas y atributos | — | Mismas claves y periodos que el firmware actual | `telemetry_keys.h`, `transport_policy.h` | Servidor | ⬜ |
| E13-S-04 | RPC: reinicio remoto, `setWifi`, instantánea PPG | — | El reinicio se niega con terapia en marcha | Plan, paso 4 | Servidor | 🟡 (2026-12-18, sin cifrar por PRB-109: reinicio probado; `capturePPG` → `started` y luego `busy`; instantánea automática y a petición con el dedo en la sonda: 400 puntos en 8 s, de −0,71 a +0,80, enviados en 11,5 s) |
| E13-S-04b | Aviso a la familia | Poner `hand_hold_until` y `family_qr_url` en el equipo de pruebas | `CTRL,FAMILY,1,<url>` a la pantalla; vence a su hora (30 min como mucho; 5 min sin hora de red); un alta lo apaga | Plan, paso 4 | Servidor (PRB-109) y tarjeta de la pantalla | 🟡 (2026-12-18, sin cifrar por PRB-109: aviso de 90 s puesto en IncuNest-386 → mensaje a la pantalla al momento y otro al vencer, a los 91 s; borrar el enlace → mensaje al momento; atributos borrados después. Falta que la pantalla lo dibuje) |
| E13-S-05 | Informe de fallos | Forzar un pánico (`crash=abort 1234`) y el perro guardián de tareas (`crash=task_wdt 1234`) | Motivo, reinicios, tarea del coredump y últimas líneas en `/debug/state` → `crash`; el informe sale a ThingsBoard una vez y borra el coredump | Plan, paso 6 | Servidor (PRB-109) | 🟡 (2026-12-18: informe completo en el banco con PANIC en `esp_timer` y TASK_WDT; envío al servidor sin probar por PRB-109) |

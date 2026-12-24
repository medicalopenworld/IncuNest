# Matriz de transporte — GPRS vs WiFi

Qué se manda, por dónde y cada cuánto.

**La fuente de verdad es código**, no este documento:
`motherBoard/include/config/transport_policy.h`. Ahí se toca; esto lo explica.

Para comprobar que el código y la tabla siguen de acuerdo:

```
cd Firmware/motherBoard && python tools/check_transport_matrix.py
```

---

## 1. Periodos de transmisión

| Qué | GPRS | WiFi | Dónde se toca |
|---|---|---|---|
| Telemetría, actuando | **60 s** | **5 s** | `TX_GPRS_PERIOD_ACTUATING_S` / `TX_WIFI_PUBLISH_MS` |
| Telemetría, solo fototerapia | **180 s** | 5 s | `TX_GPRS_PERIOD_PHOTOTHERAPY_S` |
| Telemetría, en reposo | **3600 s** | 5 s | `TX_GPRS_PERIOD_STANDBY_S` |
| Comprobación de OTA | **10 min** | **1 min** | `TX_GPRS_OTA_CHECK_MS` / `TX_WIFI_OTA_CHECK_MS` |
| Reconexión de red | 10 s | 30 s | `TX_GPRS_RECONNECT_MS` / `TX_WIFI_RECONNECT_MS` |
| Reconexión a ThingsBoard | 30 s | 30 s | `TX_THINGSBOARD_RECONNECT_MS` |
| Triangulación por torre | 30 min | — | `GPRS_TRIANGULATION_INTERVAL` |
| Captura PPG automática | — (apagada) | **5 min** con señal; reintento a 10 s sin ella | `TX_PPG_AUTOCAPTURE_WIFI_MS` / `PPG_SNAPSHOT_AUTO_RETRY_MS` |

**Por qué GPRS es variable y WiFi no.** Por WiFi la red es gratis y no bloquea,
así que cadencia fija de 5 s. Por GPRS cada publicación son datos de pago y una
ráfaga AT que bloquea el módem, así que el periodo se adapta a lo que esté
haciendo la incubadora: 1 min actuando, 3 min en fototerapia, 1 h en reposo.
Los tres son **valores por defecto**: `/config` los sobrescribe en NVS.

**Consecuencia práctica**: un evento de paciente (peso, canguro, alta) puede
tardar hasta una hora en subir si la incubadora está en reposo y solo tiene
GPRS. No se pierde — la cola reintenta y cada evento lleva su propio `ts` —
pero no aparece en el dashboard al instante.

---

## 2. Telemetrías, por grupos

91 claves en total. Se agrupan así:

| Grupo | Claves | GPRS | WiFi | Motivo |
|---|---|:--:|:--:|---|
| **CORE** | 69 | ✅ | ✅ | Constantes vitales, alarmas, actuadores, datos de bebé. Lo clínico. |
| **CELLULAR** | 4 | ✅ | ❌ | `IMEI`, `APN`, `COP`, `CSQ`. Sin sentido físico por WiFi. |
| **DIAG** | 15 (+1 solo V19) | ✅ | ✅ | Por WiFi desde 2026-10-25. Boot count, heap, uptime, resets del HMI, kills del módem; `svc_heater_h`, `svc_fan_h`, `svc_hum_h`, `svc_photo_h` (horas desde servicio); `charger_comm_fault`; `AFE_diag` y `AFE_stalls` (todas las placas) y, solo en la V19, `GSM_power_cycles`. Recuento a confirmar con `tools/check_transport_matrix.py`. |
| **CALIBRATION** | 6 | ✅ | ❌ | Referencias y ajuste fino de los sensores de temperatura. |

Se cambian con un `0`/`1` en `TX_GROUP_<grupo>_<TRANSPORTE>`.

### Cuál de estas divergencias es intencionada y cuál no

**CELLULAR es correcta.** Por WiFi esos campos irían vacíos o rancios.

**DIAG ya va por los dos transportes (2026-10-25); CALIBRATION sigue sin
decidirse.** Los dos bloques de montaje de
telemetría (`addConfigTelemetriesToGPRSJSON` en `GPRS.cpp` y su gemela en
`Wifi_OTA.cpp`) están escritos **dos veces a mano**, y alguien añadió 14 claves
solo a la copia de GPRS. Nada en ellas es específico del transporte: un equipo
conectado por WiFi simplemente no reporta diagnóstico ni calibración.

Están a `0` porque es **lo que hace el firmware hoy**, no porque sea lo
correcto. El código del lado WiFi ya está escrito y compilado en verde con los
flags a `1`; solo hay que decidirlo.

### Antes de encender un grupo: el presupuesto

`GPRS_JSON` y `WIFI_JSON` son `StaticJsonDocument<JSON_OBJECT_SIZE(64)>`
(`THINGSBOARD_FIELDS_AMOUNT` en `main.h`), pero el máximo posible por transporte
son **87 campos**. Al llenarse, **ArduinoJson descarta campos en silencio** — no
hay ninguna llamada a `overflowed()` en el código.

Solo desborda si una publicación concreta pasa de 64 campos, y muchas claves son
condicionales, así que puede que hoy no ocurra nunca. **No está verificado en
hardware.** Encender un grupo acerca el margen, así que conviene resolverlo
antes: subir `THINGSBOARD_FIELDS_AMOUNT` (≈16 bytes de RAM por campo y
documento) o registrar `overflowed()` para saber si está pasando.

---

## 3. Funcionalidades

| Funcionalidad | GPRS | WiFi | Nota |
|---|:--:|:--:|---|
| OTA | ✅ | ✅ | `GPRSCheckOTA()` / `WIFICheckOTA()` |
| Provisioning en ThingsBoard | ✅ | ✅ | |
| Eventos de paciente (cola) | ✅ | ✅ | Peso, canguro, alta |
| Sincronización de hora | ✅ | ✅ | NITZ + `AT+CNTP` / SNTP |
| Triangulación por torre | ✅ | ❌ | No existe equivalente por WiFi |
| Posición aproximada por IP | ❌ | ✅ | Suple a la de torre cuando no hay fix |
| Permanencia en la red WiFi | ❌ | ✅ | Cinco atributos de cliente; una unidad en GPRS no tiene nada que contar |
| Snapshot PPG (RPC `capturePPG`) | ✅ | ✅ | Bajo demanda, ~23 KB por captura en 34 trozos de ~800 B |
| Snapshot PPG, captura automática | ❌ | ✅ | Cada 5 min con sonda y `rsqi==1`. Por GPRS va apagada: ~23 KB × 4/h ≈ 2,2 MB/día de datos de pago |

### La posición tiene dos fuentes y una sola pareja de claves

`tri_latitud`, `tri_longitud` y `tri_accuracy` **no siempre vienen del módem**.
Desde `mb-sim-auto-deactivation`, la clave `loc_source` dice cuál de las dos
fuentes produjo el valor:

| `loc_source` | Fuente | `tri_accuracy` | Cuándo |
|---|---|---|---|
| `gsm` | Triangulación por torres del módem | Lo que reporte el módem | Siempre que haya fix; **manda sobre la otra** |
| `ip` | IP pública, vía ip-api.com | `25000` (25 km, "en esta ciudad") | Solo por WiFi, y solo si no hay fix de torre |

Se reutilizan las mismas claves **a propósito**: así una unidad a la que se le
ha dado de baja la SIM sigue apareciendo en los widgets de mapa que ya existen,
sin editar el cuadro de mando. Lo que cambia es la calidad del dato, y va
declarada en `tri_accuracy` — 25 km no se puede confundir con un fix de torre,
y menos con un GPS.

Por qué existe: al dar de baja la SIM desaparece la **única** fuente de posición
de la flota. El dato sale de la consulta que `ensureWifiTimeZoneSynced()` ya
hacía a diario para la zona horaria, con un `fields=` más largo: ni una petición
nueva, ni un host nuevo, ni otra cadencia. Esa consulta va en **HTTP en claro**
(el nivel gratuito del servicio no tiene TLS), así que la respuesta es
manipulable y se parsea como dato hostil (`modules/util/ip_geoloc.h`): el
resultado llega a esas claves y a nada más — ni al PID, ni a las alarmas, ni a
ningún actuador, ni al reloj. Lo peor que consigue quien la manipule es un punto
mal puesto en un mapa.

Una trampa del guard: la consulta se hace también cuando NITZ ya resolvió la
zona, si además **no hay fix de torre**. Sin eso, una unidad con la SIM recién
dada de baja no tendría posición hasta el siguiente reinicio, porque
`tz_source` conserva el NITZ que ya tenía en RAM.

### Permanencia en la red WiFi: atributos, no telemetría

| Atributo | Qué es |
|---|---|
| `wifi_ssid` | La red asociada, saneada a ASCII imprimible |
| `wifi_is_default` | `true` mientras sea la `WIFI_SSID` compilada, es decir: nadie ha aprovisionado el equipo |
| `wifi_dwell_days` | Días UTC **distintos** con esa red |
| `wifi_dwell_since` | Epoch de la primera asociación con reloj válido; `0` si aún no lo hubo |
| `wifi_dwell_span_d` | Días transcurridos desde ese epoch |

Son **atributos de cliente**: al servidor le interesa el valor actual y no una
serie temporal, y así no consumen del presupuesto de
`THINGSBOARD_FIELDS_AMOUNT` que acota la telemetría. Se publican cuando el
estado cambia y en cada reconexión al broker.

Días **distintos** y no tiempo transcurrido: un equipo embalado y desenchufado
dos semanas tras una sola asociación no acumula nada, y uno enchufado catorce
días sí. Se publican las dos cifras de todas formas, para que el servidor pueda
exigir un recuento *y* un intervalo.

No se publica la contraseña, ni el BSSID, ni un escaneo de las redes vecinas. El
SSID va en claro y no en hash porque la lista de redes propias que mantiene el
operador es una lista de **nombres**, y un SSID lo emite el propio AP en abierto.

Para qué sirven: para que el **servidor** pueda dar de baja la SIM de una unidad
que ya se ha asentado en la red de su hospital. El firmware publica hechos y no
lleva ni el umbral ni la lista de redes — ver la nota operativa en
`thingsboard_dashboards.md` §9.

---

## 4. RPC — la tabla que más sorprende

**Las listas de RPC de los dos transportes son independientes.** Un RPC solo
responde por el transporte donde está registrado; por el otro, ThingsBoard
espera y muestra *"el equipo no respondió"* aunque el equipo aparezca conectado.

| RPC | GPRS | WiFi |
|---|:--:|:--:|
| `restart` | ✅ | ✅ |
| `getDiag` | ✅ | ❌ |
| `setWifi` | ✅ | ✅ |
| `checkOta` | ✅ | ✅ |
| `capturePPG` | ✅ | ✅ |

`checkOta` estaba solo en GPRS y por eso el botón del dashboard fallaba en
equipos por WiFi. Ya está en los dos.

`restart` está en los dos desde motherBoard 18.70.0, con la misma guarda (se
niega con tratamiento activo) y la misma secuencia (display primero, luego la
placa): ver `known_issues.md` #33 y `PROTOCOL.md`, `CTRL,RESTART`.

**Queda un hueco.** `getDiag` no responde por WiFi. Significa que **un RPC
probado en el banco por WiFi puede no responder en campo por GPRS**, y al
revés.

**`wipeBabies` ya no existe por ningún transporte.** Estaba solo en GPRS y se
retiró a propósito: borraba el historial clínico entero de una unidad, y el
código de confirmación (`{"confirm":1234}`) evitaba accidentes pero no
cambiaba quién tenía la capacidad — cualquiera con permiso de RPC sobre el
dispositivo podía dejar sin registros una incubadora en producción sin
acercarse a ella. El borrado se conserva solo por la vía de servicio
`/config,BABY_WIPE,1234` sobre el cable entre placas (`CommTask.cpp`), que
exige acceso físico. No lo vuelvas a añadir a `rpc_callbacks[]` sin una
decisión explícita.

### Atributos compartidos de configuración (`mb-remote-config`)

A diferencia de las RPC, **los atributos compartidos de configuración están en
los dos transportes por construcción**: los dos clientes (`tb` en `GPRS.cpp`,
`tb_wifi` en `Wifi_OTA.cpp`) llaman al mismo cableado
(`modules/config/runtime_config_tb.h`).

| Pieza | GPRS | WiFi |
|---|:--:|:--:|
| Suscripción a cambios en caliente (una vez por cliente) | ✅ | ✅ |
| Petición de valores actuales tras cada conexión (solo aplica un valor nuevo; no pisa un cambio local) | ✅ | ✅ |
| Eco del valor efectivo + `cfg_src_<clave>` como atributo de cliente | ✅ | ✅ |
| Evento de telemetría `cfg_change` por cada cambio | ✅ | ✅ |

**Claves remotas hoy: solo `gprs_act, gprs_photo, gprs_stby`.** Las otras seis
(`air_tmax, skin_tmax, heater_amps, fan_supply_pwm, fan_ctl_pwm, fan_pid_en`)
quedan detrás de `RCFG_REMOTE_SAFETY_PARAMS = 0` mientras el MQTT vaya en claro
(ver `thingsboard_dashboards.md` §11). Coste por GPRS: ~120 B de petición, su
respuesta y hasta ~600 B de eco por conexión.

Las RPC de las dos listas siguen registrándose en cada reconexión, lo que las
duplica en el vector del SDK; la suscripción nueva **no** repite ese defecto
(se hace una vez por cliente). Deuda anotada, no corregida aquí.

### Por qué el snapshot PPG no se veía en ThingsBoard

No era el dashboard ni el envío: **toda la funcionalidad vivía dentro de
`WIFI_TB_OTA()`**, que empieza con `if (WiFi.status() == WL_CONNECTED)`. La
captura automática, la publicación y el RPC `capturePPG` estaban los tres ahí
dentro. En un equipo conectado por GPRS no pasaba nada de PPG: ni siquiera se
capturaba. El módulo de captura funcionaba bien; nadie le pedía nunca nada.

Ahora la publicación es común (`PpgSnapshotPublish.cpp`) y el RPC está en los
dos transportes.

### Y por qué, aun así, no llegaba ni un punto por WiFi (2026-09-23)

Con dedo real y FW 18.49.0, dos de tres capturas no llegaron nunca. En el log
serie, `WiFiClient::write()` daba `errno 11` (EAGAIN) una vez por segundo
durante ~30 s, luego `BEACON_TIMEOUT` y reconexión MQTT. La placa no se
reiniciaba y el heap no estaba corto (~90 KB libres).

La causa estaba en la librería: un payload mayor que el buffer del cliente MQTT
(`MAX_MESSAGE_SIZE`, 1024 B) no se rechaza, se manda **en streaming por un
`BufferingPrint` de 64 B** (`ThingsBoard.h`, `Serialize_Json`). Cada 64 B es una
escritura TLS y un segmento TCP. Los 23 KB del snapshot eran ~360 escrituras
seguidas, que llenaban la cola de segmentos de lwIP (de ahí el EAGAIN) y
dejaban el envío en ~400 B/s: 38–60 s cuando salía.

Ahora el snapshot sale en trozos de 12 muestras (~800 B), que caben en el buffer
y van cada uno en una sola escritura, uno por vuelta de la tarea WiFi con
250 ms entre medias. En banco: **11,9 s** por snapshot, sin un solo `errno`, y
un RPC en mitad del envío contesta en 0,4 s (antes, 408). Un test de host
comprueba que el trozo del peor caso cabe, y un `static_assert` lo ata a
`MAX_MESSAGE_SIZE`.

> Lo mismo le pasa a **toda** publicación mayor de 1024 B, incluida la
> telemetría periódica (~80 claves). No se ha tocado aquí; es la primera
> sospechosa si vuelve a verse EAGAIN.

### Y por qué el botón "Capturar PPG" no hacía nada (fallo distinto)

El botón era un `system.cards.html_card` con un `<script>` inline. **TB no
ejecuta scripts inline** en el HTML de una tarjeta: se sanea al insertarlo. Así
que `capturePpg()` nunca llegaba a existir y el `onclick` moría con un
`ReferenceError` en la consola del navegador, sin ninguna señal en la página.
Y aunque el script se hubiese ejecutado, dentro de un `<script>` suelto `self`
es `window`, no el contexto del widget: `self.ctx.controlApi` era `undefined`.

**Solo los widgets de tipo `rpc` pueden lanzar RPC.** `sendCommand()` comprueba
`rpcEnabled`, que se activa únicamente cuando la suscripción ha resuelto un
`targetDevice`; en una tabla o una gráfica falla con
*"rpc.error.target-device-is-not-set"* antes de salir del navegador.

Ahora los dos botones (`capturePPG` y `checkOta`) son widgets
`system.command_button`, de tipo `rpc`, con `targetDevice` apuntando a
`state_alias`.

### El caso de las credenciales WiFi: RPC con parámetros

La tarjeta de credenciales tenía el mismo `<script>` inline muerto, pero **no
se podía convertir en `command_button`**: ese widget manda un método fijo sin
parámetros de entrada, y aquí hacen falta el SSID y la contraseña que teclea
el usuario.

Solución: el HTML se queda (se renderiza bien; TB solo descarta el `<script>`)
y el disparo pasa a un `headerButton` con acción `custom`, que es donde el JS
sí se ejecuta y recibe `widgetContext`. Como el widget es de tipo `static` y
tampoco resuelve `targetDevice`, el RPC va **por REST** en vez de por
`controlApi`:

```
POST /api/plugins/rpc/twoway/<deviceId>
{"method":"setWifi","params":{"ssid":...,"password":...},"timeout":10000}
```

El `deviceId` sale de `entityId` y, si no está, de
`widgetContext.stateController.getStateParams().entityId`. Si la instancia solo
expone la ruta v2, reintenta contra `/api/rpc/twoway/<deviceId>`.

**Funciona igual por GPRS que por WiFi**: el RPC lo entrega ThingsBoard por la
sesión MQTT que tenga el equipo, sea cual sea. En firmware las dos
implementaciones ya eran equivalentes (misma validación, mismo
`applyWifiCredentials`); lo único que se añadió es una respuesta
`{"status":"ok"|"invalid"}` en ambas, para que el dashboard pueda distinguir
"aplicado" de "rechazado" en vez de no decir nada.

Ni el SSID ni la contraseña se escriben en el log, en ninguno de los dos
transportes.

**Dos detalles que también hacen parecer que no funciona:**

- **La primera captura automática tardaba 15 minutos.** `lastPpgSnapshotAttempt`
  arrancaba en `0`, así que `millis() - 0 > 15 min` no se cumplía hasta que el
  equipo llevaba 15 minutos encendido, y un intento sin dedo costaba otro
  intervalo entero. Desde el 2026-09-24 (`modules/util/ppg_snapshot_plan`) el
  primer intento es inmediato y sin señal se reintenta a los 10 s.
- **La gráfica tenía una ventana de 30 segundos.** Un snapshot son 8 s de onda
  publicados cada 15 min: se salía de la ventana casi al instante, así que
  había que estar mirando en el momento exacto. Subida a 30 min.
- **La captura solo arranca con sonda puesta y señal válida**
  (`probe_state == PROBE_APPLIED && rsqi == 1`). Si el gate no pasa, el RPC
  responde `signal_not_ready` — mira la respuesta del RPC, que lo dice.

### Buffer compartido entre dos tareas

`GPRS_Task` y `OTA_WIFI_Task` son tareas FreeRTOS distintas y comparten un
único buffer de snapshot. Con la publicación en ambas, las dos podrían
publicar el mismo snapshot, o una limpiarlo mientras la otra lo serializa.

Por eso `ppgSnapshotTryAcquire()` / `ppgSnapshotRelease()` reclaman el snapshot
en exclusiva bajo un `portMUX`, y `ppgSnapshotRequestCapture()` devuelve `BUSY`
mientras hay uno reclamado, para no sobrescribir muestras que se están
enviando.

Se registran en `rpc_callbacks[]` (`GPRS.cpp`) y `wifi_rpc_callbacks[]`
(`Wifi_OTA.cpp`).

# E1.2 «Función clínica»: lista de comprobaciones de banco

**Propósito.** Es el criterio de aceptación de la etapa E1.2: el firmware
IncuNest-DC pasa en el banco la misma lista de comprobaciones que el firmware
actual, alarmas incluidas. Más adelante será la base de la especificación de
requisitos de software (E10).

**Estado.** Borrador, pendiente de revisión por Pablo y Alex. Primera
redacción: 2026-12-11.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad
llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un
peligro (*hazard*; antes P-nn), SWR-nn un requisito de seguridad del software
(*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*;
antes H-nnn). El historial de git, los PR ya fusionados y los documentos
anteriores a esa fecha usan las siglas antiguas.

**Leyenda.** ✅ verificado · 🟡 verificado solo con una medida fingida o una
alarma forzada desde el banco (`POST /debug/sim`), y falta el estímulo real; o
verificado solo en parte, y la fila dice qué falta ·
❌ falló · ⬜ pendiente · ➖ no aplica en este banco.
**(S)** al principio de «Qué se comprueba» = comprobación de seguridad.

**Referencias.** Las rutas de «Fuente» son relativas a `Firmware/` (el
firmware actual, motherBoard 18.71.0 y Display_HMI 4.16.0); las que empiezan
por `src/` o `include/` sin más, o solo con el nombre del fichero
(`security.cpp`, `board.h`, `main.h`…), son de `motherBoard/`. «banco §N» es el
punto N de `docs/alarms_bench_verification.md`. Los valores «Esperado» salen
de esos documentos o del código; donde no hay fuente pone «⚠ sin fuente» y la
duda está en el anexo B. Donde documento y código no coinciden, la tabla da el
valor del **código** y el anexo B recoge la discrepancia.

## Cómo se usa

Cada comprobación se hace en la V19 del banco con el firmware IncuNest-DC y,
cuando sirve de algo, se repite con el firmware actual para comparar. El
resultado se anota aquí mismo: estado, fecha y una nota breve si falla. Los
fallos no se resuelven en notas sueltas: se enlazan desde la fila. Muchas
comprobaciones leen el log de la placa: hace falta un build con los logs de
error activos (anexo B, duda 15).

---

## A2. Configuración guardada

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-A2-01 | Mismos espacios y claves de NVS que hoy | Volcar la NVS de una placa con el FW actual; flashear DC; volcar otra vez | DC lee y escribe `mb_cfg`, `mb_cal`, `mb_rt`, `mb_state`, `photo`, `alm_hist`, `mb_baby`, `batt` con las mismas claves y tipos | `motherBoard/include/config/preferences_keys.h`, `src/system/security.cpp:1066`, `src/modules/baby_profile/baby_profile_store.cpp:15-23`, `src/main.cpp:314-345` | Volcado de NVS (esptool / `nvs_partition_tool`) | ⬜ |
| E12-A2-02 | Los espacios que E1.2 no usa no se tocan | Igual que A2-01, mirando `mb_wifi`, `mb_gprs`, `mb_rcfg`, `mb_ftest`, `diag`, `mb_crash`, `eeprom` | Contenido idéntico antes y después de pasar por DC y volver al FW actual | `preferences_keys.h`; README de `Firmware_DC` (particiones iguales) | Volcado de NVS | ⬜ |
| E12-A2-03 | Ficheros de LittleFS de bebés | Con bebés activos y archivados en el FW actual, flashear DC | `/baby_history.log`, `/weight_active`, `/weight_archive` se leen igual; la pantalla Bebés muestra lo mismo | `baby_profile_store.cpp:21-23` | Bebés de prueba creados con el FW actual | ⬜ |
| E12-A2-04 | Ida y vuelta FW actual → DC → FW actual | Cambiar idioma, modo, consignas y calibración en cada firmware y cambiar de firmware | Los ajustes cambiados en uno aparecen en el otro, en los dos sentidos | Criterio de E1.2 (A2) | — | ⬜ |
| E12-A2-05 | (S) Límites de corte térmico leídos de NVS y acotados | Escribir a mano `air_t_max`=45 y `skin_t_max`=45 en `mb_cfg`; arrancar | Ambos quedan recortados a 40 °C; NaN o ≤0 → aire 40 °C, piel 37,5 °C | `src/system/EEPROM.cpp:341-350`, `shared/include/alarm_policy.h:106-108`, `docs/alarms.md` §6 | Escritura de NVS | ⬜ |
| E12-A2-06 | (S) Unidad con `air_t_max`=38 guardado (trampa de actualización) | Arrancar DC con 38 en NVS | Se queda en 38, no se migra; aviso en el log de arranque | `docs/alarms.md` §6, `EEPROM.cpp:351-360` | Escritura de NVS | ⬜ |
| E12-A2-07 | (S) Consigna corrupta en NVS | Escribir `ctrl_temp`=NaN y 45 | Se sustituye por 32 °C (preset de aire) | `EEPROM.cpp:318-322`, `src/main.cpp:182` | Escritura de NVS | ⬜ |
| E12-A2-08 | (S) Arranque en frío: nada encendido | Con terapia en marcha, quitar y poner la alimentación | Tras POWERON o BROWNOUT no se restaura nada: actuadores apagados | `src/system/initHardware.cpp:989-990`, `docs/state_management.md` §3 | Fuente | ⬜ |
| E12-A2-09 | (S) Reinicio por fallo: se restaura la terapia | Con control y fototerapia, forzar un reinicio por software o WDT | `restoreState`=1: se restauran `actuation`, modo, consigna y fototerapia; ventana de estabilización 0 min | `initHardware.cpp:989-1000`, `include/main.h:145-146`, `docs/alarms.md` §5 | Comando de crash de banco | ⬜ |
| E12-A2-10 | (S) Temporizador de fototerapia tras un fallo | Sesión con temporizador; reiniciar a los 30 s, y otra vez tras cancelar a mano | Vuelve con su cuenta atrás; una sesión cancelada no resucita | `docs/known_issues.md` #15, `src/tasks/CommTask.cpp:316-350` | Lámpara | ⬜ parcial 2026-12-13: reinicio a los 70 s de una sesión de 2 min, vuelve con 1 min (redondeo al minuto); una sesión apagada no resucita; la cancelación a mano no se puede probar (PRB-77) |
| E12-A2-11 | Registro de alarmas persistido | Provocar y resolver una alarma; reiniciar | El registro sobrevive (10 entradas, blob v2) | banco §12, `src/modules/control/alarm_history.h:26` | — | ⬜ |
| E12-A2-12 | Contadores de vida y de servicio | Anotar `heater_t`, `fan_t`, `hum_t`, `photo_t` y `svc_b_*`; usar DC una hora | Siguen sumando desde el valor guardado; nunca se reinician solos | `PROTOCOL.md` CTRL,SERVICE, `preferences_keys.h` | — | 🟡 2026-12-13: escrito (`UsageHours`, `components/incunest_dc_settings`, aprobado por Alex), 10 pruebas en el PC; cuenta cada segundo y escribe cada 15 min solo lo que creció. Diferencias con el firmware actual en el README del componente. En la V19 el mismo día, con el sí de Alex: el reposo cuenta cada segundo desde el valor que dejó el firmware actual (104,25 h); a los 15 min, una escritura (104,50 h) que sigue ahí tras un reinicio. Con terapias, en las lecciones 4 y 5 de formación: con la humedad suben control, ventilador y humidificador; con la lámpara, control y fototerapia (0,011 h tras unos 40 s encendida), y el reposo se para. Sin probar el calefactor |
| E12-A2-13 | Ajustes de la pantalla | Idioma, humedad habilitada, formación, recordatorios | Se conservan en `hmi_cfg` y `hmi_train` | `Display_HMI` (namespaces `HMI_NS_*`), `Display_HMI/test/test_hum_en_policy` | — | ⬜ |

## A3. Protocolo completo con la pantalla

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-A3-01 | `CTRL,STATE` completo | Capturar el enlace 60 s | 24 campos, cada 1 s y además bajo `HMI,REQ,STATE`; mismos valores que el FW actual en la misma situación | `PROTOCOL.md` CTRL,STATE | Captura de UART | ⬜ |
| E12-A3-02 | `photo` y `mute` de `CTRL,STATE` son estado real | Pedir fototerapia y silenciar una alarma | `photo` = lámpara aplicada; `mute`=1 solo si todo lo que señaliza está en pausa | `PROTOCOL.md` CTRL,STATE, `known_issues.md` #20 | Lámpara | ⬜ |
| E12-A3-03 | (S) `CTRL,TEL` con medida no disponible | Quitar la sonda de piel y el sensor de aire | Tras 5 s, `-999.0` en temperatura y `-1` en humedad; la pantalla pinta `--` | `PROTOCOL.md` CTRL,TEL | — | ⬜ |
| E12-A3-04 | Trama `HMI,...` aplicada | Cambiar modo, consignas, humedad, fototerapia, idioma y minutos | Cada campo se aplica y vuelve en `CTRL,STATE` | `PROTOCOL.md` HMI, `src/main.cpp:1262-1340` | — | ⬜ |
| E12-A3-05 | (S) Trama con `photo` o minutos inválidos | Inyectar `photo`=2 y `photoMin`=601 | Se descarta la línea entera; no cambia la lámpara | `CommTask.cpp:1164-1172` | Inyector serie | ⬜ |
| E12-A3-06 | (S) Consigna fuera de rango por el enlace | Inyectar consigna de aire 45 °C | ⚠ sin fuente (la placa hoy no la recorta; anexo B, duda 17) | `Display_HMI/include/main.h:150-153` | Inyector serie | ⬜ |
| E12-A3-07 | Latido de la pantalla | Medir la cadencia de tramas `HMI,` | Al menos una por segundo | `PROTOCOL.md` trama periódica, `Display_HMI/include/tasks/CommTask.h:29` | Captura | ⬜ |
| E12-A3-08 | `HMI,UI_READY` | Reiniciar solo la pantalla con alarma activa y sonda SpO2 puesta | La placa reenvía las alarmas activas, `CTRL,PROBE` y `CTRL,SERVICE` | `PROTOCOL.md` UI_READY, CTRL,PROBE, CTRL,SERVICE | Sonda SpO2 | 🟡 2026-12-13: `CTRL,PROBE` se reenvía con `HMI,UI_READY` y con `HMI,REQ,STATE` (C1, visto reiniciando la pantalla con la sonda puesta). Sin hacer aquí: con una alarma activa a la vez |
| E12-A3-09 | Hora: `CTRL,TIME`, `HMI,RTC_TIME`, `HMI,SET_TIME` | Arrancar sin red; poner la hora desde la pantalla; fecha de 2020 | `CTRL,TIME` cada 10 s; adopta el RTC de la pantalla; `TIME_ACK,0` y con año < 2021 `TIME_ACK,1`. Desde DIF-211 la orden lleva el huso (sexto campo) y sin él se rechaza; tras aceptarla, `CTRL,TIME` lleva el instante UTC, ese huso y origen MANUAL | `PROTOCOL.md` CTRL,TIME, RTC_TIME, SET_TIME | — | ⬜ |
| E12-A3-10 | `CTRL,ALM` | Provocar una alarma de cada prioridad | `CTRL,ALM,id,título,desc,1,prio`; título con `!!!`/`!!`/`!`; al retirarse, `...,0,prio` | `PROTOCOL.md` CTRL,ALM, `security.cpp:692-726`, `shared/src/alarm_text.cpp:272-280` | — | ⬜ |
| E12-A3-11 | Alarmas con la pantalla desconectada | Provocar una alarma sin pantalla; conectarla | Al reconectar llega la instantánea completa de lo que señaliza | `docs/alarms.md` §7, `security.cpp:649-690` | — | ⬜ |
| E12-A3-12 | `HMI,ALM_SILENCE`, `HMI,ALM_RESET`, `HMI,ALM_TEST` | Pulsar SILENCIAR, REANUDAR, PROBAR y reset | Efecto visible en `silencedBitmask`, `silenceLeftS`, `almTest`, `latchedBitmask` | `PROTOCOL.md` §2 | — | ⬜ |
| E12-A3-13 | `ALM_HISTORY_REQ` y `ALM_DESC_REQ` | Abrir el registro y una fila | Hasta 10 entradas con `resolved`; descripción completa, con comas | `PROTOCOL.md` CTRL,ALM_HISTORY, CTRL,ALM_DESC | — | ⬜ |
| E12-A3-14 | `SERVICE_REQ` y `SERVICE_DONE` | Abrir la vista de servicio; registrar un servicio; id 7 | Responde `CTRL,SERVICE` con cuatro campos por actuador (id, horas desde el servicio, umbral, horas de vida; DIF-210); tras DONE, horas desde el servicio a 0 y horas de vida sin cambio; id fuera de rango se ignora | `PROTOCOL.md` SERVICE | — | 🟡 2026-12-13: al abrir la vista de servicio la placa responde `CTRL,SERVICE` (C3-16). Sin hacer: registrar un servicio e id fuera de rango |
| E12-A3-15 | Líneas desconocidas o mal formadas | Inyectar basura y líneas truncadas | Se descartan con log; nada cambia | `PROTOCOL.md` Validación | Inyector serie | ⬜ |
| E12-A3-16 | Textos de alarma en los 4 idiomas | Cambiar a ES, EN, FR y PT y provocar alarmas | Todas aparecen en pantalla, en su idioma, sin cortar la línea | banco §3, `shared/include/alarm_ids.h:117-118`, `shared/include/control_types.h:19-25` | — | ⬜ |

## A4. Sensores que faltan

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-A4-01 | Tacómetro del ventilador | Ventilador al 100 % por FAN_CTL y en lazo; comparar con el FW actual | Mismas rpm (~4000 en lazo, ~6500 al 100 % en la V19) | `docs/hw19.md` banco 2026-11-19, `include/config/board.h:331` | Ventilador | ⬜ |
| E12-A4-02 | (S) Filtro de pulsos espurios del tacómetro | Ruido en la línea de tacómetro; tacómetro suelto | Lecturas > 10000 rpm descartadas; sin pulsos durante 1 s → 0 rpm | `board.h:318-321`, `main.h:136`, `src/modules/sensors/sensors_module.cpp:509-545` | Generador o cable suelto | ⬜ |
| E12-A4-03 | SHT4x exterior | Conectar un SHT4x (0x44) y comparar con el FW actual | Misma temperatura y humedad ambiente; sin sensor, reintenta sin alarma | `sensors_module.cpp:787-799`, `docs/hardware.md` §2 | SHT4x | ⬜ |
| E12-A4-04 | ADC del BQ25730 | Con adaptador de 24 V y con batería, medir VBUS, VBAT, ICHG e IBUS | Coinciden con el multímetro y con el FW actual (tolerancia ⚠ sin fuente) | `docs/hw19.md` tabla V19.A #26 | Multímetro, 24 V, batería | ⬜ |
| E12-A4-05 | CHRG_OK frente a AC_STAT | Quitar y poner la red | Los dos bajan y suben a la vez; el pin no cuenta 1,5 s tras escribir en el cargador | `docs/hw19.md` §Cargador y red | 24 V | ⬜ |
| E12-A4-06 | Calibración de la sonda de piel | Misma sonda y misma calibración (`mb_cal`) con los dos firmwares, en agua a 2 temperaturas | Misma lectura (tolerancia ⚠ sin fuente); excitación 2,500 V | `docs/hw19.md` tabla V19.A #20, `preferences_keys.h` (`cal_sk_*`) | Baño, termómetro de referencia | ⬜ |
| E12-A4-07 | (S) Sonda de piel: corto frente a abierto | Puentear el conector; quitar la sonda | Log `CORTOCIRCUITO` (< 800 Ω) y `CIRCUITO ABIERTO` (> 6000 Ω), distintos | banco §16, `sensors_module.cpp:485-499, 548-565` | Puente | ⬜ |
| E12-A4-08 | Sensor de aire redundante | Con STS35 y SHTC3, y quitando el STS35 | Con los dos: primario STS35 y SHTC3 solo como redundante; sin STS35: SHTC3 pasa a primario | `sensors_module.cpp:688-785`, `shared/include/alarm_policy.h:97-105` | Placa de sensores I2C | ⬜ |

## A5. Alarmas, registro, zumbador, cortes y fallos de sensor

### A5.1 Una fila por condición (`shared/include/alarm_ids.h`)

Prioridad de `shared/src/alarm_policy.cpp:3`, corte de calefactor de
`alarm_policy.cpp:108`. El corte efectivo del calefactor se comprueba en B2.

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-A5-01 | (S) id 1 `AIR_THERMAL_CUTOUT` | Calentar el sensor de aire por encima de `air_t_max` | ALTA, anuncio inmediato; se retira solo al bajar de umbral − 0,5 °C; corta calefactor | `security.cpp:268, 385-412`, `alarm_policy.cpp:99` | Secador | 🟡 2026-12-12 |
| E12-A5-02 | (S) id 2 `SKIN_THERMAL_CUTOUT` | Calentar la sonda de piel por encima de `skin_t_max` (38,0 °C desde el 2026-12-26, PRB-12; antes 37,5 °C) | ALTA inmediata; retira bajo umbral − 0,2 °C; corta calefactor | `security.cpp:269, 385-412`, `main.h:375` | Agua caliente | 🟡 2026-12-12 |
| E12-A5-03 | (S) id 3 `AIR_SENSOR_FAULT` | Desconectar el sensor de aire en marcha; arrancar sin él | ALTA a los 5 s; no salta en un arranque normal con el sensor bien | `security.cpp:285, 414-466` | — | 🟡 2026-12-12 |
| E12-A5-04 | (S) id 4 `SKIN_SENSOR_FAULT_SKIN_MODE` | Modo piel con control, quitar o puentear la sonda | ALTA a los 5 s; corta calefactor | `security.cpp:286, 478-483` | Sonda de piel | ⬜ |
| E12-A5-05 | (S) id 5 `FAN_FAILURE` | Ver B1-03 y B1-04 | ALTA; corta calefactor; no corta el ventilador | `security.cpp:881-918`, `board.h:293-306` | Ventilador | 🟡 2026-12-13: declarada por la prueba de arranque sin ventilador (B1-04) y, en marcha, por velocidad (B1-03), ALTA; la habilitación del ventilador no se corta. Falta el corte real del calefactor (B2) |
| E12-A5-06 | (S) id 6 `AIR_OUTLET_BLOCKED` | Ver B1-05 | ALTA; corta calefactor | `security.cpp:920-1021` | Ventilador | ⬜ |
| E12-A5-07 | id 7 `MAINS_INTERRUPTION` | Ver B5-03 a B5-08 | MEDIA, silenciable; no corta nada | `alarm_policy.cpp:20-26`, `docs/alarms.md` §1 | 24 V, batería | ⬜ |
| E12-A5-08 | (S) id 8 `AIR_TEMP_DEVIATION_HIGH` | Ver B2-12 | MEDIA; corta calefactor | `security.cpp:208, 841-856` | Calefactor | ⬜ |
| E12-A5-09 | id 9 `AIR_TEMP_DEVIATION_LOW` | Ver B2-13 | MEDIA; no corta | `security.cpp:844-861` | Calefactor | ⬜ |
| E12-A5-10 | (S) id 10 `SKIN_TEMP_DEVIATION_HIGH` | Ver B2-14 | MEDIA; corta calefactor | `security.cpp:209, 847-857` | Calefactor, sonda | ⬜ |
| E12-A5-11 | id 11 `SKIN_TEMP_DEVIATION_LOW` | Ver B2-14 | MEDIA; no corta | `security.cpp:850-862` | Calefactor, sonda | ⬜ |
| E12-A5-12 | (S) id 12 `HEATER_FAULT` | Ver B2-02 | MEDIA, la única latching; solo se quita apagando | `alarm_policy.cpp:82`, `initHardware.cpp:731-748` | Calefactor | 🟡 2026-12-12 |
| E12-A5-13 | (S) id 13 `SUPPLY_UNDERVOLTAGE` | Bajar la tensión de sistema entre 0 y 8 V | MEDIA, evaluada cada 2 s; corta el ventilador, no el calefactor; bloquea reactivar el control | `security.cpp:590-636, 1024-1039`, `board.h:462-463`, `main.h:282` | Fuente regulable | 🟡 2026-12-12 |
| E12-A5-14 | id 14 `HMI_LINK_LOST` | Ver A5-30 a A5-33 | MEDIA a los 5 s sin tramas | `security.cpp:1152-1186` | — | ✅ 2026-12-12: 5,08 s sin líneas |
| E12-A5-15 | id 15 `SKIN_SENSOR_FAULT_AIR_MODE` | Modo aire: arrancar sin sonda; luego con sonda que lee bien y quitarla | Sin sonda nunca: ninguna alarma; sonda que leyó y falla: BAJA a los 5 s | banco §4, `security.cpp:484-492` | Sonda de piel | ⬜ |
| E12-A5-16 | id 16 `HUMIDITY_DEVIATION` | Ver B3-03 | BAJA; ±10 %RH, retira con 5 %RH de histéresis | `security.cpp:210-214, 864-874` | Humidificador | ⬜ |
| E12-A5-17 | (S) id 17 `HEATER_SENSOR_FAULT` | Desconectar el INA del calefactor (SECUNDARY) en marcha | MEDIA tras 10 fallos de sondeo; corta calefactor; título distinto de `HEATER_FAULT`. En DC, al volver a conectar: la alarma y el corte terminan solos tras 60 s de lecturas sin fallo (DIF-194) | `sensors_module.cpp:169-185`, `main.h:132` | Acceso al bus I2C | ⬜ |
| E12-A5-18 | id 18 `SENSORBOARD_LINK_LOST` | — | ➖ SensorBoard v2 sin decidir | `docs/alarms.md` §1 | SensorBoard | ➖ |
| E12-A5-19 | id 19 `SENSORBOARD_DOOR_FAULT` | — | ➖ SensorBoard v2 sin decidir | `docs/alarms.md` §1 | SensorBoard | ➖ |
| E12-A5-20 | id 20 `PHOTO_LAMP_FAULT` | Ver B4-05 | MEDIA (provisional); no corta nada | `docs/alarms.md` §1, `photo_fault.h:36-47` | Lámpara | ✅ 2026-12-13: ver B4-05 (lámpara desconectada); MEDIA, no corta nada |
| E12-A5-21 | id 21 `BATTERY_LOW` | Descargar la batería sin red | Hoy desactivada (`PROTO_BATT_ENABLED 0`): nunca se declara | `shared/include/protocol.h:82`, `security.cpp:1233-1241` | Batería | ⬜ |
| E12-A5-22 | id 22 `NOISE_HIGH` | — | ➖ depende del micrófono de la SensorBoard | `noise_detector.h:43-48` | SensorBoard | ➖ |

### A5.2 Comportamiento común

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-A5-23 | (S) El audio no cesa por tiempo | Provocar una ALTA, no tocar nada, cronometrar más de 5 min | Ráfagas de 10 pulsos cada 10 s, sin fin | banco §1, `docs/alarms.md` §8 | Cronómetro | ⬜ |
| E12-A5-24 | (S) Patrones de las tres prioridades | Escuchar una alarma de cada prioridad | ALTA: 10 pulsos de 150 ms en 5+5, ráfaga cada 10 s; MEDIA: 3 pulsos, cada 25 s; BAJA: 1 pulso, cada 30 s; 400 Hz; rampa de 30 ms | `docs/alarms.md` §8, `board.h:282` | Osciloscopio | ⬜ parcial 2026-12-12: los tres patrones oídos; alta cada 10 s y media cada 25 s medidos; falta medir la baja (30 s), los 400 Hz y la rampa |
| E12-A5-25 | (S) Ráfaga mínima de una condición breve | Provocar una ALTA y retirarla en < 1 s | Suena al menos 1,3 s (ALTA) o 1 s (MEDIA) | `alarm_machine.h:37-38`, `docs/alarms.md` §4 | — | ⬜ |
| E12-A5-26 | (S) Silencio por condición | Dos alarmas distintas; silenciar una | La otra sigue sonando; fila con campana tachada discontinua y «AUDIO EN PAUSA»; cuenta atrás en todas las pantallas que baja cada segundo; la señal visual no se va | banco §2 y §13, `docs/alarms.md` §4, `known_issues.md` #6 | Cronómetro | ⬜ |
| E12-A5-27 | (S) Fin del silencio | REANUDAR; y otra vez dejar pasar la pausa | REANUDAR devuelve el audio al instante; sin tocar, vuelve a los 10 min (anotar el plazo medido) | banco §13, `alarm_policy.h:72` | Cronómetro | 🟡 2026-12-12: REANUDAR al instante; sin tocar volvió a los 600,5 s |
| E12-A5-28 | (S) Alarma nueva durante un silencio | Silenciar una y provocar otra | La nueva suena | banco §2, `docs/alarms.md` §4 | — | ⬜ |
| E12-A5-29 | Prueba de función de alarma | Sin alarmas, PROBAR en el centro de alarmas | ~6 s: BAJA (1 pulso, cian fijo), MEDIA (3, ámbar lento ~0,75 s), ALTA (10 en 5+5, rojo rápido ~0,25 s), con 0,5 s entre ellas; banner sobre la tarjeta | banco §11, `alarm_test.h:39-42` | — | ⬜ parcial 2026-12-12: secuencia oída desde el botón de la pantalla; colores y banner sin mirar |
| E12-A5-30 | (S) La prueba no pisa una alarma real | PROBAR con una alarma activa; provocar una alarma a mitad de prueba | Rechazada y la pantalla lo dice; a mitad, se corta y suena la real | banco §11, `security.cpp:1334-1340` | — | ⬜ |
| E12-A5-31 | Registro de alarmas | Provocar, con el centro abierto resolver, abrir la fila, reiniciar | Aparece a la vez en Activas y Registro; baja sola y se pone verde; pop-up con descripción; sobrevive al reinicio; sin hora dice «resuelta» | banco §12, `PROTOCOL.md` CTRL,ALM_HISTORY | Sonda de piel | 🟡 2026-12-12 |
| E12-A5-32 | Banner y navegación | Alarma con pantalla bloqueada; pulsar banner; desbloquear; check verde | Banner solo en bloqueo, color de la prioridad más alta; abre el centro sin desbloquear; desaparece al salir del bloqueo; check verde de la principal abre el centro, el del bloqueo no | banco §14 | — | ⬜ |
| E12-A5-33 | Prioridad visual tras silenciar | Silenciar una ALTA con una BAJA activa | El banner sigue en ALTA; el zumbador suena como BAJA | `docs/alarms.md` §2 | — | ⬜ |
| E12-A5-34 | (S) Cable de enlace desconectado, placa viva | Quitar el cable serie en marcha | A los 5 s la placa declara la id 14 (MEDIA, en su log); la pantalla muestra «SIN ENLACE CON LA PLACA», medidas a `--`, consignas se quedan; los dos zumbadores suenan MEDIA; al reconectar todo vuelve solo | banco §17, `docs/alarms.md` §8.1 | — | ⬜ parcial 2026-12-12: la placa declara la id 14 a los 5 s y la retira al volver el cable; en este banco la pantalla se apaga al quitar el cable (se alimenta por él), su parte queda sin ver |
| E12-A5-35 | (S) Placa muerta, pantalla viva | Cortar solo la alimentación de la placa | El zumbador de la pantalla suena MEDIA (3 × 150 ms cada 25 s) antes de 5 s tras la última trama | banco §17, `Display_HMI/include/tasks/CommTask.h:35` | — | ⬜ |
| E12-A5-36 | Silencio local de la pantalla sin enlace | Con el cable quitado, SILENCIAR; esperar 10 min; reconectar durante la pausa y volver a quitar | Pausa de 10 min con indicador; luego vuelve; al reconectar la pausa desaparece y una pérdida nueva suena desde el primer instante | banco §17 | Cronómetro | ⬜ |
| E12-A5-37 | Placa sin pantalla desde el arranque | Arrancar solo la placa y esperar 1 min | Código actual: id 14 a los 15 s (ver anexo B, duda 7) | `security.cpp:1164-1181` | — | ⬜ |
| E12-A5-38 | (S) Cambio de modo con alarma de sonda viva | Alarma de sonda en modo piel; pasar a aire, y al revés | La condición del par contrario se retira; ninguna queda colgada | banco §9, `security.cpp:478-492` | Sonda de piel | ⬜ |
| E12-A5-39 | (S) Arranque sin falsas alarmas | Diez arranques normales | Ninguna alarma de sensor de aire, enlace o ventilador en el arranque | `security.cpp:421-447`, `known_issues.md` #31 | — | ⬜ |
| E12-A5-40 | Chasquido de confirmación | Tocar botón, interruptor, tarjeta, fondo, panel decorativo, teclas del asistente, pestaña de gráficas; tocar durante una ráfaga del zumbador de la pantalla | Suena en botón, interruptor, tarjeta y pestaña; no en fondo, panel ni teclas; durante una ráfaga se omite sin alterar el ritmo. Anotar si se oye más que la alarma | banco §15 y §17 | — | ⬜ |

## B1. Ventilador y fallo de ventilador

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-B1-01 | Encendido del ventilador | Activar control, o solo fototerapia | Gira con cualquiera de las dos; para con las dos apagadas | `src/system/Actuators.cpp` `turnFans()` | Ventilador | 🟡 2026-12-13: con el control, arranca con la orden y para al retirarla (10,4 s, nota 2). 2026-12-14: con B2 gira mientras el control está encendido y para al apagarlo. Falta con solo fototerapia |
| E12-B1-02 | Lazo de velocidad | Ventilador en lazo cerrado con y sin calefactor a tope | 4000 rpm; duty de trabajo por debajo de 200 (medido 187 con calefactor a 255) | `board.h:328-331, 399-407`, `docs/alarms.md` §9 | Ventilador de cuatro hilos en J5, calefactor | 🟡 2026-12-13: sin calefactor, 4000 ± 15 rpm con duty 147 (nota 5). Falta con el calefactor a tope (B2) 2026-12-14: con el calefactor regulando al tope de esta fuente (duty 102), 4000 rpm con duty 136-137. Con el calefactor a 255 no se ha sostenido (PRB-62) |
| E12-B1-03 | (S) Fallo de ventilador por tacómetro | Desconectar el tacómetro en marcha | Tras 6 s de arranque y 5 s seguidos < 3000 rpm: id 5 ALTA, corta calefactor, el ventilador sigue alimentado; se retira solo por encima de 3300 rpm | `board.h:293-306, 342`, `security.cpp:597-636, 881-918` | Ventilador de cuatro hilos en J5 | 🟡 2026-12-13: desenchufando J5 en marcha (el conector no deja soltar solo el tacómetro): id 5 ALTA a los 5 s de quedarse sin vueltas, la habilitación sigue arriba, y se retira sola 1 s después de volver a enchufar, al pasar de 3300 rpm. Falta el corte real del calefactor (B2) 2026-12-14: ✅ el corte real: ventilador parado con el calefactor regulando, id 5 a los 5 s y calefactor a 0 en 11 ms; al soltarlo se retira sola y el control vuelve con la rampa desde 1 (PRB-55) |
| E12-B1-04 | (S) Ventilador desconectado entero | Quitar el ventilador en marcha y antes de arrancar | En marcha: id 5 y corte; en el arranque: autotest con corriente < 0,03 A declara id 5 | banco §16, `initHardware.cpp:177-182, 808-812` | Ventilador | 🟡 2026-12-13: en el arranque, ✅ (0,000 A, id 5 a los 9,5 s, «!!! FAN FAILURE» y ráfagas de 10 pitidos; desaparece al arrancar en frío con el ventilador puesto). En marcha, ✅ la alarma (como B1-03). Falta el corte real del calefactor (B2) 2026-12-14: ✅ el corte real en marcha (ver B1-03) |
| E12-B1-05 | (S) Salida de aire obstruida | Tapar la salida con el calefactor encendido | Duty > 220 sostenido 5 s: id 6 ALTA y corte; se retira al bajar de 200 | banco §5, `board.h:399-423`, `security.cpp:997-1019` | Ventilador de cuatro hilos en J5, calefactor, tapa | 🟡 2026-12-14: con la alarma forzada, id 6 corta el calefactor. Con estímulo real no puede saltar en este banco: tapando la salida el duty del ventilador sube de 136 a 152-155 y el umbral es 220. Pendiente en la incubadora completa |
| E12-B1-06 | (S) Arranque con la salida obstruida | Tapar y encender | El autotest declara id 6 y el primer ciclo de vigilancia no la borra | banco §8, `initHardware.cpp:876-882`, `security.cpp:926-960` | Ventilador de cuatro hilos en J5, tapa | ⬜ (en la incubadora completa; ver B1-05) |
| E12-B1-07 | (S) Sin ciclos de alarma al arrancar el calefactor | Activar el control con el ventilador en lazo y mirar 10 min | Sin `FAN_FAILURE` por la caída de tensión al entrar el calefactor; reentrada en rampa tras un corte | `known_issues.md` #31, `src/system/PID.cpp:203-242` | Ventilador de cuatro hilos en J5, calefactor | 🟡 2026-12-13 y -14: en todas las sesiones de regulación (hasta duty 102, varias de más de 4 min) no apareció `FAN_FAILURE` al entrar el calefactor; reentrada en rampa desde 1 tras un corte, vista con las alarmas 5 y 8. Sin hacer con el calefactor a 255 sostenido (PRB-62) ni los 10 min seguidos |
| E12-B1-08 | (S) PID del ventilador deshabilitado | Con obstrucción declarada, deshabilitar el PID del ventilador | La condición se retira (deja de ser observable) | `security.cpp:944-959` | Ventilador de cuatro hilos en J5; comando de depuración (anexo B, duda 37) | ⬜ (necesita la obstrucción declarada, ver B1-05, y el comando de `/config`, que llega con el WiFi) |

**B1 cerrado por Alex el 2026-12-13.** Lo que queda en blanco o a medias en
la tabla necesita el calefactor encendido y se hace con B2, en el banco;
B1-01 con solo fototerapia, con B4.

**Notas del banco del 2026-12-13** (firmware 7c17604f por la mañana y
6b094d2a por la tarde).

1. Por la mañana el ventilador de la V19 del banco era de **dos hilos**, en las
   bornas FAN AUX de J3 (J3-3 positivo, J3-4 negativo), sin control de
   velocidad ni tacómetro; con él se hicieron B1-01, la mitad «en el arranque»
   de B1-04 y las notas 2 y 3. En ese montaje la prueba de arranque contesta
   «sin tacómetro», que es lo correcto. Por la tarde se montó un conjunto de
   los kits nuevos: ventilador de **cuatro hilos** en J5 y su calefactor en
   J3-1 y J3-2 (nota 5).
2. En esta etapa la placa contesta a la pantalla «control apagado», porque el
   calefactor no se gobierna hasta B2. La pantalla solo mantiene su orden 10 s
   sin confirmar (`LOCAL_CMD_CONFIRM_TIMEOUT_MS`,
   `Display_HMI/src/tasks/CommTask.cpp`) y después la retira: por eso el
   ventilador gira 10 s y para. B1-01 se repite entero con B2.
3. Vistas además, fuera de las filas: la primera activación por orden de banco
   (0,13 A a 12 V, calefactor y lámpara a 0 A, la orden caduca sola); la prueba
   de arranque en un arranque en frío (0,136 A, 4,6 s, sin alarmas); y el corte
   por subtensión fingida (`volt=7.5` en `/debug/sim`): el ventilador se queda
   sin corriente 2 ms después de la alarma 13 y vuelve al retirarse. Con el
   ventilador en J5 ese corte no lo pararía (hallazgo PRB-47).
4. Dos comportamientos del firmware actual que DC reproduce y que están en el
   registro de hallazgos: un tacómetro averiado en un arranque en frío deja la
   unidad como «sin tacómetro», sin lazo y sin alarmas de ventilador (PRB-51); y
   con tacómetro, el fallo que declara la prueba de arranque lo retira el
   primer ciclo de alarmas (PRB-52). No se han provocado en el banco.
   **Corregidos en DC el 2026-12-26** (DIF-195 y DIF-196): sin lectura de
   velocidad la prueba declara el fallo de ventilador, y ese fallo no se
   retira con el ventilador parado.
5. Con el ventilador de cuatro hilos en J5:
   - Prueba de arranque en frío: encuentra el tacómetro (0,073 A, 3505 rpm con
     duty 130) y lo guarda; calcula duty 146 para 4000 rpm; sin alarmas.
   - Lazo: 6 s en lazo abierto con duty 130 y después 4000 ± 15 rpm con duty
     146-148 y 0,085 A.
   - Salida `FAN_CTL` en lazo abierto (duty → rpm, corriente): 255 → 6340,
     0,25 A; 200 → 5130, 0,155 A; 100 → 2810, 0,044 A; 40 → 1040, 0,013 A;
     1 → parado, 0,007 A.
   - Subtensión fingida: la placa anuncia el corte del ventilador y el
     ventilador sigue a 4000 rpm, con la habilitación arriba. Es el hallazgo
     PRB-47, ahora con medida.
   - Con el ventilador sin vueltas el lazo sube el duty a 255 y la alarma de
     salida de aire obstruida (id 6) no aparece mientras dura la de fallo de
     ventilador.
6. **Defecto de DC encontrado y arreglado ese día** (commit 9cdaaae1): la
   interrupción del tacómetro llamaba a una función que una compilación de
   depuración deja en flash, y un flanco del tacómetro durante una escritura en
   flash reiniciaba la placa. Con el arreglo, 180 escrituras del historial de
   alarmas en 90 s con el ventilador a 4000 rpm, sin reinicios.
   `tools/check_isr_iram.py` lo comprueba en cada compilación de la CI.

## B2. Calefactor

Primero límites, enclavamientos y cortes; la regulación, después.

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-B2-01 | (S) Calefactor apagado sin orden | Arrancar, con y sin terapia guardada; modo espera | PWM del calefactor a 0 sin control activo | `src/main.cpp:1300-1307` | Calefactor, osciloscopio | 🟡 2026-12-13 y -14: sin orden, duty 0 y pin del calefactor leído a 0, en arranques en frío, en caliente y con el control apagado. Sin osciloscopio. Tras un reinicio en caliente con terapia guardada el control se reanuda (B2-16) |
| E12-B2-02 | (S) Autotest de corriente del calefactor | Arrancar con el calefactor quitado, y con una resistencia que pase de 13 A | Fuera de 1,5–13 A: `FALLO CALENTADOR` (id 12), no `FALLO SENSOR CALENTADOR`; latching | banco §16, `initHardware.cpp:176-181, 731-748` | Calefactor | 🟡 2026-12-14: con el calefactor quitado (J3 desconectado), ✅: «0,00 A below 1.5 A» a los 16 s, id 12 MEDIA, enclavada, corta y bloquea el arranque; desaparece al arrancar en frío con el calefactor puesto (7,04 A). Con el calefactor, la prueba pasa (7,2-7,5 A, 3 s a 255). Sin hacer: una carga que pase de 13 A |
| E12-B2-03 | (S) Límite de corriente del calefactor | Calefactor a tope con el control activo | La rampa sube 3 cuentas cada 3 muestras hasta que la corriente de sistema pasa de 9,5 A, y entonces baja | `PID.cpp:132-170`, `main.h:114-126`, `board.h:449-452` | Pinza amperimétrica | 🟡 2026-12-13 y -14: la subida, vista (3 cuentas cada 3 muestras de 200 ms: 51 s de 1 a 255, frente a 28 s en el FW actual, nota 4). La bajada por encima de 9,5 A, solo en las pruebas del PC: con esta fuente el tope es duty 102 (2,6-3,9 A) y no se llega. Sin pinza: corrientes del INA3221 |
| E12-B2-04 | (S) Tope por fuente (V19) | Calefactor a tope con 24 V, con fuente < 16 V y solo con batería | Duty máximo 255, 127 y 102 | `src/modules/control/heater_supply_limit.h:28-30`, `docs/hw19.md` banco 2026-11-19 | 24 V, fuente, batería | 🟡 2026-12-13: solo el caso «batería» (12 V por J9, que es también como se alimenta la incubadora completa, PRB-53): duty máximo 102, visto regulando. Sin hacer: 24 V por J11 y fuente < 16 V |
| E12-B2-05 | (S) Corte térmico de aire corta el calefactor | Secador sobre el sensor de aire con el control activo | Calefactor a 0 en el mismo ciclo; vuelve en rampa al bajar de 39,5 °C | `security.cpp:385-412`, `PID.cpp:203-242, 267` | Calefactor, secador | 🟡 2026-12-13 y -14: con la alarma forzada y una orden de banco, id 1 corta y al soltar vuelve el duty. Con estímulo real (aire a 42,5 °C tras la prueba a plena potencia) la id 1 saltó y se retiró sola, pero sin el control regulando. La vuelta en rampa, vista con las alarmas 5 y 8 |
| E12-B2-06 | (S) Corte térmico de piel corta el calefactor | Sonda a más de 38,0 °C en modo piel (37,5 °C hasta el 2026-12-26, PRB-12) | Corte inmediato; vuelve al bajar de 37,8 °C (antes 37,3 °C) | `security.cpp:269`, `PID.cpp:278` | Agua caliente | 🟡 2026-12-14: como B2-05: forzada corta; la id 2 real saltó y se retiró sola en la misma ocasión, sin el control regulando en modo piel |
| E12-B2-07 | (S) Fallos de sensor cortan el calefactor | Quitar el sensor de aire; en modo piel quitar la sonda; desconectar el INA del calefactor | Cada uno corta a los 5 s (aire, piel) o a los 10 sondeos (INA) | `alarm_policy.cpp:108-128` | Calefactor | 🟡 2026-12-14: sonda de piel desenchufada regulando en modo piel, ✅: id 4 a los 4,8 s y corte (y 80 ms después la pantalla pasa sola a modo aire: PRB-60). Sensor de aire e INA del calefactor: solo con la alarma forzada (ids 3 y 17 cortan). Además, sin lectura válida del sensor del modo en curso el duty es 0 sin esperar a la alarma (nota 3) |
| E12-B2-08 | (S) Silenciar no restaura el calefactor | Con un corte activo, silenciar la alarma | El calefactor sigue cortado; el corte sigue a la condición física | `docs/alarms.md` §3 | Calefactor | 🟡 2026-12-14: con la id 12 real silenciada desde la pantalla (10 min), sigue cortando y bloqueando el arranque. Sin hacer con un corte por temperatura en plena regulación |
| E12-B2-09 | (S) No se reactiva el control con fallo de cableado | Con id 12, 5 o 13 señalizando, activar el control | `temperatureControl` no se enciende | `security.cpp:590-595`, `src/main.cpp:1268-1281` | — | 🟡 2026-12-14: con la id 12 real, ✅: la orden de encender deja `temperatureControl` a 0 (el ventilador sí arranca, como en el FW actual). La pantalla además retira el botón de temperatura. Con las ids 5 y 13, sin hacer |
| E12-B2-10 | Regulación en modo aire | Consignas 32, 36 y 39 °C desde 22 °C | Alcanza y mantiene la consigna; comparar con el FW actual (Kp 150, Ki 0,75, Kd 250, muestreo 4 s) | `include/tasks/PID.h:11-16` | Calefactor, 2 h | 🟡 2026-12-13: una consigna: 34,8 °C desde 22 °C en unos 4 min con el duty al tope (102) y después ±0,15 °C con duty 76-100. Sensor a 5 cm de la salida del calefactor, en el banco, no dentro de una incubadora. Sin hacer: 32, 36 y 39 °C, las 2 h y la comparación con el FW actual |
| E12-B2-11 | Regulación en modo piel | Consigna fija del asistente | Consigna 36,5 °C; mantiene; comparar con el FW actual (Kp 100, Ki 0,5, Kd 250) | `Display_HMI/include/main.h:160`, `PID.h:19-21` | Calefactor, sonda sobre maniquí | 🟡 2026-12-14: consigna 36,5 °C con la sonda en el chorro de aire: oscila entre 36,0 y 36,6 °C, duty 56-102, periodo de unos 50 s, sin alarmas. Sin maniquí y sin comparar con el FW actual. La integral de piel se reproduce tal cual (PRB-56) |
| E12-B2-12 | (S) Desviación caliente en aire | Secador hasta consigna + 1 °C, dentro y fuera de los primeros 30 min | Corte desde el primer instante; dentro de la ventana el audio se retrasa hasta su fin, la señal visual no | banco §7, `security.cpp:208, 351-368`, `main.h:145` | Calefactor, secador | 🟡 2026-12-13: con estímulo real (bajar la consigna a 30 °C con el aire a 34,8 °C): id 8, corte del calefactor, se retira sola al enfriarse y la rampa vuelve desde 1. Sin comprobar el retraso del audio dentro de la ventana |
| E12-B2-13 | Desviación fría en aire | Consigna − 1 °C (abrir la puerta) | Antes de 30 min no se declara; después, alarma MEDIA y el calefactor sigue encendido | banco §7, `security.cpp:826, 844-846` | Calefactor | 🟡 2026-12-14: dentro de la ventana no se declara (visto en cada encendido con el aire 6 °C por debajo); con la ventana cerrada (control reanudado tras un reinicio) la id 9 salta MEDIA y el calefactor sigue calentando. Sin medir el paso por los 30 min |
| E12-B2-14 | (S) Desviaciones en modo piel | ±1 °C sobre la consigna de piel | Igual que en aire: caliente corta, fría no | banco §7, `security.cpp:209, 847-852` | Sonda | 🟡 2026-12-13: solo con la alarma forzada: la id 10 corta, la id 11 no |
| E12-B2-15 | Ventana de estabilización | Apagar y volver a activar el control; activar 40 min después de encender | La ventana se reinicia en cada paso de apagado a encendido, contada desde ese momento | `security.cpp:521-552`, `src/main.cpp:1262-1266` | — | ⬜ (sin medir; solo visto que tras un reinicio que reanuda la ventana está cerrada) |
| E12-B2-16 | (S) Pánico de la placa con terapia en marcha | Control y fototerapia temporizada; forzar un pánico | Se reanuda el control; se conserva la cuenta atrás; ningún `HMI,...` de la pantalla recién arrancada apaga nada ni cambia consignas | `docs/hw19.md` §Caso de banco OBLIGATORIO | Lámpara, calefactor | 🟡 2026-12-14: con un reinicio por software (`POST /restart`, y el de una actualización por WiFi) y el control de temperatura en marcha: vuelve a regular 1,2 s después, en su modo y con su consigna, y la pantalla lo mantiene encendido. Diferencia a propósito con el FW actual (PRB-63, nota 6). Sin hacer: un pánico forzado y la fototerapia temporizada (B4) |
| E12-B2-17 | Control tras el asistente | Activar control y fototerapia por el asistente | No se apagan solos tras el asistente | `known_issues.md` #10 y #11 | — | 🟡 2026-12-13: el control de temperatura encendido desde la pantalla sigue encendido (sesiones de más de 4 min). Fototerapia, con B4 |

**B2 cerrado por Alex el 2026-12-14.** Lo que queda a medias en la tabla está
en la nota 8; la salida de aire obstruida se hace en la incubadora completa.

**Notas del banco de B2** (2026-12-13 y 2026-12-14; firmware hasta el commit
09488085). Montaje: V19 con 12 V y 20 A por J9, ventilador de cuatro hilos en
J5, calefactor en J3-1 y J3-2, sensor de aire a unos 5 cm de la salida del
calefactor, pantalla con el Display_HMI actual. No es una incubadora.

1. **Corriente del calefactor** en lazo abierto (orden de banco, 5 s,
   ventilador a 4000 rpm): duty 10 → 0,22 A; 25 → 0,54 A; 60 → 1,40 A;
   102 → 2,6 A; 180 → 4,9 A; 255 → 7,9 A. A duty 255 sostenido la corriente
   sube al calentarse: de 7,5 A a 12 A en 30 s y seguía subiendo (PRB-62). No se
   ha repetido la plena potencia sostenida.
2. **Cortes con la alarma forzada** (`/debug/sim force=<id>`) y una orden de
   banco: cortan el calefactor las ids 1, 2, 3, 4, 5, 6, 8, 10, 12 y 17; no lo
   cortan 7, 9, 11, 13, 14, 15 y 16. Al soltar vuelve el duty.
3. **Añadidos de DC**, que el firmware actual no tiene: sin lectura válida del
   sensor del modo en curso el duty es 0 (se usa la última lectura buena hasta
   5 s, lo que tarda su alarma); un lazo no arranca hasta tener una lectura que
   sea un número; sin tarea de alarmas no hay calor; la prueba de arranque del
   calefactor solo corre si el ventilador pasó la suya; antes de un reinicio
   por software se bajan el calefactor y la habilitación (PRB-59).
4. **Diferencias a propósito** con el firmware actual: la rampa de corriente
   tarda 51 s (la corriente se muestrea cada 200 ms); `CTRL,DUTY` lleva el duty
   realmente escrito (PRB-58); un solo lazo de temperatura activo, decisión de
   Alex del 2026-12-14 (PRB-54): al cambiar de modo con el control encendido el
   otro lazo se para y el nuevo entra con la rampa desde 1, visto en el banco
   (aire → piel → aire).
5. **Dos defectos propios encontrados y arreglados** en estas pruebas: la
   alarma de fallo de calefactor no se anunciaba cuando la prueba de arranque
   fallaba (bc994f26); y un lazo arrancado antes de la primera lectura del
   sensor daba una salida que no era un número y la salida la convertía en
   plena potencia durante 4 s, por encima de la rampa y del tope de la fuente
   (b36a6f37, arreglado en tres capas y con pruebas en el PC).
6. **Reanudar tras un reinicio** (3cec6160): en el firmware actual el eco a la
   pantalla es «apagado» hasta su primera orden, y la pantalla adopta cada eco;
   con DC reproduciéndolo, la pantalla apagó la terapia. DC devuelve la orden
   reanudada desde el primer `CTRL,STATE` (PRB-63). La humedad no se reanuda
   todavía (B3); la fototerapia sí, desde B4. Como el firmware actual, un reinicio en caliente
   no repite la prueba de arranque y olvida un fallo de calefactor anterior.
7. **Hardware:** tras unos 43 s seguidos de calefactor a duty 102, el INA3221
   secundario (calefactor y humidificador) da lecturas imposibles hasta 2-3 s
   después de parar (PRB-61); afectará a B3. La clave `KEY_HEATER_TEST` del
   firmware actual («la prueba pasó alguna vez») no se reproduce: solo sirve
   para usar el equipo sin sensor de corriente.
8. **Sin verificar en B2:** la salida de aire obstruida con estímulo real
   (B1-05, -06, -08: en la incubadora completa), el calefactor a 255 sostenido
   y la bajada de la rampa por corriente, las fuentes de 24 V y < 16 V, la
   regulación larga y su comparación con el firmware actual, un pánico
   forzado, y los hallazgos PRB-60 a PRB-63 en el firmware actual (medidos solo
   en DC).

## B3. Humidificador

Estado al 2026-12-13: grabado en la V19 del banco y encendido por primera vez,
con agua y con Alex delante (salió niebla). Tres comportamientos se apartan del
firmware actual, **aprobados por Alex el 2026-12-13** con el plan de B3; las
filas E12-B3-04 y E12-B3-05 dicen ya lo que hace DC:

- E12-B3-04: tras la sobrecarga el control queda parado hasta apagarlo y
  encenderlo (PRB-66); en el firmware actual se reintenta cada segundo.
- E12-B3-05: el humidificador se para con un corte térmico, con el fallo de
  ventilador y con todo lo que corta el ventilador (PRB-05); en el firmware
  actual nada lo para.
- Sin lectura reciente de humedad, el humidificador se apaga (PRB-65). Visto en
  el banco el 2026-12-13 (nota 6).

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-B3-01 | (S) Humidificador apagado al arrancar | Osciloscopio en `USB_EN` y en 5 V | `USB_EN` en bajo antes de levantar los 5 V | `docs/hw19.md` §Secuencia de arranque | Osciloscopio | 🟡 2026-12-13: sin osciloscopio. En cada arranque el registro dice que el interruptor lee 0 y que la línea de sobrecarga está en reposo; conector a 4,99 V y 0 A |
| E12-B3-02 | Control de humedad | Consignas 40, 60 y 80 %RH | Ventana de 5 s, duty de 0 a 95 %; consigna de 20 a 90 % en pasos de 5 | `PID.cpp:40, 288-300, 405-409`, `main.h:362-371` | Humidificador | 🟡 2026-12-13: desde la pantalla, con 52-54 %RH en el banco abierto: consigna 50, apagado; 55, encendido el 13 % del tiempo (621-703 ms por ventana); 60, el 37 % (1703-2027 ms); seis encendidos en 30 s. La humedad no sigue a la consigna en el banco abierto: la regulación hasta la consigna, las consignas 40 y 80 y el tope del 95 % quedan sin hacer (nota 2) |
| E12-B3-03 | Alarma de desviación de humedad | Tras 30 min, desviar más de 10 %RH | BAJA; se retira por debajo de 5 %RH de desviación | `security.cpp:210-214, 864-874` | Humidificador | ⬜ |
| E12-B3-04 | (S) Cortocircuito del humidificador | Provocar `USB_FAULT` (sobrecarga en J13) | Humidificador apagado y control de humedad parado hasta apagarlo y encenderlo, sin `AlarmId` (PRB-66; el FW actual lo reintenta cada segundo) | `security.cpp:1042-1055`, `docs/alarms.md` §3 | Carga de prueba | ⬜ Solo en las pruebas del PC |
| E12-B3-05 | Humidificador frente a alarmas | Corte térmico con humidificador en marcha | Se para y vuelve solo al retirarse la alarma (PRB-05; en el FW actual sigue funcionando) | `docs/alarms.md` §3 | Humidificador | 🟡 2026-12-13: con la id 5 forzada y el lazo al 37 %, apagado los 12 s que duró y vuelve al soltarla. Sin hacer con las ids 1 y 2 ni con el estímulo real |

**Notas del banco de B3** (2026-12-13; humidificador USB de 5 V en J13, con
agua; ventilador de cuatro hilos en J5):

1. **Primera activación** (`hum=on` por `POST /debug/act`): pulsos de 5 s y de
   30 s con el ventilador a 4000 rpm. Corriente del conector 0,34 a 0,37 A
   (las notas de la V19 dicen 0,264 A), tensión de 4,99 a 4,95 V, línea de
   sobrecarga en reposo, sin alarmas. Niebla vista por Alex. La corriente leída
   tarda de 1,5 a 2 s en subir y en bajar; sin aclarar si es el promediado del
   INA3221 o el consumo real.
2. **El banco es abierto:** la niebla no llega al sensor de aire y la humedad
   medida apenas cambia (52 a 54 %RH). La regulación hasta la consigna necesita
   un recinto cerrado o la incubadora completa.
3. **Fallo propio encontrado y corregido:** `CTRL,STATE` confirmaba solo el
   control de temperatura, y la pantalla retira a los 10 s una orden que no se
   le confirma. El control de humedad se apagaba solo a los 10 s de encenderlo.
   Ahora se confirma también el bit de humedad.
4. **La integral (PRB-68), vista:** al bajar la consigna de 60 a 50 con 53,8 %RH
   medidos, el lazo siguió pidiendo 876 ms por ventana. Es el comportamiento
   del firmware actual, reproducido a propósito.
5. **Sin hacer:** sobrecarga real, depósito vacío (PRB-69), prueba de arranque
   de 100 ms (PRB-67), alarma de desviación de humedad y reanudar la humedad
   tras un reinicio.
6. **Sensor de aire desenchufado de J14 con el lazo en marcha** (consigna 60,
   Alex): a los 4 s del primer fallo de lectura el humidificador se apaga
   («NO HUMIDITY TO REGULATE WITH») y salta la id 3. Al enchufarlo, 19 s
   después, la id 3 se retira y el lazo reanuda solo.
7. **Humidificador desenchufado de J13 con el lazo en marcha** (por error, 90
   s): la salida sigue conmutando y la corriente del conector lee 0,000 A,
   frente a 0,34 A con el módulo puesto. Nada lo detecta, ni aquí ni en el
   firmware actual; la corriente lo permitiría (PRB-69).

**B3 cerrado por Alex el 2026-12-13**, con estos pendientes anotados:

1. **Sin probar en el banco:** sobrecarga real del conector, depósito vacío
   (PRB-69), prueba de arranque de 100 ms (PRB-67), alarma de desviación de
   humedad, reanudar la humedad tras un reinicio y los cortes por las ids 1 y
   2 (E12-B3-05).
2. **Necesita un recinto cerrado o la incubadora completa:** la regulación
   hasta la consigna (el banco es abierto y la niebla no llega al sensor).
3. **Por decidir con Pablo:** la integral que sigue pidiendo humedad tras
   bajar la consigna (PRB-68) y detectar el humidificador desenchufado por su
   corriente (PRB-69).

## B4. Fototerapia y su temporizador

Empezado el 2026-12-13. Escrita la lógica pura (`phototherapy_control` y
`phototherapy_timer`, en `components/incunest_dc_control`) con sus pruebas en
el PC (`test_dc_phototherapy_control`, 22 casos; `test_dc_phototherapy_timer`,
15 casos), e integrada el mismo día en la placa base: salida
(`drivers/lamp_pwm`), tarea de control, alarma 20, enlace con la pantalla,
guardado y reanudación, y la orden de banco `lamp=`. El plan y sus cinco
decisiones de seguridad los aprobó Alex el 2026-12-13 (están en el
`README.md` de `Firmware_DC`). Compila y pasa las pruebas del PC.

**Grabado en la V19 del banco el 2026-12-13** (por WiFi, binario del commit
491b8202, con permiso de Alex). Primero se comprobó **sin encender la
lámpara**; después, el mismo día y con Alex delante, se encendió por pasos.
Lo que sigue va en el orden en que se hizo. Lo visto en la placa antes de
encenderla:

- Antes de grabar, la fototerapia guardada estaba apagada (`photo=false`,
  0 min), así que el reinicio no podía reanudar nada.
- Arranque: «lamp: PWM ready, off, first duty 91 (stored)»; pin de la lámpara
  a 0, sin enclavamiento, pantalla enlazada y `photo=0` en `CTRL,STATE`.
  Memoria interna libre 192 943 bytes (mínimo 188 531), como antes de B4.
  `/debug/state` cabe con la sección `lamp` nueva.
- Con el ventilador encendido 8 s por orden de banco, la habilitación común
  sube y la lámpara sigue a 0: carril de la lámpara 12,07 V y 0,00 A, ningún
  enclavamiento, ninguna alarma.
- Qué cortaría la lámpara (`would_cut_lamp`, forzando cada alarma): sí con
  la 1 (corte térmico de aire), la 2 (de piel), la 5 (ventilador) y la 13
  (subtensión); no con la 3, la 6 ni la 12. Es la regla de la decisión 1.
- La alarma 20 forzada desde el banco conserva su silencio (599 s al segundo,
  595 s a los 5 s): el arreglo de `alarm_detectors` funciona en la placa.
- `lamp=off` se acepta; `lamp=256` y `lamp=on` se rechazan.
- La grabación por WiFi funciona con el watchdog de tareas de 5 s que
  reinicia (corrección de la revisión del PR #62). El reinicio por watchdog
  en sí sigue sin provocarse en la placa.

**Primera orden a la lámpara, 2026-12-13**, con permiso de Alex: orden de
banco `lamp=10 for=5` (PWM 10 de 255, un 4 %). La placa la ejecutó: salida
activa 5,0 s exactos según el registro, ventilador a 3 837 rpm, línea de la
lámpara a 12,07 V, sin enclavamiento ni alarmas, y apagada sola al acabar.
**La corriente leída fue 0,00 A durante toda la orden**: a ese PWM se
esperan unas pocas decenas de miliamperios de media, así que la lectura no
dice si la lámpara lució.

Repetida a `lamp=25 for=5` (un 10 %, el nivel de la prueba de arranque del
firmware actual): otra vez 0,00 A, cuando el firmware actual exige ahí al
menos 0,049 A. El sensor sí medía en su canal del ventilador (0,06 A). Alex
encontró **flojo el conector de la lámpara** y lo apretó. Tercera orden,
`lamp=25 for=5`: **0,10 a 0,13 A en la lámpara** con 12,06 V, y la corriente
del sistema sube de 0,32 a 0,44 A; 5,0 s y apagado solo, sin enclavamiento
ni alarmas. Es la primera vez que la lámpara conduce con IncuNest-DC.

De paso queda visto el caso del mal contacto (decisión 4, PRB-71): con el
conector flojo la corriente es 0,00 A exactos, por debajo de los 0,05 A en
los que el lazo deja de subir el PWM. Con el lazo en marcha eso habría dado
la alarma 20 a los pocos segundos; falta verlo (fila E12-B4-05).

**Primera sesión con el lazo, 2026-12-13**, con permiso de Alex: una línea
`HMI,…,photo=1,…,1` por `/debug/inject` (fototerapia con temporizador de
1 min, sin control de temperatura), leyendo el estado cada segundo.

- Arranca en PWM 91 (la semilla guardada), 3 s de asentamiento y después
  regula. Corriente leída entre 0,38 y 0,49 A, **media 0,44 A** en los 56 s
  de lazo (objetivo 0,45 A); PWM entre 82 y 92.
- El PWM sube 1 cuenta por segundo como mucho y hubo dos bajadas bruscas, de
  90 a 82 y de 89 a 82, tras lecturas de 0,49 y 0,45 A. La corriente leída
  salta ±0,05 A de un segundo a otro con el PWM quieto: no cumple el
  «± 0,02» de la fila E12-B4-01 muestra a muestra. No sé si es la lámpara o
  la medida (PWM de 10 kHz frente al tiempo de conversión del sensor); hay
  que mirarlo antes de dar la fila por buena.
- A los 9 s la placa guardó el PWM de trabajo («stored: working PWM of the
  lamp 92»). No he comprobado todavía que sea lo que se lee tras reiniciar.
- **Temporizador:** caduca a los 60,0 s exactos por el registro de la placa;
  la lámpara se apaga, se retira la orden y la pantalla pasa a mandar
  `photo=0` en el segundo siguiente. La pantalla devolvió `photo=1` con 1 min
  y después con 0 min, y la placa no rearmó el temporizador.
- Corriente del sistema 0,72 a 0,80 A con lámpara y ventilador; ventilador a
  4 000 rpm; calefactor a 0; ningún enclavamiento, ninguna alarma.

**Corte por alarma con la lámpara encendida, 2026-12-13** (decisión 1), con
permiso de Alex: sesión de 2 min ordenada igual; a los 20 s, fallo de
ventilador forzado desde el banco (`force=5`) durante 10 s.

- La lámpara se apaga 11 ms después de declararse la alarma («the alarms
  STOP the lamp») y la corriente cae a 0,00 A en 3 s. El ventilador sigue
  girando (la alarma era forzada) y suena la alarma.
- Durante el corte la orden sigue en vigor (`photo=1` en `CTRL,STATE`), la
  pantalla la sigue mandando y **no se declara la alarma 20**: una lámpara
  parada por una alarma no tiene fallo.
- Al retirar la alarma la lámpara vuelve sola 11 ms después, en PWM 88, con
  sus 3 s de asentamiento, y el lazo sigue (0,42 a 0,50 A).
- El temporizador no se para con el corte: la sesión acaba a los 120,0 s
  del arranque y la lámpara se apaga.
- La placa guardó el PWM de trabajo tres veces entre las dos sesiones (92,
  90 y 88): conviene mirar cada cuánto escribe en la memoria.

**Reanudación tras un reinicio, 2026-12-13**, con permiso de Alex: sesión de
2 min ordenada igual y `POST /restart` a los 70 s (reinicio por software,
`reset reason 3`).

- A los 60 s la placa había guardado «queda 1 min» (redondeo hacia arriba).
  Tras el reinicio: «resume after the reset: phototherapy ON, 1 min left of
  its timer», y la lámpara se enciende sola 1,16 s después de arrancar, en
  PWM 87 (el último valor de trabajo guardado), con sus 3 s de asentamiento.
  Sin prueba de arranque, sin alarmas, la pantalla sigue enlazada.
- Durante los primeros 70 ms del arranque la lámpara está retenida («the
  alarms STOP the lamp») hasta que la tarea de alarmas corre.
- **Quien acabó la sesión fue la pantalla**, no el temporizador de la placa:
  mandó `photo=0` a los 120 s del comienzo original, cuando al temporizador
  reanudado le quedaban 12 s (por el redondeo a minutos enteros). La placa
  obedeció: «phototherapy timer stopped by the display». Es el orden
  correcto, pero quiere decir que la pantalla lleva su propia cuenta.
- La humedad y la temperatura, que estaban apagadas, siguieron apagadas.
- Segundo reinicio con la fototerapia ya apagada: la lámpara no se enciende,
  lo guardado dice `photo=0` y 0 min, y el PWM inicial leído es 91, el
  último que la placa había guardado. Queda así comprobado que el PWM de
  trabajo guardado es el que se lee al arrancar.

**Fallo de lámpara (alarma 20), 2026-12-13** (fila E12-B4-05, primera
mitad), con Alex desconectando la lámpara encendida en una sesión de 4 min.

- Al desconectar, la corriente cae a 0,00 A y el PWM se queda en 91: el
  lazo no sube (decisión 4).
- La alarma 20 se declara unos 4 a 5 s después («lamp: NO CURRENT, lamp
  fault (0.000 A at duty 91)»), con prioridad MEDIA y sonido. No corta nada:
  la salida sigue activa y la orden en vigor.
- Al reconectar, la alarma se retira en 1 s («no fault any more (0.400 A at
  duty 92)») sin que nadie la rearme.
- Tras reconectar la corriente leída llegó a 0,52 A con el PWM en 94, antes
  de que el lazo bajara a 85.

Falta la segunda mitad de la fila (sin medida de corriente: desconectar el
sensor principal), que no se puede hacer sin soldador.

**Lazo y ruido de la medida (hallazgo PRB-76).** En las cuatro sesiones el PWM
hace un diente de sierra entre 82 y 94: la corriente leída salta ±0,05 A con
el PWM quieto, la banda del lazo es de ±0,02 A, y el lazo sube 1 cuenta con
cada lectura baja y baja 7 u 8 con dos altas seguidas. La resolución de la
medida es de 8 mA por cuenta (R17 = 5 mΩ) y la conversión dura 140 µs frente
a un PWM de 10 kHz. El firmware actual usa la misma regla, la misma
configuración del sensor y la misma frecuencia, así que se espera igual
allí, sin haberlo medido. La fila E12-B4-01 queda abierta por esto.

**Sesión ordenada tocando la pantalla, 2026-12-13** (fila E12-B4-03), con
Alex delante; los toques se dieron con la orden de banco de la pantalla
(`POST /debug/touch`) y se comprobó cada paso con una captura.

- PHOTOTHERAPY TURN ON abre el diálogo del bebé (SKIP) y después el aviso de
  protección ocular (ISO 7010 M025); la orden no sale hasta pulsar su TURN
  ON. Entonces la placa enciende la lámpara **sin temporizador**
  («phototherapy ordered ON by the display, no timer»).
- El panel del temporizador propone 4:00 y los botones − y + lo mueven de
  20 en 20 min (4:00, 3:40, 4:20). Al pulsar START la placa arma el
  temporizador con esos minutos («phototherapy timer: 260 min») y la
  pantalla pasa a «RUNNING».
- **La X de cancelar no hace nada** (hallazgo PRB-77): tras dos toques la
  pantalla sigue en «RUNNING» y la placa sigue descontando. La pantalla
  manda `photo=1` con 0 minutos, que la placa trata como ambiguo y no para
  un temporizador en marcha; es lo mismo que hace el firmware actual.
- TURN OFF apaga la lámpara y para el temporizador en el mismo segundo
  («phototherapy timer stopped by the display»).
- No se han probado los extremos del rango (120 y 600 min) ni se ha dejado
  caducar un temporizador armado desde la pantalla (el mínimo son 2 h).

Sin hacer todavía: línea rezagada (E12-B4-04, no se dio: la pantalla retiró
la orden enseguida), corte por una alarma real (no forzada), arranque en
frío con una sesión guardada (E12-B4-02), reanudación con la humedad
encendida antes del reinicio y medir la corriente de la lámpara con un
instrumento externo.

Dos diferencias con lo que dicen las filas, a propósito:

- **E12-A3-02** dice que `photo` es «lámpara aplicada». En DC es la orden en
  vigor en la placa: con la lámpara parada por una alarma sigue en 1, para
  que la pantalla no retire la orden y la lámpara vuelva sola (decisión 1).
- **E12-B4-02**: en DC la lámpara no se enciende en el arranque en ningún
  caso (decisión 3), así que no hay destello posible que comprobar; la fila
  se cierra viendo en el banco que el pin se queda a 0 tras un arranque en
  frío con una sesión anterior guardada.

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-B4-01 | Lazo de intensidad | Encender la lámpara y medir la corriente | Objetivo 0,45 A ± 0,02; sube 1 cuenta por segundo como mucho, baja hasta 20; PWM mínimo 10; empieza a regular a los 3 s | `include/config/task_config.h:81-92`, `known_issues.md` #17 y #21 | Lámpara, pinza | ⬜ parcial 2026-12-13: regula con media 0,44 A, sube 1 cuenta/s, empieza a los 3 s; la corriente leída salta ±0,05 A y el PWM hace diente de sierra (PRB-76); falta medir con pinza |
| E12-B4-02 | (S) Sin destello al arrancar | Arranque en frío tras una sesión | Ningún destello de 1 s | `known_issues.md` #17a | Lámpara | ⬜ arranque en frío sin probar; 2026-12-13: tras un reinicio por software con la fototerapia apagada, el pin se queda a 0 |
| E12-B4-03 | Temporizador | `+`/`−`, iniciar, cancelar, dejar caducar | Pasos de 20 min, de 120 a 600 min; al caducar, la lámpara se apaga | banco §18, `Display_HMI/include/main.h:206-210` | Lámpara | ❌ 2026-12-13: la X de cancelar no hace nada (PRB-77). Bien: pasos de 20 min, START arma el temporizador, caducidad a 60,0 y 120,0 s (línea inyectada), TURN OFF. Sin probar: extremos 120 y 600 min |
| E12-B4-04 | (S) Trama rezagada tras caducar | Dejar caducar con la pantalla mandando `photo=1` sin minutos | Se ignora hasta ver `photo=0`; una sesión nueva con minutos sí se acepta | `photo_expiry_latch.h`, `known_issues.md` #4 | Lámpara | ⬜ no se dio en el banco: la pantalla retiró la orden en el segundo siguiente a caducar |
| E12-B4-05 | Fallo de lámpara | Desconectar la lámpara encendida; desconectar el INA principal | Tras 3 s y 5 ciclos de 1 s < 0,05 A, id 20 MEDIA; se retira a 0,08 A; sin medida, igual tras 5 ciclos | `docs/alarms.md` §1, `photo_fault.h:36-47` | Lámpara | ⬜ parcial 2026-12-13: lámpara desconectada, id 20 MEDIA a los 4-5 s, se retira sola al reconectar, PWM quieto; sin hacer el caso sin medida (sensor desconectado) |
| E12-B4-06 | Minutos por bebé | Sesión de fototerapia con bebé | Suman en `phototherapyMin` del bebé solo con lámpara aplicada y sin fallo | `CommTask.cpp:1201-1215` | Lámpara | ✅ 2026-12-13: sesión desde la pantalla con bebé, lámpara encendida 137 s (0,42-0,44 A): 2 minutos en `phototherapyMin` del bebé, escritos al apagar; la lista muestra «Photo 2m». Sin hacer: con fallo de lámpara declarado (probado en el PC) |

**B4 cerrado por Alex el 2026-12-13**, con estos pendientes anotados:

1. **Sin probar en el banco:** arranque en frío con una sesión guardada
   (E12-B4-02), línea rezagada tras caducar (E12-B4-04), corte de la lámpara
   por una alarma real (solo se ha forzado), reanudación con la humedad
   encendida antes del reinicio, extremos del temporizador (120 y 600 min),
   caducidad de un temporizador armado desde la pantalla, y el caso sin
   medida de corriente (E12-B4-05, segunda mitad).
2. **Sin medir:** la corriente real de la lámpara con una pinza o un
   osciloscopio, para saber cuánto del salto de ±0,05 A es ruido (PRB-76).
3. **Sin escribir:** minutos de fototerapia por bebé (E12-B4-06), la
   indicación de las horas de lámpara (el contador ya existe, E12-A2-12). El límite de corriente con la lámpara
   encendida (PRB-71) se escribió el 2026-12-26: corte a 2,0 A (DIF-197), sin probar en el banco.
4. **Por decidir con Pablo:** promediar la corriente antes del lazo (PRB-76),
   la orden de cancelar el temporizador (PRB-77), las tres cláusulas de la
   IEC 60601-2-50 (PRB-75) y qué hace la lámpara si se pierde la pantalla en
   una sesión sin temporizador (PRB-70).
5. **Provocado en la placa el 2026-12-13** (orden de banco
   `crash=task_wdt 1234`): la tarea de control deja de alimentar el
   watchdog de tareas y la placa se reinicia a los 5 s (motivo 6), con
   `restoreState=1` (reanuda, PRB-63). Corrección de la revisión del PR #62.
## B5. Alimentación y batería

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-B5-01 | Configuración del cargador | Enchufar 24 V con el log a la vista | PWM 800 kHz e IIN 8 A releídos; VINDPM 12 544 mV; carga a 14,4 V y flotación a 13,65 V | `docs/hw19.md` tabla V19.A, §Banco, §Cargador y red | 24 V, batería | ⬜ parcial 2026-12-13, sin adaptador: configurado al primer intento, ChargeOption0 releído 0x050E (800 kHz, bajo consumo quitado) y los demás iguales menos VINDPM, que se relee 0x0000; falta con 24 V |
| E12-B5-02 | Política de carga | Batería por encima de 15,0 V y por debajo de 10,5 V | Inhibida por encima de 15,0 V (libera bajo 14,7 V); 512 mA por debajo de 10,5 V (vuelve sobre 11,0 V) | `charge_policy.h:32-37` | Fuente como batería | ⬜ |
| E12-B5-03 | Corte de red sostenido | Desenchufar la red en terapia | Alarma id 7 MEDIA (latencia real ~7 s por la caída de VBUS), pop-up e icono BATERÍA en Main y Lock; la terapia sigue | banco §19, `docs/hw19.md` §Cargador y red, `mains_detector.h:65` | 24 V, batería | ⬜ parcial 2026-12-13, con la red fingida: id 7 MEDIA a los 0,3-0,4 s de la segunda lectura sin red, banda «!! MAINS INTERRUPTION» en Lock, no corta nada; falta el corte de verdad con terapia y el icono de batería |
| E12-B5-04 | Cortes breves | Varios cortes de menos de 5 s | Ningún aviso (⚠ ver anexo B, duda 6) | banco §19 | 24 V | ⬜ |
| E12-B5-05 | Retorno de la red | Corte de 1 min y de 12 min | Se retira tras 10 lecturas seguidas con red; sin levantadas espurias en el registro | `mains_detector.h:66, 81`, banco §19 | 24 V | ⬜ parcial 2026-12-13, con la red fingida: se retira a las 10 lecturas (1,9 s); falta con red de verdad |
| E12-B5-06 | Arranque en batería | Arrancar sin red | Nunca avisa hasta ver red en 2 lecturas | `docs/alarms.md` §1 | Batería | ⬜ parcial 2026-12-13: dos arranques por J9 sin red y más de 170 lecturas, ningún aviso; con red fingida se arma a la segunda lectura. Falta con batería y red de verdad |
| E12-B5-07 | (S) Cargador mudo | Con la alarma declarada, desconectar el BQ25730 del I2C; arrancar sin él y conectarlo a los 2 min | La alarma se mantiene; a los 30 s log de ceguera; al volver se configura solo con reintentos de 5 s a 5 min | banco §19, `mains_detector.h:85`, `docs/alarms.md` §9 | Acceso al bus | ⬜ parcial 2026-12-13, con `mains=fail`: la alarma declarada se mantiene sin lectura válida; falta desconectar el cargador de verdad |
| E12-B5-08 | Silencio del corte de red | Silenciar durante el aviso | Pausa de 10 min; banner e icono siguen; si sigue sin red, vuelve a sonar | banco §19 | 24 V | ⬜ |
| E12-B5-09 | (S) Subtensión | Ver A5-13 | Igual que A5-13 | — | Fuente regulable | ⬜ |
| E12-B5-10 | Quitar y poner la red con carga | Calefactor a tope, quitar y poner 24 V | Sin reinicio; tope del calefactor 255 → 127 → 102 → 255 | `docs/hw19.md` banco 2026-11-19 | 24 V, calefactor | ⬜ |
| E12-B5-11 | (S) Reserva de energía del aviso | En terapia y sin red, medir cuánto sigue vivo y sonando | ≥ 10 min con la batería a nivel de servicio; zumbador y micro cuelgan de VSYS | banco §20 | Batería, cronómetro | ⬜ |
| E12-B5-12 | Indicador de batería y batería baja | — | Hoy desactivados (`PROTO_BATT_ENABLED 0`): no hay `CTRL,BATT` ni id 21 | `PROTOCOL.md` CTRL,BATT, `protocol.h:82` | — | ✅ 2026-12-13: con el indicador diciendo «batería baja» (6 %, descargando) la id 21 no se declara; `CTRL,BATT` no se manda |
| E12-B5-13 | Apagado | Pulsación larga del botón; quitar la red con batería | El botón no apaga (deshabilitado); ⚠ sin fuente para el apagado en batería | `src/main.cpp:1435-1440` | Batería | ⬜ |

**B5, estado al 2026-12-13.** Plan aprobado por Alex ese día, con cinco
decisiones (están en el `README.md` de `Firmware_DC`). Escrito, compilado y
grabado en la V19 del banco ese mismo día (resultados, más abajo). En el PC, 66 grupos de pruebas
pasan, entre ellos los nuevos del cargador (`test_dc_charger_config`,
`test_dc_charger_supervisor`, `test_dc_battery_persist`) y los casos nuevos
del corte de red en `test_dc_alarm_detectors` y `test_dc_alarm_bench`.

Lo que se puede y lo que no se puede probar con el material que hay:

1. **Banco como está** (fuente de 12 V en J9, nada en J11): configuración
   del cargador y relectura (E12-B5-01, sin el adaptador), medidas del
   cargador distintas de cero, alarma 7 que no salta nunca sin haber visto
   red (E12-B5-06), indicador y batería baja apagados (E12-B5-12), botón sin
   función (E12-B5-13) y la alarma 7 con la red fingida (`mains=1`,
   `mains=0`), que prueba el detector, el aviso y el silencio (E12-B5-03 y
   -08 a medias).
2. **Sin batería de plomo de 12 V** (Alex no tiene, 2026-12-13) no se puede
   probar la carga (absorción, flotación, política de carga, E12-B5-02), el
   corte de red de verdad con la terapia en marcha (E12-B5-03, -04, -05,
   -10), la reserva de energía del aviso (E12-B5-11) ni el indicador.
3. **Precaución:** con el cargador configurado, no conectar nada en J11
   mientras la fuente de 12 V siga en J9.

**Primera vez en la placa, 2026-12-13** (V19 del banco grabada con permiso
de Alex; fuente de 12 V en J9, nada en J11, todo apagado):

- El cargador queda configurado al primer intento, en la tarea de sensores,
  unos 1,2 s después del arranque. `ChargeOption0` se relee 0x050E: 800 kHz
  y el modo de bajo consumo quitado. Sus medidas dejan de salir a 0: VBAT
  12 096 mV, VSYS 12 160 mV (el INA de la placa lee 12,07 V), VBUS 0.
- **VINDPM se relee 0x0000** justo después de escribir 0x2480, las dos veces
  (dos arranques). Sin adaptador en J11 no se puede saber si el valor se
  queda al enchufarlo; la configuración se repite entera al volver la red,
  como hoy. Sin explicar: mirarlo el día que haya adaptador.
- Red: el registro y el pin CHRG_OK dicen «sin red» (válida, ausente), el
  detector no se arma y la alarma 7 no salta.
- Indicador: recupera de la memoria un 6 % que había dejado el firmware
  actual y, con la fuente en el conector de batería, lo da por batería
  descargándose y baja. Es el caso por el que el indicador y la alarma 21
  están apagados: la máscara de alarmas sigue en 0.
- Alarma 7 con la red fingida (`POST /debug/sim`): `mains=1` arma el
  detector; `mains=0` la declara a los 315 ms (dos lecturas), MEDIA, con
  sonido y sin cortar nada; la pantalla pinta la banda «!! MAINS
  INTERRUPTION»; con `mains=fail` se mantiene; `mains=1` la retira a los
  1,89 s (diez lecturas); al volver a la lectura real (sin red, ya armado)
  se declara otra vez a los 395 ms. Un reinicio desarma el detector y la
  máscara vuelve a 0.
- Pila de la tarea de sensores: quedan libres 4280 de 6144 bytes (usa unos
  1860), sin haber escrito todavía el indicador en la memoria. Memoria
  interna libre: 190 711 bytes (antes de B5, 192 575).
- El calefactor sigue clasificando la fuente como «batería» (tope 102): sin
  adaptador CHRG_OK no sube, como antes de B5.
- Sin hacer en este banco: silenciar la alarma 7 (E12-B5-08), el botón
  (E12-B5-13) y un fallo de escritura del cargador de verdad.

**Decisión de Alex, 2026-12-13:** la alimentación por J11 (adaptador) se
abordará más adelante; de momento las incubadoras se alimentan por J9. Las
comprobaciones que piden adaptador o batería (E12-B5-01 con 24 V, -02, -03,
-04, -05, -08, -10 y -11, el paso a flotación y el VINDPM que se relee a 0)
quedan aplazadas hasta entonces, no olvidadas. Con la alimentación por J9 y
sin batería, el equipo se comporta como este banco: el detector de red no se
arma nunca, el calefactor queda con el tope de «batería» y un corte de
alimentación apaga el equipo (registro de hallazgos, PRB-53 y PRB-78).

**B5 cerrado por Alex el 2026-12-13**, con estos pendientes anotados:

1. **Aplazado hasta que se aborde la alimentación por J11** (decisión de
   Alex): todo lo que pide adaptador o batería. La configuración con 24 V
   (E12-B5-01), la política de carga (-02), el corte de red de verdad y sus
   cortes breves, su retorno y su silencio con red real (-03, -04, -05,
   -08), quitar y poner la red con carga (-10), la reserva de energía del
   aviso (-11), el paso de absorción a flotación, el indicador de batería
   con una batería, y el VINDPM que se relee 0x0000 sin adaptador.
2. **Sin probar en este banco:** silenciar la alarma 7 (E12-B5-08, con la
   red fingida), el botón de apagado (E12-B5-13), un cargador que deja de
   contestar de verdad (E12-B5-07: reintentos de 5 s a 5 min y aviso de
   ceguera a los 30 s) y la escritura del indicador en la memoria (solo se
   ha visto la lectura).
3. **Apagado tras su bandera, como hoy:** indicador de batería
   (`CTRL,BATT`) y alarma de batería baja (21). Se encienden con
   `PROTO_BATT_ENABLED` en la placa y en la pantalla a la vez.
4. **Por decidir con Pablo:** qué hace el equipo tras un corte de
   alimentación sin batería (PRB-78), el tope del calefactor con la fuente en
   J9 (PRB-53) y la corrección de la flotación en el firmware actual (PRB-79).

## C1. Pulsioximetría (`incunest_afe4490`)

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-C1-01 | Versión de la librería | Ver la versión enlazada | La misma que el FW actual (v0.124) | `PROTOCOL.md` CTRL,PROBE | — | ✅ 2026-12-13: el log de arranque y `board.spo2.lib` dicen `0.124b` (la v0.124 con el arreglo de compilación para ESP-IDF 6) |
| E12-C1-02 | Estados de sonda | Sin sonda, sonda sin dedo, dedo, bajo la lámpara | `CTRL,PROBE` al cambiar y cada 2 s fuera de `2`; sin dedo suele ser `4`; con la lámpara puede ser `3` | `PROTOCOL.md` CTRL,PROBE | Sonda SpO2, lámpara | 🟡 2026-12-13, con Alex moviendo la sonda: dedo fuera → `4`; sonda desenchufada → `0`; enchufada sin dedo → `4`; dedo → `2`; la pantalla sigue cada cambio. Al desenchufar, la librería dio `2` unos 5 s (canales en −11800, sin valores) antes de pasar a `0`. Sin hacer: bajo la lámpara |
| E12-C1-03 | Constantes y onda | Sonda aplicada | `CTRL,VIT` cada 1 s y `CTRL,PPG` a 50 Hz solo con estado `2`; `0` = sin valor y la pantalla pinta `--` | `PROTOCOL.md` CTRL,PPG, CTRL,VIT | Sonda SpO2 | ✅ 2026-12-13: con la sonda en un dedo, 10 `CTRL,VIT` y 500 `CTRL,PPG` en 10,2 s (509 muestras: se salta más o menos una por segundo, cuando el bucle manda las líneas largas); la pantalla pinta la onda, PR, SpO2 y PI. Sin valores (recién aplicada), `0` y la pantalla pinta `--`: probado en el PC |
| E12-C1-04 | Valores frente al FW actual | Misma persona, misma sonda, los dos firmwares | Mismos HR, SpO2 y PI (rango HR 30–260, PI con dos decimales bajo 1 %) | `PROTOCOL.md` CTRL,VIT | Sonda, simulador si hay | ⬜ |
| E12-C1-05 | (S) Dato caducado | Enmascarar DRDY unos 15 s | En 1–3 s deja de llegar `CTRL,VIT` y llega `CTRL,PROBE,0`; a los 10 s un log de parada; sin reinicio de la librería; vuelve sola | `docs/hw19.md` §AFE4490 y checklist 13, `afe_watchdog.h:49-51` | Acceso a IO17 | ⬜ |
| E12-C1-06 | Pantalla arrancada con sonda puesta | Reiniciar la pantalla con la sonda aplicada | El panel de pulsioximetría aparece sin quitar la sonda | `PROTOCOL.md` CTRL,PROBE | Sonda SpO2 | ✅ 2026-12-13: pantalla reiniciada (pánico forzado) con la sonda en el dedo: la placa reenvía `CTRL,PROBE,2` y el panel de pulsioximetría vuelve solo, con onda y valores |
| E12-C1-07 | Picos tras un arranque en frío | Arranque en frío y onda durante 5 min | Igual que el FW actual (defecto de hardware conocido) | `known_issues.md` #28 | Sonda SpO2 | ⬜ |

**C1, estado al 2026-12-13.** Escrito, probado en el PC y **grabado en la V19
del banco** ese día con permiso de Alex; probado con su sonda de SpO2. Qué hay:

- La librería `incunest_afe4490` viene de su repositorio, fijada al commit de
  su etiqueta `v0.124b` (`motherBoard/main/idf_component.yml`), y se compila
  tal cual con la construcción para ESP-IDF que trae. El firmware actual usa
  la `v0.124`; la `v0.124b` es el mismo código con un arreglo de compilación
  para ESP-IDF 6 (fila E12-C1-01).
- Componente `incunest_dc_spo2` (lógica pura, con su `README.md`): qué manda
  la placa a la pantalla y cuándo (`CTRL,PROBE`, `CTRL,VIT`, `CTRL,PPG`), con
  11 pruebas en el PC.
- En la placa (`motherBoard/main/modules/spo2`): reinicio del AFE por PDN, bus
  SPI, los tres ajustes del firmware actual (HGAC, onda en `NORM_PI`, filtro
  0,5-20 Hz), una tarea que toma una muestra cada 20 ms y la vigilancia de
  dato caducado (más de 1 s sin muestra: «sin lectura»; más de 10 s: una línea
  de log). Prioridades de las tareas de la librería, las del firmware actual.
- `HMI,UI_READY` y `HMI,REQ,STATE` piden ya el reenvío de `CTRL,PROBE` (fila
  E12-A3-08).
- En `/debug/state`, objeto `board.spo2`: lectura, magnitudes sin elaborar,
  muestras por segundo, paradas y líneas enviadas.
- La interrupción de la librería entra en el servicio de interrupciones que
  también corre mientras se escribe la flash; `tools/check_isr_iram.py` la
  comprueba en cada compilación.

Decisiones de Alex (2026-12-13): ninguna alarma de SpO2 ni de pulso, como hoy;
los valores se muestran y se ocultan como hoy.

**Primera vez en la placa, 2026-12-13** (V19 del banco, todo apagado, sonda de
Alex):

- El chip arranca a la primera («Started: PRF=500 Hz, NUMAV=8») 2,4 s después
  del reinicio; la tarea lee 50 muestras por segundo, sin paradas.
- Con la sonda en un dedo la pantalla muestra la onda y valores creíbles (PR
  60-66, SpO2 99-100, PI 3-10 %).
- Estados de la sonda y reinicio de la pantalla con la sonda puesta: filas
  E12-C1-02 y E12-C1-06.
- **Memoria interna:** 131,9 kB libres en marcha (181,5 kB antes de C1), mayor
  bloque 55 kB, mínimo 127,7 kB. Los 50 kB son la librería: sus cuatro tareas,
  sus memorias de trabajo y la cola.
- Pila libre: tarea de pulsioximetría 3044 de 4096 bytes; tarea de
  comunicación 5016 de 8192.
- El log de arranque lleva dos líneas de error de ESP-IDF, «GPIO isr service
  already installed», una por la llamada propia y otra por la de la librería.
  No son un fallo: el servicio lo instala antes el tacómetro.
- Ningún fallo en el enlace con la pantalla ni alarmas.

**Sin hacer:** comparar valores con el firmware actual (E12-C1-04), dato
caducado en la placa (E12-C1-05, pide acceso a IO17; probado en el PC), picos
tras un arranque en frío (E12-C1-07) y la sonda bajo la lámpara.

**C1 cerrado por Alex el 2026-12-13**, con estos pendientes anotados:

1. Comparar HR, SpO2 y PI con el firmware actual, misma persona y misma sonda
   (E12-C1-04).
2. Dato caducado en la placa, enmascarando DRDY (E12-C1-05; probado en el PC).
3. Picos tras un arranque en frío (E12-C1-07) y la sonda bajo la lámpara
   (E12-C1-02).
4. Por decidir: dar un búfer de transmisión al enlace con la pantalla, para
   que la onda no pierda una muestra por segundo cuando salen las líneas
   largas (E12-C1-03).
5. Para la librería, no para DC: al desenchufar la sonda da «aplicada» unos
   5 s antes de «desconectada» (E12-C1-02).
6. Vigilar la memoria interna en E1.3: la librería cuesta 50 kB.

## C2. Perfiles de bebé e historial

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-C2-01 | Alta por el asistente | Nombre, semanas, sexo, peso | `PROFILE_NEW` persiste al instante (nombre ≤ 23); `PROFILE_SEX`; `PROFILE_RANGE` con el rango NTE | `PROTOCOL.md` PROFILE_NEW, PROFILE_SEX, PROFILE_RANGE | — | 🟡 2026-12-13: alta desde la pantalla Bebés (nombre, sexo, semanas y peso con sus teclados), ✅: la placa guarda el perfil, el sexo y el peso y la lista lo muestra. Asistente al encender humedad y fototerapia eligiendo un bebé existente, ✅: `PROFILE_SELECT`, la terapia arranca y la pantalla muestra el nombre. Sin hacer: alta nueva dentro del asistente y el rango de temperatura que aplica (pide el calefactor) |
| E12-C2-02 | Sin peso o sin edad | Peso SKIP; arrancar sin hora | SKIP: aire en manual y piel bloqueada; `ageKnown=0`: pide la edad a mano | `PROTOCOL.md` CTRL,PROFILE_RANGE | — | 🟡 2026-12-13, con Alex delante: peso omitido → modo aire con la consigna a mano. Con la placa sin hora (PRB-80) el asistente pide la edad a mano (0-365 días) y la placa la guarda (`age, seq 7: done`); con peso y edad propone el rango (1400 g y 5 días: 33,5 °C, rango 33,0-34,0). Sin comprobar: que el modo piel quede bloqueado sin peso |
| E12-C2-03 | Tres plazas y desalojo | Crear un cuarto bebé con uno controlando | Desaloja por FIFO el que no controla; si no hay elegible, `seq=0` | `PROTOCOL.md` PROFILE_NEW, `baby_profile_core.h:12` | — | ⬜ |
| E12-C2-04 | Alta clínica y canguro | Dar de alta con resultado y causa; canguro | Archiva y libera la plaza sin apagar el control; canguro suma sin alta; línea de 4 campos se descarta | `PROTOCOL.md` PROFILE_DISCHARGE, PROFILE_KANGAROO | — | 🟡 2026-12-13: alta clínica desde la pantalla (dos bebés de prueba, con resultado), ✅: libera la plaza, el historial pasa de 7 a 8 y su curva de peso pasa al archivo. Canguro por línea de banco, ✅ (la pantalla muestra «Kangaroo 1»). Línea malformada, ✅: descartada y contada. Sin hacer: con el control en marcha |
| E12-C2-05 | Historial y peso | Abrir Bebés, paginar, gráfica de peso | 10 por página; curva de ≤ 50 puntos | `PROTOCOL.md` PROFILE_HISTORY, WEIGHT_HISTORY | Bebés de prueba | 🟡 2026-12-13: la pantalla Bebés muestra los activos y el historial que dejó el FW actual, y la curva de peso de un bebé archivado (dos puntos), ✅. Sin hacer: paginar (hay menos de 10) y una curva larga |
| E12-C2-06 | (S) Identidad del bebé al mando | Reiniciar placa y pantalla por separado con terapia | `activeSeq` sobrevive; la pantalla contrasta la identidad; reiniciar la pantalla no cuenta como alta | `PROTOCOL.md` CTRL,STATE `activeSeq`, `known_issues.md` #23 y #24 | — | 🟡 2026-12-13, con humedad: reiniciando la placa, `activeSeq` sobrevive (7), pero la humedad no se reanuda (como hoy) y la pantalla saca el diálogo de salida; reiniciando la pantalla (pánico forzado), ✅: la placa sigue con la terapia y con el bebé, y la pantalla vuelve con la humedad encendida y el nombre del bebé, sin diálogo de salida. Sin hacer: con el control de temperatura, que sí se reanuda |
| E12-C2-07 | Diálogo de salida | Apagar una terapia de dos; apagar todas | Solo pregunta al apagar todas | `Display_HMI/include/ui/BabyExitDialog.h` | — | ✅ 2026-12-13, con Alex delante: apagar una de dos (humedad con temperatura) no pregunta; apagar la última sin alarma activa sí pregunta. Con una alarma crítica activa no pregunta, como manda `BabyExitDialog.cpp:310` |

**Bloque C, plan aprobado por Alex el 2026-12-13** («Sí, apruebo C»), con el
orden C2, C1, C3 y cinco decisiones:

1. Si el sistema de ficheros no se puede montar, se formatea, como hace hoy el
   firmware actual (`LittleFS.begin(true)`); el log lo dice a nivel de error.
2. La librería del pulsioxímetro se trae de su repositorio, fijada a la
   etiqueta `v0.124b` (C1).
3. Ninguna alarma de SpO2 ni de pulso, como hoy (C1).
4. Los valores se muestran y se ocultan en pantalla como hoy (C1).
5. La identidad del bebé tras un reinicio de la placa se porta tal cual; si el
   caso raro visto en la lectura se confirma al probarlo, va al registro de
   hallazgos.

**C2, estado al 2026-12-13.** Escrito, probado en el PC y **grabado en la V19
del banco** ese día con permiso de Alex; probado en la placa lo que no
enciende nada. Qué hay:

- Componente `incunest_dc_baby` (lógica pura, con su `README.md`): el guardado
  (`baby_store`), con los mismos datos, sitios y disposición que el firmware
  actual, y la sesión (`baby_session`): las diez órdenes `HMI,PROFILE_*` y
  `HMI,WEIGHT_HISTORY_REQ` con sus respuestas, el bebé al mando y los minutos
  de terapia de cada bebé (lo que quedó pendiente en B4, fila E12-B4-06).
- En la placa (`motherBoard/main/modules/baby`): LittleFS en la partición
  `spiffs` (componente `joltwallet/littlefs` 1.23.4, versión de disco fijada
  a la 2.1, la del firmware actual) y el módulo que une guardado y sesión.
  Todo ocurre en la tarea de comunicación, cuya pila pasa de 6144 a 8192.
- `CTRL,STATE` lleva ya el campo 24 (`activeSeq`), con el valor real desde la
  primera línea.
- En `/debug/state`, objeto `board.baby`: sistema de ficheros, plazas, bebé al
  mando, contadores de fallos y pila libre de la tarea. Sin nombres.
- Orden de banco `POST /debug/act` con `baby_wipe=1234`: borra todos los bebés,
  para dejar el banco limpio tras una prueba.
- Pruebas en el PC: 68 grupos de 68 (los 66 de antes, `test_dc_baby_store` con
  23 pruebas y `test_dc_baby_session` con 21).

Lo que cambia respecto al firmware actual está en el `README.md` del
componente; lo principal: los fallos de escritura se cuentan y se dicen en el
log, y los minutos de temperatura y humedad cuentan mientras el control está
en marcha, no mientras la pantalla lo ordena.

**Primera vez en la placa, 2026-12-13** (V19 del banco, todo apagado):

- **El sistema de ficheros que dejó el firmware actual monta sin formatear**
  (24576 de 2752512 bytes usados) y sus datos se leen: un bebé activo, cuatro
  curvas archivadas, el contador de altas y el historial de 7. Montar y cargar
  los perfiles lleva unos 30 ms.
- Tras un reinicio de la placa los perfiles vuelven como estaban; la elección
  del asistente, que solo vive en memoria, se olvida (como hoy).
- Ningún fallo de lectura ni de escritura en los contadores de
  `board.baby.errors`.
- Pila de la tarea de comunicación: mínimo libre visto, 3788 de 8192 bytes
  (tras un alta clínica). Memoria interna libre en marcha: 181,6 kB.
- Una orden sobre un bebé que no existe se contesta con «no hecho»
  (`CTRL,PROFILE_RANGE` de `seq` 0 o `CTRL,PROFILE_ACK,0`).
- Visto y conservado como hoy: tras un alta clínica, el bebé elegido en el
  asistente sigue en memoria hasta la elección siguiente o hasta un reinicio.

El banco queda como estaba (un bebé activo, todo apagado), con dos altas de
prueba más en el historial.

**Con una terapia encendida, 2026-12-13, con Alex delante** (humedad con
consigna 50 % y 52 % en el banco; después la lámpara, con su permiso):

- Al encender, la pantalla saca el asistente; elegido el bebé existente, la
  placa lo pone al mando (`baby in charge: 7`) en el flanco de encendido y la
  pantalla muestra su nombre en la cabecera.
- **Minutos:** humedad encendida 229 s, 3 minutos escritos al apagar;
  fototerapia 137 s, 2 minutos. La lista de la pantalla muestra «Hum 3m» y
  «Photo 2m». Los segundos sueltos no se guardan (como hoy).
- **Reinicio de la placa con la humedad en marcha:** el bebé al mando vuelve
  de la memoria; la humedad no se reanuda (solo se reanudan temperatura y
  fototerapia) y la pantalla saca el diálogo de salida. Los minutos aún no
  escritos (unos dos) se pierden, como hoy. El bebé sigue «al mando» en la
  placa con todo apagado hasta el siguiente apagado de una terapia: es lo que
  hace el firmware actual (no hay flanco de bajada tras el arranque).
- **Reinicio de la pantalla con la humedad en marcha** (pánico forzado por su
  orden de banco): la placa no cambia nada; la pantalla vuelve con la humedad
  encendida y con el nombre del bebé, que solo puede saber por el campo 24 de
  `CTRL,STATE` y la lista. Es la comprobación del campo 24 con valor
  (E12-A3-01), sin captura de la UART.
- Al apagar la última terapia, el bebé deja de estar al mando y sale el
  diálogo de salida.
- Sin alarmas ni fallos de escritura en toda la sesión. Memoria interna libre:
  181,5 kB (mínimo 177,3 kB).

El banco queda apagado, con el bebé de prueba que había (ahora con un canguro,
3 minutos de humedad y 2 de fototerapia) y dos altas de prueba más en el
historial.

**Sin hacer:** lo que pide el calefactor (asistente con alta nueva y su rango,
E12-C2-01 y -02; reinicio de la placa con el control de temperatura, E12-C2-06),
apagar una terapia de dos (E12-C2-07), tres plazas y desalojo en la placa
(E12-C2-03, probado en el PC), paginar el historial y el borrado por orden de
banco.

**C2 cerrado por Alex el 2026-12-13**, con estos pendientes anotados:

1. Lo que pide el calefactor: el alta nueva dentro del asistente con el rango
   de temperatura que aplica, peso omitido y edad a mano (E12-C2-01, -02), y
   el reinicio de la placa con el control de temperatura en marcha
   (E12-C2-06).
2. Apagar una terapia de dos (E12-C2-07).
3. Tres plazas y desalojo en la placa (E12-C2-03; probado en el PC), paginar
   el historial y una curva de peso larga (E12-C2-05).
4. El borrado de todos los bebés por orden de banco.
5. Minutos de fototerapia con un fallo de lámpara declarado (E12-B4-06;
   probado en el PC).

## C3. Interfaz real de la pantalla

Una comprobación por pantalla o diálogo de `Display_HMI/src/ui/`. Repetir en
los cuatro idiomas lo que tenga texto nuevo, y vigilar la fluidez (banco §18).

**C3, estado al 2026-12-13.** Repaso hecho en el banco con toques simulados y
capturas, todo apagado, pantalla en 4.15.2 y placa con C1:

- **Nada que escribir en la placa.** En todo el repaso, ninguna línea de la
  pantalla quedó sin atender (`hmi.unhandled` 0). Lo único que la placa no
  aplica todavía es de otra etapa: credenciales WiFi y conectividad (E1.3) y
  el test de hardware (E1.5).
- Una línea de órdenes de la pantalla llegó rota y se descartó entera (1 de
  1499 en 22 minutos). La orden se repite cada periodo, así que no se pierde
  nada; la causa no está buscada.
- Dos pantallas de la lista no se pueden abrir en la pantalla actual
  (`ui_ScreenCharts`, `ui_ScreenPulseOxi`): sus funciones viven hoy en las
  tendencias del centro de alarmas y en el panel de la pantalla de bloqueo.
- Memoria interna de la placa sin cambios durante el repaso (131,9 kB libres,
  mínimo 127,7 kB).

**Queda, con Alex delante:** control de temperatura por el asistente (aire y
piel), una lección de formación (enciende de verdad calefactor y lámpara) y
apagar una terapia de dos. **Queda, sin él:** francés y portugués, tendencias
de 12 y 24 h, registrar un servicio, un arranque en frío.

**C3 con Alex delante, 2026-12-13 (control de temperatura por el asistente).**
Completa filas de C2 que pedían el calefactor:

- **Alta nueva dentro del asistente** (E12-C2-01): TEMPERATURE TURN ON abre
  «New or existing baby»; NEW BABY, nombre, sexo, semanas y peso con sus
  teclados. La placa guarda el alta y el sexo, y el bebé nuevo queda al mando.
- **Peso omitido** (E12-C2-02): con SKIP en el peso el control arranca en modo
  aire con la consigna a mano (32,0 °C y flechas). Sin comprobar: que el modo
  piel quede bloqueado, y la edad a mano.
- **Reinicio de la placa con el control de temperatura** (E12-C2-06): el
  control se reanuda 1,3 s después con el mismo bebé al mando; la pantalla
  conserva el nombre y no saca ni el asistente ni el diálogo de salida. Salta
  la id 9 (aire frío), como en B2, porque la ventana vuelve cerrada y el aire
  estaba 8 °C por debajo.
- **Apagar una terapia de dos** (E12-C2-07): con temperatura y humedad
  encendidas, apagar la humedad no pregunta nada. Al apagar después la
  temperatura tampoco salió el diálogo: en ese momento estaba activa la id 8
  (aire 1,9 °C por encima de la consigna, artefacto de este banco, con el
  sensor a 5 cm del calefactor) y la pantalla no abre ese diálogo con una
  alarma crítica (`BabyExitDialog.cpp:310`). Causa leída, no demostrada.
- Calefactor: rampa hasta el tope de duty 102 (2,7 A), nunca a plena
  potencia. Una lectura de corriente imposible (−30,7 A) durante un instante:
  es el PRB-61.

Dos comportamientos que DC hereda del firmware actual, anotados en el
registro de hallazgos con el sí de Alex (2026-12-13) como PRB-80 y PRB-81:

1. **La placa se queda sin hora tras reiniciarse ella sola.** La pantalla le
   ofrece su hora solo hasta que la placa la ha tenido una vez; después no
   vuelve a ofrecerla hasta su propio reinicio
   (`Display_HMI/src/tasks/CommTask.cpp:1152-1165`). Sin red, la cabecera
   queda en «No time» y los registros sin fecha. **Arreglo en la placa de DC
   aprobado por Alex el 2026-12-13** (`components/incunest_dc_clock`, ver el
   README de `Firmware_DC`): la hora se guarda en memoria RTC y vuelve tras
   un reinicio que no sea un corte de alimentación. En la V19 el mismo día,
   con el sí de Alex («Sí, graba»), por WiFi:
   - tras la grabación, `kept` = `no_record` (el firmware anterior no
     dejaba registro) y la placa sin hora;
   - la pantalla, reiniciada, le ofrece su reloj: `src` 2, `tzq` 0,
     `tzsrc` 3;
   - `POST /restart`: la hora vuelve en el primer segundo («kept time
     restored … record 1626 ms old»), con `src` 2 y el mismo huso, sin
     salto frente al reloj del PC;
   - hora puesta a mano (`HMI,SET_TIME` por `/debug/inject`, `src` 4) y
     `POST /restart`: vuelve con `src` 2 y el huso manual, salto de 1 s
     (el redondeo de la medida);
   - memoria interna libre 131,9 kB, como antes.
   - corte de los 12 V de J9 por Alex, unos segundos: `kept` =
     `power_lost` («kept time not restored: power_lost (reset reason 1)»)
     y la hora llega del reloj de la pantalla a los 1,6 s del arranque
     («clock seeded from the RTC of the display»), `src` 2.
   - con las órdenes de banco `crash=… 1234`, el mismo día: fallo grave
     (motivo 4), watchdog de tareas (motivo 6, a los 5 s de dejar de
     alimentarlo) y watchdog de interrupciones (motivo 5): en los tres la
     placa vuelve sola y la hora vuelve sin salto con su rango.
2. **Encender la humedad con otra terapia ya en marcha y la ventana de
   estabilización cerrada declara al instante la id 16** (humedad baja,
   prioridad baja): la ventana solo se reinicia al pasar de todo apagado a
   algo encendido (`src/main.cpp:1255-1266` del firmware actual).

**Segunda tanda con Alex, el mismo día:** modo piel por el asistente con un
bebé con peso (ZOE, 1400 g, 5 días con la edad a mano), apagar la última
terapia sin alarma (sale la pregunta de salida, cerrada con la X sin
registrar nada) y la lección 3 de enfermería. El calefactor no pasó del tope
de 2,7 A; el PRB-61 dio otra vez lecturas de corriente imposibles (−36 A).

**En la lección**, la placa apuntó el minuto de práctica al último bebé real
elegido en el asistente (seq 7, que la placa recuerda en `wizard_seq`), y el
aviso previo de la pantalla nombraba a otro (TEST, seq 11, el de la primera
plaza). La pantalla avisa de que puede pasar; lo que no coincide es el bebé.

| ID | Qué se comprueba | Cómo | Esperado | Fuente | Necesita | Estado |
|---|---|---|---|---|---|---|
| E12-C3-01 | Arranque (`ui_ScreenIntro`, `ElementsCreation.cpp`) | Encender | Splash y paso a la principal; el botón de test de hardware queda para E1.5 | `ElementsCreation.cpp:828` | — | 🟡 2026-12-13: pantalla reiniciada (pánico forzado): vuelve sola a la de bloqueo con las medidas. Arranque en frío el mismo día (corte de los 12 V de J9 por Alex, prueba del PRB-80): placa y pantalla vuelven solas, la pantalla a la de bloqueo con las medidas y la placa toma la hora de su reloj a los 1,6 s. Sin capturar el splash |
| E12-C3-02 | Principal (`ui_ScreenMain`) | Ver medidas, consignas, interruptores, heading | Aire, piel y humedad con sus consignas; activar control, humedad y fototerapia; icono de batería solo con corte de red | banco §18 y §19, `ElementsCreation.cpp:1115` | — | 🟡 2026-12-13: principal con todo apagado, con humedad y con fototerapia (C2), cabecera con hora y bebé. Sin hacer: control de temperatura (pide a Alex) e icono de batería (J11 aplazado) |
| E12-C3-03 | Bloqueo (`ui_ScreenLock`) | Esperar el autobloqueo; deslizar | Bloquea a los 20 s sin toques; banner de alarma solo aquí | `Display_HMI/include/ui/MaintenanceDialog.h:24-28`, banco §14 | — | ✅ 2026-12-13: se bloquea sola a los 20 s; se desbloquea con la pulsación larga; el panel de pulsioximetría solo aparece con la sonda aplicada. El banner de alarma no se repitió aquí (A5) |
| E12-C3-04 | Ajustes (`ui_ScreenSettings`) | Abrir y cambiar idioma; ver Información | Idioma aplicado en todo; versión con marca de compilación | banco «Antes de empezar», `ElementsCreation.cpp:2753` | — | 🟡 2026-12-13: INFO (pantalla 4.15.2 con fecha de compilación, placa `DC-0.1.0`, S/N 0, conectividad DISCONNECTED hasta E1.3), WIFI (la placa no aplica las credenciales hasta E1.3), MODES y MAINTENANCE abren. Idioma: español e inglés; la placa recibe `lang` 0 y 1 y sus textos de alarma cambian. Francés y portugués el mismo día: Ajustes, principal, menú y ayuda traducidos (sin tildes ni cedillas, como en el firmware actual: la fuente no las lleva) y la placa recibe `lang` 2 y 3. El idioma no se guarda en la placa: lo guarda la pantalla, igual que hoy (en el firmware actual `KEY_LANG` solo se escribe con los valores por defecto). Vuelta a inglés al acabar. HARDWARE TEST sin abrir (E1.5) |
| E12-C3-05 | Gráficas (`ui_ScreenCharts`, `TelemetryHistory.cpp`) | Abrir tendencias 4, 12 y 24 h | Aire, piel y humedad con «ahora» a la derecha; hora local o «-h:mm» | `Display_HMI/include/ui/TelemetryHistory.h` | — | 🟡 2026-12-13: `ui_ScreenCharts` no se puede abrir (su botón nace oculto y nadie lo muestra). Las tendencias son `TelemetryHistory`, botón TREND del centro de alarmas: 4 h visto, con hora local, marcas de alarma y consigna de humedad. 12 y 24 h vistos el mismo día, con sus marcas de alarma; en las tres se ve el hueco de unos 30 min en que la placa estuvo sin hora tras un reinicio (PRB-80). Vuelta a 4 h al acabar |
| E12-C3-06 | Pulsioxímetro (`ui_ScreenPulseOxi`) | Sonda aplicada | Onda de 5 s a 25 mm/s, PR, SpO2, PI | `PROTOCOL.md` CTRL,PPG, `ElementsCreation.cpp:2661` | Sonda SpO2 | 🟡 2026-12-13: `ui_ScreenPulseOxi` no se puede abrir (`UITask.cpp:5084` oculta su botón). La pulsioximetría es el panel de la pantalla de bloqueo: onda, PR, SpO2 y PI vistos (C1). Sin medir la velocidad de barrido |
| E12-C3-07 | Centro de alarmas (`AlarmCenter.cpp`) | Abrir desde la barra y desde el check | Activas y Registro; SILENCIAR/REANUDAR por fila; PROBAR | banco §11 a §14 | — | 🟡 2026-12-13: abre desde la barra; Activas, Registro (10), TEST y TREND, en inglés y en español. SILENCIAR, REANUDAR y PROBAR: A5, sin repetir |
| E12-C3-08 | Pantalla de alarmas antigua (`ui_ScreenAlarms`) | Buscar cómo se llega | ⚠ sin fuente (anexo B, duda 12) | `ElementsCreation.cpp:2207`, `UITask.cpp:3364-3376` | — | 🟡 2026-12-13, leído: solo se llega tocando el aviso de error de calefactor o ventilador (`UITask.cpp:3785`), con esa alarma activa. Sin probar |
| E12-C3-09 | Menú (`MenuDialog.cpp`) | Abrir desde el heading | Cuatro tarjetas: fecha y hora, bebés, ajustes, ayuda | `MenuDialog.cpp` | — | ✅ 2026-12-13: cuatro tarjetas; las cuatro abren |
| E12-C3-10 | Fecha y hora (`TimeDialog.cpp`) | Teclear fecha y hora | Manda `HMI,SET_TIME`; la cabecera cambia | `Display_HMI/include/ui/TimeDialog.h` | — | ✅ 2026-12-13: tecleada la hora; la placa pasa `clock.src` de 2 a 4 con la hora tecleada y la cabecera cambia |
| E12-C3-11 | Asistente de bebé (`BabyWizard.cpp`, `SexPicker.cpp`, `InputKeypad.cpp`) | Activar aire, piel, fototerapia y humedad por el asistente | Pide los datos, no deja teclear comas, lleva al modo pedido | `Display_HMI/include/ui/InputKeypad.h`, `SexPicker.h` | — | ✅ 2026-12-13: aire y piel por el asistente (piel: SKIN MODE activado en Ajustes, panel de piel tocado con el control encendido; consigna 36,5 °C y la placa pasa al lazo de piel), humedad y fototerapia (C2) |
| E12-C3-12 | Bebés (`BabyHistory.cpp`) | Abrir sin control activo | Activos con alta, registro nuevo, archivados y gráfica de peso | `Display_HMI/include/ui/BabyHistory.h` | — | ✅ 2026-12-13 (C2): activos con alta, registro nuevo, archivados y curva de peso |
| E12-C3-13 | Diálogo de salida del bebé (`BabyExitDialog.cpp`) | Ver C2-07 | Ver C2-07 | — | — | 🟡 2026-12-13 (C2-07): sale al apagar la última terapia. Sin hacer: apagar una de dos |
| E12-C3-14 | Ayuda (`HelpDialog.cpp`) | Abrir las tres vías | Tutorial guiado, QR de vídeo, informe | `Display_HMI/include/ui/HelpDialog.h` | — | ✅ 2026-12-13: las tres vías abren (selector de formación, QR de vídeo, QR de soporte). El asunto del correo dice SN 0001 e INFO dice 0: la pantalla recuerda el último número de serie distinto de 0 que recibió (de otra placa); DC manda el guardado, 0 en esta V19 |
| E12-C3-15 | Formación (`training/*`) | Abrir el selector y hacer una lección | El bebé y su registro son virtuales (sin `SERVICE_DONE`, sin `PROFILE_SEX`); **la actuación es real** (`Display_HMI/src/tasks/CommTask.cpp:760`) | `PROTOCOL.md` PROFILE_SEX, SERVICE_DONE | — | ✅ 2026-12-13, con Alex delante: lección 3 de enfermería («Air temperature», 11 pasos) hecha y aprobada. Avisa de que la cabina debe estar vacía; el bebé de práctica no llega a la placa (ni alta ni selección) y la placa calienta de verdad, recibe la consigna y la cambia con las flechas. La placa sí apuntó el minuto de práctica al último bebé real elegido en el asistente (seq 7); el aviso de la pantalla nombraba a otro (TEST, seq 11). Más tarde, también con Alex delante, la lección 4 («Humidity», 7 pasos: asistente con ZOE, consigna de 50 a 55 %, la placa regula por pulsos y apaga con el botón, sin alarmas; en el banco no hay humidificador conectado) y la 5 («Safe phototherapy», 6 pasos: aviso de protección ocular ISO 7010 M025, lámpara encendida con duty 88 y 0,43 A, temporizador de práctica de 5 min, apagada con el botón a 0 A, sin alarmas). Las dos aprobadas (ALEX 4/10) |
| E12-C3-16 | Mantenimiento y pesada (`MaintenanceDialog.cpp`) | Forzar el aviso desde Ajustes | Dos salidas (HECHO, MÁS TARDE); MÁS TARDE calla 24 h | `Display_HMI/include/ui/MaintenanceDialog.h` | — | 🟡 2026-12-13: el aviso abre desde Ajustes (tres niveles de limpieza con DONE, SERVICE, CLOSE); la vista de servicio pide `HMI,SERVICE_REQ` y la placa responde (0 h de cada actuador). DONE y CONFIRMAR del calefactor el mismo día: la placa lo registra («service 0 registered: base 0.0 h») y responde con `CTRL,SERVICE`. Las horas siguen en 0 porque DC todavía no cuenta las horas de uso (E12-A2-12, sin hacer). Sin hacer: el aviso saltando solo y la pesada |
| E12-C3-17 | Aviso a la familia (`FamilyNotice.cpp`) | — | ➖ depende de ThingsBoard (E1.3) | `PROTOCOL.md` CTRL,FAMILY | — | ➖ |
| E12-C3-18 | Test de fábrica (`FactoryTest.cpp`) | — | ➖ E1.5 | `docs/hardware.md` §5 | — | ➖ |


**C3 cerrado por Alex el 2026-12-13**, con estos pendientes anotados:

1. **Necesitan una alarma real de calefactor o de ventilador:** la vista de
   error de actuador (E12-C3-08) y SILENCIAR, REANUDAR y PROBAR en la de
   alarmas con estímulos reales (E12-C3-07).
2. **Sin hacer con el calefactor:** el control de temperatura en la
   principal (E12-C3-02) y apagar una de dos terapias (E12-C3-13).
3. **No se pueden abrir:** `ui_ScreenCharts` y `ui_ScreenPulseOxi` nacen con
   el botón oculto (E12-C3-05 y 06); sus funciones están en otras vistas.
4. **Fuera de E1.2:** WiFi (E1.3), test de hardware y de fábrica (E1.5,
   E12-C3-17 y 18) y el splash sin capturar (E12-C3-01).
5. **Decidido por Pablo (2026-12-22):** en formación no se apuntan minutos a
   ningún bebé real (PRB-82). Requisito para cuando las lecciones (D9) entren en
   DC; la placa ya olvida al bebé del asistente al darle el alta (DIF-217).

---

## Fuera de E1.2

Lo que el firmware actual hace y se deja a propósito para otra etapa.

| Función del firmware actual | Etapa |
|---|---|
| WiFi, página `/config`, `/debug/state`, `/debug/coredump`, `/update` | E1.3 (OTA: fuera de E1) |
| Telemetría y alarmas a ThingsBoard (claves `air_temp_high/low_alarm`, `skin_temp_*`, `mains_alarm`; banco §10) | E1.3 |
| Subida a Drive, instantánea PPG, captura de fallos a Drive | E1.3 |
| Configuración remota (`mb_rcfg`), reinicio remoto (`CTRL,RESTART`), aviso a la familia (`CTRL,FAMILY`) | E1.3 |
| Hora por NTP y huso por IP | E1.3 |
| Módem 2G: arranque, reinicio suave, corte de VBAT, NITZ, telemetría DIAG (`charger_comm_fault`, `AFE_stalls`, `GSM_power_cycles`) | E1.4 |
| Test de fábrica (`FTEST`), comandos de banco (`LOAD`, `FANMAX`, …), consola `PHOTO,<0/1>`, flasher | E1.5 |
| SensorBoard v2 por USB: `CTRL,ENV`, alarmas 18, 19 y 22, fusión de los tres SHT40 | Sin decidir |
| OTA (WiFi y GPRS), marca de imagen | Fuera de E1 |

### Pendientes apuntados para el test de hardware (E1.5)

- **Polaridad de la alimentación de la fototerapia** (pedido por Alex, 2026-12-16):
  el test de hardware debe detectar la alimentación de la fototerapia conectada
  con la polaridad cambiada.
  - Medido en la V19 del banco con DC (2026-12-16, 10 % de PWM durante 5 s):
    bien conectada, 12,06 V y 0,10 a 0,13 A; al revés, 12,07 V y 0,000 A. Basta
    con exigir una corriente mínima (ARD usa unos 0,049 A a ese PWM). La tensión
    no distingue los dos casos.
  - Por qué ARD no lo detecta (leído, sin reproducir; PRB-107): su test sólo
    cuenta los errores nuevos de `HW_error`, que no se borra nunca. Si la
    lámpara ya estaba al revés al arrancar, el test da PASS.
  - Para DC: cada ejecución se juzga por sus propias medidas. El aviso debe decir
    «lámpara al revés o desconectada».

---

## Anexo A. Tests de host del firmware actual

Columna E1.2: «sí» si cubre lógica que E1.2 porta; si no, la etapa.

### motherBoard/test

| Test | Qué cubre | E1.2 |
|---|---|---|
| `test_afe_watchdog` | Parada del AFE y caducidad del dato SpO2 | sí |
| `test_alarm_audio_pattern` | Tiempos de pulsos y ráfagas (Tablas 3 y 4) | sí |
| `test_alarm_history` | Registro de 10 alarmas y su blob | sí |
| `test_alarm_policy` | Prioridades, latching, corte de calefactor, invariante consigna < corte | sí |
| `test_alarm_test` | Prueba de función de alarma | sí |
| `test_alarm_text` | Textos de alarma caben en el protocolo, en todos los idiomas | sí |
| `test_alarms` | Máquina de estados de alarma (retardos, silencio, ráfaga mínima) | sí |
| `test_baby_cloud` | Telemetría de bebés a la nube | no, E1.3 |
| `test_baby_profile` | Plazas, desalojo FIFO, protección `activeSeq` | sí |
| `test_baby_protocol` | Parseo de los mensajes `PROFILE_*` | sí |
| `test_battery_gauge` | Estimación de carga (`CTRL,BATT`, batería baja) | sí (con la función desactivada) |
| `test_charge_policy` | Política de carga por VBAT | sí |
| `test_civil_time` | Conversión fecha civil ↔ epoch | sí |
| `test_factory_test` | Tabla y protocolo de `FTEST` | no, E1.5 |
| `test_family_notice` | Estado del aviso a la familia | no, E1.3 |
| `test_family_proto` | Línea `CTRL,FAMILY` | no, E1.3 |
| `test_fan_guard` | Detector de fallo de ventilador | sí |
| `test_fan_tach` | Filtro del tacómetro | sí |
| `test_fw_image_tag` | Marca de imagen por revisión | no, OTA |
| `test_gprs_boot_policy` | 2G tras reinicio deliberado | no, E1.4 |
| `test_heater_supply_limit` | Tope del calefactor por fuente (V19) | sí |
| `test_ip_geoloc` | Huso horario por IP | no, E1.3 |
| `test_mains_detector` | Detector de corte de red | sí |
| `test_modem_power_cycle` | Corte de VBAT del módem | no, E1.4 |
| `test_noise_detector` | Ruido alto (SensorBoard) | no, sin decidir |
| `test_nte_table` | Tabla NTE del rango térmico | sí |
| `test_photo_expiry_latch` | Caducidad del temporizador frente a tramas rezagadas | sí |
| `test_photo_fault` | Fallo de lámpara | sí |
| `test_photo_override` | Fototerapia desde la consola de depuración | no, E1.5 |
| `test_photo_slew` | Lazo de intensidad de fototerapia | sí |
| `test_pid` | PID genérico (salida, saturación, reinicio) | sí |
| `test_ppg_snapshot_plan` | Troceado de la instantánea PPG | no, E1.3 |
| `test_remote_restart_policy` | Reinicio remoto | no, E1.3 |
| `test_retry_backoff` | Reintento progresivo (cargador) | sí |
| `test_runtime_config` | Reglas de la configuración remota | parcial: saneado de límites sí, resto E1.3 |
| `test_runtime_config_core` | Configuración remota con NVS simulada | no, E1.3 |
| `test_sensorboard_crc` | CRC del enlace con la SensorBoard | no, sin decidir |
| `test_sensorboard_door_state` | Sensor de puerta | no, sin decidir |
| `test_sensorboard_env_report` | Línea `CTRL,ENV` | no, sin decidir |
| `test_sensorboard_frame` | Tramas del enlace USB | no, sin decidir |
| `test_sensorboard_fusion` | Mediana de los tres SHT40 | no, sin decidir |
| `test_sensorboard_json` | JSON de la SensorBoard | no, sin decidir |
| `test_sensorboard_link_state` | Estado del enlace USB | no, sin decidir |
| `test_sensorboard_telemetry` | Telemetría de la SensorBoard | no, sin decidir |
| `test_service_calc` | Horas desde servicio | sí |
| `test_service_proto` | Línea `CTRL,SERVICE` | sí |
| `test_therapy_off_edge` | Flanco de fin de terapia | sí |
| `test_time_protocol` | `CTRL,TIME`, `HMI,RTC_TIME`, `SET_TIME` | sí |
| `test_time_source` | Arbitraje de fuentes de hora | sí (fuentes NTP y NITZ en E1.3 y E1.4) |
| `test_tz_source` | Origen del huso | parcial: manual sí, NITZ E1.4, IP E1.3 |
| `test_vitals_out` | NaN de la librería a `CTRL,VIT` | sí |
| `test_weight_history` | Curva de peso y presupuesto de archivo | sí |
| `test_wifi_dwell` | Permanencia en una red WiFi | no, E1.3 |

### Display_HMI/test

| Test | Qué cubre | E1.2 |
|---|---|---|
| `test_batt_report` | Parseo de `CTRL,BATT` | sí (función desactivada) |
| `test_bmp565` | Codificación BMP de capturas de pantalla | no, E1.3 (capturas por red) |
| `test_family_view` | Cuándo se pinta el aviso a la familia | no, E1.3 |
| `test_hmi_fs_format` | Formato de la partición de ficheros de la pantalla | sí |
| `test_hum_en_policy` | Habilitación del control de humedad | sí (D6: `test_dc_disp_settings`) |
| `test_maintenance_seq` | Alta frente a descarte de identidad no confirmada | sí |
| `test_patient_session` | Sesión de paciente: edad, acumuladores, NVS | sí |
| `test_ppg_fifo` | FIFO de muestras PPG | sí |
| `test_rtc_pcf8563_codec` | Registros del RTC PCF8563 | sí (D6: `test_dc_disp_rtc_codec`) |
| `test_rtc_store` | Guardado de la hora y el huso | sí (D6: `test_dc_disp_rtc_store`) |
| `test_rtc_write_policy` | Cuándo se escribe el RTC | sí (D6: `test_dc_disp_rtc_policy`) |
| `test_sb_env` | Parseo de `CTRL,ENV` | no, sin decidir |
| `test_service_state` | Estado de servicio en la pantalla | sí (D6: `test_dc_disp_service`) |
| `test_spo2_probe` | Contrato de `CTRL,PROBE` | sí |
| `test_touch_sim` | Toques simulados (control remoto de la pantalla) | no, E1.3 |
| `test_trend_clock` | Reloj de las tendencias | sí (D7: `test_dc_disp_trend_clock`) |
| `test_trend_decimate` | Diezmado de tendencias | sí (D7: `test_dc_disp_trend_decimate`) |
| `test_trend_events` | Eventos en las tendencias | sí (D7: `test_dc_disp_trend_events`; sin la carga desde fichero, D7b) |
| `test_trend_file` | Fichero de tendencias y su CRC | no, D7b (la tendencia de D7 vive sólo en RAM) |
| `test_trend_journal` | Diario de tendencias | no, D7b |
| `test_trend_policy` | Qué se registra según la actuación | sí (D7: `test_dc_disp_trend_policy`; sin la política de volcado, D7b). Lo que alimenta el modelo desde el enlace: `test_dc_disp_trend_feed` |
| `test_trend_store` | Anillo de tendencias | sí (D7: `test_dc_disp_trend_store`; sin la carga desde fichero, D7b) |
| `test_vit_msg` | Parseo de `CTRL,VIT` | sí |
| `test_weigh_reminder` | Recordatorio de pesada | sí |
| `test_weigh_state` | Estado de la pesada | sí |

---

## Anexo B. Dudas y contradicciones

Ninguna se ha resuelto aquí. Las tablas usan el valor del código.

1. **¿Los cortes térmicos son latching?** El código dice que no desde el
   2026-09-11 (`shared/src/alarm_policy.cpp:82`, solo `HEATER_FAULT`;
   `security.cpp:400-409`). Dicen que sí: banco §6 («solo se quita apagando el
   equipo»), `docs/alarms.md` §3 («Los dos cortes térmicos son latching») y §4
   («verdadero únicamente para los dos cortes térmicos»), y `PROTOCOL.md`
   (`latchedBitmask` y `HMI,ALM_RESET` descritos para los cortes térmicos).
   `docs/alarms_normative_analysis.md` §2.3 dice que 201.15.4.2.1 aa)/bb) exige
   que la alarma siga hasta un reset manual. Hay que decidir qué hace DC y
   corregir los documentos.
   **Decidido por Alex el 2026-12-17:** en DC, sí (DIF-159). El calefactor
   vuelve solo y la alarma queda hasta que alguien la quita en la pantalla.
2. **Rearme del calefactor tras un corte.** El análisis normativo (§2.3) dice
   que no se restaura hasta un reset manual o hasta bajar de 39 °C. El código
   lo restaura al bajar de 40 − 0,5 = 39,5 °C (`security.cpp:268`).
   **Decidido por Alex el 2026-12-17:** en DC, a 39 °C como máximo (DIF-158).
3. **Corte de aire por defecto.** Banco §6 dice 38 °C; el código arranca en
   40 °C (`main.h:398`) con techo 40 (desviación normativa consciente,
   `known_issues.md` #19). Las unidades con 38 guardado se quedan en 38. ¿Con
   qué valor se prueba?
4. **Umbral de desviación de aire.** Banco §7 dice ±3 °C; código y
   `docs/alarms.md` §5 dicen ±1,0 °C (`security.cpp:208`).
5. **Umbral de obstrucción.** Banco §5 dice 190; código y `docs/alarms.md` §9
   dicen 220 para disparar y 200 para retirar (`board.h:399-400`). Medido en
   una sola unidad; falta la dispersión.
6. **Corte de red: tiempos.** Banco §19: aviso a los ≈10 s, retirada a los
   ≈30 s («6 lecturas»), fuente intermitente de 10 s/10 s «se mantiene
   continua». `docs/alarms.md` §1: 2 lecturas (≈0,4 s) para declarar y 10
   (≈2 s) para retirar; §9 dice «6 lecturas». Código: 2 y 10
   (`mains_detector.h:65-66`), plazo mínimo 0. `docs/hw19.md` mide ~7 s de
   latencia real. El periodo de lectura no cuadra entre fuentes: 200 ms
   (`alarms.md` §9), 1 s (`heater_supply_limit.h`, `hw19.md`), 5 s
   (`hardware.md` §5, `known_issues.md` #25). Con retirada a ~2 s, una fuente
   de 10 s/10 s retira y vuelve a levantar la alarma en cada ciclo, al revés
   de lo que pide banco §19. `alarms.md` §9 aún la llama «ALTA que el operador
   no puede silenciar», cuando es MEDIA y silenciable.
7. **Placa arrancada sin pantalla.** Banco §17 y `docs/alarms.md` §1 y §9:
   la id 14 no se declara nunca si la pantalla no habló nunca. El código la
   declara a los 15 s (`security.cpp:1164-1181`, `HMI_LINK_BOOT_GRACE_MS`).
8. **Puerta del ventilador.** `docs/alarms.md` §3 incluye `FAN_FAILURE` entre
   lo que corta el ventilador; el código lo quitó el 2026-09-11
   (`security.cpp:597-636`). El comentario de `security.cpp:597` dice que la
   puerta de cableado gobierna también el humidificador; no lo hace.
9. **Subtensión con el calefactor encendido (posible hueco de seguridad).** La
   id 13 corta el ventilador pero no el calefactor
   (`alarm_cuts_heater()`). Con el ventilador sin alimentar, `fan_guard` ve
   `fanEnergised` = false y no declara la id 5 (`security.cpp:902`). No he
   encontrado qué impide que el calefactor siga calentando sin ventilador
   durante una subtensión. Hay que confirmarlo en banco o en el código.
   **Revisado en el código el 2026-12-11 (sesión E1 firmware), sin probar en banco:** el hueco existe. La puerta del calefactor durante el control es `ongoingCriticalAlarm()` (`security.cpp:588`, `PID.cpp:267, 278`), que usa `alarm_cuts_heater()` (`shared/src/alarm_policy.cpp:108-126`), y esa lista no incluye `ALARM_SUPPLY_UNDERVOLTAGE`. La subtensión solo pesa en `ongoingCriticalWiringAlarm()`, que se consulta únicamente al recibir una orden de la pantalla (`src/main.cpp:1273`): impide empezar a calentar, pero no para un calefactor que ya calentaba. Mientras tanto la subtensión sí corta el ventilador (`ongoingFanCriticalAlarm()`, `security.cpp:632-636`) y, como el ventilador ya no está alimentado, `fan_guard` no declara el fallo de ventilador. El comentario de `security.cpp:597` («used for heater/humidifier gating») no describe lo que hace el código. Umbral de la subtensión: entre 0 y 8 V (`board.h:462-463`). **Decidido por Alex el 2026-12-13** (segunda revisión del PR #62): en DC lo que corta el ventilador corta también el calefactor (IEC 60601-2-19, 201.12.3.101), en el motor de alarmas y, como segunda barrera, en los actuadores: el calefactor solo recibe potencia con el ventilador alimentado. Ya está en el registro de hallazgos (PRB-01) para el firmware actual. **Probado en la V19 el mismo día**, con Alex delante: calefactor por orden de banco a duty 40 (0,98 A) con el ventilador; con `volt=7.5` en `/debug/sim` salta la id 13, el calefactor pasa a duty 0 (0 A a los 3 s, el promediado del INA3221) y el ventilador queda sin alimentar; con `volt=real` vuelven los dos. El ventilador de cuatro hilos de J5 siguió girando sin alimentación (PRB-47).
10. **`HEATER_SENSOR_FAULT` no se retira nunca.** Solo hay un camino que la
    declara y ninguno que la retire (`sensors_module.cpp:169-185`); es
    no latching por política pero queda hasta reiniciar. El comentario de
    `main.h:127-131` aún dice que escala a `ALARM_HEATER_FAULT`. Plazo real
    sin confirmar: el comentario dice 10 × 110 ms; `DIGITAL_CURRENT_SENSOR_READ_PERIOD_MS`
    vale 500 ms (`main.h:273`).
11. **Reset manual sin uso.** La única latching es `HEATER_FAULT`, cuya
    condición no se retira con el equipo encendido, así que
    `HMI,ALM_RESET` siempre se rechaza y el botón no debería salir nunca.
12. **¿Existe todavía el botón global de silencio?** `docs/alarms.md` §4: se
    retiró, solo hay silencio por fila. `docs/alarms.md` §9: «por condición o
    global». Banco §2 prueba `ui_MuteAlarm`, que sigue en
    `Display_HMI/src/tasks/UITask.cpp:3364-3376` y `3744-3760`, en
    `ui_ScreenAlarms` (`ElementsCreation.cpp:2207`). Banco §2 dice además que
    el audio vuelve a los 2 min (`ALARM_AUDIO_PAUSE_MS` = 120 000 ms); el
    código dice 600 000 ms (`alarm_policy.h:72`).
13. **Batería baja y su indicador.** Están en el alcance de E1.2, pero hoy
    desactivados (`PROTO_BATT_ENABLED 0`, `protocol.h:82`) por equipos con un
    adaptador de 12 V en los bornes de la batería. ¿DC los porta desactivados
    o los activa?
14. **Cargador mudo sin alarma técnica.** `known_issues.md` #25 sigue abierto:
    solo hay log y `charger_comm_fault` por GPRS (E1.4). En E1.2, sin 2G,
    queda solo el log. ¿Se añade un `AlarmId`? **Sí, desde el 2026-12-26:**
    alarma 24, «fallo del cargador», de prioridad baja (DIF-201).
15. **Logs apagados en producción.** `LOG_ERRORS` y `LOG_INFORMATION` valen
    false (`main.h:98-101`). Muchas comprobaciones del banco leen `logE`
    (`CORTOCIRCUITO`, `[MAINS]`, cargador). En el FW actual hace falta el
    entorno `IncuNest_V19_bench`; DC necesita un equivalente.
16. **Consigna de piel igual al corte de piel.** El tope de consigna de piel
    del display es 37,5 °C (`Display_HMI/include/main.h:157`) y el corte de
    piel por defecto también (`main.h:375`). Para el aire hay un invariante
    comprobado (consigna < corte); para la piel no. El asistente fija 36,5 °C
    y dice que no se ajusta a mano (`Display_HMI/include/main.h:158-160`),
    pero el rango 35–37,5 sigue definido.
17. **La placa no comprueba el rango de las consignas.** `CommTask.cpp:1164-1172`
    solo valida la fototerapia; el comentario de
    `Display_HMI/include/main.h:150-153` lo confirma. Solo en el arranque se
    comprueba la consigna, y con los límites de aire en cualquier modo
    (`EEPROM.cpp:318-322`). El enlace no lleva CRC (`known_issues.md` #2).
    E12-A3-06 queda sin valor esperado.
18. **Apagado.** El apagado por el botón está deshabilitado
    (`src/main.cpp:1435`): el equipo solo se apaga quitando la alimentación.
    No he encontrado qué debe pasar con batería conectada. El alcance de B5
    dice «apagado».
19. **Watchdog externo TPS3431.** Deshabilitado (`EXT_WDT_ENABLED 0`); tipo y
    tWD por confirmar sin datasheet (`docs/hw19.md` §Watchdog externo). No
    tiene etapa asignada.
20. **Fallo del buck de 5 V indetectable** (`docs/hw19.md` §Limitación): el
    autotest del humidificador da un OK falso. Limitación de hardware hasta la
    V20.
21. **Reserva de 10 min sin red, zumbador y micro en VSYS** (banco §20):
    hardware sin verificar; afecta a E12-B5-11.
22. **Fuera del banco:** niveles sonoros (≥ 65 dB(A) a 3 m, ≤ 80 dB(A) dentro)
    y canal de corte térmico independiente del termostato (hoy el corte lee el
    mismo sensor que el PID; el SHTC3 solo se publica como telemetría).
    **En DC, desde el 2026-12-17:** el corte de aire mira también el SHTC3
    (DIF-160); un corte por hardware queda por hablar con Pablo.
23. **Apartado «Fuera del alcance del banco» de banco desactualizado:** dice
    que no se detecta el corto de la sonda de piel ni existe la prueba de
    función de alarma; las dos están implementadas (`docs/alarms.md` §9).
24. **`docs/hw19.md` §CHRG_OK** dice «No hay alarma de corte de red»; ya la
    hay.
25. **`docs/alarms.md` con cifras viejas:** «20 condiciones» en varios sitios
    (son 22); cita `test_alarm_machine.cpp` (el directorio es `test_alarms`);
    sitúa `ALARM_AUDIO_PAUSE_MS` en `main.h` (está en `alarm_policy.h:72`,
    igual que el comentario de `security.cpp:288`). No dice que el fallo de
    ventilador exige 5 s seguidos tras 6 s de arranque (`board.h:306, 342`).
26. **`docs/state_management.md` desactualizado:** nombres de variables que ya
    no existen (`desiredAirTemperature`, `skinModeEnabled`), fototerapia
    «ultravioleta» y «se omiten las alarmas graves en espera». No lo he usado
    como fuente salvo para el arranque con actuación apagada.
27. **`docs/hardware.md` desactualizado** en lo descriptivo (fototerapia «UV»,
    `FAN_ISSUE_ALARM`). Su §5 (test de fábrica) sí parece al día.
28. **Temporizador de fototerapia:** valor inicial de la interfaz 30 min por
    debajo del mínimo de 120 min (`Display_HMI/include/main.h:206-208`) y
    valor por defecto de EEPROM 240 min. ¿Cuál ve el operador?
29. **Paso de consigna:** 0,1 °C en la placa (`main.h:367`) y 0,2 °C en la
    pantalla (`Display_HMI/include/main.h:161`).
30. **Prioridades provisionales** a la espera del expediente de riesgos: corte
    de red MEDIA y silenciable, batería baja ALTA, fallo de lámpara MEDIA
    (`alarm_policy.cpp:4-41`). Las ids 18 y 19 se asignaron por analogía.
31. **Textos de alarma:** banco §3 habla de 16 condiciones en 3 idiomas; hoy
    son 22 en 4 (ES, EN, FR, PT).
32. **Calibración de la sonda de piel:** no he encontrado el procedimiento que
    escribe `cal_sk_low`, `cal_sk_rng`, `cal_ref_*` ni una tolerancia
    aceptable. E12-A4-06 queda sin tolerancia.
33. **Tolerancia del ADC del BQ25730** frente al multímetro: sin fuente
    (E12-A4-04).
34. **Límite de corriente del calefactor en la V19:** `HEATER_MAX_POWER_AMPS`
    = 9,5 A sobre la corriente de sistema (`main.h:117`, `board.h:449-450`),
    pero el banco del 2026-11-19 midió 10,5–11,3 A con `LOAD` en lazo
    abierto. ¿Cuál es el esperado con el control activo?
35. **Humidificador sin puerta de alarmas:** sigue inyectando vapor con un
    corte térmico o un fallo de ventilador (`docs/alarms.md` §3). Es el
    comportamiento actual; DC tiene que decidir si lo mantiene.
36. **Ventana de estabilización y puerta:** el lado frío salta al abrir la
    puerta tras los 30 min (`security.cpp:202-207`); no se usa el sensor de
    puerta. Posible fatiga de alarma en campo.
37. **Deshabilitar el PID del ventilador** solo se puede hoy por USB o
    `/config` (`security.cpp:930-933`); sin WiFi en E1.2, E12-B1-08 no tiene
    vía en el banco salvo un comando de depuración.

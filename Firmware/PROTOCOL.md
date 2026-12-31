# Protocolo de Comunicación IncuNest (v2.6.0)

> Nota (v2.6.0): nueva línea `CTRL,FAMILY,<0|1>,<url>` (aviso «Coge mi mano»
> para las familias). **NO es breaking**: es un tipo de línea nuevo, así que
> una pantalla antigua la descarta (solo un log) y una placa antigua nunca la
> manda. Ver «CTRL,FAMILY» en los mensajes de la motherBoard. Tráfico nuevo
> del display: al recuperar el enlace con la placa manda `HMI,REQ,STATE`
> (hasta 3 veces, ver «HMI,REQ,STATE»).

> Nota (v2.5.0): nuevos `CTRL,RESTART` (placa → display) y `HMI,RESTART_ACK`
> (display → placa) para el reinicio remoto de las dos placas desde
> ThingsBoard (RPC `restart`). **NO es breaking**: un display antiguo descarta
> la línea desconocida y no contesta, y la placa sigue adelante tras su plazo
> (en la V19 cortando el rail de 5 V del display); una placa antigua nunca lo
> envía.

> Nota (v2.4.0): nuevo mensaje `HMI,PROFILE_SEX,seq,sex` con el sexo al nacer
> del bebé (ISO/IEC 5218: `0` no consta, `1` niño, `2` niña). El HMI lo envía
> justo después del `CTRL,PROFILE_ACK` de un `PROFILE_NEW`; la placa no
> contesta. **NO es breaking en ningún sentido**: `PROFILE_NEW` sigue con 4
> campos, una placa antigua descarta la línea desconocida (solo un log) y un
> HMI antiguo simplemente nunca la manda (el sexo queda en `0`). La placa lo
> publica como client attribute `baby_sex` (IncuTwin elige con él el dibujo
> de niño o niña).

> Nota (v2.3.3): se añade el test de fábrica `sim_act` (id 28), que activa la
> SIM Onomondo de la unidad contra la API de Onomondo por WiFi.
> `FTEST_MB_COUNT` pasa de 28 a 29. **NO es breaking**: el id nuevo va al
> final de la tabla, así que todos los ids anteriores conservan su valor y una
> máscara ya persistida en NVS sigue siendo válida. Un display antiguo que no
> conozca el id lo pinta con su clave ASCII (`sim_act`) y sigue funcionando.
> Solo corre con una SIM de Onomondo (ICCID que empieza por `894573`, el
> prefijo que valida el propio endpoint); con otra SIM hace `SKIP`
> `sim no onomondo`, y `SKIP` `sin sim` si no hay ICCID. Dos desenlaces
> distintos según lo que se sepa de la SIM: si la API contesta y la SIM queda
> **sin activar** (404, PATCH rechazado, respuesta sin `activated`) es `FAIL`
> — una SIM Onomondo no sale de fábrica sin activar sin que quede en rojo;
> si **no se pudo consultar** la API (sin WiFi en la nave, sin respuesta,
> 5xx persistente, build sin clave) es `WARN` con el motivo, porque no se sabe
> el estado de la SIM y no es un fallo de la placa. Ya activada = `PASS`.
> Banco 2026-09-07: la primera versión daba `FAIL` sin WiFi.

> Nota (v2.3.2): tercera vuelta del test de fábrica tras la segunda prueba en
> banco (motherBoard SOLO a batería, SensorBoard conectada, sin SHT4x
> exterior). **BREAKING dentro de la familia `FTEST`**: se renumeran los ids
> de la tabla de motherBoard (`ext_sht4x` id 6 y `sensorboard` id 7 se
> fusionan en un único `env_sensor` id 6 — un equipo lleva SensorBoard O
> sensor ambiental, no ambos; todo lo que iba de id 8 en adelante baja una
> posición, `FTEST_MB_COUNT` pasa de 29 a 28). Aceptable por el mismo motivo
> que en v2.3.1: ninguna placa en campo lleva todavía la versión anterior de
> `FTEST`, es la propia prueba en banco la que encontró los problemas. Además:
> no hay mutex de bus I2C en la motherBoard, así que **ningún test hace ya
> I2C directo** (leen, con sello de frescura, el estado que ya mantiene
> `sensors_Task`; únicas excepciones `actuators`/`standby`, que
> reusan `actuatorsTest()`/`testStandByCurrent()` sin tocar); `charger` pasó
> de RUNNING infinito con la placa a batería a esperar hasta 12 s el estado
> cacheado del BQ25730; `humid_usb` se omite por ahora (`SKIP`, detail
> `omitido`) hasta que el jig de fábrica pueda medir el humidificador;
> `gsm_signal` pasa a **WARN** `sin señal` al agotar su plazo (antes `FAIL`) —
> conectarse a la red celular es opcional, igual que `gsm_net`/`wifi`. Nueva
> cota **por test** (no de toda la batería): `FTEST_TEST_TIMEOUT_MS` = 90 s;
> superarla da `FAIL` con detail `timeout` para ESE test y la batería
> continúa con el siguiente (a diferencia de las cotas de batería completa,
> que sí la abortan entera).
>
> Cuarta vuelta (mismo banco, misma versión de protocolo — no cambia ningún
> campo ni formato de línea, solo el criterio interno de algunos tests):
> `buzzer` elimina el camino `CONFIRM` (preguntarle al operario "¿sonido del
> zumbador?"); sin micrófono de la SensorBoard el test sale directo `SKIP`
> `sin microfono`, sin hacer sonar el zumbador. `power_src` y `sb_door` se
> omiten por ahora (`SKIP` `omitido`): a batería el BQ25730 no está
> alimentado y el jig todavía no tiene la puerta montada. `charger` pasa a
> **WARN** `sin vbus` al agotar su plazo de 12 s (antes `FAIL`): sin VBUS es
> normal que el BQ25730 no responda, no es un fallo de la placa. La
> motherBoard además espera 60 ms entre el resultado final de un test y el
> `RUNNING` del siguiente — con varios tests omitidos seguidos la ráfaga de
> líneas casi instantáneas podía desbordar el anillo de recepción del
> display.

> Nota (v2.3.1): segunda vuelta del test de fábrica tras la primera prueba en
> banco (motherBoard V18 + SensorBoard + HMI reales). **BREAKING dentro de la
> familia `FTEST`**: se renumeran los ids de la tabla de motherBoard
> (`sensor_src` id 7 y `sb_link` id 8 se fusionan en un único `sensorboard`
> id 7; todo lo que iba de id 9 en adelante baja una posición). Aceptable
> porque ninguna placa en campo lleva todavía la versión anterior de `FTEST`
> — es la propia primera prueba en banco la que encontró los problemas que
> motivan este cambio. El resto de la familia `FTEST` (fuera de la tabla de
> ids) sigue sin ser breaking para una placa que no la conozca en absoluto,
> igual que en v2.3.0. Además: nuevo estado `WARN` (6, final, cuenta en un
> cuarto campo de `CTRL,FTEST_DONE`, opcional al parsear), criterios nuevos
> de `gsm_at`/`gsm_sim`, y `gsm_net`/`wifi`/`tb_provision`/`time` pasan a
> plazo de 30 s con `WARN` en vez de `SKIP`/`FAIL` al agotarlo.

> Nota (v2.3.0): se añade la familia `FTEST` (test de fábrica lanzado desde el
> splash del display). **No es breaking**: son mensajes nuevos con prefijo
> propio que una placa anterior descarta como desconocidos. Un display v2.3.0
> con una motherBoard anterior marca la sección de placa como "sin soporte" a
> los 10 s y sigue con sus tests locales.

> Nota (v2.2.0): `HMI,PROFILE_DISCHARGE` y `CTRL,PROFILE_HISTORY` añaden un
> campo `cause` (causa de fallecimiento, solo relevante cuando `outcome=2`).
> Ambas placas deben actualizarse juntas: un HMI v2.2.0 espera ese campo en
> el eco/historial, y una motherBoard v2.2.0 exige exactamente 5 campos en
> `HMI,PROFILE_DISCHARGE` (antes 4) — un HMI v2.1.0 verá sus líneas
> descartadas como malformadas hasta actualizar ambos.

> Nota (v2.1.0): `CTRL,PROFILE_LIST` y `CTRL,PROFILE_HISTORY` añaden un campo
> `humidityMin` al final de cada entrada. Ambas placas deben actualizarse
> juntas: un HMI v2.1.0 descarta una línea v2.0.0 porque le falta un campo, y
> un HMI v2.0.0 desalinea el parseo de la segunda entrada en adelante por
> sobrarle uno.

Este documento describe el protocolo de comunicación serie utilizado entre la Motherboard (MCU) y el Display (HMI).

## Especificaciones de Capa Física
- **Interfaz**: UART (vía chip puente USB-Serie CH340C).
- **Baudios**: 115200.
- **Formato**: 8N1.

## Tipos de Mensajes

### 1. Mensajes de la Motherboard (MCU → HMI)

#### CTRL,STATE
Enviado **cada 1 segundo** (intercalado con `CTRL,TEL`) y además bajo petición
(`HMI,REQ,STATE`).

> El envío periódico no existía: hasta ahora solo salía bajo petición, y el
> display deja de pedirlo en cuanto se sincroniza, así que en la práctica se
> emitía unas pocas veces al arrancar y nunca más. Todo lo que viaja aquí se
> quedaba congelado con el valor del arranque. **Los campos de este mensaje son
> estado vivo, no una instantánea de sincronización** — cualquier campo nuevo
> debe poder asumir la cadencia de 1 Hz.
**Formato**: `CTRL,STATE,act,mode,airSet,skinSet,humSet,photo,mute,sn,hwNum,hwRev,fwVer,numAlarms,skinE,commStatus,photoTimeRem,lang,probeState,alarmBitmask,silencedBitmask,almTest,silenceLeftS,linkBars,latchedBitmask,activeSeq`

> 24 campos. Hasta 2026-10-25 esta tabla listaba 22 y el código mandaba 23:
> `latchedBitmask` viajaba sin documentar desde que se implementó el reset
> manual de los cortes térmicos (`HMI,ALM_RESET`). `activeSeq` (campo 24) se
> añadió el mismo día para confirmar la identidad del paciente.

- `photo`: estado **real** de la lámpara de fototerapia en la placa
  (`in3.phototherapy`, lo aplicado), no el eco de la última orden del display.
  *(Cambio 2026-10-25, `known_issues.md` #20: hasta entonces la placa devolvía
  `g_last_cmd.phototherapyMode`, así que cualquier desacuerdo entre lo pedido y
  lo aplicado se pintaba mal.)* **Única excepción**: durante una prueba de
  fototerapia de depuración (`PHOTO,1`, §consola) emite la **orden del
  display**, no el ON forzado, para que el display no lo adopte (ver allí por
  qué). El display ADOPTA este campo
  (`Display_ApplyCtrlState`) y lo devuelve en su keepalive; entre que el
  operador toca el switch y la placa aplica la orden, una trama puede salir con
  el valor anterior, y el display mantiene su valor local hasta que la placa lo
  confirma. `act`, `mode`, `airSet`, `skinSet`, `humSet` y `skinE` **siguen
  siendo el eco** de la última orden del display: no tienen un valor «real»
  equivalente de una línea (la placa guarda una única consigna según el modo).
  La placa descarta una trama `HMI,...` cuyo `photo` no sea 0 o 1.
  **Despliegue**: junto con esto la placa puede declarar `ALARM_PHOTO_LAMP_FAULT`
  (id 20 en `alarmBitmask`); un display anterior descarta la línea `CTRL,ALM`
  de ese id (`id >= ALARM_COUNT`) y el aviso no se vería en pantalla. **Flashear
  el HMI antes que la motherBoard.**
- `commStatus`: transporte activo y si llega a servidor (`CommStatus` enum: `0`=ninguno,
  `1`=GPRS sin servidor, `2`=GPRS+servidor, `3`=WiFi sin servidor, `4`=WiFi+servidor).
  Alimenta el icono WIFI/2G/sin enlace del heading del display, además de la
  etiqueta "Placa:" de la pantalla de WiFi.
- `linkBars`: cobertura del transporte activo indicado por `commStatus`, en barras
  de `0` a `4` (como el icono de señal de un móvil), o `-1` si no hay transporte
  activo o el dato de señal (RSSI de WiFi / CSQ de GPRS) no es fiable todavía. Una
  placa antigua que no mande el campo se interpreta como `-1`: el display no
  pinta ningún nivel en vez de inventarse uno. Campo añadido después de
  `silenceLeftS`.
- `alarmBitmask`: (Hexadecimal, ej: `0x60`) Indica qué IDs de alarma están activos. Requerido para sincronización robusta.
- `mute`: estado **real** del audio en la placa, no el eco del comando del HMI.
  `1` = no queda ninguna condición que el operador pueda silenciar (todas las
  que señalizan están ya en AUDIO PAUSED); `0` = hay audio vivo. El HMI decide
  con esto si enseña el botón de silencio. Tiene que venir de la placa porque
  la pausa caduca sola (60601-2-19 201.12.3.104) y el display necesita saber
  que el zumbador ha vuelto para volver a ofrecer el botón.
- `silencedBitmask`: (Hexadecimal) un bit por `AlarmId` con las condiciones que
  están en AUDIO PAUSED. 60601-1-8 6.8.1 exige que el operador pueda determinar
  **cuáles** están inactivadas, no solo que alguna lo esté, y 60601-2-19
  201.12.3.104 que cada alarma silenciada mantenga indicación visual. Campo
  añadido después de `alarmBitmask`: una placa antigua que no lo mande hace que
  el HMI asuma `0` (ninguna silenciada), que es el lado seguro — como mucho
  ofrece silenciar algo que ya lo estaba, nunca oculta que una alarma sigue
  callada.
- `almTest`: prioridad (`0`=BAJA, `1`=MEDIA, `2`=ALTA) que está reproduciendo la
  prueba de funcionamiento de alarmas, o `255` si no hay prueba en curso. El
  display la usa para pintar el banner con el color y el parpadeo de esa
  prioridad: 60601-2-19 201.12.3.105 pide comprobar las alarmas "audible **and**
  visual", así que la prueba tiene que ejercitar también la señal visual. Una
  placa antigua que no mande el campo se interpreta como "sin prueba".
- `silenceLeftS`: segundos que faltan para que caduque la pausa de audio que
  expira **antes**, o `0` si no hay ninguna condición silenciada. Alimenta la
  cuenta atrás que el display pinta junto al icono de AUDIO PAUSED: el racional
  de 6.8.5 la recomienda expresamente *"adjoining the icon... so that they can
  more easily be distinguished from ALARM OFF or AUDIO OFF"*. Se manda la más
  próxima y no una por condición porque esa es la pregunta que contesta —
  cuándo vuelve el sonido—; el estado silenciada/no de cada condición ya viaja
  en `silencedBitmask`.
- `latchedBitmask`: (Hexadecimal) un bit por `AlarmId` con las condiciones
  **enclavadas** esperando reconocimiento: su condición física ya se ha ido
  pero siguen señalizando porque 60601-2-19 201.15.4.2.1 aa)/bb) exige que los
  cortes térmicos operen hasta un reset manual. El display usa este campo para
  ofrecer el botón de reset **solo cuando sirve de algo**; la decisión sigue
  siendo de la placa (`HMI,ALM_RESET` pasa por `alarm_machine_reset()`, que
  rechaza lo que no proceda). Campo añadido después de `linkBars`: una placa
  antigua que no lo mande hace que el HMI asuma `0` (nada enclavado) y no
  ofrezca el botón.
- `activeSeq` (campo 24, `%u`): `seq` del perfil de bebé que la placa tiene **al
  mando** (`babyStore_getActiveSeq()`), o `0` si no tiene ninguno. La placa lo
  fija en el flanco de encendido de cualquier terapia, con el bebé del último
  `PROFILE_NEW`/`PROFILE_SELECT`, y lo borra al apagarse todas; sobrevive a un
  reinicio de la placa. Es lo que permite al HMI **contrastar** la identidad que
  restauró de su NVS (`hmi-patient-identity`): un `seq` solo identifica a un
  bebé dentro de una placa, y los `seq` de dos placas colisionan.
  - **Compatibilidad**: campo final y opcional, como `linkBars`. Una placa
    anterior no lo manda y el HMI lo interpreta como **desconocido**, no como
    `0`: `0` significa «la placa no tiene bebé al mando», que es información, y
    confundirlos haría borrar una identidad válida. Un HMI anterior ignora el
    campo que le sobra. No exige actualizar las dos placas a la vez.
  - Otras ramas añadirán campos detrás: el 24 queda reservado para `activeSeq`.

#### CTRL,TEL (Telemetría en tiempo real)
Enviado cada 1 segundo (intercalado con STATE).
**Formato**: `CTRL,TEL,airDet,skinDet,humDet,serverStatus`

- **Medida no disponible**: cuando la placa lleva más de 5 s sin conseguir una
  lectura válida de un sensor —o no la ha conseguido nunca, como la sonda de
  piel ausente en modo aire— el campo viaja con un centinela y **no** con `0`:
  - `airDet`/`skinDet`: `-999.0` (`PROTO_TEL_TEMP_UNAVAILABLE`)
  - `humDet`: `-1` (`PROTO_TEL_HUM_UNAVAILABLE`)
- El HMI pinta esos campos como `--`, el mismo tratamiento que ya daba a la
  caída del enlace. El motivo es de seguridad, no cosmético: `0` es un valor
  **plausible** y quien lee la pantalla lo interpreta como una medida real y
  alarmante, en lugar de como la ausencia de medida que es.
- La misma ventana de 5 s que usa `checkStatusOfSensor()` para levantar las
  alarmas de fallo de sensor, para que el `--` y la alarma aparezcan a la vez.
- Los centinelas afectan **solo a lo que se transmite**. `in3.temperature[]`
  conserva su convención interna porque alimenta el PID y las alarmas: la
  presentación no cambia el control.

#### CTRL,PROBE (Estado de contacto de la sonda SpO2)
Enviado de forma inmediata **en cada cambio de estado**, y además cada
2 segundos **mientras el estado no sea `2` (APPLIED)**. Mientras hay contacto
válido no se repite: en su lugar viaja `CTRL,VIT`.

También se envía, sea cual sea el estado, **cuando el display pide el estado**
(`HMI,UI_READY` al arrancar y `HMI,REQ,STATE`), desde la motherBoard 18.63.0.
Sin esto, un display que arrancaba con la sonda ya colocada no recibía nunca el
estado `2` y dejaba oculto el panel de pulsioximetría hasta que la sonda se
quitaba y se volvía a poner.

Hasta la motherBoard 18.62.0 solo era inmediata la transición a `2`. Las demás
esperaban al bloque de 1 Hz: hasta 1 s al retirar la sonda y hasta 2 s entre
dos estados sin contacto. La librería filtra los cambios de estado (0,2 s), así
que el aviso inmediato no puede inundar el enlace. La repetición de 2 s se
cuenta desde el último aviso enviado.
**Formato**: `CTRL,PROBE,state`

- `state` es el valor crudo del enum `ProbeState` de la librería
  `incunest_afe4490` (anclada en `motherBoard/platformio.ini`, hoy `#v0.124`).
  **El rango no es 0–2, y desde la v0.90 de la librería tampoco es 0–3**:

  | `state` | Significado |
  |---|---|
  | `0` | `DISCONNECTED` — sonda o conector sin enchufar |
  | `1` | `OT_HIGH` (antes `NOT_APPLIED`; mismo valor, renombrado en v0.90) — sonda conectada, los dos canales superan el umbral de transmitancia óptica: no hay tejido en el camino óptico |
  | `2` | `APPLIED` — sonda sobre el paciente, medida normal |
  | `3` | `AMB_SATURATING` (antes `SATURATING`; mismo valor, renombrado en v0.90) — satura también el canal ambiente (luz externa, p. ej. la lámpara de fototerapia); la presencia de tejido es **desconocida**, así que **no** implica `APPLIED` |
  | `4` | `ONLY_LED_SATURATING` (nuevo en v0.90) — satura solo la fase LED, el ambiente queda limpio: la luz del propio LED llega al fotodiodo sin nada que la atenúe |

- **En esta placa `4` es el estado habitual de "sonda retirada"**, no `3`. Con
  el HGAC encendido, sin dedo los dos canales LED se van al raíl positivo del
  ADC con el ambiente limpio, que es exactamente la firma de `4`; `3` exige
  además que sature el ambiente. Con la librería v0.81 ese mismo caso físico
  se reportaba como `1`.
- Receptores anteriores al `Display_HMI` 4.3.0 validaban `0..3` y convertían
  cualquier otro valor —incluido el `4`— en `1`. Lo que se pinta no cambia
  (todo lo que no es `2` es "sin contacto válido"); lo que se pierde es poder
  distinguir sonda retirada (`4`) de sonda deslumbrada (`3`). Desde la 4.3.0 el
  display tiene su propio tipo espejo del de la librería
  (`Display_HMI/include/protocol/spo2_probe.h`, con test de host).
- Un receptor que solo acepte un rango cerrado y **descarte** el resto se queda
  con el último `APPLIED` (fallo real corregido: la gráfica PPG no se ocultaba
  al quitar la sonda, cuando el `3` llegaba fuera de `0..2`).
- **`0` también significa "sin señal del AFE"** (motherBoard desde mb-hw19, todas
  las revisiones). Si el AFE4490 deja de entregar muestras durante más de 1 s,
  la motherBoard **sintetiza `probe_state = 0` (`DISCONNECTED`)**: el último dato
  (incluido un `2` anterior) está congelado y no debe seguir pintándose como
  constante vital en vivo. El efecto sobre el enlace es el que ya tiene cualquier
  estado distinto de `2`: se deja de emitir `CTRL,VIT` y `CTRL,PPG` y pasa a
  emitirse `CTRL,PROBE,0` cada 2 s, que el HMI ya trata como "sin contacto
  válido". El receptor no distingue "sonda sin enchufar" de "AFE parado"; la
  causa va al log de la motherBoard y a la telemetría (`AFE_stalls`, a los
  10 s). Al volver las muestras el estado real se restablece solo.
- **Regla fail-safe para el receptor**: solo `2` habilita mostrar traza y HR.
  Cualquier otro valor parseable —incluido uno que esta versión no conozca—
  debe tratarse como "sin contacto válido"; nunca descartarse. Si la librería
  añade un estado, hay que reflejarlo aquí y en `spo2_probe.h`.

#### CTRL,ENV (Entorno de la SensorBoard: puerta, luz y ruido)
Enviado **solo por equipos con SensorBoard** (los antiguos, con el bus I2C2, no
lo emiten y el display no pinta nada): **al instante** si cambia `link` o `door`
y **cada 5 s** (`PROTO_ENV_PERIOD_MS`) si no hay cambios. También se re-envía
al recibir `HMI,REQ,STATE`, para que un display recién arrancado no espere un
periodo. No va a 1 Hz a propósito: es dato lento y no hay motivo para cargar la
UART. No es un campo de `CTRL,STATE` porque esa línea va al filo de su buffer
(`msg[192]`) y porque todo campo de `STATE` debe aguantar 1 Hz.

**Formato**: `CTRL,ENV,link,door,lux,dbA`

| campo | valores |
|---|---|
| `link` | `1` enlace USB con la SensorBoard vivo (heartbeat < 90 s); `0` caído |
| `door` | `0` cerrada, `1` abierta, `2` fallo del hall (la condición de `ALARM_SENSORBOARD_DOOR_FAULT`), `-1` desconocida |
| `lux` | entero ≥ 0, o `-1` |
| `dbA` | entero ≥ 0, o `-1` |

- **No disponible = `-1`, nunca `0`** (mismo criterio que `CTRL,TEL`: `0` es un
  valor plausible y se lee como medida). Con `link=0` los tres viajan como `-1`
  (`CTRL,ENV,0,-1,-1,-1`): no se manda la última lectura buena. Un `lux` o `dbA`
  rancio (más viejo que `SB_ENV_STALE_MS`/`SB_SOUND_STALE_MS`) o marcado no
  válido también es `-1`; una puerta sin evento reciente
  (`SB_DOOR_STALE_MS`) es `-1`, y `door=2` manda sobre el último estado.
- **`lux` y `dbA` van sin calibrar** (`SensorBoard_v2/ESTADO.md`: el micrófono da
  ~60 dB en reposo y el ALS no tiene conversión a lux fiable). El display **no
  los pinta como medida**: clasifica el ruido en Bajo/Medio/Alto con umbrales
  provisionales (`<65`, `65..74`, `>=75` dBA crudos, en `sb_env.h`) y no usa la
  luz. Al calibrar hay que sustituir esos umbrales.
- Constantes compartidas en `shared/include/protocol.h` (`PROTO_ENV_*`). La línea
  mide como mucho `PROTO_ENV_LINE_MAX` (39) caracteres más el `\n`.
- **Compatibilidad**: un display que no conozca el mensaje ignora la línea (cae
  al final de la cadena de `parse_message`); un display nuevo con una placa que no
  lo envíe no pinta nada. El parser del HMI es estricto con los cuatro primeros
  campos y tolera campos extra al final. Un `CTRL,ENV` rancio (> 15 s) se ignora
  en el display.
- Es solo informativo: la puerta **no** entra en el lazo térmico ni genera alarmas
  nuevas. El fallo del hall ya lo señaliza `ALARM_SENSORBOARD_DOOR_FAULT`.

#### CTRL,BATT (Indicador de batería)
> **Desactivado hoy** (`PROTO_BATT_ENABLED 0` en `shared/include/protocol.h`,
> 2026-10-28): la motherBoard no envía la línea y el display no crea el
> indicador hasta que la batería entre en fabricación. Hay equipos con un
> adaptador de 12 V en los bornes de la batería, donde el cargador ve una
> "batería" sin red. Lo que sigue describe el comportamiento con el flag a 1.

Enviado **solo por equipos con cargador BQ25730** (HW ≥ 17) y solo cuando el
estado es conocido: **al instante** si cambia `state` o `level`, **cada 5 s**
(`PROTO_BATT_PERIOD_MS`) si no, y de nuevo al recibir `HMI,REQ,STATE`. Lo estima
la motherBoard (`modules/control/battery_gauge.h`) con cada lectura completa
del cargador (1 Hz).

**Formato**: `CTRL,BATT,state,level,pct`

| campo | valores |
|---|---|
| `state` | `1` descargando (sin red), `2` cargando (con red, absorción), `3` lleno (con red, flotación). `0` (desconocido) no se envía |
| `level` | rayas `0..4` según `pct` (≥75/50/25/10). En `3` vale `4` |
| `pct` | `0..100`. Cargando, como mucho `99` |

- **Sin red, estimación por tensión**: tensión de la batería corregida por la
  caída resistiva (`Idescarga × 50 mΩ`), media móvil de ~8 s y curva de reposo
  de una batería de plomo de 12 V. Al empezar la descarga se toma el menor entre
  eso y el último porcentaje conocido; durante la descarga solo baja.
- **Con red, por la carga que entra**: desde el último porcentaje conocido se
  suma la corriente de carga integrada sobre 9 Ah con un 85 % de rendimiento,
  con tope en 99 % hasta la flotación (100 %). El último porcentaje se guarda en
  NVS (`batt`/`pct`) cada 5 puntos y sobrevive a un apagado; sin nada guardado
  se parte de 0. El display pinta, cargando, una raya fija por cada cuarto
  completo (`pct / 25`, como mucho 3) y hace parpadear la siguiente.
- Error típico de 10–20 puntos.
- Constantes en `shared/include/protocol.h` (`PROTO_BATT_*`). La línea mide como
  mucho `PROTO_BATT_LINE_MAX` (24) caracteres más el `\n`.
- **Compatibilidad**: un display que no lo conozca ignora la línea; un display
  nuevo con una placa que no lo envíe pinta la pila vacía en ámbar mientras esté
  activa `ALARM_MAINS_INTERRUPTION`, y nada en otro caso. El parser del HMI es
  estricto con los tres primeros campos y tolera campos extra al final. Un
  `CTRL,BATT` rancio (> 15 s) se ignora.
- Solo informativo: la alarma de corte de red es `ALARM_MAINS_INTERRUPTION` y no
  depende de esta línea.

#### CTRL,PPG (Onda pletismográfica)
Enviado a **50 Hz** (cada 20 ms) **solo** cuando el estado de sonda es `2`.
Hasta la motherBoard 18.53.0 iba a 25 Hz (un número redondo del primer
`CTRL,PPG`, nunca revisado); desde la 18.57.0 va a 50 Hz para que el Nyquist
del transporte (25 Hz) quede por encima del paso banda de display de la
librería (0,5–20 Hz), el frente sistólico tenga 5–7 muestras y, a 25 mm/s, cada
muestra ocupe 2,6 px. **La tasa es una constante del contrato**: el HMI deriva
su número de puntos de ella y de la velocidad de barrido (desde el HMI 4.8.0,
250 puntos = 5 s a 25 mm/s en el chart de 649 px; en el 4.7.0, 177 puntos =
3,5 s en 460 px; antes 128 puntos a 25 Hz = 5,1 s a ~17 mm/s). Una pareja
desparejada no rompe nada, solo muestra una
ventana de tiempo equivocada (MB nueva + HMI viejo: 2,6 s; MB vieja + HMI
nuevo: 7 s). El HMI 4.7.0 encola las muestras (FIFO de 32) entre el parser y
la interfaz; hasta la 4.5.0 era un buzón de una plaza que perdía una muestra
cada vez que un repintado duraba más que un periodo.
Desde la motherBoard 18.59.0 la cadencia la marca `SPO2_Task`, que lee la
librería 50 veces por segundo: sale una línea por cada muestra leída. Hasta la
18.58.0 `CommTask` llevaba su propio reloj de 20 ms. La tasa en el cable es la
misma.
**Formato**: `CTRL,PPG,value`
- `value`: muestra `0..255` (128 = línea base). Es una muestra de `ppg_disp`
  de cada diez (la librería las produce a 500 Hz), sin promediar y con unos
  20 ms de retraso (hasta la 18.58.0, la última muestra en el instante del
  envío): el filtro de display de la librería es quien limita la banda
  (regla del consumidor de la
  spec §5.9 de `incunest_afe4490` v0.119, con el lado alto de 5.º orden:
  `f_high ≤ 0,4 × tasa de transporte` da ≥ 10 dB en el Nyquist del transporte,
  `≤ 0,3 ×` da ≥ 20 dB; con 20 Hz a 50 Hz, −10 dB a 25 Hz y −41 dB a 50 Hz;
  el contenido medido de la PPG neonatal por encima de 25 Hz es despreciable
  con cualquiera de los dos). Desde la motherBoard 18.57.0
  (`incunest_afe4490` v0.119, modo `NORM_PI`) la escala la pone la librería:
  `ppg_disp` llega en `[-1, +1]`, centrado y escalado por su propio seguidor de
  envolvente, con la amplitud en función del índice de perfusión (tamaño
  completo con PI ≥ 2 %, la mitad con PI ≤ 0,5 %, logarítmico entre medias), y
  la motherBoard solo hace `128 + ppg_disp × 127`. Con el 15 % de margen que
  deja la librería un latido normal ocupa ~17..239; vale 128 mientras la sonda
  no está aplicada o durante el primer segundo tras aplicarla (la traza queda a
  media altura hasta que la librería publica el PI, 6 s después). Hasta la 18.53.0
  era una escala fija en A/A (`1,6e-8` por LSB, nunca medida en banco). El HMI
  no cambia: dibuja `0..255` en un rango fijo. No va condicionada a la validez
  de SpO2: la librería reinicia un calentamiento de SpO2 de ~18 s en cada
  aplicación de sonda, y condicionar la traza a eso la dejaba plana 19 s.

#### CTRL,VIT (Constantes vitales fusionadas)
Enviado cada 1 segundo **solo** cuando el estado de sonda es `2`.
**Formato**: `CTRL,VIT,hr,spo2,pi`

Desde la motherBoard 18.59.0 los tres campos son los **valores de pantalla** de
`incunest_afe4490` v0.124 (`hr_disp`, `spo2_disp`, `pi_disp`; su
especificación, §2.1.2): el número que un monitor debe enseñar, finito, o NaN
si hay que pintar guiones. El formato de la línea y lo que hace el HMI no
cambian. El estado que acompaña a cada valor en la librería (sin sonda,
adquiriendo, actual, mantenido, señal inadecuada) todavía no viaja en el
protocolo.
- `hr`: lpm, entero. `0` = sin valor válido (el HMI muestra `--`). El rango lo
  decide `incunest_afe4490` (hoy 30–260); desde la motherBoard 18.57.0 y el HMI
  4.7.0 pueden pasar valores mayores que 255. Es `hr_disp`: HR2 y HR3 de
  acuerdo (menos de 8 lpm de diferencia, SQI mayor ≥ 0,8 y menor ≥ 0,5), media
  ponderada por SQI; se enseña cuando el acuerdo dura más de 1 s y, tras una
  interrupción de más de 2 s, se vuelve a exigir esa espera. Hasta la 18.58.0
  la misma regla la aplicaba `CommTask`, contando vueltas de su bloque de 1 Hz
  (2 buenas seguidas para enseñar, 3 malas para volver a exigirlas).
- `spo2`: %, entero. `0` = sin valor (el HMI muestra `--`). Es la SpO2 de
  `incunest_afe4490` redondeada (`spo2_disp`, que hoy es su `spo2` tal cual),
  y `0` solo cuando la librería no publica valor
  (SpO2 NaN: calentamiento, o retenida por alguna de sus puertas). Se envía
  también con perfusión baja: `spo2_sqi` **no** indica si hay valor, es una
  rampa del PI entre 0,5 y 2 % y vale `0` con PI ≤ 0,5 % aunque la SpO2 sea
  válida. Hasta la motherBoard 18.53.0 el campo era siempre `0`; desde la
  18.57.0 lleva la SpO2, y el HMI la muestra desde la 4.7.0.
- `pi` es opcional; el HMI acepta la línea con 2 o 3 campos.
- `pi`: índice de perfusión en %, con dos decimales. Desde la motherBoard
  18.57.0 es **PI_pp** (pico a pico: 2√2·RMS de la banda 0,5–15 Hz entre el DC
  del IR, ventana de 6 s; `PI-METHOD-1` de `incunest_afe4490`). Hasta la 18.53.0
  era **PI_rms**; para la misma señal PI_pp ≈ 2,8–3,2 × PI_rms (2,83 exacto solo
  en una senoide). Lo mismo vale para la clave de telemetría `PI`
  (`telemetry_keys.h`). Desde la motherBoard 18.58.0 (`incunest_afe4490`
  v0.120+) sigue siendo pico a pico, pero es la mediana de subventanas de 1 s
  sobre una ventana de 7 s (`PI-METHOD-2`): la misma cifra con señal estable,
  y ya no sube con una ráfaga de movimiento de menos de 2 s.
  `0.00` = sin valor (el HMI muestra `--`), como en `hr` y `spo2`. Hasta la
  motherBoard 18.57.0 viajaba `nan` cuando la librería no tenía PI. El HMI lo
  muestra desde la 4.7.0: dos decimales por debajo del 1 %, uno a partir de
  ahí, y `--` si no es mayor que 0 (lo que también descarta el `nan` de una
  motherBoard anterior).
- Los tres campos siguen la misma regla desde la 18.58.0. La librería publica
  cada magnitud como un número finito o como NaN, y NaN es la única forma de
  decir «sin valor» (su especificación, §2.1.1 y, para los valores de
  pantalla, §2.1.2). La motherBoard lo traduce a `0` en un solo sitio
  (`modules/util/vitals_out.h`) y nunca decide con un SQI.

#### CTRL,ALM (Evento de Alarma)
Enviado cuando una alarma cambia de estado.
**Formato**: `CTRL,ALM,id,short_text,long_text,active,priority`
- `active`: `1` (Activa), `0` (Eliminada).
- `priority`: `0`=BAJA, `1`=MEDIA, `2`=ALTA. La calcula **la motherBoard**; el
  display no la deduce del texto ni la recalcula. Una segunda copia de la
  política de prioridades en el HMI sería una fuente de verdad paralela
  esperando a desincronizarse.
- `short_text` se trunca a `ALARM_TITLE_MAX_CHARS` y `long_text` a
  `ALARM_DESC_MAX_CHARS`; el HMI parsea con anchos derivados de esas mismas
  macros. El campo `priority` es opcional en el parseo (se acepta la línea con
  4 campos) para tolerar una placa antigua.

#### CTRL,TIME (Reloj de pared)
Enviado cada 10 segundos (y una vez al arrancar la tarea de comunicación).
**Formato**: `CTRL,TIME,epoch,tzq,tzsrc,src`
- `epoch`: hora Unix UTC de la motherboard, o `0` si aún no ha sincronizado.
- `tzq`: offset de zona horaria en **cuartos de hora** (`-48`..`+56`, o sea
  UTC-12:00..UTC+14:00). Cuartos y no horas porque existen husos no enteros
  (Nepal, UTC+5:45), y es la unidad que ya usa `civil_to_unix_utc()`.
- `tzsrc`: origen del offset. `0`=desconocido, `1`=NITZ (red móvil), `2`=IP,
  `3`=reloj puesto a mano desde `/config`. Con `3` el offset es siempre `0`
  **por diseño**: ese epoch ya es la hora local que tecleó el operador, así que
  sumarle el offset de la red la desplazaría. `3` gana a `1` y a `2`, y nada lo
  desplaza hasta el siguiente reinicio.
  **No es redundante con `tzq`**: sin él, «offset 0 porque estamos en Togo» y
  «offset 0 porque no lo sabemos» son indistinguibles, y el HMI no puede
  decidir si pintar la hora o el aviso «Sin hora».
- **`tzq`/`tzsrc`/`src` son opcionales**: una motherBoard anterior a esta
  versión envía solo `epoch`, y el HMI lo interpreta como `tzsrc=0` (hay hora,
  no hay zona) y `src=0` (hay hora, no se sabe de dónde). Al revés también
  funciona: un HMI antiguo ignora los campos de más. El parseo es por número de
  campos encontrados, nunca por índice fijo.
- **La zona nunca altera un epoch.** Todo lo que se almacena o se transmite
  —historial de alarmas, perfiles, Drive, ThingsBoard— sigue en UTC; el offset
  se aplica solo al formatear para una persona. Un cambio de offset no
  reinterpreta ningún registro ya escrito.
- Prioridad entre fuentes **de huso**: **NITZ gana a IP, siempre**. La antena
  está físicamente donde está el equipo; una IP puede ser de una VPN, un enlace
  satelital o la sede del operador en otro país.
- `src`: rango de la fuente que fijó **el epoch**. `0`=desconocido,
  `1`=NITZ, `2`=RTC del HMI, `3`=NTP/SNTP, `4`=puesto a mano. **Gana el
  mayor.** También es opcional: una motherBoard anterior no lo envía y el HMI
  lo interpreta como `0`, y un HMI antiguo que lo reciba lo ignora.
- **`src` y `tzsrc` son escalas DISTINTAS.** `src` ordena el instante y
  `tzsrc` el huso, y no coinciden ni en los valores ni en el orden: NITZ es la
  **peor** fuente de hora y la **mejor** de huso. Están separadas justo para
  poder decir eso. Los valores de una nunca se pasan a la otra.
- La motherboard es la **única** autoridad de hora del sistema: es la que
  arbitra entre manual, NTP, RTC y NITZ, y la única que fija el reloj. El HMI
  no decide nada sobre la hora — solo **lee** su RTC al arrancar para
  ofrecérselo (`HMI,RTC_TIME`) y lo **escribe** con lo que la motherboard
  difunda. Entre difusiones interpola con su propio `millis()`
  (`HMI_GetEpochNow()`).
- Cadencia de 10 s a propósito, no 1 Hz: el HMI solo la necesita para
  formatear fechas, y `known_issues.md` #2 desaconseja añadir tráfico UART
  periódico evitable. El campo `src` **no añade ningún mensaje**: viaja dentro
  de esta difusión que ya existía.

#### HMI,RTC_TIME (Semilla del RTC del HMI)
El HMI lleva un **PCF8563** con pila (I2C `0x51`, en el bus del táctil). Es la
única pieza del equipo que conserva la hora con la alimentación cortada, así
que tras un ciclo de alimentación es la única que puede decir qué día es
mientras no haya red.

**Formato**: `HMI,RTC_TIME,epoch,tzq,tzsrc`
- Mismos campos y mismas unidades que `CTRL,TIME`, porque es literalmente lo
  que el HMI guardó de la última difusión: el epoch en el chip y el huso en su
  NVS (el PCF8563 no tiene RAM de usuario donde guardarlo).
- La motherboard lo trata como una fuente de rango `2` (RTC). O sea que lo
  adopta cuando aún no tiene hora, y lo **descarta** si ya la fijó por NTP o a
  mano. NITZ sí queda por debajo y no lo desplaza.
- Se descarta también, en silencio y sin tocar el reloj, si la línea viene mal
  formada o si el epoch cae fuera de `[2021-01-01, 2100-01-01)` — la misma
  ventana que impone `civil_to_unix_utc()`.
- El HMI **no** lo envía periódicamente. Lo manda al arrancar y después solo
  mientras la motherboard siga difundiendo `epoch=0`, como mucho uno por cada
  `CTRL,TIME` recibido; en cuanto la motherboard anuncie hora, se calla hasta
  el siguiente reinicio. Esta restricción responde a `known_issues.md` #2.
- El HMI escribe su RTC solo cuando el `CTRL,TIME` recibido trae un `src`
  mejor que el que tiene guardado, o del mismo rango con más de 2 s de deriva.
  Nunca de forma periódica: el I2C es el mismo bus del táctil.

#### HMI,SET_TIME
Ajuste manual del reloj desde la pantalla táctil de la HMI: se toca la propia
hora de cabecera (pantalla principal) para abrir el panel. Llega por el UART
motherBoard↔HMI, así que funciona sin WiFi — a diferencia del formulario
`/config` (campo `set_time`), que necesita que el navegador llegue al
webserver del motherBoard por WiFi. Pensado para el caso GPRS puro sin NITZ
fiable, donde `/config` es inalcanzable.

**Formato**: `HMI,SET_TIME,YYYY,MM,DD,HH,MM` → `CTRL,TIME_ACK,0|1`
- Mismo contrato que `/config,set_time`: los campos son la hora LOCAL tal
  cual la ve el operador en el reloj de pared, sin zona — la motherBoard la
  aplica con offset `0` vía `systemClockSetManual()`, exactamente la misma
  función que usa el formulario web. Una vez fijada así, ninguna fuente
  automática (NITZ, NTP, IP) la desplaza hasta el siguiente reinicio.
- `CTRL,TIME_ACK,0` = aceptada. `CTRL,TIME_ACK,1` = rechazada (fecha/hora
  fuera de rango, año anterior a 2021).

#### CTRL,PROFILE_LIST (Respuesta a HMI,PROFILE_LIST_REQ)
Lista de los perfiles de bebé activos (0–3 slots).
**Formato**: `CTRL,PROFILE_LIST,n{,seq,name,gestWeeks,weightGrams,kangarooCount,phototherapyMin,thermoMin,humidityMin}×n`
- `weightGrams`: `0` = nunca informado (SKIP).
- `kangarooCount`: veces que el bebé ha salido con la madre.
- `phototherapyMin` / `thermoMin` / `humidityMin`: minutos acumulados **de ese
  bebé** bajo fototerapia, bajo control térmico y bajo control de humedad. No
  confundir con los contadores de vida del equipo
  (`Phototherapy_active_time`, `Control_active_time`,
  `Humidifier_active_time`).
- `humidityMin` cuenta cualquier actuación que incluya humedad (`act=2` o
  `act=3`), así que un tramo con temperatura + humedad suma en `thermoMin` y
  en `humidityMin` a la vez.

#### CTRL,PROFILE_ACK (Respuesta a PROFILE_NEW / PROFILE_SELECT / PROFILE_DISCHARGE)
Confirma la operación con el `seq` afectado.
**Formato**: `CTRL,PROFILE_ACK,seq`
- Tras `PROFILE_NEW`: `seq` es el identificador recién asignado (el HMI lo
  usa en el resto del flujo). `seq=0` = operación rechazada (p. ej. no hay
  slot elegible para desalojo porque el candidato está controlando ahora).
- Tras `PROFILE_SELECT`/`PROFILE_DISCHARGE`: eco del `seq`, o `0` si el
  `seq` no existe.

#### CTRL,PROFILE_RANGE (Respuesta a PROFILE_WEIGHT / PROFILE_AGE_MANUAL)
Rango NTE calculado por la motherboard (tabla clínica en `shared/nte_table`).
**Formato**: `CTRL,PROFILE_RANGE,seq,ageKnown,ageDays,lo,hi,mid,estimated`
- `ageKnown=0`: la placa no pudo derivar la edad (sin hora sincronizada o
  perfil sin `admissionEpoch`); el HMI debe preguntarla y responder con
  `HMI,PROFILE_AGE_MANUAL`. En ese caso `lo/hi/mid` llegan como `-1.0`.
- `estimated=1` con `lo=hi=mid=-1.0`: sin rango automático (peso SKIP o
  fuera de tabla). El HMI arranca AIR en manual y bloquea SKIN.

#### CTRL,PROFILE_HISTORY (Respuesta a HMI,PROFILE_HISTORY_REQ)
Página del historial de bebés archivados, más recientes primero.
**Formato**: `CTRL,PROFILE_HISTORY,page,totalCount,n{,seq,name,gestWeeks,lastWeightGrams,admissionEpoch,dischargeEpoch,outcome,cause,kangarooCount,phototherapyMin,thermoMin,humidityMin}×n`
- `outcome`: `0`=Desconocido, `1`=Sobrevivió, `2`=Fallecido, `3`=Trasladado.
- `cause` (BabyCause): solo relevante cuando `outcome=2`; para el resto de
  outcomes se guarda y se envía tal cual llegó (normalmente `0`), sin
  reinterpretarlo. `0`=Desconocida, `1`=Prematuridad, `2`=Asfixia perinatal,
  `3`=Sepsis/infección, `4`=Malformación congénita, `5`=Hipotermia,
  `6`=Otra. Orden por frecuencia de causas de mortalidad neonatal en
  entornos de bajos recursos (OMS/UNICEF), no alfabético.
- `dischargeEpoch=0`: nunca se dio de alta explícitamente (desalojo FIFO).
- Longitud máxima de línea (10 entradas, todos los campos al ancho máximo):
  ~1130 caracteres. Buffers dimensionados a 1280 en ambas placas — cualquier
  campo nuevo obliga a recalcular este margen.

#### CTRL,WEIGHT_HISTORY (Respuesta a HMI,WEIGHT_HISTORY_REQ)
Curva de evolución de peso, submuestreada a ≤50 puntos equiespaciados.
**Formato**: `CTRL,WEIGHT_HISTORY,seq,n{,dayOffset,weightGrams}×n`
- `dayOffset`: días de vida desde la admisión (o desde el primer punto si
  la admisión no tiene fecha).
- Longitud máxima de línea (peor caso, n=50): <700 caracteres — el buffer
  RX del HMI debe dimensionarse en consecuencia (≥1024).

#### CTRL,ALM_HISTORY (Respuesta a HMI,ALM_HISTORY_REQ)
Registro de alarmas exigido por IEC 60601-1-8 6.12.2: las últimas 10
condiciones, persistidas en NVS de la motherBoard.
**Formato**: `CTRL,ALM_HISTORY,n{,id,prio,resolved,raisedEpoch,clearedEpoch,limitCenti,valueCenti,titulo}×n`
- `n`: 0..10. El HMI descarta la línea entera si `n` está fuera de rango o si
  alguna entrada viene incompleta — nunca pinta un registro clínico a medias.
- `prio`: `0`=BAJA, `1`=MEDIA, `2`=ALTA.
- `resolved`: `1` si la condición ya se resolvió. Es un campo **propio**, no se
  deduce de `clearedEpoch != 0`: sin hora sincronizada la placa guarda
  `clearedEpoch = 0` también al resolverse, y una alarma resuelta quedaba
  indistinguible de una viva. El equipo arranca sin NTP, así que ese era el
  caso normal, no el raro.
- `raisedEpoch=0`: la placa no tenía hora sincronizada al registrarla.
- `clearedEpoch=0`: la placa no tenía hora al resolverla (mírese `resolved`
  para saber si se resolvió).
- `limitCenti`/`valueCenti`: límite en vigor y medida que la disparó, ×100;
  `0` cuando no aplica a esa condición.
- El **título viaja resuelto y traducido** por la motherBoard, no el id: la
  placa es la dueña de la información de alarmas y el display sólo la pinta.
- Longitud máxima de línea: buffer `ALARM_HISTORY_LINE_BUF_SIZE` (1024). La
  descripción **no** cabe aquí y por eso va aparte (`CTRL,ALM_DESC`).

#### CTRL,ALM_DESC (Respuesta a HMI,ALM_DESC_REQ)
Descripción de una alarma concreta, ya traducida.
**Formato**: `CTRL,ALM_DESC,id,titulo,descripcion`
- La descripción es el último campo y **puede contener comas**: se parsea
  hasta el fin de línea, no hasta la siguiente coma.
- Se pide bajo demanda, sólo al abrir el detalle de una entrada del registro
  (acción humana y esporádica). No entra en la telemetría periódica:
  `known_issues.md` #2 documenta una inundación real de UART por tráfico
  periódico evitable.

#### CTRL,SERVICE (Horas de uso desde el último servicio)
Aviso de servicio por horas de uso de cada actuador con vida útil acotada. Es
**información, no una alarma**: no hay `AlarmId` ni suena el zumbador.
**Formato**: `CTRL,SERVICE,n{,id,horasDesdeServicio,umbralHoras}×n`
- `n`: número de entradas (0 a 4). `id`: 0 calefactor, 1 ventilador,
  2 humidificador, 3 fototerapia (`ServiceActuator` en
  `shared/include/service_hours_proto.h`; solo se añaden ids al final).
- `horasDesdeServicio`: horas de uso enteras (hacia abajo) desde el último
  `HMI,SERVICE_DONE` de ese actuador, es decir, contador de vida − base. Si el
  contador de vida es menor que la base (NVS borrada), vale el contador.
  `umbralHoras`: umbral compilado en la placa
  (`motherBoard/include/config/service_thresholds.h`, provisionales); **0 = sin
  aviso** para ese actuador. Vencido = `horas >= umbral`.
- Ejemplo: `CTRL,SERVICE,4,0,12,5000,1,30,10000,2,2001,2000,3,0,10000`
- Se envía al recibir `HMI,UI_READY`, al recibir `HMI,SERVICE_REQ`, tras
  registrar un `HMI,SERVICE_DONE` (con los valores ya actualizados, que hace de
  confirmación) y cada hora. No va dentro de `CTRL,STATE`.
- El HMI descarta la línea entera si es malformada (n incoherente con los
  campos, no numérico, id desconocido o repetido) y conserva el último estado
  válido.
- Los contadores de vida útil (NVS `heater_t`, `fan_t`, `hum_t`, `photo_t`;
  telemetría `*_active_time`) NO se reinician al registrar un servicio y se
  siguen publicando tal cual a ThingsBoard.

#### CTRL,RESTART (Reinicio remoto)
**Formato**: `CTRL,RESTART` → `HMI,RESTART_ACK`
- Lo envía la placa cuando ThingsBoard pide el RPC `restart` (por 2G o por
  WiFi) y **no hay tratamiento activo**: ni control de temperatura, ni de
  humedad, ni fototerapia, ni test de fábrica. La decisión es solo de la placa
  (`modules/control/remote_restart_policy.*`); el display no la repite.
- El display contesta `HMI,RESTART_ACK`, vacía su UART y hace `ESP.restart()`.
  Es un `ESP_RST_SW`: arranca sin splash, directo a la pantalla de bloqueo
  (`g_hmiRestoreState`).
- La placa espera el ACK hasta 3 s (`REMOTE_RESTART_HMI_ACK_TIMEOUT_MS`).
  Sin ACK, en la V19 corta `PWR_5V_EN` 2 s y lo restaura (el display cuelga de
  ese rail); en la V18 no hay rail que cortar y se reinicia solo la placa.
  Después se reinicia ella.
- Primero el display y después la placa: al revés, la placa ya no estaría
  para dar la orden.

#### CTRL,FAMILY (Aviso «Coge mi mano» para la familia)
Aviso a la familia de que puede coger la mano del bebé, con un QR opcional.
Es **información, no una alarma**: no hay `AlarmId` ni suena el zumbador.
**Formato**: `CTRL,FAMILY,<0|1>,<url>`
- Campo 1: `1` aviso activo, `0` sin aviso. Cualquier otro valor invalida la
  línea.
- Campo 2: URL completa del QR (la decide el servidor, no el firmware); puede
  ir vacía (`CTRL,FAMILY,1,`) = sin QR. Válida si empieza por `https://`, mide
  9 a 96 caracteres, solo ASCII imprimible 0x21–0x7E y **sin coma** (viaja en
  una línea CSV). Una URL no vacía e inválida descarta la línea entera.
- Ejemplo: `CTRL,FAMILY,1,https://incutwin.org/f/7KQ2M9`
- Se envía **solo al cambiar** y al recibir `HMI,UI_READY` o `HMI,REQ,STATE`;
  nunca periódico (`known_issues.md` #2). No va dentro de `CTRL,STATE`.
- El HMI descarta la línea entera si es malformada (flag no 0/1, campos de
  menos o de más, URL inválida) y conserva el último estado válido.
- Enlace con la placa: al perderlo (`Display_IsBoardLinkLost()`) el HMI
  **olvida** aviso y URL (un aviso viejo no puede volver solo); al
  recuperarlo manda `HMI,REQ,STATE` hasta 3 veces, cada 3 s, y para en cuanto
  llega un `CTRL,FAMILY` (una placa antigua nunca lo manda: por eso el tope).
- La tarjeta «Familia» de la ayuda depende solo de la URL (y del enlace), no
  del aviso: la enfermera enseña el QR a la madre al ingreso.
- Claves de ThingsBoard (atributos compartidos): `hand_hold_until` y
  `family_qr_url`. En un cambio en vivo, una clave ausente no toca su parte;
  en la respuesta a la petición de reconexión (foto completa de las dos
  claves) un `family_qr_url` ausente **borra** la URL.
- **Contrato con el servidor**: para quitar el QR, escribir
  `family_qr_url` = `""`; **no borrar el atributo** (el SDK entrega el borrado
  en vivo como `{"deleted":[…]}`, que la placa no ve; solo lo notaría al
  reconectar). URL de ≲ 40 caracteres para que el QR de 105 px de la pantalla
  de bloqueo salga a ≥ 3 px por módulo (con ECC media, hasta 62 bytes da
  versión ≤ 4 de 33 módulos; 40 deja margen).
- Compatibilidad: línea nueva, no cambia ningún mensaje existente. Una pantalla
  antigua la descarta con un log.
- Definición compartida: `shared/include/family_proto.h`
  (`family_proto_build` / `family_proto_parse`).

### 2. Mensajes del Display (HMI → MCU)

#### HMI,UI_READY (Handshake Crítico)
Enviado una sola vez cuando la interfaz gráfica del HMI está completamente cargada.
**Efecto**: La Motherboard responde reenviando inmediatamente el estado de todas las alarmas activas.

#### HMI (Comandos de Configuración)
Enviado cuando el usuario cambia un parámetro.
**Formato**: `HMI,act,skinE,mode,airSet,skinSet,humSet,photo,mute,lang,photoMin`

> Nota (v2.0.0): las versiones 1.5.x reales añadían 3 campos extra no
> documentados (`babyWeightGrams,babyGestWeeks,babyAgeDays`) a esta línea.
> Esos campos se han eliminado — los datos del bebé viajan ahora por los
> mensajes `PROFILE_*` dedicados. Ambas placas deben flashearse juntas
> (cambio breaking sin shim de compatibilidad, por diseño).

#### HMI,REQ,STATE
Solicitud manual de sincronización completa.
- Desde Display_HMI 4.16.0 el HMI también lo manda al **recuperar el enlace**
  con la placa (hasta 3 veces, cada 3 s, hasta que llega un `CTRL,FAMILY`),
  para que la placa reenvíe su estado, `CTRL,FAMILY` incluido.

#### HMI,PROFILE_LIST_REQ
Pide la lista de perfiles activos. Respuesta: `CTRL,PROFILE_LIST`.

#### HMI,PROFILE_NEW
Crea un perfil de bebé nuevo. Lo envían el wizard de activación (BEBE NUEVO
al confirmar las semanas) y la pantalla Bebes (BEBE NUEVO → nombre, semanas,
peso → REGISTRAR; en este camino la HMI no lo envía si ya hay 3 activos).
**Formato**: `HMI,PROFILE_NEW,name,gestWeeks`
- `name`: sin comas (el teclado del HMI bloquea la tecla; la placa además
  las filtra defensivamente). Máx. 23 caracteres.
- Respuesta: `CTRL,PROFILE_ACK,seq`. Si los 3 slots están llenos, se
  desaloja por FIFO (menor `seq`) el que no esté controlando (`activeSeq`).
- El perfil (nombre, semanas, `admissionEpoch` = ahora, `weightGrams` = 0) se
  **persiste en NVS en este mismo mensaje** (`babyStore_createProfile`):
  un reinicio después del ACK conserva el bebé aunque nunca llegue
  `PROFILE_WEIGHT`.

#### HMI,PROFILE_SEX
Sexo al nacer del bebé recién creado (v2.4.0). Lo envían el wizard de
activación y la pantalla Bebes tras el `CTRL,PROFILE_ACK` de su
`PROFILE_NEW`, antes del peso.
**Formato**: `HMI,PROFILE_SEX,seq,sex`
- `sex`: ISO/IEC 5218. `0` = no consta, `1` = niño, `2` = niña. Cualquier
  otro valor descarta la línea.
- Sin respuesta. Un `seq` que no está en los slots activos se ignora (log).
- El HMI no lo envía cuando la enfermera elige NO CONSTA (`0` ya es lo que
  guarda la placa), en modo formación ni para un `seq` de práctica.
- Se guarda en el slot activo (byte que antes era relleno del struct: el
  tamaño del blob NVS no cambia y los bebés activos sobreviven a la
  actualización) y sale en el client attribute `baby_sex`. **No** entra en el
  registro de auditoría de 60 bytes: los bebés archivados lo leen como `0`.
- Es un mensaje aparte, y no un 5.º campo de `PROFILE_NEW`, para que una
  placa antigua no rechace el registro del bebé.

#### HMI,PROFILE_SELECT
Selecciona un bebé existente para el wizard.
**Formato**: `HMI,PROFILE_SELECT,seq` → `CTRL,PROFILE_ACK,seq|0`

#### HMI,PROFILE_WEIGHT
Peso actual del bebé del wizard (o SKIP si no se conoce).
**Formato**: `HMI,PROFILE_WEIGHT,seq,grams` o `HMI,PROFILE_WEIGHT,seq,SKIP`
- Con peso: actualiza el último peso conocido y añade un punto
  `(timestamp,grams)` a la curva de evolución (deduplicado si no cambió).
- Respuesta: `CTRL,PROFILE_RANGE`.
- Con `SKIP` no se persiste nada nuevo (el perfil ya quedó en NVS con
  `PROFILE_NEW`); por eso la pantalla Bebes no envía `SKIP` cuando se
  registra SIN PESO.

#### HMI,PROFILE_AGE_MANUAL
Edad en días introducida a mano (solo cuando `CTRL,PROFILE_RANGE` llegó con
`ageKnown=0`).
**Formato**: `HMI,PROFILE_AGE_MANUAL,seq,ageDays` → `CTRL,PROFILE_RANGE`
- No modifica `admissionEpoch`: si la hora vuelve a sincronizarse, la
  derivación automática se reanuda sola.

#### HMI,PROFILE_DISCHARGE
Alta explícita del bebé con su resultado clínico.
**Formato**: `HMI,PROFILE_DISCHARGE,seq,outcome,cause` → `CTRL,PROFILE_ACK,seq|0`
- `outcome`: `0`=Desconocido, `1`=Sobrevivió, `2`=Fallecido, `3`=Trasladado.
- `cause` (BabyCause, `0`-`6`): solo tiene sentido clínico cuando
  `outcome=2` (Fallecido); para el resto de outcomes el HMI envía `0` y la
  motherBoard lo almacena igual, sin exigir ni interpretar nada especial.
  `0`=Desconocida, `1`=Prematuridad, `2`=Asfixia perinatal,
  `3`=Sepsis/infección, `4`=Malformación congénita, `5`=Hipotermia,
  `6`=Otra.
- Línea con 4 campos (formato anterior a v2.2.0) o `cause` fuera de `0-6` se
  descarta entera como malformada (security.md) — no se archiva el alta a
  medias.
- Archiva inmediatamente (historial + curva de peso) y libera el slot. No
  apaga el control AIR/SKIN si estaba activo (acciones independientes).

#### HMI,PROFILE_KANGAROO
El bebé sale de la incubadora para estar con la madre (método canguro).
**Formato**: `HMI,PROFILE_KANGAROO,seq` → `CTRL,PROFILE_ACK,seq|0`
- **No es un alta**: el perfil se queda en su slot activo y conserva su
  protección `activeSeq`. Solo incrementa `kangarooCount` y sella
  `lastKangarooEpoch` (0 si no hay hora sincronizada — el contador sube
  igualmente, para no perder el evento por no tener fecha).
- Se publica a ThingsBoard como `baby_kangaroo_count` /
  `baby_kangaroo_last_epoch`. Los minutos por terapia van en
  `baby_phototherapy_min` y `baby_thermo_min`.

#### HMI,PROFILE_HISTORY_REQ
Página del historial de archivados (10 por página, página 0 = más reciente).
**Formato**: `HMI,PROFILE_HISTORY_REQ,page` → `CTRL,PROFILE_HISTORY`

#### HMI,WEIGHT_HISTORY_REQ
Curva de peso de cualquier bebé (activo o archivado).
**Formato**: `HMI,WEIGHT_HISTORY_REQ,seq` → `CTRL,WEIGHT_HISTORY`

#### HMI,ALM_HISTORY_REQ
Registro completo de alarmas (últimas 10).
**Formato**: `HMI,ALM_HISTORY_REQ` → `CTRL,ALM_HISTORY`

#### HMI,SERVICE_REQ
Pide el estado de servicio por horas ahora (el HMI lo manda al abrir la vista de
servicio y, cada 30 s, mientras no haya recibido ningún informe).
**Formato**: `HMI,SERVICE_REQ` → `CTRL,SERVICE`

#### HMI,SERVICE_DONE
Registra que se ha hecho el servicio de un actuador.
**Formato**: `HMI,SERVICE_DONE,id` → `CTRL,SERVICE` (ya actualizado)
- La placa guarda en NVS (`mb_rt`) las horas de vida actuales del actuador como
  base (`svc_b_heater`, `svc_b_fan`, `svc_b_hum`, `svc_b_photo`, float) y el
  epoch UTC del servicio (`svc_e_*`, uint32; 0 si no hay hora válida). Si la
  escritura falla no cambia nada y no hay respuesta.
- `id` fuera de `[0, 4)`, vacío o no numérico se descarta con log, sin efecto.
- El HMI exige dos pasos (HECHO y CONFIRMAR) y no lo manda en modo formación.

#### HMI,ALM_DESC_REQ
Descripción de una alarma concreta, para el pop-up de detalle.
**Formato**: `HMI,ALM_DESC_REQ,id` → `CTRL,ALM_DESC`
- `id` fuera de `[0, ALARM_COUNT)` se descarta con log en la motherBoard.

#### HMI,ALM_SILENCE
AUDIO PAUSED de **una** condición concreta.
**Formato**: `HMI,ALM_SILENCE,id,on` (sin respuesta; el efecto se observa en
`silencedBitmask` del siguiente `CTRL,STATE`)
- `on=1`: silencia esa condición durante `ALARM_AUDIO_PAUSE_MS` (10 min).
- `on=0`: **cancela** el silencio de inmediato. Lo exige 60601-1-8 6.8.4
  (*"Means shall be provided for the OPERATOR to terminate any ALARM SIGNAL
  inactivation state"*).
- Silenciar una condición no afecta a las demás (6.8.1).
- `id` fuera de rango o línea malformada: descarte con log.

#### HMI,ALM_RESET
Reset manual de una condición **enclavada** (los cortes térmicos, latching
según 60601-2-19 201.15.4.2.1 aa)/bb)) cuya condición física ya ha
desaparecido.
**Formato**: `HMI,ALM_RESET[,id]` (sin respuesta propia; si algo se resetea la
placa fuerza un `CTRL,STATE` inmediato para que el botón no parezca inerte, y
el efecto se observa en `latchedBitmask` y `alarmBitmask`)
- Sin `id`, o con `id=0`: resetea todas las condiciones enclavadas que se dejen.
- Con `id`: solo esa condición.
- La política vive en un único sitio, `alarm_machine_reset()`: rechaza la
  petición si la condición no es latching o si **su condición sigue
  presente**. El operador no puede hacer desaparecer un aviso vivo pulsando un
  botón; solo reconoce uno que ya se ha resuelto.
- Una condición que no esté enclavada se ignora sin error. Resultado
  (reseteadas/rechazadas) en el log `[ALARM] ALM_RESET`.
- El display solo ofrece el botón cuando `latchedBitmask` de `CTRL,STATE`
  tiene algún bit a 1.

#### HMI (trama de estado periódica)
El display manda su trama **al menos cada 1 s** (`HMI_KEEPALIVE_PERIOD_MS`),
aunque no haya cambiado nada. Es el latido que permite a la motherBoard
detectar `ALARM_HMI_LINK_LOST` tras 5 s de silencio (`HMI_LINK_TIMEOUT_MS`).
Cualquier trama con prefijo `HMI,` cuenta como latido, no solo la de estado:
lo que se vigila es que el display siga hablando, no lo que diga.

#### HMI,ALM_TEST
Lanza la prueba de funcionamiento de las señales de alarma
(60601-2-19 201.12.3.105).
**Formato**: `HMI,ALM_TEST` (sin respuesta directa; el avance se observa en
`almTest` de `CTRL,STATE`)
- Reproduce **una ráfaga de cada prioridad**, de BAJA a ALTA, por el mismo
  camino de audio que las alarmas reales. Comprobar una imitación no valdría:
  lo que se verifica es la cadena que sonará de verdad.
- **La placa la rechaza** si hay cualquier condición señalizando, y una alarma
  que aparezca a mitad la **cancela en el acto**. Una prueba no puede pisar el
  patrón de una alarma real: el operador dejaría de poder identificar qué suena
  (6.3.2.2.2).
- No toca actuadores ni declara condición alguna.

#### HMI,RESTART_ACK
Respuesta a `CTRL,RESTART`: el display confirma que se reinicia. Sin campos.
Ver `CTRL,RESTART`.

### 2.bis Consola de depuración (NO es este protocolo)

La motherBoard tiene **dos** puertos serie y conviene no confundirlos:

| puerto | objeto | pines | qué lleva |
|---|---|---|---|
| enlace con el display | `Serial1` (`hmiSerial`) | TX 15 / RX 16 | todo lo descrito en este documento |
| consola de depuración | `Serial` (`debugSerial`) | UART0 (el del flasheo) | el log, y dos comandos de banco |

#### `PHOTO,<0|1>` — fototerapia desde el modo depuración

Enciende (`1`) o suelta (`0`) la fototerapia sin nadie en la pantalla, para
probar el lazo de intensidad en banco.

- **`PHOTO,1` exige el modo depuración encendido** (`POST /debug/mode?on=1`); si
  no, se rechaza con `PHOTO,1 rechazado: el modo depuracion esta apagado`.
  `PHOTO,0` se acepta siempre: apagar nunca es lo peligroso.
- **Solo por esta consola, sin endpoint HTTP, a propósito.** Acciona un
  actuador sobre un paciente; la consola exige acceso físico al USB de la
  placa, y `/debug/*` se alcanza desde toda la red con una contraseña que viaja
  en claro (`known_issues.md` #16).
- Se aplica en el siguiente tick de la placa (no espera ninguna trama del
  display), por el mismo camino que una orden real, así que lo que se prueba es
  el lazo de producción.
- **El ON forzado de la prueba nunca se guarda** en NVS (solo vive en
  `in3.phototherapy`): una caída a mitad de sesión vuelve sin él. Las órdenes
  del display **sí se guardan**, también durante la prueba, porque como el
  campo `photo` emite esa misma orden nunca vienen contaminadas por el ON
  forzado; al soltar se guarda además el valor aplicado.
- **Durante la prueba, la pantalla NO muestra el ON de depuración**: el campo
  `photo` de `CTRL,STATE` emite la **orden del display** (la última del
  operador), no el ON forzado. Es a propósito: el display ADOPTA ese campo y lo
  devuelve en su keepalive, y si adoptase el ON de la prueba habría que
  neutralizar un 1 rancio al soltar. Una ventana fija de 5 s y después una
  confirmación con plazos no lo aguantaron (con el temporizador vencido durante
  la liberación el ON se auto-confirmaba y se guardaba como sesión continua, un
  OFF del operador se perdía, y una trama rancia del anillo de RX del display
  se colaba). Quitada la raíz, no hay nada que neutralizar. El ON de la prueba
  se ve en `GET /debug/state` (`ctl.photo_dbg`) y en el log.
- Durante la prueba las órdenes del display **se registran** (no se aplican), y
  la caducidad del temporizador de fototerapia cuenta como una orden de
  apagado. **Soltar** (con `PHOTO,0` o apagando el modo) aplica en el
  acto —sin ventana de gracia ni confirmación— la **última orden del display**
  (la del operador manda; si no hubo ninguna, la que había al empezar), sin
  esperar ninguna trama: con la tarea Comm del display atascada
  (`known_issues.md` #7) la lámpara también se apaga.
- Estado en `GET /debug/state`: `ctl.photo_dbg` (1 mientras dure la prueba).
- **Caducidad del temporizador de fototerapia** (dentro y fuera de la prueba):
  tras vencer, la placa IGNORA un `HMI,...` con `photo=1` y sin minutos
  (`photoMin<=0`) hasta ver un `photo=0`; una sesión nueva con minutos
  (`photo=1`, `photoMin>0`) se acepta siempre. Es una trama que el display tenía
  en vuelo, o retenida hasta 10 s por su guarda de confirmación, y que de otro
  modo reenciende la lámpara recién caducada. Lógica en
  `modules/control/photo_expiry_latch.h`.
- Efectos secundarios conocidos de la prueba: los minutos de una terapia real
  que ya estuviera ON al empezar no cuentan por bebé
  (`updateTherapyAccounting`, que exige lámpara aplicada, sin prueba activa y
  sin `ALARM_PHOTO_LAMP_FAULT`); `timeTrackHandler` NO suma la prueba a las
  horas de fototerapia, pero la telemetría `Phototherapy_active` sí la publica
  como activa (es el estado real); y con la prueba activa puede verse un fallo
  de lámpara (`ALARM_PHOTO_LAMP_FAULT`) mientras el campo 8 dice OFF.
- Lógica en `modules/control/photo_override.h`, con test de host
  (`test/test_photo_override`).

#### `WIFI_EN,<0|1>`

En la consola se acepta **`WIFI_EN,<0|1>`** (`main.cpp::debugConsolePoll`).
Enciende o apaga la WiFi en caliente para poder probar la OTA por 2G: con
enlace WiFi, `GPRS_Handler()` solo refresca localización y hora — ni publica
telemetría ni llama a `GPRSCheckOTA()`, así que ese camino no se ejercita
nunca.

- Confirmación: una línea de log con el testigo `CTRL,WIFI_EN,<0|1>` cuando el
  cambio **ya está aplicado**.
- **No se persiste en ningún sitio.** `WIFI_EN` nace a `true` en cada arranque,
  así que cualquier reinicio —incluido el que hace la propia OTA— devuelve la
  WiFi encendida. Es deliberado: que no exista forma de que una unidad salga de
  fábrica con la WiFi apagada por un comando que alguien se dejó puesto.
- El comando solo **anota** la petición; la aplica `WifiOTAHandler()` en el lazo
  principal. Tocar la API WiFi desde otra tarea mientras ese lazo está dentro de
  `wifiInit()` es la misma clase de carrera que el issue #11 de
  `docs/known_issues.md`.
- Argumento que no sea exactamente `0` o `1`: se rechaza con aviso. Cualquier
  otra línea se ignora y se registra.
- Los acuses van con `ESP_LOGx`, no con `logI`/`logE`: `main.h` compila esos dos
  fuera del binario (`LOG_INFORMATION` y `LOG_ERRORS` a `false`), y un acuse
  escrito con `logI` no se imprime nunca aunque el comando funcione.

### 3. Test de fábrica (`FTEST`)

Batería de comprobaciones de hardware para el montaje en fábrica y el servicio
en campo. La lanza el operario desde la fila "Test de hardware" de la pantalla
de ajustes del display (zona técnica, tras el candado con pulsación larga;
solo con control y fototerapia apagados); el display ejecuta primero sus tests
locales y después ordena a la motherBoard los suyos.
Identificadores, estados y codec viven en `shared/include/factory_test.h`
(`ftest_format_*` / `ftest_parse_*`): **ninguna de las dos placas tiene una
copia propia de la tabla**.

#### HMI,FTEST,START / HMI,FTEST,RUN / HMI,FTEST,ABORT / HMI,FTEST,CONFIRM
- `HMI,FTEST,START` — batería completa (los `FTEST_MB_COUNT` = 29 tests).
- `HMI,FTEST,RUN,<id>` — un solo test (reintento). `id` debe ser de motherBoard
  (`0..28`); si no, `CTRL,FTEST_REJECT,2`.
- `HMI,FTEST,ABORT` — cancela la batería en curso. El test que estuviera
  corriendo termina como `SKIP` con `detail=abort` y se emite `FTEST_DONE`.
- `HMI,FTEST,CONFIRM,<id>,<0|1>` — respuesta del operario a un `CONFIRM`.
  Desde la cuarta vuelta ningún test de motherBoard usa ya este camino
  (`buzzer`, el único que preguntaba, SKIP directo sin micrófono): la placa
  sigue aceptando el comando para no romper a un display que lo mande, pero
  lo descarta con log "sin uso".

##### Orden de ejecución (quinta ronda, banco 2026-09-06: solape cooperativo)
Sin esto, `START` tardaba 4-5 min en fábrica sin cobertura celular ni AP: cada
test de conectividad (`gsm_at` 45 s, `gsm_sim` 15 s, `gsm_signal` 15 s,
`gsm_net`/`wifi`/`tb_provision`/`time` 30 s cada uno) agotaba su plazo
secuencialmente uno detrás de otro. La tabla se divide en **PASIVOS** (solo
observan un estado ya cacheado por otra tarea o una petición asíncrona ya en
vuelo: `charger`, `env_sensor`, `sb_status`, `sb_camera`, `gsm_at`, `gsm_sim`,
`gsm_signal`, `gsm_net`, `wifi`, `tb_provision`, `time` y los instantáneos
`sysinfo`, `ina3221`, `skin_adc`, `hmi_link`, `nvs`, `littlefs`, `power_src`,
`sb_door`, `afe_probe`, `sim_act`) y **ACTIVOS** (`standby`, `actuators`,
`fan_rpm`, `humid_usb`, `buzzer`, `afe_spi`, `sb_env`, `sb_light`, en ese orden — no el
ascendente de id: `sb_env`/`sb_light` van al final para dar tiempo a que
`env_sensor` resuelva la cascada `sb_usb` en paralelo). Al arrancar `START`,
la motherBoard emite `RUNNING` de **todos** los pasivos a la vez y arranca un
único plazo común para ellos; los activos corren secuenciales, un turno cada
uno, como siempre, pero los pasivos siguen resolviéndose por debajo mientras
tanto. El HMI puede ver **varios `RUNNING` simultáneos** y los resultados
**no llegan en orden de id**: el test que "manda" en cada momento (el que
tiene el foco de la UI de fábrica) es el último que emitió `RUNNING`. Un
`ABORT`/dead-man del HMI/control reactivado/tope de batería corta de golpe a
los pasivos que sigan pendientes (`SKIP` con el motivo), igual que al activo
en curso. Peor caso: **~45 s** (el plazo más largo, `gsm_at`) en vez de
4-5 min. `HMI,FTEST,RUN,<id>` de un solo test no cambia: si `id` es pasivo se
sondea igual, sin el resto de la batería corriendo debajo.

**Precondición**: la motherBoard rechaza `START` y `RUN` con
`CTRL,FTEST_REJECT,1` si `in3.actuation != OFF` o hay fototerapia activa. Los
tests de actuadores encienden el calefactor y la fototerapia en lazo abierto y
no pueden pisar un control real; el test no tiene autoridad para apagarlo.
Con una batería ya en curso responde `CTRL,FTEST_REJECT,0`.

Mientras dura la batería la placa pone `in3.alarmsEnabled = false`, levanta
`g_factoryTestActive` (que inhibe todos los escritores de PWM: `PIDHandler()`,
`turnFans()`, el bloque `newCommand` de la trama HMI, la regulación de
fototerapia y `buzzerHandler()`) y deja todos los PWM a 0; lo restaura siempre
al terminar, abortar o fallar. Ese estado tiene cotas DE TODA LA BATERÍA: la
tarea está en el task WDT, la batería aborta a los 6 min (`detail=max time`),
si el HMI deja de enviar líneas durante 5 s (`detail=hmi lost`) o si alguien
enciende control o fototerapia a mitad (`detail=control on`); cualquiera de
estas cuatro hace que el resto de tests pendientes salga `SKIP`. Por eso el
display debe seguir emitiendo su trama periódica mientras la pantalla de test
está abierta.

Además hay una cota **por test** (`FTEST_TEST_TIMEOUT_MS` = 90 s), distinta de
las cuatro de arriba: si un cuerpo concreto tarda más de eso (ninguno de los
plazos propios de la tabla de abajo pasa de 60 s, así que superarlo solo
puede ser un cuerpo colgado), ESE test sale `FAIL` con `detail=timeout` y la
batería **continúa** con el siguiente — no se trata como las cotas de arriba,
que abortan el resto de la batería entera. Un cuerpo bloqueado dentro de una
llamada I2C/USB no cooperativa (sin bucle de sondeo que compruebe nada) no lo
detecta ni esta cota ni las de arriba: solo lo cubre el task WDT global
(75 s), que reinicia la placa — es el motivo por el que, desde esta versión,
ningún test de la tabla hace ya I2C directo salvo `actuators`/`standby`
(reusan `actuatorsTest()`/`testStandByCurrent()` tal cual, sin tocarlos).

#### CTRL,FTEST (resultado de un test)
**Formato**: `CTRL,FTEST,<id>,<status>,<detail>`
- `status`: `0` RUNNING (empieza), `1` PASS, `2` FAIL, `3` SKIP (opcional sin
  entorno, o en cascada tras un fallo previo), `4` WAIT (espera un estímulo del
  operario: abrir la puerta, tapar el sensor de luz), `5` CONFIRM (pregunta al
  operario; espera `HMI,FTEST,CONFIRM`), `6` WARN (no pudo completarse por
  falta de entorno — sin cobertura, sin AP, sin servidor, sin hora — dentro de
  su plazo; no es un fallo de la placa, pero es un estado FINAL: cuenta en
  `FTEST_DONE` y debe verse en ámbar, no ocultarse como SKIP).
- `detail`: último campo, hasta `FTEST_DETAIL_MAX` (40) caracteres, sin comas
  (el codec sustituye `,`/`\r`/`\n` por `;`). Lleva la medida o el motivo
  (`timeout`, `sin sim`, `sin sonda`, `sin usb`…). Puede ir vacío.
- Cada test emite exactamente un `RUNNING` y un resultado final; los estados
  `WAIT`/`CONFIRM` pueden repetirse y no cuentan en los totales.
- El receptor descarta la línea si faltan campos, si `id`/`status` no son
  numéricos, si `id` no es de motherBoard o `status` > 6.
- Las líneas salen por una **cola** drenada por la tarea de comunicación
  (`CommunicationHost_Enqueue()`), nunca desde la tarea de test: el `CTRL,PPG`
  a 50 Hz comparte el mismo UART y dos escritores entrelazarían caracteres.
  Cola llena = línea perdida con log; el display la da por FAIL por plazo.

| id | clave | qué verifica | opcional |
|---|---|---|---|
| 0 | sysinfo | flash, heap libre, reset reason, MAC | |
| 1 | ina3221 | ambos INA3221 presentes (0x40/0x41), solo flags cacheados | |
| 2 | standby | `testStandByCurrent()` sin bits nuevos en `HW_error` | |
| 3 | charger | el BQ25730 responde (estado cacheado por `sensors_Task`, ≤ 12 s); VBAT/VSYS y red/batería en detail, sin exigir VBUS ni carga activa; agotado el plazo → **WARN** `sin vbus` (sin VBUS es normal que no responda, no un fallo de placa) | |
| 4 | power_src | **omitido por ahora** (`SKIP`, detail `omitido`): a batería el BQ25730 no está alimentado (sin VBUS); reactivar cuando el jig alimente por VBUS | |
| 5 | skin_adc | NTC en rango con lectura de `sensors_Task` reciente (≤ 5 s) o `sin sonda` | |
| 6 | env_sensor | sensor ambiental por CUALQUIERA de los tres caminos (un equipo lleva SensorBoard O sensor ambiental, no ambos): SHT40 de la SensorBoard por USB (detail `usb`), STS35/SHTC3 por I2C2 (equipo antiguo, detail `i2c`) o SHT4x exterior por I2C1 (detail `sht4x`); FAIL `sin sensor ambiental` a los 10 s | |
| 7 | sb_status | `status`: sht0/sht1/sht2/als/door/cam disponibles; `fw` y `usb_swap` en detail; SKIP `sin usb` si 6 no fue por USB | |
| 8 | sb_env | 3×SHT40 válidas, dispersión ≤ 1.0 °C; vs SHT4x exterior ≤ 3.0 °C solo si hay uno con lectura fresca (si no, PASA solo con la dispersión); SKIP `sin usb` | |
| 9 | sb_door | **omitido por ahora** (`SKIP`, detail `omitido`, sin emitir WAIT): el jig de fábrica todavía no tiene la puerta montada; reactivar cuando la tenga | |
| 10 | sb_light | WAIT: lux cae < 50 % de la base (20 s); base < 20 lux → SKIP; SKIP `sin usb` | |
| 11 | sb_camera | `capture` devuelve JPEG ≥ 1000 B en 10 s; SKIP `sin usb` | |
| 12 | actuators | `actuatorsTest()` sin bits nuevos de calefactor/foto/ventilador | |
| 13 | fan_rpm | tacómetro con feedback y RPM ≥ `FAN_MIN_RPM` | |
| 14 | humid_usb | **activo** (desde el banco de la V19.A, 19/11/2026): enciende el humidificador (`USB_EN`) 5 s y mide su corriente por R19 (canal USB del INA3221 secundario, lecturas de `sensors_Task`); PASA si el incremento sobre el reposo está entre 20 y 800 mA y `USB_FAULT` no se activa. Detail `i=<mA> base=<mA>` (+` FAULT`) | |
| 15 | buzzer | ΔdBA ≥ 6 dB con el micrófono de la SensorBoard; sin micrófono → **SKIP** `sin microfono` (ya no pregunta al operario, camino CONFIRM retirado) | |
| 16 | afe_spi | registros de timing del AFE4490 releídos por SPI; DIAG en detail | |
| 17 | afe_probe | sonda SpO2 conectada | ✓ |
| 18 | hmi_link | enlace con el display vivo | |
| 19 | gsm_at | módem ha respondido a algún AT o ya está más adelante en la secuencia (`GPRS.modemResponded`/`simReady`/`connect`/`post`, ≤ 45 s) | |
| 20 | gsm_sim | SIM lista (`GPRS.simReady`, `+CPIN: READY`, ≤ 15 s); CCID en detail si ya se leyó | |
| 21 | gsm_signal | CSQ 1..31 (≤ 15 s); con WiFi → SKIP `con wifi`; agotado el plazo → **WARN** `sin señal` (conectarse a la red celular es opcional) | |
| 22 | gsm_net | adjunto a red (≤ 30 s); con WiFi → SKIP `con wifi`; agotado el plazo → **WARN** `sin red` | ✓ |
| 23 | wifi | conectado al AP por defecto (≤ 30 s), RSSI en detail; agotado el plazo → **WARN** `sin AP` | ✓ |
| 24 | tb_provision | sesión ThingsBoard aceptada con el token provisionado (≤ 30 s); `sin serie` → **WARN** inmediato; agotado el plazo → **WARN** `sin servidor` | ✓ |
| 25 | time | hora sincronizada dentro de 30 s; fuente en detail; agotado el plazo → **WARN** `sin hora` | ✓ |
| 26 | nvs | escribir y releer `mb_ftest/probe` | |
| 27 | littlefs | partición montada | |
| 28 | sim_act | activación de la SIM en la API de Onomondo por WiFi (≤ 80 s). **Solo existe en los entornos `*_factory`** de `platformio.ini`: en el firmware que se distribuye la funcionalidad está compilada fuera (`FTEST_SIM_ACT_ENABLED` a 0, para que `ONOMONDO_API_KEY` —que controla TODAS las SIM de la organización— no viaje en un binario público) y el test da PASS solo si esa SIM ya consta activada en la placa (lo confirmó antes la API o abrió una sesión de datos 2G); si no, **WARN** `activacion sin confirmar (sin 2G)`. Solo con ICCID `894573…`; otra SIM → SKIP `sim no onomondo`. Ya activada o activada ahora → PASS; la API contesta y queda sin activar → **FAIL**; sin WiFi / sin respuesta → PASS si ya consta activada, si no **WARN** con el motivo | |

El test `env_sensor` (id 6) fusiona a los antiguos `ext_sht4x` (6) y
`sensorboard` (7): un equipo lleva SensorBoard O sensor ambiental, no ambos, y
exigir los dos por separado convertía la ausencia del que ese equipo no lleva
en un FAIL de fábrica con hardware sano. Con una SensorBoard conectada, el
sondeo I2C2 de clasificación de generación se hace además sobre las mismas
líneas que son D+/D− del USB y devuelve un ACK falso. Lo que importa en
fábrica es que la cabina tenga sensor ambiental de alguna fuente, no por qué
camino llega. Los tests `sb_status`/`sb_env`/`sb_door`/`sb_light`/`sb_camera`
solo tienen datos que leer si `env_sensor` pasó por el camino USB; si pasó por
I2C2/SHT4x, o si no llegó a correr (un `RUN` aislado de uno de ellos sin haber
corrido antes el 6), salen `SKIP` con detail `sin usb`.

**Ningún test hace ya I2C directo** (banco 2026-09-06): no hay mutex de bus
I2C en la motherBoard, así que una transacción I2C lanzada desde el cuerpo de
un test se entrelaza con las de `sensors_Task` (bucle de 1 ms, con el
refresco del BQ25730 cada 5 s), y puede ver un ACK falso o quedarse
esperando una respuesta que nunca llega — es lo que dejaba `charger` en
RUNNING para siempre con la placa a batería, y lo que hacía FALLAR
`skin_adc`/`ext_sht4x`/el antiguo sondeo de generación de `sensorboard` con
hardware sano. Los tests leen ahora el estado que ya mantienen esas tareas;
las únicas excepciones son `actuators`/`standby`, que reusan
`actuatorsTest()`/`testStandByCurrent()` sin tocarlos (ya funcionaban así en
banco).

Los tests GSM/WiFi/ThingsBoard son **pasivos**: leen el estado que ya
recogen `GPRS_Task` y la tarea WiFi, no envían comandos AT ni tocan
credenciales. El módem no tiene PWRKEY cableado y un reset por software lo
dejaría apagado hasta ciclo de alimentación. `gsm_signal` y `gsm_net` siguen
en cascada: `SKIP` con detail `sin sim` si `gsm_sim` falló, en vez de esperar
un plazo entero sin SIM.

#### CTRL,FTEST_DONE
**Formato**: `CTRL,FTEST_DONE,<pass>,<fail>,<skip>,<warn>` — cierre de la
batería o del test único. `warn` es el cuarto campo (avisos, estado `WARN`);
al **parsear**, una línea de 3 campos (placa anterior a esta versión) se
acepta con `warn = 0`, y una de 5 o más se rechaza. Los contadores coinciden
con la secuencia de resultados emitida. Tras una batería completa la placa
persiste en NVS `mb_ftest` el epoch, las máscaras PASA/FALLA/AVISO/EJECUTADO,
`FWversion` y el `fw` de la SensorBoard; un `RUN` actualiza solo los bits de
su `id`.

#### CTRL,FTEST_REJECT
**Formato**: `CTRL,FTEST_REJECT,<reason>` — `0` batería ya en curso, `1`
control o fototerapia activos, `2` `id` desconocido.

### Validación (ambos sentidos)
Toda línea `PROFILE_*`/`WEIGHT_HISTORY_*`/`ALM_*` malformada (número de campos
incorrecto, campo numérico no parseable, `outcome` fuera de 0–3, `cause`
fuera de 0–6, nombre vacío) se descarta en silencio con log de error — nunca se actúa sobre
datos parciales (regla general del protocolo, `.claude/rules/security.md`).

---

## Lógica de Sincronización Robusta

Para garantizar que el sistema siempre muestre el estado correcto, se siguen estas reglas:

1.  **Handshake**: Tras un reinicio o reconexión del HMI, este debe enviar `HMI,UI_READY`. La Board no disparará el reenvío de alarmas hasta recibir este comando o detectar tráfico válido.
2.  **Auto-Corrección vía Bitmask**: Si el HMI recibe un mensaje de `CTRL,STATE` con un `alarmBitmask` que no coincide con su lista interna de alarmas pintadas en pantalla, el HMI limpiará visualmente las alarmas que no figuren en el bitmask.
3.  **Filtrado de Etiquetas**: El HMI implementa un filtro de cambios en `update_labels()` para ignorar actualizaciones de texto idénticas, mejorando la respuesta táctil.

---

## Enlace con el SensorBoard (Motherboard ↔ SensorBoard, USB)

Enlace **distinto** al de la HMI: aquí la motherboard actúa de **USB host** y el
SensorBoard es un dispositivo **CDC-ACM nativo** (TinyUSB, VID `0x303A` / PID
`0x4001`), con framing binario propio en vez de las líneas `CTRL,...`/`HMI,...`.

**Los pines 19/20 tienen dos funciones según la generación del equipo.** En los
antiguos son el bus **I2C2** hacia una PCBA con SHTC3 + STS35 principal y
redundante; en los nuevos son el **USB** hacia el SensorBoard, que lleva esos
sensores a bordo (3× SHT40). No es un conflicto de pines: es un multiplexado
por generación, y la fuente se decide **una vez por arranque** sondeando el bus
I2C2 (`initRoomSensor()` ya lo sondea en 10 ms por dirección). Si responde
alguien → equipo antiguo, y el host USB **no se levanta**. Si el bus está mudo
→ equipo nuevo: se sueltan los pads y se abre el enlace USB. No se persiste en
NVS: un solo cambio de modo por arranque. Ver
`modules/sensors/sensor_source.h`.

**En modo SensorBoard, sus lecturas NO son telemetría auxiliar: son el sensor
de aire y de humedad de la incubadora.** `sensorboard_apply_room_sensor()`
—llamada desde la tarea de sensores, la misma que escribe esas variables en el
camino I2C— funde las posiciones válidas, aplica el mismo gate de
plausibilidad y alimenta `in3.temperature[ROOM_DIGITAL_TEMP_SENSOR]`,
`in3.airTemperatureRedundantSensor`, `in3.humidity[ROOM_DIGITAL_HUM_SENSOR]` y
`lastSuccesfullSensorUpdate[]`. Cadena de seguridad:

```
SensorBoard publica cada 1 s -> rancio a los 3 s -> deja de refrescarse el
sello -> ALARM_AIR_SENSOR_FAULT (ALTA, corta calefactor) a los 5 s
```

Esa es la protección real: `ALARM_SENSORBOARD_LINK_LOST` es el aviso que
explica **por qué**, no la única señal. Con la cadencia de 5 s original, una
sola publicación perdida cortaba el calefactor.

**El wire format lo define el SensorBoard** — fuente de verdad:
`SensorBoard_v2/README.md` y su `sensorBoard_comm_protocol.h`. Aquí solo se
documenta lo que la motherboard hace con él.

- **Trama**: `Magic(0xAB 0xCD) + Type(1B) + Length(4B LE) + Payload + CRC16(2B BE)`,
  CRC16-CCITT FALSE sobre `Type+Length+Payload`. `Type 0x00` = JSON (≤256 B),
  `Type 0x01` = JPEG. Los comandos salientes viajan enmarcados igual.
- **Consumido** (`modules/sensorboard_comm/`): `heartbeat`, `sensor_data`
  (3 temperaturas + 3 humedades + lux, con `null` por sensor caído),
  `door_open`/`door_closed`, `sound_level`, `log`, y las respuestas de
  `status`/`capture`. **Emitido**: `status` y `capture` bajo demanda.
- **DTR es obligatorio**: el SensorBoard guarda *toda* su transmisión con la
  señal de line state (`s_cdc_ready`), así que el host debe asertar DTR/RTS
  tras abrir el dispositivo. Sin eso el enlace enumera, abre y no llega ni un
  byte, y el único síntoma sería la alarma de enlace perdido.
- **Fail-safe del enlace**: sin `heartbeat` durante 90 s (3 periodos de 30 s) se
  declara `ALARM_SENSORBOARD_LINK_LOST` (prioridad MEDIA, mismo criterio que
  `ALARM_HMI_LINK_LOST`). Antes del primer heartbeat el enlace cuenta como
  caído, aunque el USB haya enumerado, pero la alarma tiene **60 s de margen de
  arranque** mientras no se haya visto ningún heartbeat: el primero llega a los
  30 s y sin margen sonaba una alarma audible en cada encendido. Una
  desconexión física del USB tumba el enlace **de inmediato**, sin esperar el
  timeout. Un `uptime` que retrocede delata un reinicio del SensorBoard con el
  USB enumerado e invalida las lecturas anteriores.
- **Fail-safe de la puerta**: 4 transiciones `open`/`closed` dentro de 60 s se
  tratan como hall sospechoso (`ALARM_SENSORBOARD_DOOR_FAULT`, prioridad BAJA).
  Las re-aserciones periódicas del mismo estado no cuentan como transición.
- **Ninguna de las dos alarmas corta el calefactor por sí misma**: quien corta
  es `ALARM_AIR_SENSOR_FAULT`, por caducidad del dato, igual que con un STS35
  averiado. La puerta y el nivel sonoro **no entran en el lazo de control ni en
  la UI**.
- **Telemetría**: la temperatura y la humedad salen por las claves clínicas de
  siempre (`Air_temp`, `Amb_humidity`…), porque son las de la incubadora. Solo
  lo genuinamente nuevo viaja como `sb_*` (luz, sonido, puerta, estado del
  enlace), cada clave omitida si su magnitud está rancia. Grupo `SENSORBOARD`
  de `config/transport_policy.h`: activo por WiFi, apagado por GPRS mientras el
  presupuesto de esa publicación siga al límite.
- **Captura JPEG**: `sensorboard_capture_request()` la encola y la transmite la
  tarea del módulo (único dueño del handle). El JPEG se recoge con
  `sensorboard_capture_take()`, que **transfiere la propiedad** del buffer; hay
  que devolverlo con `sensorboard_capture_free()`. Se reserva del montón solo
  mientras la captura está en vuelo (esta placa no tiene PSRAM), con tope de
  48 KB y caducidad de 10 s si el binario no llega. Hoy **no se sube a ningún
  sitio**.

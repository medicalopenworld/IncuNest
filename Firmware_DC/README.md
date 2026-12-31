# Firmware_DC: firmware de IncuNest-DC

IncuNest-DC (*Design Control*) es el proyecto para llegar a una versión
certificable de IncuNest. Esta carpeta contiene su firmware. El producto sigue
llamándose IncuNest.

El firmware actual vive en `Firmware/` y no se toca desde aquí.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad
llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un
peligro (*hazard*; antes P-nn), SWR-nn un requisito de seguridad del software
(*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*;
antes H-nnn). El historial de git, los PR ya fusionados y los documentos
anteriores a esa fecha usan las siglas antiguas.

## Estado

Este apartado es un diario por etapas: cada párrafo dice lo que había al
cerrar su etapa, y una etapa posterior puede haberlo cambiado. En particular,
desde E1.2 la placa base sí configura los PWM y mueve los actuadores (bloque
B), aplica las órdenes de la pantalla y `CTRL,STATE` dice lo que está en
marcha; las frases de E1.1 y de los pasos A1-A3 que dicen lo contrario valen
solo para aquellas etapas.

Fase DC1, entregable E1, etapa E1.1 «Arranque y enlaces». Solo se cubre la
placa base V19.

- **Placa base:** arranca la V19 (enclava la alimentación, deja todos los
  actuadores apagados, enciende el raíl de 5 V y mantiene apagados el módem y el
  AFE4490) y escribe la memoria libre cada 10 s. No configura ningún PWM: en
  esta etapa ningún actuador se puede activar. Lee los sensores de la propia
  placa: tensión y consumo de cada raíl (dos INA3221), sonda de piel (ADS1110,
  temperatura sin calibrar) e identidad del cargador (BQ25730, sin escribirle
  nada). Lee el sensor de aire por I2C en J14 (STS35 y SHTC3); si no hay
  ninguno, J14 queda como puerto USB. Habla con la pantalla por la UART con
  el protocolo actual (`Firmware/PROTOCOL.md`): envía `CTRL,STATE`, `CTRL,TEL`
  y `CTRL,TIME`, y recibe la trama periódica de la pantalla, `HMI,UI_READY`,
  `HMI,REQ,STATE` y `HMI,RTC_TIME`; el resto de líneas se cuentan y se
  descartan. Las órdenes de la pantalla se guardan pero no se aplican, y
  `CTRL,STATE` dice siempre que no hay nada en marcha. Lleva además el WiFi de banco (ver más abajo). Probado en
  la V19 del banco el 2026-12-11, con USB y con 12 V.
- **Pantalla:** arranca el panel RGB (driver `esp_lcd` de ESP-IDF), la
  retroiluminación, LVGL 8.3.11 y el táctil GT911 (controlador propio, solo
  lectura), habla con la placa base por la UART0 y enseña una pantalla
  provisional con temperatura de aire, de piel y humedad. No es la interfaz del
  producto, que se porta después. No ordena nada: devuelve a la placa el
  estado que la placa le envía. Lleva el WiFi de banco. Grabada en la pantalla
  del banco el 2026-12-11: arrancan el panel, la retroiluminación, el táctil
  y el WiFi; la imagen se ve bien, cuenta los toques y, con el cable de la
  placa base puesto, enseña las medidas reales (comprobado a la vista y por
  WiFi desde las dos placas).
  Lee su reloj con pila (PCF8563) al arrancar y se lo ofrece a la placa base
  (`HMI,RTC_TIME`) al arrancar y cada vez que la placa dice que no tiene hora;
  enseña la hora de la placa. Solo lectura: todavía no escribe en el reloj.

Etapa E1.2 «Función clínica», completa: todos sus bloques cerrados por Alex
(el último, B3 y C3, el 2026-12-13), con los pendientes de cada uno
anotados en `docs/e1_2_lista_de_comprobaciones.md`:

- **A0:** lista de comprobaciones de banco en `docs/e1_2_lista_de_comprobaciones.md`
  (borrador, pendiente de revisión).
- **A1:** la lógica pura de la placa base del firmware actual (alarmas,
  decisiones de control, alimentación, hora, reglas de configuración…) está
  en `components/incunest_dc_logic`, copiada sin cambios salvo dos anotados en
  su `README.md`, con sus pruebas en `host_tests`: 45 grupos, 828 casos, que
  pasan en el PC y en la CI. El firmware todavía no la usa.
- **A2:** la configuración guardada de la placa base (`components/incunest_dc_settings`)
  usa los mismos espacios, claves y tipos de NVS que el firmware actual y los
  mismos recortes al leer; una placa pasa de un firmware a otro sin perder sus
  ajustes. Un arranque normal solo lee; el primer arranque de una placa sin
  inicializar escribe los valores por defecto, como el firmware actual (y,
  como él, borra `mb_wifi`). Lo que se restauraría tras un reinicio se decide
  pero no se aplica: en el bloque A no se mueve ningún actuador. Se ve en el
  registro de arranque (etiqueta `CFG`) y en `/debug/state` → `board.settings`.
  Pruebas en `host_tests/test_dc_settings`, con los datos reales de la V19 del
  banco como referencia.
- **A3:** el protocolo con la pantalla (`components/incunest_dc_hmi_link`,
  lógica pura con sus pruebas en `host_tests/test_dc_hmi_link`). La placa base
  trata el mando de la pantalla como el firmware actual (validación, lazos que
  correrían, consignas y lo que guarda en NVS) pero no mueve nada: a la
  pantalla le dice `act` 0, `photo` 0 y `CTRL,DUTY,0,0`. También `HMI,BOOT`,
  `RESTART_ACK`, `RTC_TIME`, `SET_TIME` con `CTRL,TIME_ACK`, las horas de
  servicio (`SERVICE_REQ`, `SERVICE_DONE`, `CTRL,SERVICE`) y `CTRL,TIME`. Las
  credenciales WiFi no se aplican ni se registran; de las líneas de etapas
  posteriores solo se guarda su nombre. Lo que se aplicaría se ve en
  `/debug/state` → `board.hmi.would_apply`. Probado con la pantalla con el
  HMI 4.15.2.
- **A4:** los sensores que faltaban (`components/incunest_dc_sensing`, lógica
  pura con sus pruebas):
  - filtro Butterworth propio, que sustituye a la biblioteca GPL-3.0 del
    firmware actual con la misma respuesta (comprobado contra SciPy);
  - cadena completa de la sonda de piel (averías, filtro, calibración, ajuste
    fino);
  - medidas del cargador BQ25730 una vez por segundo e indicador de batería
    (solo se escribe ADCOption, que enciende su conversor; la carga es B5);
  - sensor ambiental SHT4x con driver propio;
  - tacómetro del ventilador, con la misma interrupción que el firmware
    actual.

  Todo se ve en `/debug/state` (`skin`, `charger`, `battery`, `ambient`,
  `fan`). En el banco el cargador mide 0: la placa se alimenta por J9 (el
  conector de batería) y el BQ25730 sigue en su modo de bajo consumo de
  fábrica (`EN_LWPWR` = 1 en ChargeOption0), que apaga su conversor sin red.
  El firmware actual lo pone a 0 al configurar la carga; en DC llega con B5.
  Falta probar también el SHT4x (no hay ninguno en el banco). El tacómetro
  se probó girando el 2026-12-13, con el ventilador de cuatro hilos (ver B1).
- **A5:** el sistema de alarmas (`components/incunest_dc_alarms`,
  lógica pura con sus pruebas). Las condiciones se declaran con los umbrales y
  tiempos del firmware actual; el motor, la política, el historial y la prueba
  de alarmas son los suyos sin cambios (`incunest_dc_logic`). Diferencias
  buscadas, anotadas en el `README.md` del componente: una sola tarea es dueña
  del estado de las alarmas (las demás le dejan peticiones en una cola), un
  sensor caducado sigue caducado hasta una lectura buena nueva, y el zumbador
  repite las ráfagas cada 10, 25 y 30 s contados desde su inicio.
  - La tarea `alarms` (5 ms) lee las medidas y el enlace, publica lo que las
    alarmas cortarían (en el bloque A no se corta nada), guarda el historial en
    NVS con el formato del firmware actual y maneja el zumbador.
  - Con la pantalla: `CTRL,ALM`, los campos de alarma de `CTRL,STATE`,
    `CTRL,ALM_HISTORY`, `CTRL,ALM_DESC`, y `HMI,ALM_SILENCE`, `ALM_RESET`,
    `ALM_TEST`, `ALM_HISTORY_REQ`, `ALM_DESC_REQ` y el flanco de `mute`
    (`hmi_alarms.h`, pruebas en `host_tests/test_dc_hmi_alarms`).
  - Sin hacer en A5, porque dependen de actuadores o de otras etapas: fallo de
    ventilador y salida de aire obstruida (B1), fallo de calefactor y de su
    sensor (B2), lámpara (B4), corte de red (B5); batería baja sigue
    desactivada, como hoy. (Las de B1, B2 y B4 ya están: ver cada bloque.)

  Se ve en `/debug/state` → `board.alarms`. Probado en el banco con medidas
  fingidas y con la pantalla con el HMI 4.15.2 (banda, silencio con su cuenta
  atrás, alarma enclavada y su reset, prueba de alarmas, historial con fechas
  y detalle). Zumbador oído en el banco: los tres patrones, ráfagas de alta
  cada 10 s y de media cada 25 s, y el silencio vuelve solo a los 10 min
  (600,5 s medidos). Enlace perdido quitando el cable: alarma a los 5 s y se
  retira al volver. Pitido de arranque en frío oído el 2026-12-13. Falta: el
  ritmo de la baja (30 s), más de 5 min seguidos de alarma y las alarmas con
  estímulo real.
- **B1 (cerrado el 2026-12-13):** el ventilador (`components/incunest_dc_control`, lógica pura con sus
  pruebas; lo que mueve los pines está en `main/drivers/fan_pwm.*` y
  `main/modules/actuators/`). Es el primer actuador que DC gobierna de verdad.
  - La tarea `control` (10 ms) es la única dueña de las salidas y de la
    habilitación de actuadores. El ventilador gira mientras la pantalla tenga
    encendido un control o la fototerapia, con el lazo de velocidad del
    firmware actual (4000 rpm) si la unidad tiene tacómetro.
  - Enclavamiento: la habilitación de actuadores solo sube si los pines del
    calefactor y de la lámpara se leen a cero, porque esa línea alimenta
    también esas dos cargas.
  - Prueba de arranque del ventilador en cada arranque en frío (corriente,
    tacómetro, lazo), que declara el fallo de ventilador o la salida de aire
    obstruida al sistema de alarmas. A diferencia del firmware actual, no
    enciende el calefactor ni la lámpara: sus pruebas llegan con B2 y B4.
  - Lo que cortan las alarmas se aplica ya al ventilador (subtensión).
  - Hasta B2 la placa contestaba a la pantalla «control apagado» y la pantalla
    retiraba por eso su orden a los 10 s. Desde B2 contesta la orden aplicada.

  Se ve en `/debug/state` → `board.actuators`. Probado en el banco el
  2026-12-13, primero con un ventilador de dos hilos en las bornas FAN AUX de
  J3 (primera activación, seguimiento de la pantalla, prueba de arranque en
  frío, arranque sin ventilador con su alarma y corte por subtensión fingida)
  y después con uno de cuatro hilos en J5 (tacómetro encontrado y guardado,
  lazo a 4000 ± 15 rpm, la salida `FAN_CTL` gobierna la velocidad de 1040 a
  6340 rpm, fallo de ventilador a los 5 s de desenchufarlo en marcha y
  retirada sola al volver). **Sin verificar:** la salida de aire obstruida con
  estímulo real, que en este banco no puede saltar (ver B2). El detalle está
  en el `README.md` del componente y en la lista de comprobaciones.
- **B2 (cerrado el 2026-12-14):** el calefactor (`heater_control` y
  `heater_selftest` en `components/incunest_dc_control`, lógica pura con sus
  pruebas; la salida está en `main/drivers/heater_pwm.*`, IO45 a 400 Hz).
  - Dos lazos PID con las ganancias del firmware actual (aire y piel), el del
    aire con la integral solo cerca de la consigna, y una sola salida.
    **Solo funciona el lazo del modo en vigor** (decisión de Alex del
    2026-12-14, hallazgo PRB-54): al cambiar de modo con el control encendido el
    otro lazo se para y el nuevo entra como al encender.
  - Límites, por este orden: rampa de corriente (entra en 1 y sube 3 cuentas
    cada 3 muestras mientras la corriente del sistema esté 1 A por debajo del
    límite guardado, 9,5 A), tope por fuente (100 %, 50 % u 80 %; con 12 V por
    J9 la V19 se clasifica como «batería»: 80 %, PRB-53) y corte por alarma.
  - Los cortes los decide el sistema de alarmas (corte térmico de aire y de
    piel, fallo de sensor, fallo de ventilador, salida obstruida, desviación
    caliente, fallo de calefactor y de su sensor). Al acabar un corte la rampa
    vuelve a empezar desde 1.
  - Prueba de arranque del calefactor en cada arranque en frío, después de la
    del ventilador y solo si esta pasó: plena potencia entre 1,5 y 8 s,
    corriente entre 1,5 y 13 A. Si falla, alarma de fallo de calefactor
    (media, enclavada), que impide encender el control.
  - Con la pantalla: `CTRL,STATE` devuelve la orden de temperatura aplicada y
    `CTRL,DUTY` el duty realmente escrito (PRB-58). Tras un reinicio que
    recupera (software, pánico, watchdog) el control de temperatura se reanuda
    en su modo y con su consigna, y la pantalla lo ve encendido desde el
    primer mensaje (PRB-63). La humedad no se reanuda todavía; la fototerapia
    sí, desde B4.
  - Protecciones propias, que el firmware actual no tiene: sin lectura válida
    del sensor del modo en curso no se calienta; un lazo no arranca sin una
    lectura que sea un número; lo que no es un número nunca llega a la salida;
    la tarea no escribe más que el tope de la fuente; antes de un reinicio por
    software se bajan el calefactor y la habilitación (PRB-59).

  Probado en el banco con el calefactor de los kits nuevos (unos 8 A a 12 V):
  primera activación, cortes con alarma forzada y con estímulo real (sonda de
  piel desenchufada, ventilador parado, desviación caliente, cortes térmicos),
  arranques en frío con y sin calefactor, silencio, bloqueo del arranque,
  regulación en modo aire (±0,15 °C a 34,8 °C) y en modo piel (36,0-36,6 °C
  para 36,5 °C), cambio de modo con el control encendido y reanudación tras
  un reinicio. **Sin verificar:** la salida de aire obstruida con estímulo
  real (en este banco el duty del ventilador sube de 136 a 154 y el umbral es
  220: se hará en la incubadora completa), el calefactor a plena potencia
  sostenida (su corriente sube al calentarse, PRB-62), las fuentes de 24 V y de
  menos de 16 V, y la regulación larga comparada con el firmware actual. Dos
  hallazgos de hardware abiertos: PRB-61 (el INA3221 del calefactor y del
  humidificador da lecturas imposibles tras 43 s al 40 %) y PRB-62. El detalle,
  fila por fila, en la lista de comprobaciones.
- **B3 (cerrado el 2026-12-13, con pendientes; en el banco desde ese día):** el humidificador
  (`humidifier_control` en `components/incunest_dc_control`, lógica pura con
  sus pruebas; la salida es `USB_EN`, IO5, todo o nada, que escribe la tarea
  de control). Encendido por primera vez el 2026-12-13, con agua: 0,34 A en el
  conector, sin sobrecarga, y el lazo gobernado desde la pantalla. El detalle,
  en la lista de comprobaciones.
  - Lazo PID de humedad con las ganancias del firmware actual: cada ventana
    de 5 s está encendido de 0 a 4750 ms (0 a 95 %).
  - Solo se enciende con la habilitación común arriba desde el ciclo anterior
    (o sea, con el ventilador ordenado), la tarea de alarmas en marcha y sin
    corte de alarma, y nunca durante la prueba de arranque del ventilador.
  - Distinto del firmware actual a propósito, las tres cosas **aprobadas por
    Alex el 2026-12-13**: sin lectura reciente de humedad, apagado (PRB-65);
    se para con el fallo de ventilador, con un corte térmico y con todo lo que
    corta el ventilador (PRB-05); tras una sobrecarga de su conector
    (`USB_FAULT`) el control queda parado hasta apagarlo y encenderlo (PRB-66).
  - Reproducido tal cual: la integral del lazo, que se activa por un solo lado
    y no se quita (PRB-68).
  - Orden de banco `hum=on` (`POST /debug/act`): 5 s por defecto, 60 s como
    máximo, con el ventilador encendido. Corta a propósito: nada detecta el
    depósito vacío (PRB-69).
  - `CTRL,DUTY` lleva el tiempo de encendido del humidificador en la escala
    0..255, y 0 cuando no puede funcionar. `CTRL,STATE` confirma a la pantalla
    el control de humedad (bit 1 de `act`); sin esa confirmación la pantalla
    retira la orden a los 10 s.
  - Sin hacer: la prueba de arranque de 100 ms del firmware actual (PRB-67),
    reanudar el control de humedad tras un reinicio, la sobrecarga real y la
    regulación en un recinto cerrado.
- **B4 (cerrado el 2026-12-13, con pendientes; el detalle y la lista, en
  `docs/e1_2_lista_de_comprobaciones.md`):** la fototerapia y su
  temporizador. Probado en la V19 del banco con la lámpara: lazo de
  corriente (media 0,44 A para 0,45 A), temporizador, corte por alarma
  forzada y vuelta sola, reanudación tras un reinicio por software, alarma
  20 al desconectar la lámpara y sesión ordenada desde la pantalla.
  - Lógica pura en `components/incunest_dc_control`: `phototherapy_control`
    (encendido, 3 s de asentamiento, lazo de corriente a 0,45 A, semilla y
    fallo de lámpara) y `phototherapy_timer` (el temporizador de la placa, el
    guardado del tiempo restante y el cerrojo de la línea rezagada). Lo que
    hacen distinto del firmware actual está al principio de cada cabecera.
  - Salida: `main/drivers/lamp_pwm.*` (IO13, 10 kHz, 8 bits; temporizador
    LEDC 2, canal 4; sin fundidos). La tarea de control relee el pin: si no
    lee 0 cuando ha escrito 0, no sube la habilitación común (como con el
    calefactor). Antes, cualquier nivel alto en ese pin la bloqueaba.
  - La lámpara se enciende con la orden de la pantalla, y solo con la
    habilitación común arriba desde el ciclo anterior (o sea, con el
    ventilador ordenado), la tarea de alarmas en marcha y sin la prueba de
    arranque del ventilador en curso. La corriente se lee cada 200 ms.
  - Decisiones de seguridad aprobadas por Alex el 2026-12-13:
    1. La apagan las mismas alarmas que al humidificador: fallo de
       ventilador, corte térmico de aire o de piel, y lo que corta el
       ventilador (subtensión). Vuelve sola al retirarse la alarma. El
       firmware actual no la apaga con ninguna (PRB-70).
    2. Si se pierde la pantalla, la lámpara sigue y suena la alarma de enlace
       perdido; con temporizador, la placa la apaga al caducar.
    3. No se enciende en el arranque: no se hace la prueba del firmware
       actual (10 % unos segundos, con el calefactor al máximo). La primera
       sesión empieza al 40 % (PWM 102) y el lazo sube.
    4. Por debajo de 0,05 A el lazo no se mueve. No hay límite de corriente
       en marcha (pendiente de Pablo).
    5. La alarma 20 (fallo de lámpara) es MEDIA, no enclava y no corta nada,
       como hoy. Además se declara si la salida de la lámpara no se pudo
       configurar y la pantalla la ordena (propio de DC).
  - Con la pantalla: `CTRL,STATE` lleva en `photo` la orden en vigor (lo que
    mandó la pantalla, menos una línea rezagada tras caducar, y apagada al
    caducar) y el tiempo restante en formato MM.SS. Con la lámpara parada por
    una alarma `photo` sigue en 1: si no, la pantalla retiraría la orden y no
    volvería sola. El tiempo restante se guarda al armar y cada minuto.
  - Tras un reinicio que recupera (software, pánico, watchdog) la fototerapia
    y su temporizador se reanudan; tras un arranque en frío, no (como hoy).
  - La semilla (el PWM que da 0,45 A) se guarda en la memoria como hoy, con
    su objetivo, cuando el lazo está en banda y como mucho una vez por minuto.
  - Orden de banco `lamp=<1..255>` (`POST /debug/act`): potencia fija, 5 s
    por defecto y 60 s como máximo, con el ventilador encendido; obedece el
    corte por alarma y se acaba por encima de 0,60 A. `lamp=off` la termina.
  - De paso: una alarma forzada desde el banco que además tiene detector
    (corte térmico, lámpara…) se retiraba y se volvía a declarar en cada
    ciclo, con lo que perdía el silencio y, si tenía retardo de anuncio, no
    llegaba a sonar. Arreglado en `alarm_detectors` con su prueba.
  - Sin hacer: minutos de fototerapia por bebé y contador de horas de
    lámpara; límite de corriente en marcha; todo el banco (filas E12-B4-*).
  - Frente a la IEC 60601-2-50 (ed. 3.0, 2020) quedan sin cubrir tres puntos,
    que también faltan en el firmware actual: apagado automático si la salida
    se excede más de 30 s con un fallo (201.13.2.101), indicación de las
    horas de lámpara (201.15.4.4.101) y qué hacer tras un corte de
    alimentación de hasta 10 min (201.11.8). Registro de hallazgos, PRB-75.
- **B5 (cerrado el 2026-12-13, con pendientes; el detalle y la lista, en
  `docs/e1_2_lista_de_comprobaciones.md`; en la V19 del banco desde ese
  día, sin adaptador ni batería):** alimentación y batería. Lo que pide
  adaptador en J11 o batería queda aplazado por decisión de Alex: de momento
  las incubadoras se alimentan por J9.
  Probado en el banco: el cargador se configura y mide, la alarma 7 no salta
  sin haber visto red y se declara y se retira con la red fingida.
  - Lógica pura en `components/incunest_dc_power`: `charger_config` (qué se
    escribe en cada registro del cargador BQ25730 de una V19, en orden),
    `charger_supervisor` (cuándo se configura y se reintenta, la
    configuración al volver la red, la política de carga y el paso de
    absorción a flotación) y `battery_persist` (cuándo se guarda el
    porcentaje del indicador). Lo que hace distinto del firmware actual está
    en su `README.md`.
  - `main/drivers/bq25730.*` escribe la configuración y relee cada registro.
    Las diferencias se anotan en el log y en `/debug/state`
    (`charging.diff`); solo la frecuencia del convertidor (800 kHz) impide
    dar el cargador por configurado, como hoy.
  - La tarea de sensores lleva el supervisor, lee la red cinco veces por
    segundo (el bit AC_STAT del cargador y el pin CHRG_OK, combinados como
    hoy) y guarda el porcentaje del indicador en la memoria (`batt`/`soc`,
    cada 5 puntos). Su pila pasa de 4096 a 6144 bytes.
  - La alarma 7 (corte de red) la decide el `mains_detector` del firmware
    actual dentro de `alarm_detectors`: dos lecturas seguidas sin red la
    declaran, diez con red la retiran, y no se declara nunca si no se ha
    visto red desde el arranque (un equipo alimentado por el conector de
    batería, como el banco, no avisa). No corta nada.
  - Decisiones aprobadas por Alex el 2026-12-13:
    1. Alarma 7 MEDIA, silenciable y sin retención, como hoy.
    2. Indicador de batería (`CTRL,BATT`) y alarma de batería baja (21)
       portados y apagados tras `PROTO_BATT_ENABLED 0`, como hoy.
    3. Un cargador que deja de contestar no tiene alarma propia: log y
       `/debug/state` (`charging.comm_fault`).
    4. Se relee todo lo escrito y se registran las diferencias.
    5. Apagado: como hoy (botón sin función; sin apagado por batería
       agotada).
  - Banco: `POST /debug/sim` con `mains=1`, `mains=0`, `mains=fail` o
    `mains=real` finge lo que lee el detector de red (no su resultado).
  - **Precaución:** con el cargador configurado, no conectar nada en J11
    mientras la fuente de 12 V siga en J9: el cargador intentaría cargarla a
    14,4 V.
  - Sin hacer: lo que pide red y batería de verdad (carga, corte real,
    reserva de energía); no hay batería de plomo de 12 V. El detalle, en las
    filas E12-B5-* de la lista de comprobaciones.
  - Frente a la IEC 60601-2-19: 201.12.3.103 (aviso del corte de
    alimentación durante 10 min) depende de la reserva de energía, que es
    hardware; 201.11.8 (un corte de hasta 10 min no cambia la consigna) no
    se cumple sin batería: el equipo vuelve con la terapia apagada (registro
    de hallazgos, PRB-78).
- **Bloque C (plan aprobado por Alex el 2026-12-13; orden C2, C1, C3). C2,
  C1 y C3 cerrados por Alex ese día, con pendientes anotados en la lista de
  comprobaciones.**
  **C3, repaso pantalla a pantalla: hecho el 2026-12-13 lo que no enciende
  nada; la placa atiende todo lo que la pantalla manda, salvo lo que es de
  E1.3 y E1.5. Con Alex delante, el mismo día: aire y piel por el asistente, reinicio con
  el control encendido, apagar una terapia de dos y las lecciones de formación de temperatura,
  humedad y fototerapia.**
  **C2, perfiles de bebé: en la V19 del banco desde el 2026-12-13 y probado
  con Alex (el sistema de ficheros del firmware actual monta sin formatear;
  lista, alta, alta clínica, canguro e historial desde la pantalla; asistente,
  bebé al mando, minutos de humedad y de fototerapia, reinicio de la placa y
  de la pantalla con la humedad en marcha); falta lo que pide el
  calefactor.** El detalle y las decisiones, en
  `docs/e1_2_lista_de_comprobaciones.md`.
  - Lógica pura en `components/incunest_dc_baby`: `baby_store` (tres perfiles
    activos en la memoria NVS `mb_baby`; historial y curvas de peso en
    ficheros) y `baby_session` (las órdenes del asistente de bebé de la
    pantalla y sus respuestas, el bebé al mando y los minutos de terapia de
    cada bebé). Mismos datos, mismos sitios y misma disposición que el
    firmware actual: un equipo conserva sus bebés al cambiar de firmware, en
    los dos sentidos. Lo que hace distinto está en su `README.md`.
  - `main/modules/baby`: los ficheros van en LittleFS, en la partición
    `spiffs`, con el componente `joltwallet/littlefs` 1.23.4 (el mismo
    `esp_littlefs` que lleva el núcleo de Arduino del firmware actual) y la
    versión de disco fijada a la 2.1 en `sdkconfig.defaults`. Si no se puede
    montar se formatea, como hoy, y el log lo dice a nivel de error.
  - Todo lo de perfiles ocurre en la tarea de comunicación (pila de 6144 a
    8192 bytes); el montaje se hace al empezar esa tarea, antes del primer
    `CTRL,STATE`.
  - `CTRL,STATE` lleva el campo 24, `activeSeq`: el bebé al mando.
  - Los minutos de fototerapia solo cuentan con la lámpara encendida de
    verdad por su control (ni orden de banco, ni fallo de lámpara declarado).
  - Banco: `/debug/state` → `board.baby` (sin nombres); `POST /debug/act`
    con `baby_wipe=1234` borra todos los bebés.
  - Frente a la IEC 60601-2-19, 201.11.8 (un corte de hasta 10 min no cambia
    los ajustes): los perfiles y el bebé al mando están guardados y vuelven;
    los minutos de terapia aún no escritos (hasta 10 por terapia) se pierden.
  **C1, pulsioximetría: en la V19 del banco desde el 2026-12-13 y probado
  con la sonda de Alex (onda y valores en la pantalla, estados de la sonda,
  reinicio de la pantalla con la sonda puesta); falta comparar con el
  firmware actual y el dato caducado en la placa.** Cuesta 50 kB de memoria
  interna.
  - La medida es la librería `incunest_afe4490`, que el proyecto de la placa
    toma de su repositorio en el commit de su etiqueta `v0.124b`
    (`main/idf_component.yml`) y compila tal cual, sin copia ni parches.
  - Lógica pura en `components/incunest_dc_spo2`: qué se manda a la pantalla
    y cuándo (`CTRL,PROBE`, `CTRL,VIT`, `CTRL,PPG`), como el firmware actual.
    Lo que hace distinto está en su `README.md`.
  - `main/modules/spo2`: reinicio del AFE por PDN, bus SPI, los ajustes del
    firmware actual y una tarea que publica una muestra cada 20 ms; una
    muestra de más de un segundo se retira («sin lectura»).
  - Ninguna alarma de SpO2 ni de pulso, y los valores se muestran y se
    ocultan como hoy (decisiones de Alex, 2026-12-13).
  - Banco: `/debug/state` → `board.spo2`.
  **Hora conservada tras un reinicio (hallazgo PRB-80, aprobado por Alex el
  2026-12-13): en la V19 del banco desde el 2026-12-13 y probado con
  reinicios (software, fallo grave y los dos watchdogs) y con un corte de
  alimentación.** Una
  placa que se reiniciaba sola (un fallo, un watchdog, una actualización) se
  quedaba sin hora: el rango de la fuente vive en RAM, y la pantalla actual
  solo le ofrece su reloj una vez por arranque.
  - Lógica pura en `components/incunest_dc_clock` (`clock_keep`): cada 10 s,
    con `CTRL,TIME`, y cada vez que se pone la hora, la placa guarda en
    memoria RTC que el arranque no borra (`RTC_NOINIT_ATTR`) la hora, su
    fuente, el huso y el contador RTC del chip, con un CRC-32.
  - Al arrancar, antes que nada que lea la hora
    (`system/system_clock.cpp`, `systemClockKeepRestore()`): si el reinicio
    conserva el contador RTC (software, pánico, watchdog, USB) y el registro
    es válido, tiene menos de 10 min y da una fecha posible, la hora vuelve
    con lo que el contador contó desde entonces y con el rango que tenía.
    Una hora puesta a mano vuelve con el rango del reloj de la pantalla: por
    el protocolo, lo manual solo manda hasta el siguiente reinicio.
  - Tras un corte de alimentación, el pin de reset o una caída de tensión
    no vuelve nada; la hora llega, como hasta ahora, del reloj de la
    pantalla.
  - Banco: `/debug/state` → `board.clock.kept` («restored», «power_lost»,
    «no_record»…) y `kept_age_ms`; el log dice «kept time restored» o por
    qué no.
- **Banco:** `POST /debug/inject` (cuerpo: una línea) hace que la placa base
  trate esa línea como si viniera de la pantalla; sirve para probar líneas
  malformadas. `POST /debug/sim` (cuerpo: una línea) finge una medida para las
  comprobaciones de alarma o fuerza una alarma; las órdenes están en el
  `README.md` de `components/incunest_dc_alarms`. Una medida fingida caduca
  sola (10 min por defecto). `POST /debug/act` (cuerpo: una línea) da órdenes
  a los actuadores (`fan=on for=60`, `heat=25 for=5`, `heattest`, `selftest`,
  `clear`…); cada orden caduca
  sola y están en el `README.md` de `components/incunest_dc_control`.
  `POST /debug/act` con `crash=abort 1234`, `crash=task_wdt 1234`,
  `crash=comm_wdt 1234` o `crash=int_wdt 1234` reinicia la placa a propósito
  (fallo grave; la tarea de control o la de comunicación deja de alimentar el
  watchdog de tareas; o interrupciones apagadas para el watchdog de
  interrupciones), para comprobar que los watchdogs reinician y qué sobrevive
  al reinicio. Las cuatro se rechazan con los actuadores habilitados o el
  humidificador encendido: mientras el fallo escribe su volcado, las salidas
  siguen como estaban.
- **Watchdog de tareas:** vigila la tarea de control, la de alarmas y, desde
  la segunda revisión del PR #62, la de comunicación, que lleva el
  temporizador de la fototerapia (si se colgara, la lámpara no se apagaría al
  acabar el tiempo). Entra en el watchdog después de montar los perfiles,
  porque un primer formateo puede pasar de 5 s. El estado de banco da la
  vuelta más larga de su bucle (`hmi.max_turn_ms`). Probado en la V19 el
  2026-12-13: `crash=comm_wdt` reinicia la placa con el motivo 6 y vuelve con
  su hora; con el ventilador encendido por orden de banco se rechazan las
  cuatro órdenes; vuelta más larga del bucle, 65 ms en reposo (sin medir aún
  con perfiles de bebé escribiéndose).
- **Ventana de estabilización tras un arranque en frío** (segunda revisión
  del PR #62): la tarea de comunicación arranca con lo que de verdad funciona
  (`hmiResumedActuation()`), no con lo guardado. Así, la primera orden de la
  pantalla que llega ya «encendida» tras un arranque en frío abre la ventana
  de 30 min, y no suenan las alarmas de desviación durante el calentamiento
  (IEC 60601-2-19, 201.15.4.2.1 dd y ee). Tras un reinicio que reanuda, no se
  abre. Probado en el PC. En la V19, el 2026-12-14, con Alex: control del
  aire encendido a 30 °C (ventana abierta, 1800 s) y corte de los 12 V de J9
  unos 10 s. La placa vuelve por arranque en frío (motivo 1), hace sus
  pruebas de arranque (calefactor a plena potencia unos 2 s, 7,9 A) y no
  reanuda el control; la ventana de 30 min queda abierta desde el arranque.
  La pantalla, que se alimenta de la placa, también vuelve apagada, así que
  el caso del arreglo (una pantalla que sigue encendida tras el arranque en
  frío de la placa) no se da en este banco: queda cubierto solo en el PC. Sin
  alarmas al volver (lo de no reanudar tras un corte es el PRB-78).
- **Perfiles de bebés ante un corte y ficheros dañados** (puntos que la
  segunda revisión del PR #62 dejó sin comprobar). Se comprobaron uno a uno:
  - un reinicio a mitad de un alta o de un desalojo dejaba el perfil en su
    plaza y a la vez como último registro válido del historial, quizá con su
    curva ya archivada. Ahora el arranque lo devuelve a su plaza: marca el
    registro como no válido y la curva vuelve con las activas (contador
    `repaired`);
  - `nextSeq`, si se perdió su escritura, se pone por encima de las curvas
    archivadas y del último registro del historial, y no solo de las plazas:
    el bebé siguiente ya no toma el número de uno archivado;
  - las cabeceras de los ficheros se comprueban (cuenta e índice dentro del
    tope): una cabecera dañada no se sigue ni hace crecer el fichero
    (contador `bad_headers`);
  - un número de página de la pantalla que desbordaría en 32 bits da una
    página vacía;
  - con el índice de 128 curvas archivadas lleno, la más vieja sale antes de
    archivar otra, y al arrancar el índice se queda con las 128 más nuevas.

  Probado en el PC (4 casos nuevos). En la V19, el 2026-12-14, con líneas
  inyectadas y sin encender nada: la vuelta más larga del bucle de la
  comunicación, que era de 68 ms, llega a 116 ms con un peso y a 139 ms con un
  alta (archivo del perfil), sin errores de NVS ni de ficheros. Es poco frente
  a los 5 s del aviso de enlace perdido de la pantalla. La reparación tras un
  corte no se ha provocado en la placa (pide cortar la luz en el momento
  justo).
- **Tres puntos bajos de la primera revisión del PR #62**, arreglados con
  pruebas en el PC el 2026-12-14:
  - B-2: al arrancar el ventilador desde parado, el filtro de su velocidad
    oscilaba y se publicaban de 30 000 a 450 000 rpm durante un segundo
    (y, por debajo de ese tope, hasta 8 veces la velocidad real). Ahora tres
    periodos seguidos a más de un 30 % del filtrado vuelven a cebar el
    filtro con el periodo medido: en el PC nunca pasa de 1,01 veces la
    velocidad real y un periodo suelto se sigue suavizando. Un ventilador
    que gira nunca da 0 ni más de 10 000 rpm. Falta verlo en el banco;
  - B-3: una corriente que no sea un número daba por buena la prueba de
    arranque del calefactor tras 8 s a plena potencia. Ahora es un fallo al
    instante («sin monitor de corriente»), en el calefactor y en el
    ventilador. Hoy no puede ocurrir (la corriente sale de un registro
    entero);
  - B-7: un coeficiente de la calibración de piel que no sea un número daba
    una lectura de piel NaN tomada por válida. Ahora se lee como sonda sin
    calibrar (bit `FIELD_SKIN_CAL` en el informe de carga) y la cadena de
    piel no da nunca por válida una lectura que no sea un número.

  Siguen abiertos, porque cambian el comportamiento o son una decisión: M-3,
  M-4, B-8 y B-9. B-6 se ha leído y su riesgo es bajo (si la NVS no se deja
  leer, tampoco se deja escribir): arreglarlo pide cambiar la interfaz del
  almacén. B-5 lo resuelve la rama de E1.3, que da por buena la imagen nueva
  en todas las compilaciones.

Etapa E1.3 «Conectividad por WiFi», en curso (plan aprobado por Alex el
2026-12-13, en la rama `incunest-dc-e1-3`):

- **Paso 1, la WiFi de la placa base (hecho y probado en la V19 el
  2026-12-13):** una tarea de red dueña del controlador WiFi
  (`main/system/wifi_manager`, lógica pura en `components/incunest_dc_net`,
  con sus diferencias con el firmware actual en su README). Red guardada en
  `mb_wifi` o la que manda la pantalla (`HMI,WIFI`, la contraseña nunca va al
  registro), un intento cada 30 s, `commStatus` y barras en `CTRL,STATE` y
  `CTRL,TEL`, días en la misma red (`wifi_dwell`) y hora por SNTP a través de
  `time_source`. En el banco: se une a la zona WiFi en 1,3 s con 4 barras y
  la pantalla enseña el icono; la hora NTP llega a los 2,5 s del arranque y
  coincide con la del PC; con una red falsa inyectada como si viniera de la
  pantalla hace tres intentos y a los 91 s vuelve sola a la red guardada, sin
  la contraseña en el registro. Memoria interna libre tras el arranque:
  125,3 kB (131,9 kB antes). Red desde el teclado de la pantalla, probada con
  Alex el mismo día: la placa recibe la línea, se une en 1,1 s y la guarda en
  `mb_wifi`, sin la contraseña en el registro. La pantalla actual solo la manda
  con «Connect», que desaparece a los 5 s de «Disconnect» (hallazgo PRB-84).
  Sin probar: una caída larga de la zona WiFi.
- **Paso 2, huso horario por IP (hecho y probado en la V19 el
  2026-12-13):** por HTTPS con el certificado del servidor validado; el
  firmware actual lo pide en claro. Servicio provisional `time.now`: falta
  decidir el definitivo (sus condiciones hablan de uso no comercial). En el
  banco: UTC+1 recibido 2,0 s después de tener WiFi y la pantalla enseña la
  hora local. El TLS toma su memoria de la PSRAM: 4,5 kB de RAM interna en
  vez de 41 kB; memoria interna libre 121,6 kB y mínimo desde el arranque
  114,8 kB. Pila de la tarea de red: 8 kB, quedan 4 kB libres.
- **Paso 3, cliente de ThingsBoard (escrito y compilado, SIN PROBAR contra
  el servidor):** lógica pura en `components/incunest_dc_net`
  (`tb_telemetry`, `json_out`; pruebas `test_dc_tb_telemetry`) y cliente en
  `main/system/tb_client`, sobre esp-mqtt (`espressif/mqtt` 1.2.0, que desde
  ESP-IDF 6.0 es un componente aparte). Siempre con TLS en el 8883 y el
  certificado del servidor comprobado con el paquete de certificados de ESP-IDF
  (el servidor presenta uno de Let's Encrypt, comprobado el 2026-12-14). Alta
  como el firmware actual (usuario `provision`, nombre `IncuNest-<sn>` y
  `_1`..`_3`, token en `mb_gprs/token`); telemetría cada 5 s y un mensaje de
  configuración por conexión, con las mismas claves del firmware actual por
  WiFi. Diferencias a propósito, en `tb_telemetry.h`: no se manda una medida
  sin valor, una alarma que cesa se informa `false` enseguida y lo enviado solo
  se da por enviado si el broker lo aceptó. Todavía no se mandan pulsioximetría,
  batería y cargador, posición, test de hardware ni nada de `baby_*` (datos
  personales): esperan una decisión. Doble guarda para no dar de alta un
  equipo sin querer: la opción `CONFIG_INCUNEST_DC_TB` viene apagada, y sin
  número de serie (S/N 0) no hay alta. La clave y el secreto de alta van en
  `motherBoard/Credentials.h`, local e ignorado por Git; sin él (la CI) la placa
  compila y solo puede conectar con un token que ya tenga. Ni la clave, ni el
  secreto, ni el token van al registro. Estado en `/debug/state` (`tb`). Sin
  probar en placa: falta el número de serie de pruebas (el S/N 1 ya existe en el
  servidor) y el sí de Alex para crear un equipo en el servidor.
  Probado después en el banco (2026-12-18), sólo con MQTT sin cifrar por PRB-109
  (el 8883 del servidor no contesta a MQTT): alta como IncuNest-386 y
  telemetría aceptada.
- **Paso 4, RPC (probado en el banco el 2026-12-18):** `restart` con la guarda
  y la secuencia del firmware actual (`remote_restart.cpp`; la pantalla contesta
  `CTRL,RESTART` y se reinicia sola), `setWifi`, `checkOta` y `capturePPG`.
  Instantánea PPG como el firmware actual (`main/system/ppg_snapshot`): 8 s de
  `ppg_disp` a 50 Hz, a petición o cada 5 min con la sonda puesta y señal
  válida, enviados en trozos de 12 puntos con su hora (`PPG_snapshot_v1`);
  estado en `/debug/state` → `ppg_snapshot`. Probado en el banco sin cifrar
  (2026-12-18), con un dedo en la sonda: la automática y la pedida llegan
  enteras a ThingsBoard (400 puntos en 8 s). Aviso a la familia («coge mi mano»), como el
  firmware actual: atributos compartidos `hand_hold_until` y `family_qr_url`,
  pedidos en cada conexión y seguidos en vivo (`tb_family.h`, pruebas
  `test_dc_tb_family`; `main/system/family_state`); `CTRL,FAMILY` a la pantalla
  al cambiar, al vencer y cuando la pantalla pide el estado; un alta lo apaga.
  Probado en el banco sin cifrar (2026-12-18) con atributos puestos y borrados
  en IncuNest-386: `CTRL,FAMILY` al poner el aviso, al vencer y al borrar el
  enlace. La pantalla DC aún no lo dibuja (falta su tarjeta y la ayuda con el
  QR, trabajo de interfaz). El
  atributo `mb_rcfg` llega con E1.4: en el firmware actual sólo admite desde el
  servidor los tres periodos de envío por 2G (los parámetros de seguridad
  siguen cerrados, `RCFG_REMOTE_SAFETY_PARAMS` a 0), y DC aún no tiene 2G.
- **Paso 5, actualización por ThingsBoard con firma (probado en el banco el
  2026-12-18):** lógica pura en `tb_ota.h` (pruebas `test_dc_tb_ota`) y
  cliente en `main/system/tb_ota_client`. Mismo protocolo que el firmware
  actual (atributos `fw_*`, trozos de 512 B por `v2/fw`, `fw_state`), título
  `IncuNest_HW19` y versión `DC-<versión>`. Antes de aceptar una imagen: el
  primer trozo debe ser de este proyecto, la SHA-256 la de ThingsBoard y la
  firma (Secure Boot V2, RSA-3072, sin arranque seguro por hardware) la de la
  clave que firmó la imagen en marcha (DIF-161). La compilación hace imágenes
  sin firmar; `tools/bench.py flash-board` firma con la clave que diga
  `INCUNEST_DC_SIGNING_KEY` (fichero local, nunca en el repositorio). Como el
  firmware actual, no reinicia al acabar: la imagen arranca en el siguiente
  encendido o con el reinicio remoto. Una descarga de 1,38 MB tarda unos
  10 min (un trozo cada vez, como el firmware actual). En el banco: imagen
  firmada descargada, comprobada y arrancada (`fw_state` UPDATED en
  ThingsBoard); sin firmar o con otra clave, rechazada. Falta: la clave de
  liberación (con Pablo) y la vuelta atrás si la imagen nueva no llega a
  ThingsBoard (hoy basta con tener red), que espera a PRB-109.
- **Paso 6, informe de fallos (probado en el banco el 2026-12-18, salvo el
  envío):** como el firmware actual, una copia del registro en memoria RTC
  sobrevive a un pánico o a un perro guardián; al arrancar, el motivo, los
  reinicios desde el encendido, la tarea y la traza del coredump y las últimas
  líneas van a ThingsBoard con las mismas claves `Crash_*`, con QoS 1: sólo
  cuando el servidor lo confirma se da por enviado y se borra el coredump
  (DIF-163); hasta entonces el informe se guarda en memoria RTC y sobrevive a
  un reinicio que no sea un fallo (reinicio remoto, actualización). Un
  coredump ilegible se borra, como en el firmware actual. Lógica pura en `crash_report.h` (pruebas
  `test_dc_crash_report`), placa en `main/system/crash_reporter`, estado en
  `/debug/state` → `crash`. Probado con las órdenes de banco `crash=abort` y
  `crash=task_wdt`, y con un reinicio remoto después del fallo (el informe
  sigue pendiente). Envío y confirmación probados sin cifrar el 2026-12-18
  (confirmado a los 0,4 s de conectar; también tras el reinicio de una
  actualización); con TLS espera a PRB-109.
- **Siguientes:** la tarjeta del aviso a la familia en la pantalla (interfaz),
  `mb_rcfg` con E1.4, y probar contra el servidor lo que espera a PRB-109.
- **PRB-109, 2026-12-22, sigue abierto:** el 8883 del servidor acepta TLS 1.3 con
  un certificado válido, pero detrás contesta un servidor web (HTTP 404), no
  MQTT. Con un token inventado, el 1883 contesta a MQTT en 0,3 s y el 8883 no
  contesta en 12 s (medido desde el PC).
- **E1.4, ThingsBoard por 2G (el paso de red, probado en el banco):** el
  mismo cliente sale por el 2G cuando la WiFi lleva 30 s caída, con los periodos
  de envío del firmware actual, y vuelve a la WiFi en cuanto hay (DIF-183 a
  DIF-186). La actualización por 2G no está: espera una decisión. Para probarlo
  en el banco, `POST /debug/act` con `wifi_off=<segundos>` (máximo 900) deja la
  WiFi ese tiempo; al volver, `/debug/state` → `tb` dice `connects_2g`,
  `sent_2g` y `open_ms`.
  En el banco (2026-12-22, WiFi cortada 150 s): relevo a los 30 s justos, TLS
  por el módem en unos 4 s, reintento a los 30 s del primer fallo y vuelta a la
  WiFi sola; memoria interna mínima, 42,7 kB. Ningún dato llegó al servidor, ni
  por WiFi ni por 2G: el 8883 no habla MQTT (PRB-109).
  Repetido el mismo día sin cifrar, con el sí de Alex (modo de banco, puerto
  1883, WiFi cortada 100 s): el servidor acepta la conexión por 2G en 2,1 s, salen
  la configuración y una telemetría, la sesión se mantiene 69 s y vuelve a la
  WiFi; memoria interna mínima, 45,4 kB. La placa volvió después a la versión
  cifrada. Sin probar en la placa: los periodos de 60 s y 180 s (hace falta una
  terapia en marcha) y el aviso al apagarla.
- **E1.4, hora sin WiFi (probada en el banco el 2026-12-22):** arrancando con el
  punto de acceso apagado, la hora por NTP llega por el 2G a los 28 s del
  arranque, 5 s después de tener enlace (DIF-187). La hora y el huso de la red
  móvil (NITZ) no llegan con la SIM del banco: con el ajuste ya guardado en el
  módem y tras reiniciarlo, su reloj sigue en 2004 a los 2 min. Así, una unidad
  que nunca haya tenido WiFi sabe la hora UTC, pero no su huso. Estado en
  `/debug/state` → `modem` (`cclk`, `clock_reads`, `clock_valid`).
- **E1.4, velocidad del 2G (medida en el banco el 2026-12-22):** 100 kB por HTTPS
  desde el servidor de ThingsBoard en 20,1 s, unos 5 kB/s, con CSQ 17; abrir la
  conexión cifrada, 4,5 s. La imagen de la placa (1,5 MB) tardaría unos 5 min
  como mínimo; por MQTT, bloque a bloque, más. Un servidor público de descargas
  no contestó por esta SIM; ThingsBoard, la hora y otros dos sitios sí.
- **E1.4, revisión de otra sesión (2026-12-22):** corregido que el «false» de una
  alarma ya apagada pudiera perderse al cambiar de red (cada conexión nueva lo
  repite, y también el modo de control); la espera entre intentos por 2G se
  conserva si el enlace va y viene; la pantalla ya no puede mostrar «WiFi con
  servidor» por una sesión del 2G; y `/debug/state` tiene sitio de sobra.

Etapa D1 de la pantalla «Pantalla principal y enlace» (plan aprobado por Alex
el 2026-12-14). La interfaz provisional se sustituye por una arquitectura
nueva con el aspecto de la pantalla principal actual. Compila y pasan las
pruebas en el PC; **sin probar en la pantalla del banco**.

- **Lógica pura** (`components/incunest_dc_display_logic`, probada en el PC):
  lectura de líneas de la placa, lectores de `CTRL,STATE` (de 12 a 24 campos),
  `CTRL,TEL`, `CTRL,DUTY`, `CTRL,TIME` y `CTRL,ALM`, construcción y repetición
  de órdenes, vigilancia del enlace, lista de alarmas y señal propia de enlace
  perdido. Las pruebas comprueban que lo que escribe la placa se lee igual y
  que cada orden de la pantalla la acepta `hmiParseCommand()` de la placa.
- **Órdenes:** solo cuando el operador toca algo, nunca antes del primer
  estado de la placa ni sobre un estado de más de 2 s; se construyen sobre el
  último estado, se repiten cada segundo hasta que la placa confirma y, a los
  10 s, la pantalla dice que no se hizo. Aire de 30 a 37 °C en pasos de 0,2
  (solo modo aire), humedad de 20 a 90 % en pasos de 5, fototerapia de 120 a
  600 minutos tras el aviso M025. Apagar temperatura o fototerapia pide
  confirmación. La pantalla no guarda consignas ni minutos.
- **Enlace:** `HMI,BOOT`, `HMI,RTC_TIME` y `HMI,REQ,STATE` hasta el primer
  estado; después `HMI,UI_READY` y `HMI,HB,<n>` cada segundo (n cuenta las
  vueltas de la interfaz, para ver una interfaz congelada). La tarea del
  enlace va por encima de la interfaz y nunca toma el cerrojo de LVGL.
- **Señal propia de enlace perdido** (IEC 60601-1-8 6.3.3): a los 5 s sin
  líneas de la placa, zumbador con el patrón de prioridad MEDIA y banda en
  pantalla; pausa de 10 minutos, nunca apagado; las cifras pasan a «--».
- **Alarmas:** banda y lista en la capa superior, encima de cualquier
  diálogo, con color y parpadeo según la prioridad (tabla 2 de la 60601-1-8)
  y botones de silenciar, reanudar y rearmar por alarma. Una alarma de la que
  aún no ha llegado el texto toma la prioridad de la tabla común
  (`alarm_priority()`). La temperatura de aire no se tapa nunca
  (201.12.1.105).
- **Plataforma:** LVGL 8.4.0; textos en los cuatro idiomas copiados de la
  pantalla actual (`components/incunest_dc_i18n`); el microcontrolador de
  retroiluminación y zumbador en `drivers/stc8`; el táctil se lee fuera del
  cerrojo de LVGL y un toque se suelta tras tres lecturas sin dedo. Binario
  de 1,40 MB.
- **Fuera de D1:** modo piel desde la pantalla, perfiles, pulsioximetría,
  ajustes, WiFi y formación (etapas siguientes del plan). Los puntos para
  Pablo (B1 a B7, entre ellos que la placa acepte `HMI,HB`) siguen abiertos.

## Reglas

- Solo ESP-IDF, con `idf.py` y CMake. Sin Arduino, sin PlatformIO y sin una capa
  propia que imite a Arduino (ninguna clase ni función con nombre o forma de
  Arduino). La CI lo comprueba con `tools/check_no_arduino.sh`.
- Versión de ESP-IDF fijada: **6.0.3** (`Firmware/SensorBoard_v2`, que no es de
  DC, sigue en la 6.0.1). Está en `main/idf_component.yml` de cada placa y en su `dependencies.lock`;
  con otra versión la compilación se detiene.
- El código propio en C++ se compila como C++17 (`cmake/incunest_dc_cxx.cmake`).
- Comentarios y documentación dentro del código, en inglés.
- Carpetas, ficheros e identificadores con guion bajo: `incunest_dc_`,
  `INCUNEST_DC`.

## Versiones

Cada placa lleva su propio número, `mayor.menor.parche`, en `PROJECT_VER` de su
`CMakeLists.txt` (`motherBoard` y `Display_HMI`). La placa base lo anuncia como
`DC-<versión>`: es lo que enseña la pantalla, lo que recibe ThingsBoard y lo que
compara la actualización remota. La pantalla enseña además el suyo.

- **mayor:** 0 hasta la primera versión liberada, que será la 1.0.0.
- **menor:** sube con cada PR hacia `incunest-dc` que cambia lo que hace la
  imagen de esa placa. Cuenta también un cambio en el código compartido
  (`components/`) que entra en ella, como una alarma nueva.
- **parche:** sube con un arreglo que no cambia lo especificado.

El número se cambia en el mismo PR que el código. Una placa cuya imagen no
cambia conserva el suyo: los dos números no tienen por qué coincidir.

| Placa base | Pantalla | Qué trae |
|---|---|---|
| 0.1.0 | 0.1.0 | E1.1 a E1.5: todo lo anterior al 2026-12-26 |
| 0.2.0 | 0.2.0 | Bloque 1 de seguridad (PR #89). La pantalla cambia por la alarma 23, que comparte con la placa base |
| 0.3.0 | 0.3.0 | Bloques 2 y 3, hallazgos de la auditoría, PRB-137 y arreglos de la revisión del bloque 1 (PR #90, #91 y #92). Los PR #91 y #92 no subieron el número: ver `docs/liberacion_primera_version.md` |
| 0.4.0 | 0.3.0 | Sin la biblioteca ArduinoJson: el JSON se lee y se escribe con código propio (DIF-227 a DIF-229). La pantalla no cambia: no usa nada de eso |
| 0.4.1 | 0.3.0 | Al encender con el control apagado, la placa le cuenta a la pantalla las últimas consignas usadas, y la pantalla las propone en vez de su mínimo (PRB-139) |
| 0.4.1 | 0.3.1 | La gráfica de peso del bebé deja de perder memoria cada vez que se dibuja: un fallo de LVGL 8.4.0 que se evita desde el código propio (PRB-140). La placa base no cambia |
| 0.4.2 | 0.3.2 | ESP-IDF 6.0.3 en lugar de la 6.0.1: las dos imágenes se compilan con la versión de corrección más nueva de la misma línea (PRB-141). El código propio no cambia |
| 0.4.3 | 0.3.2 | El paso «información del sistema» del test de hardware juzga la memoria que la placa tiene libre sin contar la que gasta el propio test; antes fallaba si coincidía con una conexión cifrada (PRB-146). La pantalla no cambia |
| 0.4.4 | 0.3.2 | El sensor de aire deja de quedarse sin lecturas en rachas de 10 s, que hacían saltar su alarma sin que le pasara nada: en marcha ya no se usa el sondeo del controlador I2C de ESP-IDF, los sensores que faltan se buscan con una medida, y una lectura de aire fallida se repite una vez tras reiniciar el bus. El barrido de diagnóstico del banco se hace una sola vez, al arrancar (PRB-147). La pantalla no cambia |
| 0.4.5 | 0.3.2 | `espressif/mqtt` 1.2.0 en lugar de la 1.1.0: el cliente MQTT de la conexión con ThingsBoard pasa a su versión más nueva, que arregla una parada del cliente que podía quedarse esperando. El código propio no cambia. La pantalla no cambia |
| 0.4.6 | 0.3.2 | Arreglo de PRB-148: la alarma «fallo del cargador» (id 24) salta también cuando el cargador BQ25730 lleva 30 s sin contestar. Hasta ahora sólo saltaba si no había ninguna lectura de la red, y con el cargador mudo su patilla CHRG_OK seguía dando una, así que la alarma no salía nunca por esa causa. La pantalla no cambia |
| 0.4.7 | 0.3.2 | Arreglo de PRB-149: la orden remota de cambiar la red WiFi (`setWifi`) pasa la misma comprobación que las credenciales que llegan por el enlace (nombre de 1 a 32 bytes, contraseña de 8 a 63 caracteres imprimibles). Antes aceptaba cualquier cadena de 1 a 63 caracteres y recortaba un nombre demasiado largo (DIF-232). La pantalla no cambia |
## Estructura

| Carpeta | Contenido |
|---|---|
| `motherBoard/` | Proyecto ESP-IDF de la placa base (V19: ESP32-S3-WROOM-1-N8R2) |
| `Display_HMI/` | Proyecto ESP-IDF de la pantalla (CrowPanel 7.0, ESP32-S3) |
| `components/` | Código común a las dos placas, lógica pura (`incunest_dc_logic`), configuración guardada (`incunest_dc_settings`), protocolo con la pantalla (`incunest_dc_hmi_link`), procesado de sensores (`incunest_dc_sensing`) y hora conservada tras un reinicio (`incunest_dc_clock`), entre otros |
| `host_tests/` | Pruebas de la lógica pura en el PC (CMake y Unity) |
| `cmake/` | Ajustes de CMake comunes |
| `tools/` | Comprobaciones que usa la CI |

Las tablas de particiones son iguales a las del firmware actual, para que una
placa del banco pueda pasar de un firmware a otro sin perder sus datos.

## Compilar

En Windows, en PowerShell, con ESP-IDF 6.0.3 instalado en `C:\esp\v6.0.3`:

```powershell
. C:\esp\v6.0.3\esp-idf\export.ps1
idf.py -C Firmware_DC\motherBoard build
idf.py -C Firmware_DC\Display_HMI build
```

`sdkconfig` se genera a partir de `sdkconfig.defaults` y no se versiona. Si
cambias `sdkconfig.defaults`, borra `sdkconfig` antes de compilar y pasa después
esta comprobación: Kconfig descarta sin avisar las opciones que no conoce.

```powershell
python Firmware_DC\tools\check_sdkconfig_defaults.py Firmware_DC\motherBoard Firmware_DC\Display_HMI
```

## Pruebas en el PC

Prueban la lógica pura (`components/incunest_dc_logic`) sin placa. Hacen falta
ESP-IDF (Unity sale de ahí), un compilador de C++ para el PC con CMake y Ninja
(en Windows, MinGW-w64 en `C:\mingw64\bin`). No descargan nada:

```powershell
powershell -File Firmware_DC\host_tests\run_host_tests.ps1
```

En Linux, con el entorno de ESP-IDF cargado:
`sh Firmware_DC/host_tests/run_host_tests.sh`. La CI las ejecuta en cada PR.

## Memoria

El intento anterior de quitar Arduino (septiembre de 2026) se paró por falta de
memoria interna. Por eso cada placa escribe desde el primer arranque una línea
con la etiqueta `MEM`: memoria interna libre, mayor bloque contiguo y mínimo
desde el arranque, y lo mismo para la PSRAM, siempre por separado.

## WiFi de banco (ayuda de desarrollo)

Componente `components/incunest_dc_bench`, tras la opción
`CONFIG_INCUNEST_DC_BENCH_NET`. No forma parte del producto y tiene que quedar
apagada en las compilaciones de liberación.

En la placa base la red la pone el producto desde E1.3 (`wifi_manager`): el
banco solo sirve HTTP sobre ella. En la pantalla de DC el banco se une a la
red guardada en su NVS (espacio `hmi_wifi`, solo lectura). Sirve, con
autenticación básica HTTP:

| Petición | Qué hace |
|---|---|
| `GET /debug/state` | JSON con versión, partición, memoria, WiFi y estado de la placa |
| `GET /debug/log` | El registro reciente (16 KB); `?from=<n>` continúa desde la posición que dio la cabecera `X-Log-Next` |
| `GET /debug/coredump` | El volcado que dejó en flash el último fallo, tal cual; 404 si no hay. Se descifra en el PC con el ELF del firmware que falló: `esp-coredump info_corefile --core <fichero> --core-format raw <elf>` |
| `POST /update` | Graba la imagen enviada como cuerpo de la petición y reinicia |
| `POST /restart` | Reinicio por software |

La contraseña no está en el repositorio: se pone en el `sdkconfig` local
(`idf.py menuconfig`, «IncuNest-DC bench network», `HTTP password`), que no se
versiona, igual que el firmware actual guarda la suya en `Credentials.h`. Con
la contraseña vacía o `changeme` la placa se une a la red pero no arranca el
servidor HTTP (lo dice el registro con la etiqueta `BENCH`).

Grabar por WiFi (la IP se busca por MAC con `arp -a`):

```
curl -u incunest:<contraseña> -X POST -H "Content-Type: application/octet-stream" --data-binary @build/incunest_dc_motherboard.bin http://<ip>/update
```

Protecciones de la actualización: solo acepta una imagen del mismo proyecto
(la de la pantalla se rechaza en la placa base y al revés) y, si la imagen
nueva no consigue dirección IP en 120 s en su primer arranque, el cargador
vuelve a la anterior (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). En la placa
base esa comprobación la hace ahora la tarea de red.

Desde el 2026-12-14, si pasados los 120 s alguna salida puede estar
alimentada (control de temperatura o humidificador), la placa base no se
reinicia para volver atrás: espera a que se apaguen y entonces decide (si
llegó a la red, acepta la imagen; si no, vuelve atrás). Riesgo aceptado: mientras
espera, la imagen sigue sin dar por buena, y cualquier reinicio en ese
tiempo (watchdog, fallo grave) arranca la imagen anterior, que es la que
estaba probada y que reanuda la terapia como tras cualquier reinicio por
software.

Para volver al firmware actual hay que pedirlo expresamente, con
`/update?image=current`: entonces sólo se acepta una imagen del firmware actual
y para el tamaño de flash de esa placa. No comprueba la versión de hardware
(V18, V19): eso es cosa de quien graba.

Probado en la V19 el 2026-12-11: actualización por WiFi (unos 7 s), rechazo de
la imagen de la pantalla y vuelta atrás con una imagen hecha a propósito para
no encontrar la red.

## Grabar la V19 por USB (J14)

Solo con los 12 V quitados. Si la placa lleva el firmware actual (`Firmware/`),
hay que entrar en modo descarga manteniendo S2 al enchufar el USB. Con el
firmware de `Firmware_DC/` el puerto USB está disponible sin pulsar nada
siempre que al arrancar no haya un sensor de aire por I2C en J14.

```
idf.py -C Firmware_DC/motherBoard -p COM14 flash
```

Si se entró en modo descarga con S2, el reinicio normal no saca a la placa de
ahí: `python -m esptool -p COM14 --before no-reset --after watchdog-reset read-mac`.

## Grabar la pantalla por USB

El USB de la pantalla (CH340) y el enlace con la placa base usan la misma
UART0: para grabar hay que desenchufar antes el cable entre las dos placas.

**No usar `idf.py flash` en una pantalla que lleve el firmware actual.**
Reescribiría el cargador y la tabla de particiones, y la pantalla del banco
no lleva la tabla del repositorio (ver más abajo): el firmware actual dejaría
de arrancar. Se graba solo la aplicación, en la mitad que no está en uso, y se
cambia la partición de arranque dejando armada la vuelta atrás:

1. Copia de la flash completa:
   `python -m esptool --chip esp32s3 -p COMx -b 921600 read-flash 0 0x1000000 copia.bin`
   (3 minutos).
2. Leer en la copia la tabla de particiones (0x8000) y `otadata` (0xE000,
   dos entradas de 32 bytes en 0xE000 y 0xF000): la mitad activa es
   `(seq - 1) % 2` de la entrada con `seq` mayor.
3. Grabar `build/incunest_dc_display_hmi.bin` en la dirección de la otra
   mitad, con `--flash-mode keep --flash-freq keep --flash-size keep`.
4. Escribir en la entrada más antigua de `otadata` una entrada con `seq`
   siguiente, estado 0 (imagen nueva) y su CRC. Con estado 0 el cargador
   arranca la imagen nueva una vez y, si esta no se da por buena (llegar a la
   red en 120 s), vuelve a la otra.

Hecho así el 2026-12-11 en la pantalla 98:88:E0:11:CC:64. A partir de ahí se
actualiza por WiFi (`/update`, unos 20 s). **La primera actualización por
WiFi escribe en la otra mitad y borra el firmware actual que quedaba allí:**
desde entonces solo está en la copia de la flash, y volver a él exige grabar
por USB la copia completa (o su `app1` y su `otadata`).

**Tabla de particiones de la pantalla del banco.** No es
`partitions/hmi_16mb_ota.csv` (dos mitades de 5 MB), sino una anterior: dos
mitades de 3 MB (`app0` en 0x10000, `app1` en 0x310000), `spiffs` de 8 MB en
0x610000 y `coredump` en 0xE10000. Una actualización por WiFi no cambia la
tabla, así que cada pantalla conserva la del día en que se grabó por cable.
El firmware actual (HMI 4.15.2) ocupa 2,79 MB: el 89 % de esas mitades.

## Medidas

- Memoria interna libre: [docs/memoria_interna.md](docs/memoria_interna.md).

## Documentos de desarrollo

Borradores, sin aprobar:

- Plan de desarrollo: [docs/plan_desarrollo_software.md](docs/plan_desarrollo_software.md).
- Clase de seguridad, peligros y requisitos de seguridad: [docs/seguridad_software.md](docs/seguridad_software.md).
- Especificación de requisitos del software (SWR-13 en adelante): [docs/especificacion_requisitos_software.md](docs/especificacion_requisitos_software.md).
- Arquitectura: [docs/arquitectura_software.md](docs/arquitectura_software.md).
- Software de terceros (lista SOUP): [docs/lista_soup.md](docs/lista_soup.md).
- Liberación de la primera versión, con lo que falta: [docs/liberacion_primera_version.md](docs/liberacion_primera_version.md).
- Diferencias de comportamiento con el firmware actual: [docs/diferencias_ard_dc.md](docs/diferencias_ard_dc.md).

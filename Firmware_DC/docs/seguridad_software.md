# IncuNest-DC: seguridad del software

**Estado:** borrador del 2026-12-26, sin aprobar. Es una propuesta de trabajo; la clase de seguridad y el expediente de riesgos los aprueba el fabricante.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un peligro (*hazard*; antes P-nn), SWR-nn un requisito de seguridad del software (*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*; antes H-nnn). El historial de git, los PR ya fusionados y los documentos anteriores a esa fecha usan las siglas antiguas.

Este documento reúne las tres piezas mínimas de documentación que acompañan a los cambios de seguridad del firmware de DC:

1. la clase de seguridad del software (IEC 62304, apartado 4.3);
2. la lista inicial de peligros, que es el arranque del expediente de riesgos (ISO 14971);
3. los requisitos de seguridad del software, cada uno con su prueba.

No sustituye al plan de desarrollo ([plan_desarrollo_software.md](plan_desarrollo_software.md)), a la especificación de requisitos completa ([especificacion_requisitos_software.md](especificacion_requisitos_software.md), que sigue la numeración desde SWR-13) ni al expediente de riesgos, que no existe todavía.

## 1. Clase de seguridad del software

**Propuesta: todo el software de DC en la placa V19 es de clase C.**

La IEC 62304 (apartado 4.3) clasifica el software según el daño al que puede contribuir un fallo suyo:

| Clase | Criterio |
| --- | --- |
| A | El fallo no puede llevar a una situación peligrosa, o el riesgo resultante es aceptable gracias a una medida de control externa al software. |
| B | El fallo puede llevar a una situación peligrosa cuyo daño posible no es una lesión grave. |
| C | El fallo puede llevar a una situación peligrosa cuyo daño posible es la muerte o una lesión grave. |

Razones de la clase C:

- **El daño posible es grave.** El firmware gobierna el calefactor de una incubadora con un recién nacido dentro. Un fallo suyo puede sobrecalentar al bebé o dejarlo sin calor sin que nadie se entere.
- **No hay ninguna medida de control externa al software.** La norma deja bajar de clase cuando una protección independiente del software (de hardware, por ejemplo) reduce el riesgo. La placa V19 no la tiene:
  - no hay corte térmico por hardware;
  - el vigilante externo TPS3431 no está montado;
  - el corte térmico que exige la IEC 60601-2-19 (201.15.4.2.1 aa y bb) lo hace el mismo microcontrolador ESP32-S3 que regula.
- **No se reclama separación entre elementos.** El firmware de la placa base, el enlace con la pantalla, el firmware de la pantalla (que da las señales de alarma) y la conexión a la nube corren sin una separación demostrada. La norma hace que cada elemento herede la clase del sistema mientras no se justifique esa separación.

Consecuencias prácticas de la clase C (IEC 62304, capítulo 5):

- arquitectura documentada (5.3) y diseño detallado por unidad (5.4);
- verificación de cada unidad con criterios de aceptación (5.5);
- pruebas de integración y del sistema con registro (5.6 y 5.7);
- lista del software de terceros, con su versión (ESP-IDF, LVGL, esp_modem y los demás).

De esa lista, hoy sólo existen la verificación por unidades (las pruebas de PC de `host_tests/`) y la integración continua. Lo demás está por escribir.

**Cuándo se revisa.** Con la placa V20, que prevé protección por hardware (vigilante TPS3431, corte por temperatura con comparador y NTC, y termostato bimetálico). El objetivo del plan es que el núcleo de control pase entonces a clase B.

## 2. Lista inicial de peligros

Son los peligros que tocan los cambios de seguridad en curso. La lista no está completa: faltan, entre otros, la fototerapia, la humedad, la señalización de alarmas y la actualización del firmware. Tampoco están estimadas la probabilidad ni la gravedad; eso es trabajo del expediente de riesgos.

| Id | Peligro | Situación peligrosa | Daño posible | Causas conocidas en el firmware o la placa | Cláusula de la IEC 60601-2-19 |
| --- | --- | --- | --- | --- | --- |
| HAZ-01 | Temperatura excesiva del aire o de la piel | El calefactor sigue dando calor cuando no debe | Hipertermia, quemadura, muerte | Transistor del calefactor en corto (PRB-86); consigna fuera de rango aceptada (PRB-03, PRB-57); corte de piel igual a la consigna máxima (PRB-12); el corte lee el mismo sensor que regula (PRB-04); el bloqueo por fallo del calefactor se pierde al reiniciar (PRB-42, PRB-88) | 201.15.4.2.1 aa), bb), dd), ee); 201.15.4.2.2.101 y .102 |
| HAZ-02 | Lectura de temperatura falsa o ausente | El control o el corte trabajan con un valor que no es el real | Hipertermia o hipotermia | Lectura fallida tomada como 0 °C (PRB-87); sonda de piel suelta, abierta o en corto; fallo del sensor de aire | 201.12.3.102; 201.12.1.105 |
| HAZ-03 | Ventilador parado o sin vigilancia | El calefactor trabaja sin circulación de aire | Sobrecalentamiento local, quemadura, incendio | Tacómetro ausente tomado como «unidad sin tacómetro» (PRB-51); el fallo de ventilador del arranque se retira solo (PRB-52) | 201.12.3.101; 201.11.1.2.2 |
| HAZ-04 | Corriente excesiva en una carga | Un calefactor, una lámpara o un humidificador consumen más de lo previsto | Incendio, daño de la placa, pérdida de la terapia | Sin corte de la lámpara por exceso de corriente (PRB-71); fallo del sensor de corriente del calefactor que no se recupera (PRB-41); corriente con el calefactor mandado a cero (PRB-86) | Por determinar |
| HAZ-05 | Alimentación insuficiente o interrumpida | La tensión cae o se corta con el equipo en marcha | Hipotermia por pérdida de calor sin aviso; comportamiento errático de las cargas | Con subtensión no se corta todo (PRB-01, PRB-47); vuelta de la alimentación con la terapia apagada (PRB-78) | 201.12.3.103; 201.11.8 |

## 3. Requisitos de seguridad del software

Cada cambio de seguridad añade aquí una fila en el mismo commit que el código y su prueba. La fila dice qué debe hacer el software, de qué peligro protege y qué prueba lo comprueba.

| Id | Requisito | Peligro | Hallazgo | Código | Prueba |
| --- | --- | --- | --- | --- | --- |
| SWR-01 | Con el calefactor mandado a cero, si la corriente total de la placa supera 3,0 A en 5 lecturas seguidas (1 s), contadas tras 1,5 s de espera, el software abre la habilitación común de los actuadores (`ACTUATORS_EN`) y la mantiene abierta hasta que el equipo se apague y se encienda. A la vez señala una alarma de prioridad alta, sin retardo y sin reinicio manual | HAZ-01, HAZ-04 | PRB-86 | `heater_stuck.h` y `heater_stuck.cpp` (detector); `actuators_module.cpp` (habilitación); `alarm_engine.cpp` y `alarm_policy.cpp` (alarma 23) | En el PC: `test_dc_heater_stuck` (13 casos), `test_dc_alarm_engine` (caso del calefactor que no se apaga) y `test_alarm_policy`. En el banco, 2026-12-26, placa V19 del banco con su pantalla: con el ventilador en marcha (3970 rpm), la orden `stucktest` (da la avería por encontrada, sin encender el calefactor) bajó la habilitación en menos de 0,3 s, el ventilador se paró en 1 s, la pantalla mostró la alarma 23 con prioridad alta y no apareció ninguna otra alarma en 35 s; una orden nueva de ventilador no volvió a habilitar los actuadores |
| SWR-02 | Mientras una alarma corte el ventilador (subtensión, fallo de calefactor sin tacómetro o calefactor que no se apaga), el software mantiene abierta la habilitación común de los actuadores, salvo durante la prueba de arranque del ventilador. La subtensión (tensión de alimentación por debajo de 8 V) se da por terminada sólo cuando la tensión lleva 60 s seguidos en 10 V o más; sin lectura de tensión no termina | HAZ-05, HAZ-03 | PRB-47 | `alarm_detectors.cpp` (`checkSupply`); `actuators_module.cpp` (habilitación) | En el PC: `test_dc_alarm_detectors` (5 casos nuevos de la espera y los 2 de antes). En el banco, 2026-12-26, placa V19 del banco: con el ventilador en marcha (3970 rpm) y una tensión fingida de 7,5 V, la alarma 13 apareció y la habilitación bajó en menos de 1,6 s, con el ventilador parado; al quitar la tensión fingida (12,06 V reales) la alarma y el corte siguieron y se retiraron entre 59 s y 61 s después, y el ventilador volvió a 3970 rpm. Hecho dos veces |
| SWR-03 | El corte térmico de piel por defecto (38,0 °C) queda por encima de la consigna máxima de piel (37,5 °C) y no pasa de 40 °C. Una unidad que tenía guardado el corte antiguo (37,5 °C) pasa a 38,0 °C una sola vez; cualquier otro valor guardado se respeta, y si no queda por encima de la consigna máxima se avisa | HAZ-01 | PRB-12 | `settings.h` (valores y comprobación al compilar); `settings.cpp` (`raiseLegacySkinCutout`) | En el PC: `test_dc_settings` (4 casos nuevos). En el banco, 2026-12-26, placa V19 del banco, que tenía guardado 37,5 °C: en el primer arranque con esta versión pasó a 38,0 °C con 2 escrituras y el aviso; en el arranque siguiente siguió en 38,0 °C, sin escrituras y sin aviso. Ningún actuador encendido. El corte real con la sonda a más de 38,0 °C: pendiente |
| SWR-04 | La placa sólo adopta una consigna de temperatura dentro del rango del modo en uso: aire de 30 a 39 °C, piel de 35 a 37,5 °C. Fuera de él la orden se ignora y sigue la consigna anterior; si la anterior, que era del otro modo, queda fuera del rango del modo nuevo, se toma la consigna por defecto del modo (36,5 °C en piel, 32 °C en aire). La consigna guardada pasa la misma comprobación al arrancar | HAZ-01 | PRB-03, PRB-57 | `hmi_link.cpp` (`hmiApplyCommand`); `settings.cpp` (`settingsSetpointInRange`, `readConfig`) | En el PC: `test_dc_hmi_link` (2 casos nuevos) y `test_dc_settings` (1 caso nuevo). En el banco: pendiente (exige arrancar el control de temperatura, con Alex delante) |
| SWR-05 | Una lectura fallida del sensor de aire o de la sonda de piel no llega a las alarmas como 0 °C: las alarmas juzgan la última lectura buena. Un corte térmico o una desviación alta declarados sólo se retiran con una lectura buena por debajo de su límite. Si el sensor sigue sin leer 5 s, se declara además su alarma de fallo de sensor | HAZ-02, HAZ-01 | PRB-87 | `alarm_detectors.h` (`alarmHeldTemperature`, `alarmHeldHumidity`); `alarms_module.cpp` (`readInputs`) | En el PC: `test_dc_alarm_detectors` (4 casos nuevos) y `test_dc_alarm_bench` (1 caso nuevo). En el banco (2026-12-26, lecturas fingidas): con el aire a 41,5 °C salta el corte por aire; al dejar de leer el sensor, el corte sigue, el calefactor sigue cortado y se añade el fallo de sensor |
| SWR-06 | Un fallo del calefactor (la alarma de fallo del calefactor o la del calefactor que no se apaga) se guarda en la memoria no volátil y sobrevive a cualquier reinicio. Tras un reinicio que reanuda la terapia, la alarma se declara otra vez sin esperar y el control no da orden de calentar; con el calefactor que no se apaga, además, la habilitación común sigue abierta. El bloqueo sólo se levanta cuando la prueba de arranque del calefactor sale bien en un arranque en frío (encendido o caída de tensión). Si en ese arranque la prueba falla, no se puede hacer o no se llega a ella, la alarma se declara otra vez. Con el calefactor que no se apaga guardado, un reinicio por caída de tensión no hace las pruebas de arranque: la habilitación común sigue abierta y la alarma se declara sin esperar, como tras un reinicio que reanuda; sólo un encendido las hace | HAZ-01, HAZ-04 | PRB-42, PRB-88 | `heater_lock.h` (regla); `actuators_module.cpp` (lectura al arrancar, escritura y habilitación); `settings_keys.h` (clave `mb_state:heater_lock`) | En el PC: `test_dc_heater_lock` (11 casos) y `test_dc_fan_control` (orden de banco `lockclear`). En el banco (2026-12-26, con `stucktest`): tras un reinicio por software la alarma del calefactor que no se apaga vuelve, la habilitación sigue abierta y el ventilador pedido por el banco no arranca; con `lockclear` y otro reinicio, limpio |
| SWR-07 | Mientras el medidor de corriente del calefactor (el segundo INA3221) no contesta (10 lecturas fallidas seguidas, 2 s), el calefactor queda cortado y se señala una alarma de prioridad media. La alarma y el corte terminan solos cuando el medidor lleva 60 s contestando sin una sola lectura fallida; cada lectura fallida reinicia la espera | HAZ-04, HAZ-01 | PRB-41 | `alarm_detectors.h` y `alarm_detectors.cpp` (`checkHeaterMonitor`); `sensors_module.cpp` (`readHeaterRail`); `alarm_policy.cpp` (la alarma 17 corta el calefactor) | En el PC: `test_dc_alarm_detectors` (6 casos nuevos), `test_dc_alarm_engine` (1 caso) y `test_dc_alarm_bench` (orden `hmon=fail`). En el banco (2026-12-26, con `hmon=fail for=20`): la alarma salta en menos de 3 s, corta el calefactor y se retira sola unos 60 s después de volver el medidor |
| SWR-08 | El tacómetro del ventilador es obligatorio. Una prueba de arranque del ventilador sin lectura de velocidad, o con menos de 3000 rpm, declara el fallo de ventilador, que corta el calefactor e impide arrancar el control. Ese fallo no se retira con el ventilador parado: sólo cuando el ventilador, alimentado y pasado su arranque, gira por encima de 3000 rpm más la histéresis. En marcha, el ventilador se vigila siempre por su velocidad, diga lo que diga la memoria de la unidad | HAZ-03 | PRB-51, PRB-52 | `fan_selftest.cpp` (paso del tacómetro); `actuators_module.cpp` (`has_feedback` siempre cierto); `alarm_detectors.cpp` (`checkFanSpeed`); `alarm_engine.cpp` (`declare`) | En el PC: `test_dc_fan_selftest` (caso sin lectura de velocidad), `test_dc_alarm_engine` (2 casos). En el banco: pendiente |
| SWR-09 | Una lámpara de fototerapia encendida que toma más de 2,0 A en 3 lecturas seguidas de su corriente (0,6 s) se apaga y sigue apagada, con la alarma de fallo de lámpara presente, hasta que el operador ordena apagar la fototerapia. El siguiente encendido no empieza por encima del 40 % del PWM | HAZ-04 | PRB-71 | `phototherapy_control.h` y `phototherapy_control.cpp`; `actuators_module.cpp` (mensajes y estado) | En el PC: `test_dc_phototherapy_control` (7 casos nuevos, y 3 del reinicio). En el banco: pendiente |
| SWR-10 | Un control de temperatura ordenado y retenido por una alarma que bloquea su arranque (subtensión, fallo de ventilador, fallo de calefactor, calefactor que no se apaga) vuelve a funcionar cuando esa alarma termina, sin esperar una orden nueva de la pantalla, y con la consigna de la última orden. Tras un arranque en frío no se enciende nada que la pantalla no haya ordenado en esa sesión | HAZ-05 | PRB-118 (A-01 de la auditoría del 2026-12-26) | `hmi_link.h` y `hmi_link.cpp` (`hmiReviewTemperatureBlock`); `CommTask.cpp` (`reviewTemperatureBlock`, en cada vuelta de la tarea de enlace) | En el PC: `test_dc_hmi_link` (4 casos nuevos). En el banco: pendiente |
| SWR-11 | Tras un arranque en frío (encendido o caída de tensión) con un control o la fototerapia guardados como en marcha, el equipo vuelve con todo apagado y declara la alarma de prioridad media «terapia interrumpida». La alarma sigue, con su sonido, hasta que el operador la rearma en la pantalla o enciende una terapia. Mientras nadie conteste, lo guardado no se toca: un segundo corte vuelve a dar el aviso | HAZ-05 | PRB-78 (decisión de Pablo, 2026-12-22) | `alarm_ids.h` (alarma 26), `alarm_policy.cpp` (media, enclavada), `alarm_engine.cpp` (`declare`); `hmi_link.cpp` (`hmiTherapyInterrupted`, `hmiStoreSessionOrder`); `CommTask.cpp` (`reviewInterruptedTherapy`) | En el PC: `test_alarm_policy`, `test_dc_alarm_engine` y `test_dc_hmi_link` (5 casos nuevos). En el banco: pendiente (necesita un arranque en frío de la placa) |
| SWR-12 | Si el control de temperatura que funcionaba para un bebé registrado se apaga y, pasados 15 min (provisionales), no se ha vuelto a encender ni se ha anotado la salida del bebé (con la madre o alta), el equipo declara la alarma de prioridad media «control apagado con bebé». Sigue, con su sonido, hasta que se enciende el control, se anota la salida o el operador la rearma en la pantalla | HAZ-05 | Decisión de Pablo, 2026-12-22 | `baby_session.cpp` (`watchControlOff`, `controlOffDue`); `baby_module.cpp`; `CommTask.cpp` (`reviewControlOffWithBaby`); `alarm_ids.h` (alarma 27), `alarm_policy.cpp` (media, enclavada), `alarm_engine.cpp` (`declare`) | En el PC: `test_dc_baby_session` (9 casos nuevos), `test_alarm_policy` y `test_dc_alarm_engine` (1 caso nuevo cada una). En el banco: pendiente (hay que encender el control de temperatura, con el calefactor: sólo con una persona delante) |

### Límites conocidos de cada requisito

**SWR-01.**

- No cubre el fallo del transistor de la habilitación común (Q1). Si Q1 y el transistor del calefactor (Q2) fallan en corto a la vez, el software sólo puede avisar.
- Hasta el requisito SWR-06 un reinicio por software borraba el bloqueo. Desde SWR-06 se guarda: tras el reinicio la alarma vuelve y la habilitación sigue abierta.
- Depende del medidor de la corriente total. Si ese medidor deja de contestar, no hay lecturas nuevas y la avería no se detecta. Hoy ese fallo no tiene alarma.
- No está comprobado en el esquema si la corriente total incluye la carga de la batería cuando la placa se alimenta por J11 a través del cargador BQ25730. Si la incluye, una carga de más de 3,0 A con el calefactor apagado daría la alarma en falso. Hoy las incubadoras se alimentan por J9; hay que comprobarlo antes de usar J11.
- Margen frente a un apagado normal, medido en el banco el 2026-12-26: tras apagar el calefactor desde 6,80 A, la corriente leída tarda unos 0,5 s en bajar de 3,0 A y unos 2,5 s en llegar a cero (la medida promedia). La alarma pide 1,5 s, y no saltó. Falta medirlo apagando desde una corriente mayor, con el calefactor caliente.
- El límite de 3,0 A sale de medidas en una sola incubadora con alimentación de 12 V (0,32 A a 0,34 A sin calefactor; 6,7 A a 7,0 A con el calefactor al 80 %). Falta comprobarlo con la lámpara y el humidificador encendidos.
- La detección en una placa real no está probada. Poner en corto el transistor no es una prueba razonable; la orden de banco `stucktest` prueba lo que pasa después de detectar, no la detección.
- En la prueba de banco del 2026-12-26, hecha antes de SWR-06, un reinicio por software dejó la placa sin la alarma y sin el bloqueo, como se esperaba entonces del segundo límite.

**SWR-02.**

- Los 10 V y los 60 s son provisionales. Con una batería agotada el equipo puede volver a conectar y volver a cortar una vez por minuto, indefinidamente; la alarma avisa cada vez.
- Con la habilitación abierta el bebé se queda sin calor y sin ventilación mientras dure la subtensión. Es lo que pide el hallazgo, pero el riesgo de enfriamiento hay que valorarlo en el expediente de riesgos.
- Si el medidor de tensión deja de contestar después de una subtensión, el corte no termina hasta reiniciar el equipo.
- La apertura de la habilitación está en el módulo de actuadores, que no tiene pruebas de PC: se comprueba en el banco.
- La prueba de banco finge la tensión sólo para las alarmas. Una caída real de la alimentación, con calefactor y batería, está sin probar.

**SWR-03.**

- Con la consigna de piel fija en 36,5 °C de la pantalla de DC, subir el corte de 37,5 °C a 38,0 °C hace que actúe 0,5 °C más tarde. En modo piel actúa antes la alarma de desviación (consigna más 1 °C, es decir 37,5 °C), que también corta el calefactor; en modo aire esa alarma no existe y el corte de piel es la única protección sobre la temperatura de piel, así que ahí el cambio sí retrasa el corte 0,5 °C. El valor lo decidió Pablo (2026-12-22) y hay que confirmarlo en el expediente de riesgos.
- No se distingue un 37,5 °C guardado por defecto de uno escrito a propósito antes de esta versión: los dos suben a 38,0 °C.
- El corte de piel sigue en el mismo procesador y con la misma sonda que el control: no es un corte independiente.
- Si la unidad vuelve a ARD, ARD lee 38,0 °C como corte de piel (lo admite, hasta 40 °C).
- La subida del corte antiguo se hace una sola vez por unidad. Si una unidad ya migrada vuelve a ARD, ARD reescribe 37,5 °C y la unidad vuelve después a DC, el corte se queda en 37,5 °C, igual a la consigna máxima de piel; sólo lo dice un aviso en el registro.

**SWR-04.**

- La línea del enlace sigue sin suma de comprobación (segunda parte de PRB-03): un valor dañado que caiga dentro del rango se acepta. Queda abierto.
- Una orden dañada cuyo valor caiga dentro del rango de su campo (por ejemplo, el modo cambiado de aire a piel) se adopta y se queda: la pantalla de DC no repite sus órdenes y construye la siguiente sobre lo que la placa le devuelve (PRB-123). En ARD duraba 1 s, hasta la siguiente línea. Desde el 2026-12-26 la placa rechaza la línea entera si no trae exactamente sus diez campos o si alguno está fuera de su rango (`hmiParseCommand`; en el PC, `test_dc_hmi_link`, 23 líneas dañadas), lo que deja como único caso abierto el del valor dañado pero válido: necesita la suma de comprobación.
- La configuración remota (aplazada a E1.4) tendrá que pasar por la misma comprobación.
- Una consigna anterior del otro modo que cae dentro del rango del modo nuevo se conserva (por ejemplo, 36 °C de aire pasan a ser 36 °C de piel si la orden de piel llega rechazada). La pantalla la muestra, porque enseña lo que la placa devuelve.
- La consigna guardada se corrige y se escribe también con el control de temperatura apagado, si el modo cambia y la anterior queda fuera del rango del modo nuevo. Sólo deja una línea en el registro.

**SWR-05.**

- Si la sonda de piel se desenchufa con el corte de piel declarado, el corte sigue hasta que una sonda vuelva a leer por debajo del límite o se reinicie el equipo. En modo aire eso deja el equipo sin calentar aunque la sonda no se use: es el lado seguro, pero hay que explicarlo en el manual.
- Un reinicio pierde la última lectura buena: tras él, un sensor que no lee no declara ningún corte (sí su alarma de fallo).
- El segundo sensor de aire (SHTC3) no entra en este requisito: sigue dejando de contar a los 5 s sin lectura, y un corte que sólo él había declarado se retira entonces si el sensor principal marca menos (hallazgo PRB-116, abierto).
- El paso de la lectura a las alarmas está en el módulo de la placa (`readInputs`), sin prueba de PC propia: las pruebas cubren la regla y los detectores.

**SWR-06.**

- Sólo se guardan el fallo del calefactor y el calefactor que no se apaga. El fallo del sensor de corriente del calefactor no se guarda: se recupera solo (requisito SWR-07).
- Un arranque en frío cuya prueba del calefactor sale bien levanta el bloqueo aunque la avería fuese intermitente. Es lo que se quiere con esta alarma: apagar, revisar el cableado y encender.
- Con el bloqueo del calefactor que no se apaga guardado, un encendido cierra la habilitación para hacer sus pruebas. Si el transistor sigue en corto, el calefactor recibe potencia hasta que el detector de SWR-01 lo corta (unos 2,5 s), como en cualquier arranque en frío con esa avería. Un reinicio por caída de tensión ya no lo hace (revisión del PR #89, 2026-12-26): antes, si el calefactor en corto hundía la alimentación dentro de esos 2,5 s, el ciclo se repetía sin fin y sin alarma.
- Sigue abierto el mismo ciclo cuando el bloqueo aún no está guardado (la primera vez que el transistor queda en corto con una alimentación que cae antes de los 2,5 s), y el de una prueba de arranque del calefactor, a plena potencia, que hunde una batería floja: cada reinicio por caída de tensión repite las pruebas. Pide contar los reinicios por caída de tensión seguidos; pendiente de decisión.
- El bloqueo lo escribe una tarea auxiliar, hasta 20 ms después de declararse la alarma. Un reinicio dentro de ese hueco lo pierde.
- Si la memoria no se puede leer al arrancar, se toma como «sin bloqueo» y queda un mensaje de error en el registro. Si no se puede escribir, queda otro mensaje y el bloqueo vale sólo hasta el siguiente reinicio.
- Borrar la memoria no volátil (grabación de fábrica con borrado completo) quita el bloqueo. ARD no lee esta clave: una unidad con el bloqueo puesto que se graba con ARD trabaja como ARD.
- El operador no recibe un aviso distinto por tratarse de una alarma heredada de antes del reinicio, y no hay límite de reinicios seguidos. Las dos cosas son recomendaciones de Pablo en PRB-88 y quedan abiertas.
- La imagen de banco tiene la orden `lockclear`, que levanta el bloqueo sin arranque en frío. No existe en la imagen de producto.
- La conexión con el módulo de la placa no tiene prueba de PC propia: las pruebas cubren la regla. En el banco se ha visto con la orden `stucktest` y un reinicio por software; falta verlo con un arranque en frío (la prueba de arranque del calefactor que levanta el bloqueo).

**SWR-07.**

- Sólo mira si el medidor contesta, no si lo que dice es creíble. Ese medidor ha dado lecturas imposibles con el calefactor en marcha (PRB-61); por eso el límite de corriente y el requisito SWR-01 usan la corriente total de la placa y no la de este medidor.
- Un medidor que no contestó al arrancar no se vigila. En un arranque en frío lo ve la prueba de arranque del calefactor, que declara el fallo del calefactor; tras un reinicio por software no hay prueba y nadie lo ve.
- El minuto de espera lo ha elegido esta sesión; la decisión de Pablo dice «un tiempo». Es el mismo minuto de la subtensión (SWR-02). Pendiente de que Pablo lo confirme.
- Al terminar la alarma el control vuelve a calentar solo, como con cualquier alarma no enclavada que corta el calefactor (PRB-55).
- No está probado con un medidor real que deje de contestar. La orden de banco `hmon=fail` finge la pérdida para ver lo que sigue.

**SWR-08.**

- Un ventilador de dos hilos, sin tacómetro, deja el equipo en fallo de ventilador y sin calentar. Es lo decidido: todas las placas V19 llevan ventilador con tacómetro.
- El fallo de ventilador de la prueba de arranque impide arrancar el control, pero no dura hasta apagar y encender (revisión del PR #89, 2026-12-26): el ventilador se enciende con la orden de la pantalla aunque el control esté retenido, y si entonces, pasado su arranque, gira por encima de 3000 rpm más la histéresis, el fallo se retira. Con un ventilador sin tacómetro o lento de verdad, el fallo se queda.
- Ese fallo se retira sólo por la velocidad. Si la prueba de arranque falló por la corriente del ventilador (más de 0,8 A, menos de 0,03 A o su medidor sin contestar), nadie vuelve a mirar esa corriente en esa sesión: la prueba del ventilador no se repite. La del calefactor sí (queda debida y se repite con el ventilador girando, PRB-125).
- Tras un reinicio por software no hay prueba de arranque. Un tacómetro roto se ve entonces en marcha: el ventilador alimentado sin velocidad durante 5 s, pasado su arranque, declara el fallo y corta el calefactor.
- Con el tacómetro roto y el lazo de velocidad activo, el lazo sube el ventilador al máximo antes de que salte el fallo. Es el lado seguro (más aire).
- La imagen de banco conserva la orden `tach=no`, que hace trabajar a la unidad como «sin tacómetro». No existe en la imagen de producto.
- Las ramas del código para unidades sin tacómetro (el fallo de calefactor que para también el ventilador) siguen en el código y sólo se alcanzan desde el banco.
- No probado en el banco: hace falta desconectar el cable del tacómetro con Alex delante.

**SWR-09.**

- El límite de 2,0 A no está medido: sale de dos datos de Pablo (la lámpara aguanta 4 A; la nuestra toma unos 1,2 A de pico). Falta medir en el banco el pico real de una lámpara al encenderse con el PWM alto.
- Depende del medidor de la corriente de la lámpara. Sin lecturas no hay corte; a los 5 s sin lecturas salta la alarma de fallo de lámpara, que no apaga la lámpara.
- Un corto franco lo ve antes el hardware que estas 3 lecturas (0,6 s). El corte por software cubre el exceso sostenido, no el instante.
- La alarma de fallo de lámpara es de prioridad media y es la misma para «sin corriente» y «demasiada corriente»: la pantalla no las distingue. El registro de la placa sí.
- El tope del 40 % del PWM en el siguiente encendido vale dentro de la sesión. La intensidad guardada no se recorta: tras un reinicio, el primer encendido sale con la guardada, y si sigue habiendo exceso el corte actúa otra vez a los 0,6 s.
- El temporizador de la fototerapia sigue contando con la lámpara apagada por este corte.
- La orden de banco de la lámpara (`lamp=`) tiene su propio límite, más bajo (0,60 A), y no pasa por este control.
- No probado en el banco: no hay forma razonable de provocar el exceso con una lámpara buena.
- El corte sobrevive a un reinicio que reanuda la fototerapia (PRB-133, 2026-12-26): la marca se guarda en la NVS (`mb_state/photo_over`) al cortar y se borra al ordenar el apagado. Si la marca no se puede leer se toma como corte. Tras un arranque en frío no se reanuda nada y la marca se descarta. Si la escritura de la marca falla, queda un mensaje en el registro y un reinicio volvería a encender la lámpara desde el PWM guardado.

**SWR-10.**

- Mientras dura la alarma que bloquea, el control de temperatura figura como apagado para las alarmas: las de desviación de temperatura no se evalúan en ese tiempo (igual que en ARD). Suena la alarma que bloquea.
- La pantalla sigue mostrando la temperatura encendida durante el bloqueo: la placa le devuelve lo ordenado, no lo aplicado (PRB-122 propone cambiarlo).
- La ventana de estabilización de 30 min no se abre de nuevo cuando el control vuelve: si la temperatura cayó durante el bloqueo, la alarma de temperatura baja puede sonar enseguida.
- La tarea de enlace no tiene prueba de PC: está probada la regla (`hmiReviewTemperatureBlock`), no su llamada en cada vuelta.
- No probado en el banco.

**SWR-11.**

- El equipo no distingue un corte de alimentación de un apagado normal con la terapia en marcha: en los dos casos avisa al volver a encender.
- La norma (IEC 60601-2-19, 201.11.8) pide que un corte de hasta 10 min no cambie la consigna ni los valores preajustados. Las consignas se conservan; que la terapia vuelva apagada es una decisión de diseño (arranque limpio con sus pruebas, sin dar corriente al calefactor sin que nadie lo ordene). Queda por confirmar con quien evalúe la norma que el estado encendido o apagado no cuenta como valor preajustado.
- La humedad no se reanuda tampoco tras un reinicio por fallo (los que sí reanudan la temperatura y la fototerapia), y en ese caso no hay aviso: la pantalla la muestra apagada.
- Depende de que la orden se guardase: una orden de encender cuya escritura falló no deja rastro (SWR-04 y PRB-128 reintentan la escritura cada segundo).
- Si la petición de rearme automático al encender una terapia no cabe en la cola de las alarmas, el aviso sigue hasta que el operador lo rearma a mano.
- La tarea de enlace no tiene prueba de PC: están probadas la regla y la alarma, no su encadenado.
- No probado en el banco.

**SWR-12.**

- La cuenta se guarda sólo en memoria: si la placa se reinicia con el control apagado y la cuenta en marcha, se pierde y no hay aviso (tras un arranque en frío con la terapia en marcha avisa SWR-11).
- El equipo no sabe si el bebé está dentro: supone que sí mientras nadie anote su salida. No hay «fin del canguro»: tras anotar una salida con la madre no vuelve a vigilar hasta que el control funcione otra vez para ese bebé.
- Se avisa una vez por apagado. Si el operador rearma la alarma y deja el control apagado, no hay más avisos.
- Si el bebé no se registró (asistente saltado), el control funciona para nadie y no hay aviso.
- Cuenta el control aplicado, no el ordenado: un control que una alarma de cableado no dejó arrancar no llegó a estar encendido.
- Los 15 min son provisionales (sin base clínica documentada todavía).
- La tarea de enlace no tiene prueba de PC: están probadas la vigilancia y la alarma, no su encadenado. No probado en el banco.

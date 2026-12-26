# IncuNest-DC: seguridad del software

**Estado:** borrador del 2026-12-26, sin aprobar. Es una propuesta de trabajo; la clase de seguridad y el expediente de riesgos los aprueba el fabricante.

Este documento reúne las tres piezas mínimas de documentación que acompañan a los cambios de seguridad del firmware de DC:

1. la clase de seguridad del software (IEC 62304, apartado 4.3);
2. la lista inicial de peligros, que es el arranque del expediente de riesgos (ISO 14971);
3. los requisitos de seguridad del software, cada uno con su prueba.

No sustituye al plan de desarrollo, a la especificación de requisitos completa ni al expediente de riesgos. Esos documentos no existen todavía.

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
| P-01 | Temperatura excesiva del aire o de la piel | El calefactor sigue dando calor cuando no debe | Hipertermia, quemadura, muerte | Transistor del calefactor en corto (H-86); consigna fuera de rango aceptada (H-03, H-57); corte de piel igual a la consigna máxima (H-12); el corte lee el mismo sensor que regula (H-04); el bloqueo por fallo del calefactor se pierde al reiniciar (H-42, H-88) | 201.15.4.2.1 aa), bb), dd), ee); 201.15.4.2.2.101 y .102 |
| P-02 | Lectura de temperatura falsa o ausente | El control o el corte trabajan con un valor que no es el real | Hipertermia o hipotermia | Lectura fallida tomada como 0 °C (H-87); sonda de piel suelta, abierta o en corto; fallo del sensor de aire | 201.12.3.102; 201.12.1.105 |
| P-03 | Ventilador parado o sin vigilancia | El calefactor trabaja sin circulación de aire | Sobrecalentamiento local, quemadura, incendio | Tacómetro ausente tomado como «unidad sin tacómetro» (H-51); el fallo de ventilador del arranque se retira solo (H-52) | 201.12.3.101; 201.11.1.2.2 |
| P-04 | Corriente excesiva en una carga | Un calefactor, una lámpara o un humidificador consumen más de lo previsto | Incendio, daño de la placa, pérdida de la terapia | Sin corte de la lámpara por exceso de corriente (H-71); fallo del sensor de corriente del calefactor que no se recupera (H-41); corriente con el calefactor mandado a cero (H-86) | Por determinar |
| P-05 | Alimentación insuficiente o interrumpida | La tensión cae o se corta con el equipo en marcha | Hipotermia por pérdida de calor sin aviso; comportamiento errático de las cargas | Con subtensión no se corta todo (H-01, H-47); vuelta de la alimentación con la terapia apagada (H-78) | 201.12.3.103; 201.11.8 |

## 3. Requisitos de seguridad del software

Cada cambio de seguridad añade aquí una fila en el mismo commit que el código y su prueba. La fila dice qué debe hacer el software, de qué peligro protege y qué prueba lo comprueba.

| Id | Requisito | Peligro | Hallazgo | Código | Prueba |
| --- | --- | --- | --- | --- | --- |
| RS-01 | Con el calefactor mandado a cero, si la corriente total de la placa supera 3,0 A en 5 lecturas seguidas (1 s), contadas tras 1,5 s de espera, el software abre la habilitación común de los actuadores (`ACTUATORS_EN`) y la mantiene abierta hasta que el equipo se apague y se encienda. A la vez señala una alarma de prioridad alta, sin retardo y sin reinicio manual | P-01, P-04 | H-86 | `heater_stuck.h` y `heater_stuck.cpp` (detector); `actuators_module.cpp` (habilitación); `alarm_engine.cpp` y `alarm_policy.cpp` (alarma 23) | En el PC: `test_dc_heater_stuck` (13 casos), `test_dc_alarm_engine` (caso del calefactor que no se apaga) y `test_alarm_policy`. En el banco, 2026-12-26, placa V19 del banco con su pantalla: con el ventilador en marcha (3970 rpm), la orden `stucktest` (da la avería por encontrada, sin encender el calefactor) bajó la habilitación en menos de 0,3 s, el ventilador se paró en 1 s, la pantalla mostró la alarma 23 con prioridad alta y no apareció ninguna otra alarma en 35 s; una orden nueva de ventilador no volvió a habilitar los actuadores |
| RS-02 | Mientras una alarma corte el ventilador (subtensión, fallo de calefactor sin tacómetro o calefactor que no se apaga), el software mantiene abierta la habilitación común de los actuadores, salvo durante la prueba de arranque del ventilador. La subtensión (tensión de alimentación por debajo de 8 V) se da por terminada sólo cuando la tensión lleva 60 s seguidos en 10 V o más; sin lectura de tensión no termina | P-05, P-03 | H-47 | `alarm_detectors.cpp` (`checkSupply`); `actuators_module.cpp` (habilitación) | En el PC: `test_dc_alarm_detectors` (5 casos nuevos de la espera y los 2 de antes). En el banco, 2026-12-26, placa V19 del banco: con el ventilador en marcha (3970 rpm) y una tensión fingida de 7,5 V, la alarma 13 apareció y la habilitación bajó en menos de 1,6 s, con el ventilador parado; al quitar la tensión fingida (12,06 V reales) la alarma y el corte siguieron y se retiraron entre 59 s y 61 s después, y el ventilador volvió a 3970 rpm. Hecho dos veces |

### Límites conocidos de cada requisito

**RS-01.**

- No cubre el fallo del transistor de la habilitación común (Q1). Si Q1 y el transistor del calefactor (Q2) fallan en corto a la vez, el software sólo puede avisar.
- Un reinicio por software borra el bloqueo. El equipo vuelve a detectar la avería en unos segundos, en cuanto se cierra la habilitación. Guardar el bloqueo entre reinicios es el cambio de H-42 y H-88.
- Depende del medidor de la corriente total. Si ese medidor deja de contestar, no hay lecturas nuevas y la avería no se detecta. Hoy ese fallo no tiene alarma.
- El límite de 3,0 A sale de medidas en una sola incubadora con alimentación de 12 V (0,32 A a 0,34 A sin calefactor; 6,7 A a 7,0 A con el calefactor al 80 %). Falta comprobarlo con la lámpara y el humidificador encendidos.
- La detección en una placa real no está probada. Poner en corto el transistor no es una prueba razonable; la orden de banco `stucktest` prueba lo que pasa después de detectar, no la detección.
- En la prueba de banco, un reinicio por software dejó la placa sin la alarma y sin el bloqueo, como se esperaba del segundo límite.

**RS-02.**

- Los 10 V y los 60 s son provisionales. Con una batería agotada el equipo puede volver a conectar y volver a cortar una vez por minuto, indefinidamente; la alarma avisa cada vez.
- Con la habilitación abierta el bebé se queda sin calor y sin ventilación mientras dure la subtensión. Es lo que pide el hallazgo, pero el riesgo de enfriamiento hay que valorarlo en el expediente de riesgos.
- Si el medidor de tensión deja de contestar después de una subtensión, el corte no termina hasta reiniciar el equipo.
- La apertura de la habilitación está en el módulo de actuadores, que no tiene pruebas de PC: se comprueba en el banco.
- La prueba de banco finge la tensión sólo para las alarmas. Una caída real de la alimentación, con calefactor y batería, está sin probar.

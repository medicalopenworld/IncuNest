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

La tabla está vacía hasta el primer cambio.

| Id | Requisito | Peligro | Hallazgo | Código | Prueba |
| --- | --- | --- | --- | --- | --- |

# IncuNest-DC: liberación de la primera versión

**Estado:** borrador del 2026-12-26, sin aprobar. **La primera versión no está liberada.** Este documento dice qué hay hoy, qué pide la norma para liberar y qué falta. La liberación la decide el fabricante.

La IEC 62304 (apartado 5.8) pide, antes de liberar un software: que la verificación esté terminada, que los fallos conocidos estén escritos y valorados, y que quede anotado qué se libera, cómo se construyó y dónde se guarda. Los números de apartado son los de la IEC 62304:2006 con su modificación 1 de 2015 y están citados de memoria: hay que contrastarlos con el texto de la norma antes de aprobar el documento.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un peligro (*hazard*; antes P-nn), SWR-nn un requisito de seguridad del software (*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*; antes H-nnn). El historial de git, los PR ya fusionados y los documentos anteriores a esa fecha usan las siglas antiguas.

## 1. Qué se liberaría

| Dato | Valor hoy |
| --- | --- |
| Producto | IncuNest, firmware IncuNest-DC |
| Repositorio y rama | `medicalopenworld/IncuNest`, rama de integración `incunest-dc`, carpeta `Firmware_DC/` |
| Commit | `ea46d299` (2026-12-30), con los PR #89 a #102 fusionados, más el paso a `espressif/mqtt` 1.2.0 y el arreglo de PRB-148, que van en su propio PR |
| Imágenes | `incunest_dc_motherboard.bin` (placa base) e `incunest_dc_display_hmi.bin` (pantalla) |
| Versión de la placa base | 0.4.6; se anuncia como `DC-0.4.6` |
| Versión de la pantalla | 0.3.2 |
| Hardware | Placa base V19 (ESP32-S3-WROOM-1-N8R2) y pantalla CrowPanel 7.0 (ESP32-S3) |
| Tamaño de la imagen de la placa base | 0x180000 bytes (1,5 MB), el 57 % de su partición de 0x2a0000 bytes |
| Tamaño de la imagen de la pantalla | 0x1d1bd0 bytes (1,82 MB), el 36 % de su partición de 0x500000 bytes |

La primera versión liberada será la 1.0.0 (regla del apartado «Versiones» del [README](../README.md)).

**Hueco en la numeración.** La regla dice que el número sube en cada PR que cambia lo que hace una imagen. Los PR #91 y #92 cambiaron las imágenes y dejaron el 0.3.0; el PR #94 ya subió la placa base a 0.4.0. «0.3.0» nombra más de un commit, así que el número solo no identifica una imagen: hay que dar también el commit. Se corrige al fijar la versión que se libere.

## 2. Cómo se construye

- **Entorno.** ESP-IDF 6.0.3 con `idf.py` y CMake (6.0.1 hasta el 2026-12-28). La CI compila en la imagen `espressif/idf` fijada por su huella (`.github/workflows/ci_incunest_dc.yml`). Las versiones de todo el software de terceros y de las herramientas están en [lista_soup.md](lista_soup.md).
- **Órdenes.** `idf.py -C Firmware_DC/motherBoard build` e `idf.py -C Firmware_DC/Display_HMI build`.
- **Configuración.** `sdkconfig` se genera a partir de `sdkconfig.defaults` y no se versiona; la CI comprueba que lo pedido está en vigor.
- **Firma.** La placa base sólo acepta por actualización remota una imagen firmada con la misma clave que la imagen en marcha (firma de aplicación RSA-3072, sin arranque seguro por hardware). La compilación da imágenes sin firmar; la firma es un paso aparte con una clave que no está en el repositorio.
- **Credenciales.** Los datos de conexión van en un `Credentials.h` local que no se versiona.

Lo que falta para que una liberación se pueda repetir:

| Falta | Por qué importa |
| --- | --- |
| Clave de firma de liberación y quién la guarda | Hoy sólo existe una clave de desarrollo. Una unidad grabada con ella no aceptará imágenes firmadas con otra |
| Procedimiento escrito para compilar la imagen de liberación con las credenciales reales | Hoy lo hace una persona en su equipo, sin registro |
| Comprobar que la compilación de la CI y la local dan la misma imagen | Sin eso no se puede demostrar de qué fuentes salió una imagen |
| Identificar la imagen con el commit además del número | Ver el hueco del apartado 1 |

## 3. Verificación hecha

| Qué | Resultado | Dónde queda |
| --- | --- | --- |
| Pruebas de PC de la lógica (Unity) | 113 de 113 ejecutables pasan | `host_tests/`; la CI las pasa en cada PR |
| Compilación de las dos imágenes | Sin avisos | CI, en cada PR |
| Comprobaciones automáticas de la CI | Sin Arduino ni PlatformIO; `sdkconfig.defaults` en vigor; rutinas de interrupción en memoria segura; `dependencies.lock` sin cambios; tamaño de las imágenes | `.github/workflows/ci_incunest_dc.yml` |
| Pruebas de banco por bloque (placa V19 del banco) | Anotadas una a una, con fecha | `docs/e1_2_lista_de_comprobaciones.md` y `docs/e1_3_lista_de_comprobaciones.md` |
| Requisitos de seguridad SWR-01 a SWR-12 | Cada uno con su prueba de PC; parte con prueba de banco | [seguridad_software.md](seguridad_software.md) |
| Diferencias de comportamiento con el firmware actual | 226 anotadas, cada una con su justificación | [diferencias_ard_dc.md](diferencias_ard_dc.md) |
| Auditoría independiente del código | Hecha; sus hallazgos, corregidos en su mayoría en el PR #90 | Registro interno de hallazgos |
| Revisión independiente del bloque 1 de seguridad (PR #89) | Ningún hallazgo crítico ni alto; 2 medios y 5 bajos; lo corregible, en el PR #92 | Registro interno de hallazgos |
| Revisión independiente del lector de JSON propio (PR #94) | Nada que bloquee: unos 102 millones de textos contra páginas de memoria prohibidas, sin un acceso fuera de sitio; el texto de los números, igual al de la biblioteca retirada para todos los `float`. 1 hallazgo de documentación y 8 menores, arreglados en el mismo PR | Descripción del PR #94 |
| Prueba del PR #94 en la placa del banco contra ThingsBoard (2026-12-26) | Aviso a la familia leído bien en sus cinco casos reales; instantánea de la onda enviada entera y vista en el servidor. Hecha con MQTT sin cifrar, porque el puerto cifrado no contesta (PRB-109) | Descripción del PR #94 |
| Prueba de 24 h de la pantalla en el banco | Terminada bien el 2026-12-17 | Registro interno |
| Paso a ESP-IDF 6.0.3 (2026-12-29) | Las dos placas compilan sin avisos y pasan las 113 pruebas de PC. La configuración que genera cada versión se comparó opción a opción: cambiaban dos valores por defecto y quedan fijados. Primeras pruebas en la placa del banco: actualización firmada, rechazo de una imagen mal firmada, configuración conservada, memoria, enlace, sensores, WiFi y estabilidad de la imagen, bien. Una noche en reposo (6 h 47 min, 400 lecturas): sin reinicios ni alarmas, la memoria no baja con las horas, 0 líneas mal formadas en el enlace y la imagen de la pantalla sin desplazarse. Test de hardware completo: 20 pasos bien, 0 fallos, 2 avisos (sonda de pulsioximetría sin dedo; pregunta del zumbador sin contestar) y 7 saltados; el paso de memoria fallaba si coincidía con una conexión cifrada (PRB-146, arreglado en la placa base 0.4.3 y probado en el banco). Arreglo de PRB-140 probado: abrir la gráfica de peso no gasta memoria. Alarmas de prioridad baja, media y alta: banda, silencio, rearme y sonido, bien. Tres arranques en frío: las pruebas de arranque de ventilador y calefactor pasan (calefactor 6,50 A a 6,58 A durante 2,80 s); tras uno de ellos el barrido de diagnóstico del bus I2C dio direcciones falsas e hizo saltar la alarma del sensor de aire (PRB-147: eran lecturas del sensor de aire que fallaban tras el sondeo de direcciones del controlador I2C; arreglado en la placa base 0.4.4 y probado con reinicios por software, falta un arranque en frío). **Falta repetir el resto de las pruebas de banco** | [lista_soup.md](lista_soup.md), apartado 7.5 |

### Pruebas de banco del 2026-12-26

Placa V19 del banco con la imagen del commit `53d4e505` (la misma que quedó fusionada), alimentada por J9 a 12,06 V, con una persona delante.

**Arranque en frío** (alimentación cortada 12,4 s):

| Qué | Medido |
| --- | --- |
| Motivo del arranque que ve la placa | Encendido; no se restaura ningún estado |
| Prueba de arranque del ventilador | Dura 6,8 s; 0,070 A y 3729 rpm; pasa |
| Prueba de arranque del calefactor | 2,78 s al 100 %; 6,80 A; pasa |
| Secuencia completa | Termina 11,4 s después del encendido |
| Tensión de alimentación con el calefactor encendido | Baja de 12,06 V a 11,80 V |
| Corriente total máxima | 7,00 A |
| Después | Todo apagado, sin alarmas, sin bloqueo del calefactor, enlace con la pantalla vivo |
| Corriente leída tras apagar el calefactor | Tarda unos 0,5 s en bajar de 3,0 A y unos 2,5 s en llegar a cero |

El último dato importa para SWR-01: la alarma del calefactor que no se apaga pide 1,5 s por encima de 3,0 A, y en un apagado normal la lectura baja de ese límite en unos 0,5 s. No saltó.

**Alarmas forzadas desde el banco**, con todo apagado (`force=` en `POST /debug/sim`):

| Alarma | Prioridad | En la pantalla | Al soltar la condición |
| --- | --- | --- | --- |
| 24, el cargador no contesta | Baja | Banda azul, «! CHARGER FAULT» | Se retira sola |
| 25, humidificador sobrecargado | Baja | Banda azul, «! HUMIDIFIER OVERLOAD» | Se retira sola |
| 26, terapia interrumpida | Media | Banda amarilla, «!! THERAPY INTERRUPTED» | Se queda hasta que el operador la rearma |
| 27, control apagado con bebé | Media | El contador pasa a 2; la banda sigue con el texto de la 26 | Se queda hasta que el operador la rearma |
| 3, fallo del sensor de aire | Alta | Banda roja, «!!! AIR SENSOR FAULT»; corta el calefactor | Se retira sola |

- El operador rearmó la 26 y la 27 en la pantalla, una a una, y las dos se retiraron.
- Juicio de quien escuchaba: las tres prioridades suenan distintas y la alta se reconoce.
- Sin medir: los tiempos de los pulsos del zumbador (la lectura por WiFi es demasiado lenta para verlos).
- Por mirar: con dos alarmas de prioridad media activas, la banda enseña el texto de la primera y sólo el contador delata la segunda.

**Arranque en frío con el ventilador desenchufado** (J5 quitado con la placa sin alimentación):

| Qué | Medido |
| --- | --- |
| Prueba de arranque del ventilador | Falla a los 10,0 s del encendido: 0,000 A, por debajo del mínimo de 0,03 A |
| Alarma | Fallo de ventilador (5), prioridad alta, a los 10,1 s; llega a la pantalla y suena |
| Calefactor | No se enciende: 0,00 A todo el tiempo, y su prueba de arranque no empieza |
| Después | La alarma corta el calefactor y bloquea el arranque de una terapia; la prueba del calefactor queda debida |

Con el ventilador repuesto y otro arranque en frío, las dos pruebas pasan (ventilador 0,058 A y 3723 rpm; calefactor 6,84 A, 2,77 s al 100 %), no queda ninguna alarma y la prueba del calefactor deja de estar debida.

**Ventilador repuesto con la placa encendida** (tras otro arranque en frío sin ventilador):

| Qué | Medido |
| --- | --- |
| Al enchufar el ventilador | No gira y la alarma sigue: enchufarlo no basta |
| Al ordenar el ventilador (orden de banco `fan=on`) | Gira; a los 6,0 s, con 3697 rpm, la alarma se retira y deja de cortar el calefactor |
| Prueba debida del calefactor | Se pide sola 3,0 s después de retirarse la alarma; pasa: 6,90 A, 2,80 s al 100 % |
| Después | Calefactor apagado, sin alarmas, prueba ya no debida |

**Lo mismo desde la pantalla**, que es el camino de uso real (otro arranque en frío sin ventilador, ventilador enchufado con la placa encendida y TEMPERATURE TURN ON pulsado por el operador con la alarma activa):

| Momento desde TURN ON | Qué hace la placa |
| --- | --- |
| Al instante | Enciende el ventilador, con el control de temperatura retenido por la alarma |
| 6,0 s | Con 3730 rpm retira la alarma de ventilador y el control de temperatura vuelve a encenderse solo (aire, consigna 30,0 °C) |
| 9,0 s | Pide sola la prueba debida del calefactor; pasa: 6,84 A, 2,78 s al 100 % |
| 12,5 s | El control empieza a calentar desde casi cero y sube con su rampa |
| 34 s | La rampa llega a 106 de 255 (42 %, 2,3 A) |

La prueba se cortó ahí a propósito, con una alarma forzada desde el banco, para no calentar más; el operador apagó la terapia después y todo quedó apagado y sin alarmas. La rampa sube unos 5 puntos de 255 por segundo.

## 4. Verificación que falta

Nada de lo siguiente está hecho. Casi todo pide a una persona delante del equipo, porque enciende el calefactor, hace sonar el zumbador o corta la alimentación.

**En el banco:**

- **Repetir con ESP-IDF 6.0.3 las pruebas de banco ya hechas.** Todo lo anotado en el apartado 3 como probado en el banco se probó con la 6.0.1. La lista de lo que hay que repetir está en [lista_soup.md](lista_soup.md), apartado 7.5.
- Reinicio por caída de tensión con el bloqueo del calefactor guardado (arreglo del PR #92).
- Detección de un calefactor que no se apaga con una avería real (sólo está probado lo que pasa después de detectar).
- Lazo de temperatura de piel y lazo de humedad con carga real.
- Corte de la lámpara de fototerapia por exceso de corriente, y medir el pico real de encendido.
- Sonda de piel por encima de 42 °C.
- Cambio de bebé con la tendencia de 24 h, y servicio real.
- Textos en español, francés y portugués en la pantalla.
- Actualización remota por ThingsBoard con una terapia en marcha.
- Envíos por la red 2G.

**Fuera del banco:**

- Prueba larga en una incubadora real, con sus sondas en su sitio.
- Ensayos de la IEC 60601-2-19 (estabilidad y uniformidad de la temperatura, tiempo de calentamiento, alarmas). Son del equipo completo, no sólo del firmware.

## 5. Fallos y límites conocidos

La lista completa está en el registro interno de hallazgos del proyecto (145 a fecha del 2026-12-29) y, para lo que toca a la seguridad, en los «Límites conocidos de cada requisito» de [seguridad_software.md](seguridad_software.md). Aquí van los que siguen abiertos en el firmware de DC y pesan en la decisión de liberar. Los asuntos de seguridad de la información no se detallan en este documento porque el repositorio es público.

| Asunto | Estado |
| --- | --- |
| La placa V19 no tiene un corte térmico independiente del ESP32-S3 que regula (IEC 60601-2-19, 201.15.4.2.1) | Es del hardware. El firmware no lo puede resolver; condiciona el uso clínico de la V19 |
| Las líneas del enlace entre la placa base y la pantalla no llevan suma de comprobación (segunda parte de PRB-03) | Abierto |
| La medida de corriente da un dato nuevo cada 476 ms y se lee cada 200 ms; la tarea de sensores no está bajo el perro guardián (PRB-126) | Abierto; pide medir en el banco antes de cambiarlo |
| El fallo de ventilador de la prueba de arranque se retira sólo por la velocidad, aunque la prueba fallase por corriente | Abierto, pendiente de decisión |
| Una alimentación que se hunde con el calefactor a plena potencia puede dejar la placa reiniciándose sin fin y sin alarma (PRB-138) | Abierto, pendiente de decisión; arreglado sólo el caso con el bloqueo guardado |
| No hay alarma de discrepancia entre los dos sensores de aire (segunda mitad de PRB-127) | Abierto, pendiente de decisión |
| El lazo de la lámpara de fototerapia persigue el ruido de su medida de corriente (PRB-76) | Abierto en parte |
| Tras un corte de alimentación sin batería el equipo vuelve con todo apagado y la alarma de «terapia interrumpida» (SWR-11), no con la terapia en marcha (IEC 60601-2-19, 201.11.8) | Decidido así; a confirmar frente a la norma |
| Varios umbrales y plazos son elecciones provisionales sin medida que las respalde (2,0 A de la lámpara, 60 s del medidor del calefactor, entre otros) | A confirmar |
| Actualización remota con una terapia en marcha (PRB-137) | Arreglada la grabación por WiFi de banco; sin medir por ThingsBoard |

Otros hallazgos abiertos, en el registro interno: PRB-13, PRB-115, PRB-119, PRB-120, PRB-121, PRB-123 (una parte), PRB-124 (una parte), PRB-129 (una parte), PRB-130, PRB-131, PRB-142, PRB-143, PRB-144 y PRB-145.

La norma pide además valorar cada fallo conocido y dejar escrito que no supone un riesgo inaceptable (5.8.3). Esa valoración no está hecha: necesita el expediente de riesgos, que todavía no existe.

## 6. Lista de comprobación de la liberación (IEC 62304, 5.8)

| Apartado | Qué pide | Estado |
| --- | --- | --- |
| 5.8.1 | Verificación terminada y valorada | No. Ver el apartado 4 |
| 5.8.2 | Fallos conocidos escritos | Sí, en el registro de hallazgos; resumen en el apartado 5 |
| 5.8.3 | Fallos conocidos valorados | No. Falta el expediente de riesgos |
| 5.8.4 | Versiones liberadas anotadas | No hay ninguna liberada. Hueco de numeración por corregir (apartado 1) |
| 5.8.5 | Cómo se creó el software liberado | A medias. Ver el apartado 2 |
| 5.8.6 | Actividades y tareas del plan terminadas | No. No hay plan de desarrollo escrito |
| 5.8.7 | Software y documentación archivados | A medias. El código y estos documentos están en git; falta decidir dónde se archivan las imágenes liberadas, sus huellas y la clave pública |
| 5.8.8 | Entrega fiable y repetible | A medias. La actualización remota comprueba la SHA-256 y la firma; falta el procedimiento de grabación en fábrica para DC |

## 7. Qué falta para la 1.0.0, por orden

1. Decisiones pendientes del apartado 5.
2. Pruebas de banco del apartado 4.
3. Prueba larga en una incubadora real.
4. Clave de firma de liberación y procedimiento de compilación (apartado 2).
5. Lo que falta de la lista SOUP ([lista_soup.md](lista_soup.md), apartado 5).
6. Hecho: biblioteca ArduinoJson retirada (PR #94, 2026-12-26; [lista_soup.md](lista_soup.md), apartado 5).
7. Documento que no existe: el expediente de riesgos (ISO 14971). Del plan de desarrollo, de la arquitectura y, desde el 2026-12-30, de la especificación de requisitos hay borradores sin revisar: [plan_desarrollo_software.md](plan_desarrollo_software.md), [arquitectura_software.md](arquitectura_software.md) y [especificacion_requisitos_software.md](especificacion_requisitos_software.md).
8. Fijar la versión 1.0.0 en las dos placas, etiquetar el commit y archivar las imágenes con sus huellas.

Los puntos 1 a 4 son los que hacen falta para una primera versión de uso en pruebas. Los puntos 5 a 7 son los que pide además un producto certificable.

# IncuNest-DC: software de terceros (lista SOUP)

**Estado:** borrador del 2026-12-26, sin aprobar. Inventario hecho a partir del repositorio en el commit `5f5ba6e8` de la rama `incunest-dc`, puesto al día con el `07a5b457` (ArduinoJson retirada) y de una compilación local de las dos placas. Puesto al día el 2026-12-29 con el paso a ESP-IDF 6.0.3 (apartado 7.5).

SOUP (*Software Of Unknown Provenance*) es, en la IEC 62304, todo el software que entra en el producto y que no se ha desarrollado con el proceso del fabricante: bibliotecas, sistema operativo, pilas de red. La norma pide identificarlo con exactitud y, para la clase de seguridad C que propone [seguridad_software.md](seguridad_software.md), especificar qué se le exige y revisar sus fallos conocidos.

Este documento cubre lo primero, la identificación. El apartado 5 dice qué falta.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un peligro (*hazard*; antes P-nn), SWR-nn un requisito de seguridad del software (*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*; antes H-nnn). El historial de git, los PR ya fusionados y los documentos anteriores a esa fecha usan las siglas antiguas.

Los números de apartado citados son los de la IEC 62304:2006 con su modificación 1 de 2015. Están citados de memoria: hay que contrastarlos con el texto de la norma antes de aprobar el documento.

## 1. Cómo se fija cada versión

Ninguna versión es «la última»: todas están fijadas, y cambiar una es un cambio deliberado en el repositorio.

| Qué | Dónde se fija | Qué lo comprueba |
| --- | --- | --- |
| ESP-IDF | `main/idf_component.yml` de cada placa (`idf: "==6.0.3"`) | Con otra versión la compilación se detiene |
| Componentes gestionados | `main/idf_component.yml` (versión exacta) y `dependencies.lock` (versión y huella del contenido) | La CI falla si `dependencies.lock` cambia al compilar |
| Biblioteca de pulsioximetría | `main/idf_component.yml` de la placa base, por commit de git | El commit es inamovible; una etiqueta no lo sería |
| Compilador y herramientas de la CI | `.github/workflows/ci_incunest_dc.yml`, imagen `espressif/idf` fijada por su huella `sha256:54278f2c…08f555` (etiqueta `v6.0.3` del 2026-09-02) | La imagen no puede cambiar sin cambiar la huella |
| Configuración de ESP-IDF | `sdkconfig.defaults` de cada placa (`sdkconfig` se genera y no se versiona) | La CI comprueba que lo pedido está en vigor |

## 2. Software de terceros que entra en las imágenes

La huella es el `component_hash` de `dependencies.lock`, abreviado a sus primeros 8 caracteres; el fichero tiene la huella entera.

| Elemento | Origen | Versión | Identificador | Licencia | Placa | Para qué se usa |
| --- | --- | --- | --- | --- | --- | --- |
| ESP-IDF | Espressif Systems | 6.0.3 | Etiqueta `v6.0.3` | Apache-2.0 y las de sus partes | Las dos | Arranque, sistema operativo, controladores del ESP32-S3, WiFi, red, memoria flash, actualización de la imagen. Ver el apartado 3 |
| `espressif/mqtt` (ESP-MQTT) | Espressif Systems | 1.2.0 | Huella `ffe3c286` | Apache-2.0 | Placa base | Conexión con ThingsBoard |
| `espressif/esp_modem` | Espressif Systems | 2.1.0 | Huella `06abed97` | Apache-2.0 | Placa base | El módem SIM800C como enlace PPP (red 2G) |
| `joltwallet/littlefs` (esp_littlefs) | Brian Pugh; littlefs es de Arm | 1.23.4, con littlefs 2.11 | Huella `98b5f96b` | MIT; littlefs, BSD-3-Clause | Las dos | Sistema de ficheros: perfiles de bebé (placa base) y tendencia de 24 h (pantalla) |
| `lvgl/lvgl` (LVGL) | LVGL Kft. | 8.4.0 | Huella `d7c1ac03` | MIT | Pantalla | Interfaz gráfica. Incluye sus tipos de letra Montserrat (licencia OFL 1.1) |
| `incunest_afe4490` | Medical Open World (repositorio propio) | 0.124.1 (etiqueta `v0.124b`) | Commit `88c41562b3e5f586863974d8ce567f03fbbcc21a` | MIT | Placa base | Pulsioximetría con el AFE4490: SpO2, pulso e índice de perfusión |
| Biblioteca de C++ y de apoyo del compilador (`libstdc++`, `libgcc`) | Proyecto GNU, distribución de Espressif | GCC 15.2.0 | `esp-15.2.0_20251204` | GPL-3.0 con excepción de biblioteca en tiempo de ejecución | Las dos | Se enlazan en la imagen |
| Código de la ROM del ESP32-S3 | Espressif Systems | El de la revisión del ESP32-S3 montado | Sin anotar | Propietario | Las dos | Primer arranque y rutinas de bajo nivel. Está en el silicio: no se elige ni se actualiza |

Sobre `incunest_afe4490`: es de la misma organización, pero se desarrolla en otro repositorio y sin este proceso, así que aquí se trata como software de terceros hasta que tenga su propia documentación. Se compila tal cual, sin copia ni parches.

## 3. Partes de ESP-IDF 6.0.3 que se enlazan

ESP-IDF es un conjunto de componentes. Estos son los de terceros que van dentro y entran en las imágenes; la versión es la que trae la etiqueta `v6.0.3`, leída en su código.

| Parte | Origen | Versión | Licencia | Placa | Para qué se usa |
| --- | --- | --- | --- | --- | --- |
| Núcleo de FreeRTOS | Amazon, con los cambios de Espressif para dos núcleos | V10.5.1 | MIT | Las dos | Tareas, colas, temporizadores |
| lwIP | Proyecto lwIP, rama de Espressif | 2.2.0 (rama de desarrollo) | BSD-3-Clause | Las dos | Pila TCP/IP |
| Mbed TLS, con TF-PSA-Crypto | Arm / Trusted Firmware | 4.1.1 y 1.1.1 | Apache-2.0 | Las dos | TLS con ThingsBoard, SHA-256 y comprobación de la firma RSA de las imágenes |
| picolibc | Keith Packard y otros | La de la distribución del compilador | BSD | Las dos | Biblioteca estándar de C (`CONFIG_LIBC_PICOLIBC`) |
| wpa_supplicant | Jouni Malinen, versión de Espressif | La de ESP-IDF 6.0.3 | BSD | Las dos | Autenticación WiFi |
| http_parser | Proyecto Node.js | 2.7 | MIT | Las dos | Análisis de HTTP del servidor de banco y del cliente HTTP |
| Bibliotecas de WiFi y de radio (`esp_wifi`, `esp_phy`, `esp_coex`) | Espressif Systems | Las de ESP-IDF 6.0.3 | Propietario; se distribuyen ya compiladas, sin código fuente | Las dos | Radio WiFi del ESP32-S3 |
| Cargador de arranque de segunda etapa | Espressif Systems | 6.0.3 en una placa grabada por cable; el de la versión con que se grabó en una placa que sólo se ha actualizado por WiFi | Apache-2.0 | Las dos | Elige la partición, comprueba la imagen y vuelve a la anterior si la nueva no arranca. Una actualización por WiFi cambia la aplicación y no el cargador: las placas del banco siguen con el de la 6.0.1 |

Componentes propios de Espressif que entran y cuentan como ESP-IDF 6.0.3: `nvs_flash` (configuración guardada), `spi_flash`, `app_update` (actualización), `esp_http_server`, `esp_http_client`, `esp-tls`, `tcp_transport`, `espcoredump` (volcado tras un fallo), `esp_lcd` (pantalla), y los controladores de GPIO, I2C, SPI, UART, LEDC (PWM) e I2S. La lista completa de cada imagen está en `build/project_description.json` tras compilar: 97 componentes en la placa base y 89 en la pantalla, contando los propios (con la 6.0.1 eran 98 y 90).

## 4. Lo que no es SOUP pero conviene tener a la vista

**Código propio que reproduce el de otros.** `components/incunest_dc_control/include/pid_v1.h` reescribe paso a paso la aritmética de Arduino-PID-Library 1.2.1 (Brett Beauregard, licencia MIT), porque las ganancias de los lazos se ajustaron con ella. Es código propio, con su prueba (`host_tests/test_dc_pid_v1`): no se enlaza la biblioteca original. Lo mismo pasa con `components/incunest_dc_logic/modules/util/json_number_text.cpp`: escribe un número con el mismo texto que ArduinoJson 6.21.5 (Benoît Blanchon, licencia MIT), reescribiendo su aritmética, para que lo que se envía a ThingsBoard no cambiase al retirar esa biblioteca. Su prueba (`host_tests/test_json_number_text`) guarda 157 valores escritos por la biblioteca antes de quitarla.

**Datos de terceros.** Los cuatro tipos de letra de las cifras (`Display_HMI/main/ui/assets/ui_font_vitals_*.c`) son glifos de Roboto Flex (The Roboto Flex Project Authors, licencia OFL 1.1), generados con `Firmware/Display_HMI/tools/gen_vitals_fonts.py`. No son código ejecutable.

**Software que está en el equipo y fuera de las imágenes.** El módem SIM800C lleva su propio firmware (SIMCom). No se graba ni se actualiza desde este proyecto, y su versión no está anotada.

**Herramientas.** No entran en el producto, pero pueden cambiar lo que sale de la compilación, y la IEC 62304 pide tenerlas controladas.

| Herramienta | Versión | Para qué |
| --- | --- | --- |
| Compilador `xtensa-esp-elf` (GCC) | 15.2.0, distribución `esp-15.2.0_20251204`. ESP-IDF 6.0.3 pide la misma que la 6.0.1 | Compila las dos imágenes |
| CMake | 4.0.3 | Sistema de compilación |
| Ninja | 1.12.1 | Sistema de compilación |
| esptool | 5.7.0 | Genera y graba las imágenes. Era la 5.4.0 hasta el 2026-12-29: al instalar ESP-IDF 6.0.3 se actualizó el entorno de Python, que las dos versiones comparten |
| Gestor de componentes de ESP-IDF | 3.1.3; formato 3.0.0 de `dependencies.lock` | Descarga los componentes gestionados y comprueba sus huellas |
| Unity | 2.6.0, la copia de ESP-IDF 6.0.3 (la misma que traía la 6.0.1) | Pruebas de PC |
| Compilador de las pruebas de PC | En la CI, el `g++` de la imagen fijada; en el equipo de desarrollo, MinGW-w64 15.1.0 | Compila las pruebas de PC |
| Python | 3.13.4 en el equipo de desarrollo | Guiones de ESP-IDF y de `tools/` |
| `actions/checkout` | `v4` | Baja el código en la CI. Está fijada por etiqueta, no por huella |

Las versiones de CMake, Ninja, esptool y Python son las del equipo de desarrollo. Las de la CI son las de la imagen fijada y no se han comparado una a una con éstas.

## 5. Lo que falta

La IEC 62304 pide más que la identificación para un software de clase C. Nada de lo siguiente está hecho.

| Qué pide la norma | Apartado | Estado |
| --- | --- | --- |
| Identificar cada elemento: título, fabricante e identificador único | 8.1.2 | Hecho en los apartados 2 y 3, salvo la revisión del ESP32-S3 y el firmware del SIM800C |
| Decir qué se le exige a cada elemento (funciones y prestaciones) | 5.3.3 | Borrador en el apartado 6: las funciones están; las prestaciones, sin cuantificar |
| Decir qué hardware y software necesita cada elemento | 5.3.4 | Borrador en el apartado 6 |
| Revisar las listas de fallos publicadas de cada elemento y valorar si alguno afecta a la seguridad | 7.1.3 | Primera pasada en el apartado 7: falta la valoración de riesgo y repetirla en cada versión |
| Procedimiento para valorar y aplicar una versión nueva de un elemento | 6.1 f) | Sin hacer. Hoy sólo existe la regla de que cada subida de versión va en su propio PR |

Otros cabos:

- **Texto de las licencias.** El repositorio no incluye el texto de la licencia OFL 1.1 de Roboto Flex. Falta decidir cómo se entregan los avisos de licencia de todo lo anterior junto con el producto.
- **ArduinoJson, retirada** (PR #94, 2026-12-26; placa base 0.4.0). Era un elemento entero de terceros para muy poco uso. El JSON se lee ahora con un lector propio (`json_reader`) y los números se escriben con `json_number_text` (apartado 4). No se añadió ningún elemento nuevo de terceros. Las diferencias de comportamiento están en `diferencias_ard_dc.md`, filas DIF-227 a DIF-229.
- **Bibliotecas de WiFi sin código fuente.** No se pueden revisar; sólo se puede seguir la lista de fallos y de avisos de seguridad de Espressif.
- **lwIP en rama de desarrollo.** ESP-IDF 6.0.3 trae lwIP 2.2.0 marcado como versión de desarrollo, con cambios de Espressif. La referencia para sus fallos es Espressif, no el proyecto original.
- **Comparar la compilación local con la de la CI.** No se ha comprobado que las dos den la misma imagen.

## 6. Qué se le exige a cada elemento y qué necesita (borrador)

Borrador del 2026-12-27, sin revisar. «Se le exige» está sacado del uso que hace hoy el código, no de una especificación escrita antes: dice de qué funciones del elemento depende el producto. Las prestaciones (tiempos, tamaños, tasas) no están cuantificadas salvo donde se da un número, y ese número es el que fija el código o la configuración, no una medida. «Necesita» sale de lo que declara cada elemento (`idf_component.yml`, `dependencies.lock`) y de la configuración fijada en `sdkconfig.defaults`.

| Elemento | Qué se le exige | Qué necesita |
| --- | --- | --- |
| ESP-IDF 6.0.3 (y sus partes del apartado 3) | Arrancar la imagen correcta de las dos particiones de aplicación y volver a la anterior si la nueva no arranca. Comprobar la firma RSA de una imagen nueva antes de aceptarla (placa base). Planificar las tareas con un tic de 1 ms. Reiniciar el equipo si una tarea vigilada se bloquea (vigilante de tareas con pánico) o si se hunde la alimentación. Guardar la configuración en NVS sin perderla en un corte. Los controladores de los periféricos de cada placa. WiFi como estación, TCP/IP, PPP sobre el módem, TLS hacia el servidor, hora por SNTP. Guardar un volcado en la memoria flash tras un fallo. Dibujar en el panel RGB (pantalla) | ESP32-S3. Placa base: flash de 8 MB y PSRAM de 2 MB en modo cuádruple. Pantalla: flash de 16 MB y PSRAM en modo octal. Tabla de particiones propia de cada placa. Compilador `xtensa-esp-elf` GCC 15.2.0 y las herramientas del apartado 4 |
| `espressif/mqtt` 1.2.0 | Cliente MQTT 3.1.1 hacia ThingsBoard, por WiFi o por el enlace PPP: conectar con las credenciales del equipo, publicar telemetría y atributos, recibir atributos compartidos, órdenes y trozos de la imagen de actualización, y avisar de la conexión y de su pérdida para volver a conectar. Mensajes de hasta 1024 bytes (el búfer que se le configura) | ESP-IDF 5.3 o posterior (lo declara). De ESP-IDF: `tcp_transport`, `esp-tls` con Mbed TLS, lwIP. Sus búferes van a la PSRAM (`CONFIG_MQTT_BUFFERS_ON_EXTERNAL_MEMORY`) |
| `espressif/esp_modem` 2.1.0 | Hablar con el módem SIM800C por la UART: órdenes AT (estado, identificadores, cobertura) y paso al modo de datos PPP y vuelta | ESP-IDF 4.1 o posterior (lo declara). Una UART del ESP32-S3 con su rutina de interrupción en memoria interna (`CONFIG_UART_ISR_IN_IRAM`). lwIP con PPP, PAP y CHAP (`CONFIG_LWIP_PPP_SUPPORT`, `CONFIG_LWIP_PPP_PAP_SUPPORT`, `CONFIG_LWIP_PPP_CHAP_SUPPORT`). El módem SIM800C con su propio firmware |
| `joltwallet/littlefs` 1.23.4 (littlefs 2.11) | Un sistema de ficheros que no se corrompa si se corta la alimentación a media escritura: perfiles de bebé en la placa base y tendencia de 24 h en la pantalla. Formato de disco fijado en la versión 2.1 (`CONFIG_LITTLEFS_DISK_VERSION_2_1`), para que una versión futura de la biblioteca no cambie el formato sin decisión | ESP-IDF 5.0 o posterior (lo declara). La partición `spiffs` de la memoria flash interna: 0x2A0000 bytes en la placa base y 0x5E0000 bytes en la pantalla. De ESP-IDF: `esp_partition`, `spi_flash` y el sistema de ficheros virtual |
| `lvgl/lvgl` 8.4.0 | Dibujar la interfaz en el panel de 800×480: textos con sus tipos de letra, botones, imágenes y gráficas; y repartir los toques del panel táctil a los elementos de la pantalla. Todo lo que se ve en la pantalla pasa por ella, incluidos los textos de alarma | No declara dependencias. Se le da desde el código propio: un reloj de milisegundos, memoria para dibujar y la función que vuelca lo dibujado al panel por `esp_lcd`. No es segura entre tareas: el código propio la llama siempre con un cerrojo tomado |
| `incunest_afe4490` 0.124.1 | SpO2, pulso, índice de perfusión y la onda del pulso a 50 Hz a partir del AFE4490; decir cuándo no hay sonda o no hay dedo | El AFE4490 conectado por SPI con su línea de dato listo, y FreeRTOS. Es de la propia organización, pero se desarrolla en otro repositorio y con otro proceso: por eso está en esta lista |
| `libstdc++` y `libgcc` (GCC 15.2.0) | Soporte de C++ y la aritmética de `double` por software (el ESP32-S3 sólo tiene unidad de coma flotante de precisión simple). De esa aritmética depende, entre otras cosas, el texto de los números que se envían a ThingsBoard | Las trae el compilador; no necesitan nada más |

Qué falta en este apartado:

- Cuantificar las prestaciones de las que depende la seguridad. Las que afectan a un requisito de seguridad (por ejemplo, cuánto tarda el vigilante de tareas en reiniciar, o el periodo real del tic) deben salir de los requisitos de [seguridad_software.md](seguridad_software.md) y verificarse.
- Decir, para cada elemento, qué funciones suyas **no** se usan y quedan enlazadas.
- Revisión por alguien que no lo haya escrito.

## 7. Fallos publicados de cada elemento (primera pasada)

Primera pasada del 2026-12-27, sin revisar. Qué se ha hecho: buscar en las fuentes públicas de cada elemento (lista de versiones, registro de cambios, incidencias abiertas, avisos de seguridad y erratas del ESP32-S3) y contrastar cada fallo con lo que DC usa de verdad, leyendo el código y la configuración. Qué **no** es: ni una lista completa ni una valoración de riesgo. Los límites están al final del apartado.

Los fallos que son de seguridad de la información (avisos con CVE y correcciones de memoria en código que recibe datos de fuera) no se detallan aquí porque el repositorio es público: están en el hallazgo PRB-141 del registro de hallazgos.

### 7.1 Versiones: qué hay más nuevo

| Elemento | La que usa DC | La más nueva publicada el 2026-12-27 | Qué significa |
| --- | --- | --- | --- |
| ESP-IDF | 6.0.3 (2026-09-02) | 6.0.3 en la misma línea; 6.1.1 en la siguiente | Al día en su línea desde el 2026-12-29. Hasta entonces DC usaba la 6.0.1 (2026-04-27), dos versiones de corrección por detrás (PRB-141; apartado 7.5) |
| `espressif/mqtt` | 1.2.0 (2026-12-14) | 1.2.0 | Al día desde el 2026-12-30 (placa base 0.4.5; apartado 7.6). Hasta entonces DC usaba la 1.1.0 (2026-07-30) |
| `espressif/esp_modem` | 2.1.0 (2026-07-31) | 2.1.0 | Al día. Hay arreglos en la rama principal sin publicar |
| `joltwallet/littlefs` | 1.23.4 (2026-12-01), con littlefs 2.11.3 | 1.23.4 y 2.11.3 | Al día. Los fallos abiertos no tienen versión que los arregle |
| `lvgl/lvgl` | 8.4.0 (2024-03-19) | 8.4.0 es la última de la serie 8; la serie 9 va por la 9.6.1 | La serie 8 no ha tenido más versiones: hay arreglos en su rama (`release/v8.4`) que nunca se publicaron. Pasar a la serie 9 es reescribir parte de la interfaz |

### 7.2 Fallos de funcionamiento que tocan a algo que DC usa

«Comprobado» quiere decir que se ha leído en el código de DC que la condición se da; no que el fallo se haya reproducido.

| Elemento | Fallo publicado | Arreglado en | Qué usa DC que le toca | Estado |
| --- | --- | --- | --- | --- |
| LVGL 8.4.0 | La gráfica de dispersión no libera la tabla de las X al destruirse (arreglo `acc3006` de la rama `release/v8.4`) | Sin publicar | La gráfica de peso del bebé es la única de dispersión (`baby_screen.cpp`). Comprobado en la copia local de LVGL: el destructor libera las Y y no las X. Se pierden 2 bytes por punto (100 bytes como mucho) de la PSRAM cada vez que se dibuja | Hallazgo PRB-140. Se arregla desde el código propio, sin tocar LVGL |
| LVGL 8.4.0 | La última línea visible de una etiqueta con puntos suspensivos (`LV_LABEL_LONG_DOT`) se dibuja mal (incidencia 8335 de LVGL, arreglo `8382874`). La incidencia no describe el efecto con palabras | Sin publicar | 29 etiquetas usan ese modo, 13 de ellas en la capa de alarmas y 2 en el aviso de enlace perdido. Comprobado | **Por valorar con prioridad**: comprobar en el banco, en los cuatro idiomas, que ningún texto de alarma llega a cortarse; si cabe entero, el modo no actúa |
| LVGL 8.4.0 | Al buscar un carácter en un tipo de letra, el que va justo después del final de un rango se da por presente (`rcp > range_length` donde debía ser `>=`; arreglo `5de4903`) | Sin publicar | Todos los textos. Comprobado que la copia local tiene la comparación antigua (`lv_font_fmt_txt.c`) | Efecto bajo: sólo cambia qué se dibuja para un carácter que el tipo de letra no tiene (otro signo en lugar del hueco). Los textos fijos sólo usan caracteres que existen |
| LVGL 8.4.0 | Sin memoria, la disposición flexible fallaba sin control (arreglo `6e65b96`) | Sin publicar | 7 usos. En DC la memoria de LVGL sale de la PSRAM y una reserva fallida aborta y reinicia la pantalla (`LV_ASSERT_HANDLER`) | Sin efecto esperado: el reinicio ya es la respuesta elegida |
| littlefs 2.11.3 | Tras un corte de alimentación a mitad de mover un fichero entre dos carpetas, otro fichero puede darse por inexistente hasta la primera escritura (incidencia 1227 de littlefs) | Abierto | Al dar el alta, la placa mueve el fichero de pesos de `/weight_active` a `/weight_archive` (`baby_store.cpp`). Comprobado | Por valorar: qué pasa con el historial de pesos si falta la alimentación justo entonces |
| littlefs 2.11.3 | Tras un error de lectura de la memoria flash: datos perdidos o cambiados sin aviso (incidencias 1205, 1228 y 1229) | Abierto | Todo el uso del sistema de ficheros | Por valorar. Necesita un fallo de lectura de la flash, que no es un fallo de software. Los datos guardados (pesos, historial, tendencia) no entran en el control térmico |
| littlefs 2.11.3 | Un fichero que se deja abierto y se sincroniza a menudo compacta en cada sincronización y gasta la flash (incidencia 1247) | Abierto | Ni la pantalla (`disp_fs.cpp`) ni la placa (`baby_store.cpp`) dejan ficheros abiertos: abren, escriben y cierran en cada operación. Comprobado | No le toca |
| `esp_littlefs` | «Sin espacio» con espacio libre, y vigilante, con el sistema casi lleno (incidencia 240) | Abierto | Registros circulares en particiones mucho mayores que los datos | Por valorar: confirmar que nunca se acerca al lleno |
| `espressif/mqtt` 1.1.0 | La parada del cliente puede quedarse esperando si coincide con una reconexión | 1.2.0 | DC para y destruye el cliente cada vez que rehace la conexión (`stopClient` en `tb_client.cpp`) | Entra con la 1.2.0 (apartado 7.6). Leído el cambio: la petición de parada despierta ahora a la tarea del cliente si está esperando para reconectar. La parada sigue esperando sin plazo a que esa tarea termine, y la tarea de DC que la pide sigue sin estar bajo el vigilante de tareas: un bloqueo en otro punto dejaría el equipo sin telemetría, sin reinicio |
| `espressif/mqtt` 1.1.0 y 1.2.0 | Un mensaje que se queda a medias de leer corta la conexión o se da por bueno (incidencias 350 y 356) | Sin arreglo confirmado: no figura en el registro de cambios de la 1.2.0 | DC pide los trozos de la actualización de 512 bytes con un búfer de 1024 bytes, y descarta todo mensaje que no llegue entero | Por valorar en la prueba por 2G, que es donde los mensajes llegan a trozos |
| `espressif/mqtt` 1.1.0 y 1.2.0 | Destruir el cliente justo después de arrancarlo usa memoria ya liberada (incidencia 354) | Abierto: no figura en el registro de cambios de la 1.2.0 | Ver la fila de la parada | Por valorar con la misma lectura |
| `espressif/esp_modem` 2.1.0 | Doble liberación al cambiar de modo con ruido en la UART (incidencia 1116, vista con ESP-IDF 6.0.1 en un ESP32-S3) | Se cree arreglado en 2.1.0; sin confirmar para el modo multiplexado | DC usa el modo multiplexado (CMUX) y cambia de modo en cada conexión (`modem_manager.cpp`). Comprobado | Por valorar en la prueba por 2G |
| `espressif/esp_modem` 2.1.0 | Puntero nulo al recuperar el enlace en modo multiplexado (arreglo `69194e4`) | Sin publicar | Modo multiplexado | Por valorar: ver si DC llega a esa función |
| `espressif/esp_modem` 2.1.0 | Tras perder la conexión no vuelve a conectar sin reiniciar el módem (incidencias 723 y 910) | Abierto | DC lleva su propia máquina de estados del módem y lo reinicia | Por valorar en la prueba por 2G |
| ESP-IDF 6.0.1 | El almacén de certificados pierde memoria en cada conexión TLS y rechaza algunas cadenas válidas (informe de un tercero, no de Espressif) | 6.0.3 | DC usa el almacén de certificados en todas sus conexiones cifradas. Comprobado. Los dos fallos dependen de opciones de configuración que DC tiene apagadas | No le toca, y entra con la 6.0.3. Leído el cambio: lo que cambia en la comprobación sólo actúa con la verificación de firma cruzada, que DC tiene apagada; la lista de certificados raíz es la misma. Ojo: la 6.0.3 enciende esa opción por defecto y DC la deja apagada por escrito (PRB-144) |
| ESP-IDF 6.0.1 | Fallos de envío por WiFi con los búferes en la PSRAM | 6.0.3 | Las dos placas ponen esos búferes en la PSRAM (`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`). Comprobado | Entra con la 6.0.3. El arreglo está en las bibliotecas de WiFi, que no tienen código fuente: no se puede leer. Por comprobar en el banco |
| ESP-IDF 6.0.1 | Panel RGB: un cambio de enlace del DMA que no hacía efecto y una comprobación de límites | 6.0.3 | La pantalla | No le toca. Leído el cambio: el aviso de cambio de enlace sólo existe en chips con otro tipo de DMA, no en el ESP32-S3. Las funciones que arrancan y reinician el panel son las mismas en las dos versiones, así que el desplazamiento de la imagen ni mejora ni empeora por esto |
| ESP-IDF 6.0.3 | Panel RGB: recuperación del búfer intermedio y resincronización al reiniciar el DMA | Sin publicar (rama `release/v6.0`) | La pantalla, por lo mismo | Por valorar |
| ESP-IDF 6.0.1 | I2C: cerrojo que se queda tomado, cesión que falta en la interrupción, secuencia de reinicio del bus | 6.0.3 | Todos los sensores de la placa y el panel táctil, el reloj y el STC8 de la pantalla | Entra con la 6.0.3. Leído el cambio: las lecturas sin error no cambian; cambia el orden de la recuperación del bus tras un error. Por probar en el banco con un fallo provocado (un sensor desenchufado en marcha) |
| ESP-IDF 6.0.3 | I2C: cálculo del tiempo de espera, interrupciones viejas, carrera en la lectura | Sin publicar | Lo mismo | Por valorar |
| ESP-IDF 6.0.3 | UART: `uart_write_bytes` se queda bloqueada con el búfer de salida lleno | Sin publicar | El enlace entre placa y pantalla (3 usos) | Por valorar: la tarea del enlace está bajo el vigilante en los dos lados |
| ESP-IDF 6.0.1 | NVS: limpieza de un dato binario cuando no queda sitio | 6.0.3 | DC guarda como dato binario los valores con decimales de la configuración (consignas, calibración), el historial de alarmas y datos de los perfiles de bebé (`setBlob` en `nvs_kv_store.cpp`). Comprobado | Entra con la 6.0.3. Leído el cambio: al fallar la escritura de un dato binario ya sólo se borran los trozos de la versión nueva; antes podía borrar el valor anterior. El formato guardado no cambia: una unidad conserva su configuración al actualizar y al volver atrás |
| ESP-IDF 6.0.3 | NVS: versión de un dato binario tras una actualización interrumpida | Sin publicar | Lo mismo | Por valorar |
| ESP-IDF 6.0.1 | La comprobación de una firma RSA puede fallar por un tamaño mal guardado | 6.0.3 | La firma de las imágenes de actualización | Entra con la 6.0.3. El efecto sería rechazar una imagen buena, no aceptar una mala. El formato de la firma no cambia. Por probar en el banco: una actualización firmada de la 6.0.1 a la 6.0.3 y la vuelta, y el rechazo de una firma mala |
| ESP-IDF 6.0.1 | PSRAM: posible bloqueo en el arranque; vigilante de interrupciones con PSRAM | 6.0.3 | Las dos placas llevan PSRAM | Entra con la 6.0.3: la caché se suspende mientras se cambia la velocidad del bus de la memoria en el arranque. Además la 6.0.3 sube el vigilante de interrupciones por defecto de 300 ms a 800 ms en las placas con PSRAM. DC no lo tenía fijado (esta fila decía lo contrario: era el valor por defecto); ahora lo deja en 300 ms por escrito (PRB-144). Por probar: arranques repetidos de las dos placas |
| ESP32-S3 (errata LCD-239) | Con el reloj de píxel igual al reloj de origen (divisor 1) la salida RGB falla | Se evita no usando ese divisor | La pantalla pide 20 MHz de reloj de píxel (`DISPLAY_FREQ_WRITE`) a la fuente por defecto, mucho más rápida: el divisor no es 1 | No le toca. Por confirmar en el controlador de ESP-IDF qué divisor programa |
| ESP32-S3 (errata CACHE-126) | Dato erróneo al volcar la caché | ESP-IDF lo evita solo | Las dos placas | Sin acción |

Fallos publicados que **no** le tocan, con el motivo comprobado en la configuración: todo lo de MQTT 5 (DC usa 3.1.1), lo de la cola de salida del cliente MQTT (DC publica directamente), lo de TLS 1.3 (apagado), el fallo de `esp_littlefs` con la flash cifrada (no se cifra), la actualización por el enlace del módem (DC sólo actualiza por WiFi), los decodificadores de imagen y la carga de tipos de letra de LVGL (apagados o sin usar), y Bluetooth, Thread, ESP-NOW, TEE y WPS (sin usar).

### 7.3 Qué se desprende

1. **ESP-IDF 6.0.3.** DC estaba dos versiones de corrección por detrás, y varias correcciones caen en lo que DC usa: TLS, NVS, I2C, WiFi con PSRAM y el arranque con PSRAM. Decidido el 2026-12-28 (PRB-141): DC pasa a la 6.0.3 antes de las pruebas de banco que quedan. Cambia las dos imágenes enteras; lo que hay que repetir está en el apartado 7.5.
2. **`espressif/mqtt` 1.2.0.** Mismo caso, de menor tamaño. Hecho el 2026-12-30 (placa base 0.4.5; apartado 7.6).
3. **LVGL 8.4.0.** La serie no recibe versiones. Los arreglos pendientes hay que valorarlos uno a uno y, si alguno importa, evitarlo desde el código propio, como PRB-140.
4. **Lo que se prueba poco coincide con lo que más fallos abiertos tiene**: el envío por 2G y la conexión cifrada. Las dos pruebas están pendientes.

### 7.4 Límites de esta pasada

- Las páginas se leyeron a través de un resumen automático y varias listas largas salieron cortadas. Antes de apoyarse en una fila hay que abrir su fuente.
- Las notas oficiales de las versiones 6.0.1, 6.0.2 y 6.0.3 de ESP-IDF no se pudieron leer: las filas de ESP-IDF salieron de los títulos de los cambios por componente, no del registro oficial. El 2026-12-29 se comparó además el código de la 6.0.1 con el de la 6.0.3 en los componentes que DC usa (apartado 7.5); lo que esa comparación confirma o corrige está anotado en cada fila.
- En casi ningún fallo abierto se ha comprobado que la versión exacta de DC lo tenga: se da lo que dice quien lo comunicó. La excepción es PRB-140.
- No se han mirado las bases de datos NVD y OSV elemento por elemento, ni FreeRTOS, picolibc y las bibliotecas del compilador.
- No se ha mirado `incunest_afe4490`: sus fallos conocidos están en su propio repositorio.
- Falta lo que pide el apartado 7.1.3 de verdad: decidir, fallo a fallo, si puede contribuir a una situación peligrosa, y dejarlo en el expediente de riesgos, que no existe todavía.

### 7.5 Paso a ESP-IDF 6.0.3 (2026-12-29)

Qué se hizo: instalar la 6.0.3 junto a la 6.0.1, compilar las dos placas desde cero, pasar las pruebas de PC y comparar el código de las dos versiones en los componentes que DC usa. La comparación la hizo una lectura automática en tres partes (controladores de periféricos, sistema y red), y lo que importa de ella se contrastó después a mano en el código. Placa base 0.4.2 y pantalla 0.3.2: el código propio no cambia, salvo tres comentarios y la configuración fijada.

**Lo que no cambia**

- El compilador: la 6.0.3 pide la misma distribución, `esp-15.2.0_20251204`.
- FreeRTOS: núcleo, tic y planificador sin cambios de comportamiento. lwIP sigue en 2.2.0 de desarrollo, con otro commit.
- Las tablas de particiones, el formato de la imagen, el de los datos de arranque (`otadata`) y el de NVS. Una placa puede pasar de una versión a otra y volver sin perder su configuración.
- El vigilante de tareas (`task_wdt.c` es el mismo fichero) y la lectura del volcado guardado (`core_dump_flash.c`, el mismo fichero).
- El arranque y el reinicio del panel RGB, el envío y la recepción por la UART, y el PWM (LEDC): mismas funciones.
- La lista de certificados raíz del almacén.

**Lo que cambia y se ha fijado para que no cambie sin decidirlo**

Kconfig no avisa cuando una versión nueva cambia un valor por defecto. Se generó la configuración de las dos placas con cada versión, partiendo sólo de `sdkconfig.defaults`, y se compararon: cambiaban dos valores, y un equipo de desarrollo con un `sdkconfig` antiguo habría conservado los viejos mientras la CI tomaba los nuevos. Los dos quedan escritos en `sdkconfig.defaults` de las dos placas, con el valor con el que se ha probado todo hasta hoy. Cambiarlos es una decisión aparte (PRB-144).

| Opción | Hasta la 6.0.1 | Por defecto en la 6.0.3 | En DC |
| --- | --- | --- | --- |
| `CONFIG_ESP_INT_WDT_TIMEOUT_MS` (vigilante de interrupciones) | 300 ms | 800 ms en placas con PSRAM | 300 ms |
| `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_CROSS_SIGNED_VERIFY` (firma cruzada en el almacén de certificados) | Apagada | Encendida | Apagada |

Opciones nuevas de la 6.0.3 que entran con su valor por defecto: `CONFIG_ESP_HTTP_CLIENT_STRICT_HEADER_BUFFER` (el cliente HTTP da error si una cabecera no cabe en su búfer, en vez de cortarla; sólo en la placa base), `CONFIG_HTTPD_ENABLE_EVENTS`, `CONFIG_ESP_PHY_ENABLE_VERSION_PRINT` (una línea más en el registro) y dos del modo de reposo, sin efecto porque DC no lo usa.

**Lo que cambia de verdad en las imágenes**

| Parte | Qué cambia | Qué hay que mirar |
| --- | --- | --- |
| Mbed TLS | De la 4.0.0 a la 4.1.1 (TF-PSA-Crypto, de la 1.0.0 a la 1.1.1). No se ha comparado su código | Todas las conexiones cifradas y la comprobación de la firma de una imagen |
| Aceleración de cifrado por hardware (AES, SHA, RSA) | Comprobaciones de tamaños y de estado, y limpieza de memoria. Ver PRB-141 | Lo mismo: está en cada mensaje cifrado |
| Bibliotecas de WiFi y de radio | Todas cambian, sin código fuente. La autenticación WPA2 usa otro cálculo de la clave | Asociación WiFi, reconexiones y pérdida del punto de acceso |
| Reserva de memoria interna (32 kB, `CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL`) | Las reservas normales pueden usarla cuando se acaba el resto de la memoria interna; antes era sólo para quien la pedía expresamente | La memoria interna libre y su mínimo en las dos placas. Las cifras de memoria que se envían a ThingsBoard (`free_heap`, `min_free_heap`) pueden dar otro valor con el mismo uso real |
| lwIP (adaptación de Espressif) | Sus colas y semáforos pasan a memoria interna reservada de antemano | Lo mismo |
| I2C | Orden de la recuperación del bus tras un error | Un sensor desenchufado en marcha |
| Arranque con PSRAM | La caché se suspende al cambiar la velocidad del bus | Arranques repetidos |
| Servidor HTTP del banco | Más estricto con cabeceras largas o mal formadas | Autenticación y `/update` del banco |
| NVS, comprobación de la imagen, volcado de fallos | Arreglos en caminos de error | Una actualización completa y un fallo provocado con su informe |

**Qué pruebas del banco hay que repetir.** Todas las que dependen de lo anterior: arranque en frío y reinicios, enlace entre placa y pantalla, sensores, PWM de calefactor, ventilador, lámpara y zumbador, alarmas, WiFi, conexión con ThingsBoard, actualización firmada con vuelta atrás, informe de fallos, y la estabilidad de la imagen de la pantalla. La prueba larga se repite con la 6.0.3.

**Primeras medidas en el banco (2026-12-29).** Placa V19 del banco y su pantalla, actualizadas por WiFi de la 6.0.1 a la 6.0.3 (placa base 0.4.2, pantalla 0.3.2). Sólo cambia la aplicación: el cargador de arranque de las dos sigue siendo el de la 6.0.1. Todo apagado, sin terapia.

| Qué | Con la 6.0.1 | Con la 6.0.3 |
| --- | --- | --- |
| Actualización firmada por WiFi | — | Aceptada dos veces: hecha por el código de la 6.0.1 y, después, por el de la 6.0.3. La imagen nueva se da por buena entre 4,3 s y 4,5 s después de arrancar, al llegar a la red |
| Imagen sin firmar, e imagen firmada con un bit cambiado | — | Rechazadas las dos; la placa sigue con la que tenía |
| Configuración guardada (NVS) y perfiles | — | Conservados en las dos placas tras las dos actualizaciones: número de serie, idioma, modo, consignas, cortes, horas de uso, perfiles de bebé, y el histórico de la pantalla |
| Placa base, memoria interna libre | 46,9 kB a 58,0 kB (7,5 h) | 46,3 kB a 57,2 kB (15 min) |
| Placa base, mayor bloque libre | 23,6 kB a 27,6 kB | 31,7 kB |
| Placa base, mínimo de memoria interna | 45,3 kB a 46,4 kB | 39,8 kB a 40,1 kB. **No se pueden comparar:** ver abajo |
| Memoria interna que gasta una petición cifrada (TLS) | 8,0 kB | 16,2 kB |
| Pantalla, memoria interna libre | 49,1 kB a 49,3 kB | 48,2 kB a 48,6 kB |
| Pantalla, interrupciones de imagen que llegan tarde | 0,29 % (6,4 h) | 0,32 % (15 min) |
| Pantalla, imagen desplazada o transferencia rehecha desde cero | 0 | 0 |
| Enlace entre placa y pantalla, líneas mal formadas | 0 nuevas | 0 |
| Lecturas fallidas de la sonda de piel y del sensor de aire | 0 y 1 (3 min) | 0 y 1 (15 min) |
| WiFi (WPA2), hora por red, huso horario por HTTPS, módem 2G en línea | Bien | Bien |
| ThingsBoard por el puerto cifrado | No contesta (PRB-109) | Igual |
| Servidor de banco sin credenciales o con credenciales malas | — | Rechazado (401) en las dos placas |

Tres cosas que salen de estas medidas (PRB-145):

- **El mínimo de memoria interna ya no significa lo mismo.** En la 6.0.3 la reserva de 32 kB no entra en la cuenta del mínimo (`heap_caps_init.c` pone a cero el mínimo de las regiones que se añaden después del arranque): nada más arrancar, el mínimo es 32 031 bytes menor que la memoria libre en las dos placas, y con la 6.0.1 era igual a ella. La cifra de la 6.0.3 es una cota inferior del mínimo real. Toca a `min_free_heap` de la telemetría y a cualquier umbral que se ponga sobre él. La memoria libre sí se cuenta igual en las dos versiones, y da lo mismo.
- **Una conexión cifrada gasta el doble de memoria interna** (16,2 kB frente a 8,0 kB, medido en la petición del huso horario). Cabe, pero es margen que se pierde mientras dura la negociación.
- **El paso «memoria» del test de hardware pide 40 kB libres.** En reposo hay de 46 kB a 57 kB. Durante la subida de una imagen por WiFi la memoria libre bajó a 42,0 kB. No hay cifra de la 6.0.1 en esa misma situación. Medido después en el test completo (más abajo): el paso leyó 47 kB y pasó, pero repetido tres veces mientras la placa intentaba la conexión cifrada con ThingsBoard falló las tres («heap 36KB»). Es el hallazgo PRB-146, y no parece de la 6.0.3: la noche en reposo con la 6.0.1 la memoria libre iba de 46,9 kB a 58,0 kB, casi lo mismo que ahora; con la 6.0.1 no se ha repetido el paso.

El primer barrido del bus I2C tras arrancar dio direcciones de más en las dos versiones (0x0C con la 6.0.1; 0x19 y 0x69, y en otro arranque 0x3C, con la 6.0.3); los siguientes, las cuatro esperadas (398 barridos seguidos en la noche de abajo). Es sólo el barrido de diagnóstico, no las lecturas. Por mirar, junto con PRB-147 (más abajo).

**Una noche en reposo con la 6.0.3 (2026-12-29, 6 h 47 min).** Las mismas dos placas, todo apagado, sin tocar nada: una lectura del estado de cada placa por minuto, 400 lecturas. La noche equivalente con la 6.0.1 es la del 2026-12-27 (449 lecturas, 7,5 h).

| Qué | Con la 6.0.1 (7,5 h) | Con la 6.0.3 (6 h 47 min) |
| --- | --- | --- |
| Reinicios, alarmas, informes de fallo | 0, 0, 0 | 0, 0, 0 |
| Lecturas sin respuesta | 0 | 0 de la pantalla; 1 de la placa base, que no es de la placa: el PC no encontró su dirección en esa lectura, y el tiempo de marcha de la placa siguió sin salto |
| Placa base, memoria interna libre | 46,9 kB a 58,0 kB | 46,0 kB a 56,9 kB |
| Placa base, mayor bloque libre | 27,6 kB al empezar, 26,6 kB al acabar | 31,7 kB toda la noche |
| Placa base, mínimo de memoria interna | 46,4 kB al empezar, 45,7 kB al acabar | 39,8 kB toda la noche (no comparable, ver arriba) |
| Placa base, mínimo de PSRAM | — | 1 924 452 bytes toda la noche |
| Memoria interna de una petición cifrada (TLS) | 8,0 kB | 16,0 kB, sin crecer |
| Pila libre de la tarea de ThingsBoard | 3668 bytes | De 3704 bytes a 3448 bytes en los primeros 48 min; sin cambio después |
| Pantalla, memoria interna libre y su mínimo | — | 48,2 kB y 31,6 kB toda la noche |
| Pantalla, interrupciones de imagen que llegan tarde | 0,29 % (6,4 h) | 0,26 % (3077 de 1 172 599 cuadros); la peor, 400 µs tarde |
| Pantalla, imagen desplazada o transferencia rehecha desde cero | 0 | 0 |
| Enlace, líneas mal formadas o demasiado largas, desbordamientos | 0 nuevas | 0 en 110 235 líneas recibidas por la pantalla; 0 en la placa base |
| Lecturas fallidas de la sonda de piel | — | 1 de 122 832 |
| Lecturas fallidas del sensor de aire | — | 0 de 24 567 |
| Corrientes de calefactor, ventilador y lámpara | 0,0 A | 0,0 A |
| Alimentación | — | 12,06 V; 0,26 A a 0,28 A |
| WiFi | — | 1 asociación, 0 caídas, de −33 dBm a −32 dBm |
| Módem 2G | — | En línea toda la noche, 0 caídas |
| ThingsBoard por el puerto cifrado | No contesta (PRB-109) | Igual: un intento cada 41 s, toda la noche |
| Estado de la sonda de pulsioximetría | Cambió 7 veces entre 4 y 1 | 4 toda la noche |

No sale nada nuevo. La memoria no baja con las horas: ni la libre, ni el mínimo, ni el mayor bloque, y la pila de la tarea de ThingsBoard se queda quieta tras la primera hora. El fallo suelto de la sonda de piel (hacia las 02:30) no dejó rastro: el registro de la placa ya no lo guardaba por la mañana. Que la sonda de pulsioximetría no cambiase de estado esta noche y sí la del 2026-12-27 no se puede achacar a la versión: no se ha buscado la causa de aquellos cambios ni se sabe si la sonda estaba colocada igual las dos noches. Las 24 peticiones de reinicio de la transferencia de imagen que cuenta la pantalla son las que hace ella misma al escribir su histórico en la flash.

Es una noche en reposo: no sustituye a la prueba larga con terapia.

**El arreglo de PRB-140 en el banco (2026-12-29, pantalla 0.3.2).** La gráfica de peso se abre desde MENU, REGISTERED BABIES, tocando la tarjeta de un bebé; esa pantalla no actúa sobre la terapia. Con toques simulados y dos bebés de prueba (uno con una pesada, otro con dos):

- 90 aperturas por la mañana: la gráfica se dibuja igual en la 2.ª y en la 30.ª, y hay 30 aperturas seguidas sin que cambie la PSRAM libre de la pantalla. En toda esa sesión (menús, desbloqueos, capturas y unas 450 peticiones al servidor de banco) la PSRAM libre quedó 304 bytes por debajo, en escalones sueltos.
- Prueba de control por la noche, en una sola tanda: 60 aperturas del menú, 30 de la lista de bebés sin gráfica, 30 con gráfica y otras 30 sin ella. La PSRAM libre en la pantalla principal fue 4 665 496 bytes antes, entre tanda y tanda y al final: 0 bytes de diferencia.

El arreglo funciona: abrir la gráfica no gasta memoria. Los 304 bytes de la mañana no son de la gráfica, ni de la lista, ni del menú; no se ha buscado de qué son, y no se repitieron en la prueba de control. Durante la noche en reposo esa cifra tampoco bajó.

**El test de hardware completo con la 6.0.3 (2026-12-29).** Lanzado desde la pantalla (SETTINGS, MAINTENANCE, HARDWARE TEST), con la placa alimentada por J9 a 12,06 V. Resultado: 20 pasos bien, 0 fallos, 2 avisos y 7 saltados, en 84 s (60 s de ellos esperando la respuesta a la pregunta del zumbador).

| Paso | Resultado |
| --- | --- |
| Información del sistema | Bien: 47 kB de memoria interna libre (pide 40 kB; ver PRB-146 abajo) |
| Medida de corriente (INA3221) y cargador (BQ25730) | Bien: contestan |
| Sonda de piel y sensor de ambiente | Bien: 27,5 °C; 23,8 °C y 46 % |
| Enlace con la pantalla | Bien |
| Módem 2G, SIM y red 2G | Bien: SIM lista, con datos |
| Activación de la SIM | Bien: ya estaba activa (la consulta contesta 200 y no se cambia nada) |
| Señal 2G | Saltado: hay WiFi |
| WiFi | Bien: −34 dBm |
| ThingsBoard | Bien: con credenciales, conectando (el puerto cifrado sigue sin contestar, PRB-109) |
| Hora, NVS y LittleFS | Bien: 264 de 630 entradas; 28 kB de 2688 kB |
| Consumo en reposo | Bien: 0,28 A |
| Actuadores | Bien: ventilador 0,07 A; calefactor 2,43 A a ciclo 102 de 255 (40 %) durante 4 s; lámpara 0,12 A a ciclo 26 de 255 durante 3 s |
| Vueltas del ventilador | Bien: 3715 rpm |
| Humidificador | Bien: 0,16 A más durante 3 s |
| Zumbador | Aviso: nadie contestó en 60 s a la pregunta de la pantalla; sin confirmar que sonase |
| AFE4490 por SPI | Bien: 26 muestras en 0,5 s |
| Sonda de pulsioximetría | Aviso: sin dedo o sin sonda |
| Fuente de alimentación y SensorBoard (estado, puerta, cámara, ambiente, luz) | Saltados: no están en DC |

Visto desde el PC, con una lectura del estado cada 0,6 s: pico de 2,46 A en el calefactor y de 2,78 A en la entrada, ninguna alarma, ningún reinicio, y todo a 0,0 A al acabar. La memoria interna libre bajó hasta 37,5 kB durante el test (su tarea ocupa 8 kB de pila, y coincidió un intento de conexión cifrada), el mayor bloque libre a 23,6 kB, y el mínimo que cuenta la 6.0.3 pasó de 39,8 kB a 31,6 kB; al acabar, memoria libre y mayor bloque volvieron a 56,8 kB y 31,7 kB.

**PRB-146: el paso de memoria falla si coincide con una conexión cifrada.** El paso «información del sistema» lee la memoria interna libre con la tarea del test ya creada (8 kB de pila) y pide 40 kB. Mientras la placa negocia una conexión cifrada la memoria libre en reposo es de 46 kB, y el paso lee 36 kB: repetido tres veces en ese momento (el paso solo, que no enciende nada), falló las tres. Hoy eso pasa más o menos la cuarta parte del tiempo, porque ThingsBoard no contesta (PRB-109) y la placa lo reintenta cada 41 s con un intento de 11 s. Sin comprobar: qué pasa con ThingsBoard conectado por el puerto cifrado, que es el estado normal de un equipo y mantiene esa memoria ocupada. Propuesta: leer la memoria antes de crear la tarea del test, que es consumo del propio test; da 46 kB en el peor momento medido.

**Arreglado en la placa base 0.4.3 (2026-12-30).** El paso juzga la memoria leída al pedir el test, antes de crear su tarea (DIF-230). En el banco, con el paso lanzado solo en el momento en que la memoria libre baja de 47,5 kB (un intento de conexión cifrada en marcha): con la 0.4.2, 3 de 3 fallan («heap 36KB», con 46,1 kB libres un instante antes); con la 0.4.3, grabada por WiFi, 5 de 5 pasan («heap 44KB» y «heap 45KB») y 2 de 2 en reposo («heap 55KB»). El umbral de 40 kB no cambia. Sigue sin comprobar con ThingsBoard conectado por el puerto cifrado: ahí la memoria queda ocupada todo el tiempo y el margen sobre los 40 kB será de unos 5 kB.

**Alarmas con la 6.0.3 (2026-12-29).** Con todo apagado, la pantalla bloqueada y una persona delante escuchando:

| Alarma | Cómo se provocó | Prioridad | En la pantalla | Al quitar la causa |
| --- | --- | --- | --- | --- |
| 24, el cargador no contesta | Forzada (`force=24` en `POST /debug/sim`) | Baja | Banda azul, «! CHARGER FAULT» | Se retira sola |
| 26, terapia interrumpida | Forzada | Media | Banda amarilla, «!! THERAPY INTERRUPTED» | Se queda enclavada; se retira al pulsar ACKNOWLEDGE en la banda |
| 3, fallo del sensor de aire | Lectura fingida para el detector: el sensor deja de dar lecturas (`air=fail`) | Alta | Banda roja, «!!! AIR SENSOR FAULT» | Se retira sola al volver las lecturas |

- La alarma 3 saltó unos 6 s después de cortar las lecturas (lectura del estado cada 0,8 s), y la placa marcó que cortaría el calefactor, que estaba apagado.
- Silencio: al pulsar SILENCE en la banda, la placa paró el audio 600 s, la banda pasó a «AUDIO PAUSED 9:55» y el botón a RESUME. Al retirarse la alarma el silencio se borró.
- La pantalla siguió cada cambio con la misma cuenta y las mismas máscaras que la placa.
- Sonido: repetidas después una a una, 10 s cada una. Juicio de quien escuchaba: las tres suenan, y con un ritmo distinto cada una. Sin medir los tiempos de los pulsos (la lectura por WiFi es demasiado lenta para verlos).

**Arranque en frío con la 6.0.3 (2026-12-29).** Tres arranques, cortando a mano la alimentación de J9, con una persona delante. En los tres el ESP32-S3 vio un encendido (motivo de arranque 1), no restauró ningún estado e hizo las dos pruebas de arranque:

| Qué | Primero | Segundo | Tercero | Con la 6.0.1 (2026-12-26) |
| --- | --- | --- | --- | --- |
| Tiempo sin alimentación | Unos 3 s (menos de 4,5 s medidos) | Unos 20 s (23 s sin responder) | Alrededor de 1 s (menos de 1,6 s sin responder) | 12,4 s |
| Prueba de arranque del ventilador | 6,8 s; 0,073 A; 3705 rpm; pasa | 0,067 A; 3718 rpm; pasa | 0,065 A; 3706 rpm; pasa | 6,8 s; 0,070 A; 3729 rpm |
| Prueba de arranque del calefactor | 2,80 s al 100 %; 6,56 A; pasa | 2,80 s; 6,58 A; pasa | 2,80 s; 6,50 A; pasa | 2,78 s; 6,80 A |
| Fin de la secuencia | 11,3 s tras el encendido | 11,3 s | 11,3 s | 11,4 s |
| Primera consulta del estado (con barrido del bus I2C) | A los 4 s, durante la prueba del ventilador | A los 93 s | A los 93 s | — |
| Barridos del bus I2C después | 16 direcciones o más, falsas, en los dos buses | Las 4 esperadas; en J14, 0x6A de más en el primero | Las 4 esperadas y la de J14 | — |
| Lecturas fallidas de sensores | 33 de 548 del aire y 4 de 2738 de la piel, en 9 min | 0 de 160 y 0 de 799 | 0 de 160 y 0 de 798 | — |
| Alarmas | La 3 (fallo del sensor de aire), 5 veces, de 1 s a 5 s cada una | Ninguna | Ninguna | Ninguna |

Sólo del primero hay corrientes leídas por WiFi durante las pruebas (una lectura cada 0,5 s): la tensión bajó de 12,06 V a 11,80 V, la corriente total llegó a 6,68 A, y tras apagar el calefactor la lectura bajó de 3,0 A en unos 0,5 s y llegó a cero en unos 2,5 s, como el 2026-12-26. Después, en los tres: todo apagado, sin bloqueo del calefactor y el enlace con la pantalla vivo. La pantalla también arranca de cero (se alimenta de la placa) y deja 1 línea mal formada al empezar.

**PRB-147: tras el primer arranque el bus I2C quedó mal mientras duró ese arranque.** El barrido de diagnóstico, que sólo existe con el servidor de banco y se hace al pedir el estado (uno por minuto como mucho), daba direcciones falsas en los dos buses, distintas cada vez, y el registro anotaba esperas agotadas («probe device timeout»). Cada barrido dejaba el bus ocupado unos segundos, el sensor de aire se quedaba sin lecturas y saltaba la alarma 3, de verdad y con sonido; una vez el cargador dejó de contestar medio segundo. Entre barridos las lecturas iban bien. No se sabe la causa. En los otros dos arranques, uno con un corte más largo y otro con uno más corto, no se pidió el estado hasta los 93 s y no pasó nada: lo que queda como sospechoso es el barrido pedido a los 4 s, con la placa todavía arrancando, pero no se ha repetido esa combinación para confirmarlo. Si es eso, no toca al equipo, que no hace barridos; aun así, que una consulta de diagnóstico pueda hacer saltar una alarma real en el banco hay que quitarlo.

**PRB-147, 2026-12-30: no era el barrido pedido pronto, y sí toca al equipo.** La sospecha de arriba era errónea. Con la placa base 0.4.3 recién grabada por WiFi (reinicio por software, sin arranque en frío) la alarma 3 saltó de verdad cuatro veces en 9 min, la cuarta sin ninguna consulta de diagnóstico en marcha. Lo medido después, con la lectura de aire oculta a las alarmas por el simulador de banco para que no sonara:

- Las lecturas de aire fallaban en rachas de exactamente 10 lecturas (10 s; la alarma salta a los 5 s sin lectura válida): 4 rachas en 240 s. Empezaban y acababan en la lectura en la que la placa vuelve a buscar los STS35 que faltan, cosa que hace cada 10 lecturas desde el 2026-12-26 (PRB-127). Los barridos de diagnóstico de ese rato no coincidían con ninguna.
- Con un registro nuevo de por qué falla una lectura: falla el primer paso, despertar el SHTC3, con el error 0x108 del controlador I2C de ESP-IDF («respuesta no válida»), en la lectura que sigue a la búsqueda. En un arranque de los buenos falla sólo esa lectura (1 de 400); en uno de los malos, todas hasta la búsqueda siguiente.
- La búsqueda se hacía con el sondeo de direcciones del controlador (`i2c_master_probe`). Ese sondeo va siempre a 100 kHz aunque el bus vaya a 10 kHz, y da por presente todo lo que no sea una negativa expresa. Espressif tiene anotado un fallo del controlador (incidencia 19204 de `espressif/esp-idf`) por el que, tras una dirección que nadie contesta, puede quedar un aviso pendiente que la operación siguiente toma por suyo; su arreglo está en la rama `release/v6.0` y no en la 6.0.3. No se ha comprobado en esta placa que el mecanismo sea ése: lo medido es lo de arriba.
- El barrido de diagnóstico, hecho desde la tarea del servidor de banco mientras la tarea de sensores lee, da direcciones falsas en los dos buses en parte de los arranques, también pedido a los 90 s (2 de 4 reinicios seguidos), con «probe device timeout», «charger not answering» y lecturas de aire fallidas justo después. No es cosa de pedirlo pronto. El de la 6.0.1 del apartado anterior es lo mismo.
- En el bus principal había otro sondeo en marcha: el del sensor ambiente (SHT4x, dirección 0x44, que hoy no va montado), una vez por segundo.

**Arreglado en la placa base 0.4.4 (2026-12-30, DIF-231).** (1) Con la placa en marcha ya no se usa el sondeo del controlador: un sensor que falta se busca pidiéndole una medida, los STS35 cada 10 lecturas y el de ambiente cada 10 lecturas en vez de en cada una. (2) Una lectura de aire fallida se repite una vez tras reiniciar el bus de J14. (3) El barrido de diagnóstico se hace una sola vez, al arrancar, antes de que exista ninguna tarea que use los buses, y sólo en imágenes con servidor de banco. (4) El registro dice qué paso falló y cuántas lecturas duró el fallo.

Banco, reinicios por software (grabando por WiFi), cada uno vigilado 5 min con unas 2,7 consultas del estado por segundo y la lectura de aire oculta a las alarmas:

| Imagen | Reinicios | Lecturas de aire fallidas | Barrido | Otros |
|---|---|---|---|---|
| 0.4.3 | 1 (4 min vigilados) | 40 de 240, en 4 rachas de 10 | Limpio, uno por minuto | — |
| Con (1), (2) y (4), y un barrido único a los 90 s | 4 | 3 de 1200, las 3 seguidas y pegadas a un barrido malo; ninguna racha de 10 | Direcciones falsas en 2 de 4 | «charger not answering» en 2; una lectura salvada por el segundo intento; el sondeo del sensor ambiente agotó la espera 9 veces |
| 0.4.4 (todo) | 5 | 0 de 1500; ningún segundo intento | Limpio las 5 veces: 0x40, 0x41, 0x48 y 0x6B, y 0x70 en J14 | Ninguna línea de error del bus; de la sonda de piel, 1 lectura fallida de unas 7500 |

Vigilancia larga de la 0.4.4 (2026-12-30, de 02:32 a 08:33, un solo arranque por software, una consulta del estado por minuto y la lectura de aire oculta a las alarmas): 0 lecturas de aire fallidas de 21 672, 0 de la sonda de piel de 108 359, 0 alarmas, ninguna línea de error del bus en el registro de la placa, y el mínimo de memoria interna libre quieto en 35 728 bytes desde la primera media hora.

El mismo arranque siguió hasta las 14:40 (12 h 8 min de marcha): 0 lecturas de aire fallidas de 43 690 y 0 de la sonda de piel de 218 449. De las 09:52 a las 14:39 el banco estuvo sin punto de acceso WiFi (se apagó el del PC), así que nadie lo consultaba y la lectura de aire dejó de estar oculta a las alarmas hacia las 10:50 como muy tarde: en esas 3 h 50 min a la vista la alarma 3 no saltó (su última entrada en el historial de la placa es de la 01:16, antes de este arranque, con la 0.4.3). La placa reintentó unirse cada 30 s (567 intentos fallidos) y volvió sola al encender el punto de acceso; la pantalla también. Esto último se vio de paso, no sustituye a la prueba de pérdida y vuelta del WiFi de la lista de abajo.

Ese arranque llegó a 15 h (17:33): 0 lecturas de aire fallidas de 54 056 y 0 de la sonda de piel de 270 276, con la lectura otra vez a la vista de las alarmas desde las 15:35 y sin que saltara ninguna.

**Arranque en frío con la 0.4.4 (2026-12-30, 17:34, con Alex; un arranque):** alimentación quitada unos 10 s; motivo de reinicio 1 (encendido). Barrido del arranque limpio (0x40, 0x41, 0x48 y 0x6B, y 0x70 en J14). Pruebas de arranque pasadas: ventilador 0,074 A y 3723 rpm; calefactor 6,52 A, 2800 ms al 100 %, sin fallo. En los 5 min siguientes, con la lectura de aire a la vista de las alarmas y la placa consultada cada 2 s (135 consultas): 0 lecturas de aire fallidas de 302, 0 de la sonda de piel de 1510, 0 alarmas y ninguna línea de error del bus.

Ese arranque en frío siguió 17 h 39 min, hasta que se grabó la 0.4.6 (2026-12-31, 11:13): 0 lecturas de aire fallidas de 63 537 y 0 de la sonda de piel de 317 685, sin ocultar la lectura de aire a las alarmas, y ninguna alarma activa ni retenida al consultarla al final. Buena parte de ese tiempo el banco estuvo otra vez sin punto de acceso WiFi (apagado el del PC); al encenderlo, la placa y la pantalla volvieron solas en unos 20 s.

**Sin probar:** un STS35 o un sensor ambiente montados, y más de un arranque en frío (los fallos de la 0.4.3 no salían en todos los arranques). **Queda abierto:** el mecanismo exacto; y el fallo del controlador sigue ahí para cualquier transferencia que nadie conteste, como la búsqueda de un STS35 que falta, hasta que la línea 6.0 de ESP-IDF publique su arreglo.

**Sin probar todavía con la 6.0.3:** el cargador de arranque nuevo (pide grabar por cable), la pérdida y la vuelta del punto de acceso WiFi, un fallo de I2C provocado, el calefactor por encima del ciclo 102 de 255, las alarmas por su estímulo real, el informe tras un fallo provocado, los envíos por 2G y la prueba larga con terapia.

**Límites.** No se ha comparado el código de Mbed TLS ni el de lwIP (son repositorios aparte), ni se puede comparar el de las bibliotecas de WiFi. La comparación de los demás componentes es una lectura resumida, no una revisión línea a línea. El cargador de arranque de una placa sólo cambia si se graba por cable.

### 7.6 Paso a `espressif/mqtt` 1.2.0 (2026-12-30)

Placa base 0.4.5. La pantalla no usa este componente.

**Qué se ha comparado**, con las dos versiones del componente tal como las descarga el gestor de componentes (huellas `fb18bc3b` y `ffe3c286`):

- **Configuración.** El fichero de opciones del componente (`Kconfig`) es idéntico en las dos versiones: no aparece ni cambia ninguna opción.
- **Interfaz.** Lo que DC usa (crear, arrancar, parar y destruir el cliente; suscribirse; publicar; los avisos de conexión, desconexión, mensaje publicado, mensaje recibido y error) no cambia. La 1.2.0 añade un aviso nuevo por cada mensaje de mantenimiento de la conexión, que DC ignora (`onMqttEvent` no hace nada con un aviso que no conoce), y un estado «conectando» en una consulta que DC no usa.
- **Interior.** No es un cambio pequeño: la parte que compone y lee los mensajes se ha reorganizado en ficheros nuevos y `mqtt_client.c` cambia en unas 1800 líneas del listado de diferencias. No se ha leído línea a línea.
- **Arreglos que tocan a lo que DC usa.** La parada del cliente (fila del apartado 7.2), y correcciones de memoria en la lectura de lo que llega del servidor, que no se detallan aquí (PRB-141). El resto de los arreglos son de MQTT 5 y de la cola de salida, que DC no usa.

**Qué no arregla:** las incidencias 350, 356 y 354 del apartado 7.2 no figuran en su registro de cambios.

**Verificación.** La placa base compila sin avisos y las 113 pruebas de PC pasan; ninguna de ellas ejercita el cliente MQTT, que sólo se prueba en la placa. **En el banco (2026-12-31, placa base 0.4.6, grabada por WiFi):** la imagen arranca (reinicio por software, partición `app0`), pasa el plazo de 120 s de una imagen nueva sin volver atrás y sigue en marcha. El puerto cifrado del servidor sigue sin contestar al saludo de MQTT (PRB-109), así que lo que se ha visto es el camino del fallo: el cliente 1.2.0 abre la conexión TLS, no recibe respuesta, DC lo para y lo destruye y lo vuelve a crear, un intento cada 41 s más o menos. En 8 min 32 s de vigilancia (una consulta por minuto): ningún reinicio, ningún bloqueo, 0 alarmas; la memoria interna libre baja unos 11 kB durante cada intento y vuelve a 56 891 bytes, con el mínimo quieto en 40 636 bytes; la PSRAM libre vuelve a 1 989 924 bytes; la pila libre de la tarea de ThingsBoard no baja de 3560 bytes. La alarma 24 (fallo del cargador) no sale con el BQ25730 contestando, que es lo esperado tras el arreglo de PRB-148; el caso contrario, con el BQ25730 mudo, sólo está probado en el PC.

**Sin probar:** una conexión que llegue a establecerse y publique (pide MQTT sin cifrar mientras PRB-109 siga abierto, y eso necesita el sí de Alex), la parada del cliente con la conexión establecida, los envíos por 2G y una marcha larga con la 1.2.0 (la vigilancia se cortó a los 8 min 32 s porque el punto de acceso del PC volvió a apagarse).

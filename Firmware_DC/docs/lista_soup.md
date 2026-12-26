# IncuNest-DC: software de terceros (lista SOUP)

**Estado:** borrador del 2026-12-26, sin aprobar. Inventario hecho a partir del repositorio en el commit `5f5ba6e8` de la rama `incunest-dc` y de una compilación local de las dos placas.

SOUP (*Software Of Unknown Provenance*) es, en la IEC 62304, todo el software que entra en el producto y que no se ha desarrollado con el proceso del fabricante: bibliotecas, sistema operativo, pilas de red. La norma pide identificarlo con exactitud y, para la clase de seguridad C que propone [seguridad_software.md](seguridad_software.md), especificar qué se le exige y revisar sus fallos conocidos.

Este documento cubre lo primero, la identificación. El apartado 5 dice qué falta.

Los números de apartado citados son los de la IEC 62304:2006 con su modificación 1 de 2015. Están citados de memoria: hay que contrastarlos con el texto de la norma antes de aprobar el documento.

## 1. Cómo se fija cada versión

Ninguna versión es «la última»: todas están fijadas, y cambiar una es un cambio deliberado en el repositorio.

| Qué | Dónde se fija | Qué lo comprueba |
| --- | --- | --- |
| ESP-IDF | `main/idf_component.yml` de cada placa (`idf: "==6.0.1"`) | Con otra versión la compilación se detiene |
| Componentes gestionados | `main/idf_component.yml` (versión exacta) y `dependencies.lock` (versión y huella del contenido) | La CI falla si `dependencies.lock` cambia al compilar |
| Biblioteca de pulsioximetría | `main/idf_component.yml` de la placa base, por commit de git | El commit es inamovible; una etiqueta no lo sería |
| Compilador y herramientas de la CI | `.github/workflows/ci_incunest_dc.yml`, imagen `espressif/idf` fijada por su huella `sha256:efc19fae…17b587` | La imagen no puede cambiar sin cambiar la huella |
| Configuración de ESP-IDF | `sdkconfig.defaults` de cada placa (`sdkconfig` se genera y no se versiona) | La CI comprueba que lo pedido está en vigor |

## 2. Software de terceros que entra en las imágenes

La huella es el `component_hash` de `dependencies.lock`, abreviado a sus primeros 8 caracteres; el fichero tiene la huella entera.

| Elemento | Origen | Versión | Identificador | Licencia | Placa | Para qué se usa |
| --- | --- | --- | --- | --- | --- | --- |
| ESP-IDF | Espressif Systems | 6.0.1 | Etiqueta `v6.0.1` | Apache-2.0 y las de sus partes | Las dos | Arranque, sistema operativo, controladores del ESP32-S3, WiFi, red, memoria flash, actualización de la imagen. Ver el apartado 3 |
| `espressif/mqtt` (ESP-MQTT) | Espressif Systems | 1.1.0 | Huella `fb18bc3b` | Apache-2.0 | Placa base | Conexión con ThingsBoard |
| `espressif/esp_modem` | Espressif Systems | 2.1.0 | Huella `06abed97` | Apache-2.0 | Placa base | El módem SIM800C como enlace PPP (red 2G) |
| `joltwallet/littlefs` (esp_littlefs) | Brian Pugh; littlefs es de Arm | 1.23.4, con littlefs 2.11 | Huella `98b5f96b` | MIT; littlefs, BSD-3-Clause | Las dos | Sistema de ficheros: perfiles de bebé (placa base) y tendencia de 24 h (pantalla) |
| `bblanchon/arduinojson` (ArduinoJson) | Benoît Blanchon | 6.21.5 | Huella `46381293` | MIT | Las dos | Lectura y escritura de JSON. Es una biblioteca de cabeceras, no el entorno Arduino. Entra por `incunest_dc_logic` |
| `lvgl/lvgl` (LVGL) | LVGL Kft. | 8.4.0 | Huella `d7c1ac03` | MIT | Pantalla | Interfaz gráfica. Incluye sus tipos de letra Montserrat (licencia OFL 1.1) |
| `incunest_afe4490` | Medical Open World (repositorio propio) | 0.124.1 (etiqueta `v0.124b`) | Commit `88c41562b3e5f586863974d8ce567f03fbbcc21a` | MIT | Placa base | Pulsioximetría con el AFE4490: SpO2, pulso e índice de perfusión |
| Biblioteca de C++ y de apoyo del compilador (`libstdc++`, `libgcc`) | Proyecto GNU, distribución de Espressif | GCC 15.2.0 | `esp-15.2.0_20251204` | GPL-3.0 con excepción de biblioteca en tiempo de ejecución | Las dos | Se enlazan en la imagen |
| Código de la ROM del ESP32-S3 | Espressif Systems | El de la revisión del ESP32-S3 montado | Sin anotar | Propietario | Las dos | Primer arranque y rutinas de bajo nivel. Está en el silicio: no se elige ni se actualiza |

Sobre `incunest_afe4490`: es de la misma organización, pero se desarrolla en otro repositorio y sin este proceso, así que aquí se trata como software de terceros hasta que tenga su propia documentación. Se compila tal cual, sin copia ni parches.

## 3. Partes de ESP-IDF 6.0.1 que se enlazan

ESP-IDF es un conjunto de componentes. Estos son los de terceros que van dentro y entran en las imágenes; la versión es la que trae la etiqueta `v6.0.1`.

| Parte | Origen | Versión | Licencia | Placa | Para qué se usa |
| --- | --- | --- | --- | --- | --- |
| Núcleo de FreeRTOS | Amazon, con los cambios de Espressif para dos núcleos | V10.5.1 | MIT | Las dos | Tareas, colas, temporizadores |
| lwIP | Proyecto lwIP, rama de Espressif | 2.2.0 (rama de desarrollo) | BSD-3-Clause | Las dos | Pila TCP/IP |
| Mbed TLS, con TF-PSA-Crypto | Arm / Trusted Firmware | 4.0.0 y 1.0.0 | Apache-2.0 | Las dos | TLS con ThingsBoard, SHA-256 y comprobación de la firma RSA de las imágenes |
| picolibc | Keith Packard y otros | La de la distribución del compilador | BSD | Las dos | Biblioteca estándar de C (`CONFIG_LIBC_PICOLIBC`) |
| wpa_supplicant | Jouni Malinen, versión de Espressif | La de ESP-IDF 6.0.1 | BSD | Las dos | Autenticación WiFi |
| http_parser | Proyecto Node.js | 2.7 | MIT | Las dos | Análisis de HTTP del servidor de banco y del cliente HTTP |
| Bibliotecas de WiFi y de radio (`esp_wifi`, `esp_phy`, `esp_coex`) | Espressif Systems | Las de ESP-IDF 6.0.1 | Propietario; se distribuyen ya compiladas, sin código fuente | Las dos | Radio WiFi del ESP32-S3 |
| Cargador de arranque de segunda etapa | Espressif Systems | 6.0.1 | Apache-2.0 | Las dos | Elige la partición, comprueba la imagen y vuelve a la anterior si la nueva no arranca |

Componentes propios de Espressif que entran y cuentan como ESP-IDF 6.0.1: `nvs_flash` (configuración guardada), `spi_flash`, `app_update` (actualización), `esp_http_server`, `esp_http_client`, `esp-tls`, `tcp_transport`, `espcoredump` (volcado tras un fallo), `esp_lcd` (pantalla), y los controladores de GPIO, I2C, SPI, UART, LEDC (PWM) e I2S. La lista completa de cada imagen está en `build/project_description.json` tras compilar: 98 componentes en la placa base y 90 en la pantalla, contando los propios.

## 4. Lo que no es SOUP pero conviene tener a la vista

**Código propio que reproduce el de otros.** `components/incunest_dc_control/include/pid_v1.h` reescribe paso a paso la aritmética de Arduino-PID-Library 1.2.1 (Brett Beauregard, licencia MIT), porque las ganancias de los lazos se ajustaron con ella. Es código propio, con su prueba (`host_tests/test_dc_pid_v1`): no se enlaza la biblioteca original.

**Datos de terceros.** Los cuatro tipos de letra de las cifras (`Display_HMI/main/ui/assets/ui_font_vitals_*.c`) son glifos de Roboto Flex (The Roboto Flex Project Authors, licencia OFL 1.1), generados con `Firmware/Display_HMI/tools/gen_vitals_fonts.py`. No son código ejecutable.

**Software que está en el equipo y fuera de las imágenes.** El módem SIM800C lleva su propio firmware (SIMCom). No se graba ni se actualiza desde este proyecto, y su versión no está anotada.

**Herramientas.** No entran en el producto, pero pueden cambiar lo que sale de la compilación, y la IEC 62304 pide tenerlas controladas.

| Herramienta | Versión | Para qué |
| --- | --- | --- |
| Compilador `xtensa-esp-elf` (GCC) | 15.2.0, distribución `esp-15.2.0_20251204` | Compila las dos imágenes |
| CMake | 4.0.3 | Sistema de compilación |
| Ninja | 1.12.1 | Sistema de compilación |
| esptool | 5.4.0 | Genera y graba las imágenes |
| Gestor de componentes de ESP-IDF | El de ESP-IDF 6.0.1; formato 3.0.0 de `dependencies.lock` | Descarga los componentes gestionados y comprueba sus huellas |
| Unity | 2.6.0, la copia de ESP-IDF 6.0.1 | Pruebas de PC |
| Compilador de las pruebas de PC | En la CI, el `g++` de la imagen fijada; en el equipo de desarrollo, MinGW-w64 15.1.0 | Compila las pruebas de PC |
| Python | 3.13.4 en el equipo de desarrollo | Guiones de ESP-IDF y de `tools/` |
| `actions/checkout` | `v4` | Baja el código en la CI. Está fijada por etiqueta, no por huella |

Las versiones de CMake, Ninja, esptool y Python son las del equipo de desarrollo. Las de la CI son las de la imagen fijada y no se han comparado una a una con éstas.

## 5. Lo que falta

La IEC 62304 pide más que la identificación para un software de clase C. Nada de lo siguiente está hecho.

| Qué pide la norma | Apartado | Estado |
| --- | --- | --- |
| Identificar cada elemento: título, fabricante e identificador único | 8.1.2 | Hecho en los apartados 2 y 3, salvo la revisión del ESP32-S3 y el firmware del SIM800C |
| Decir qué se le exige a cada elemento (funciones y prestaciones) | 5.3.3 | Sin hacer |
| Decir qué hardware y software necesita cada elemento | 5.3.4 | Sin hacer |
| Revisar las listas de fallos publicadas de cada elemento y valorar si alguno afecta a la seguridad | 7.1.3 | Sin hacer |
| Procedimiento para valorar y aplicar una versión nueva de un elemento | 6.1 f) | Sin hacer. Hoy sólo existe la regla de que cada subida de versión va en su propio PR |

Otros cabos:

- **Texto de las licencias.** El repositorio no incluye el texto de la licencia OFL 1.1 de Roboto Flex. Falta decidir cómo se entregan los avisos de licencia de todo lo anterior junto con el producto.
- **Retirar ArduinoJson antes de la 1.0.0** (pedido el 2026-12-26). Es un elemento entero de terceros para muy poco uso, y su nombre confunde en un proyecto que ha dejado Arduino. Entró el 2026-12-12 (commit `95cfb3c0`) al traer tal cual lógica del firmware anterior. Hoy la usan sólo:
  - la configuración remota: `components/incunest_dc_logic/modules/config/runtime_config_rules.cpp` y `.h`;
  - la instantánea de la onda: `components/incunest_dc_logic/modules/util/ppg_snapshot_plan.cpp` y `.h`, y `motherBoard/main/system/ppg_snapshot.cpp`;
  - `components/incunest_dc_net/tb_family.cpp`;
  - las pruebas `test_runtime_config` y `test_ppg_snapshot_plan`.

  El resto del firmware ya escribe JSON con `json_out.h`. Propuesta, sin medir el trabajo: escribir ese JSON con `json_out.h` y leer la configuración remota con cJSON (de Espressif) o con un lector propio mínimo. Antes de retirarla, comprobar en el PC que lo que se envía a ThingsBoard no cambia ni en un carácter. Al quitarla hay que actualizar `idf_component.yml` de `incunest_dc_logic`, `dependencies.lock` de las dos placas, `host_tests/CMakeLists.txt` y este documento. Ojo: cJSON sería otro elemento de terceros que apuntar aquí.
- **Bibliotecas de WiFi sin código fuente.** No se pueden revisar; sólo se puede seguir la lista de fallos y de avisos de seguridad de Espressif.
- **lwIP en rama de desarrollo.** ESP-IDF 6.0.1 trae lwIP 2.2.0 marcado como versión de desarrollo, con cambios de Espressif. La referencia para sus fallos es Espressif, no el proyecto original.
- **Comparar la compilación local con la de la CI.** No se ha comprobado que las dos den la misma imagen.

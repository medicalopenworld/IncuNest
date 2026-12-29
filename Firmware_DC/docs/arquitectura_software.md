# Arquitectura del software de IncuNest-DC

**Estado: borrador del 2026-12-27, sin revisar.** Describe el código de la rama `incunest-dc` en el commit `07a5b457` (placa base 0.4.0, pantalla 0.3.0). Está sacado de leer el código, no de un diseño escrito antes; donde el código y este documento no coincidan, manda el código y hay que corregir el documento.

Responde a lo que la IEC 62304 pide para la arquitectura (apartado 5.3: elementos de software, sus interfaces y la separación de los que afectan a la seguridad). El texto completo de la norma no está disponible en el proyecto: los apartados se citan de memoria y hay que comprobarlos antes de una auditoría.

Qué falta para que deje de ser un borrador está en el apartado 9.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un peligro (*hazard*; antes P-nn), SWR-nn un requisito de seguridad del software (*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*; antes H-nnn). El historial de git, los PR ya fusionados y los documentos anteriores a esa fecha usan las siglas antiguas.

## 1. Vista general

El producto lleva dos microcontroladores ESP32-S3, cada uno con su imagen:

- **Placa base** (`motherBoard/`). Lee los sensores, decide las alarmas y gobierna el calefactor, el ventilador, el humidificador y la lámpara de fototerapia. Es donde está todo lo que afecta a la seguridad térmica. También mide el pulso y el oxígeno, guarda los perfiles de bebé y habla con el servidor.
- **Pantalla** (`Display_HMI/`). Dibuja la interfaz, recoge los toques y manda las órdenes del usuario. No decide ninguna salida: sólo pide.

Las dos se hablan por una línea serie con mensajes de texto. El código que no toca hardware está en `components/` y se prueba en el PC (`host_tests/`); el que toca hardware está en la carpeta `main/` de cada imagen.

```
        sensores I2C, sonda de piel, corrientes, tacómetro
                              |
   +--------------------------v---------------------------+
   |                     PLACA BASE                       |
   |  sensores -> alarmas -> control -> salidas (PWM,GPIO)|      calefactor, ventilador,
   |      |          |          ^                         +----> humidificador, lámpara,
   |      +----------+----------+                         |      zumbador
   |                 enlace  <--- órdenes                 |
   |   pulsioximetría   perfiles de bebé   red y servidor |
   +----------------^------------------------^------------+
                    | UART 115200, texto     | WiFi o 2G, MQTT
   +----------------v-----------+     +------v------+
   |          PANTALLA          |     |  servidor   |
   |  enlace -> interfaz (LVGL) |     +-------------+
   +----------------------------+
```

## 2. Elementos de software

Clase de seguridad del sistema de software: la que fija [seguridad_software.md](seguridad_software.md) en su apartado 1. La columna «Seguridad» dice si el elemento participa en un requisito de seguridad (SWR) de ese documento; no es todavía una clasificación por elemento (apartado 9).

### 2.1 Componentes compartidos (`components/`)

Todos llevan el prefijo `incunest_dc_`. «PC» quiere decir que el componente no toca hardware y tiene pruebas en `host_tests/`.

| Componente | Imagen | Qué hace | Depende de | PC | Seguridad |
| --- | --- | --- | --- | --- | --- |
| `logic` | Las dos | Lógica heredada del firmware anterior: máquina de alarmas, política de alarmas, perfiles de bebé, textos de números, lector de JSON | `protocol` | Sí | Sí |
| `protocol` | Las dos | Sólo cabeceras: nombres y constantes de los mensajes del enlace | — | — | Sí |
| `control` | Placa | Reguladores del calefactor, el ventilador, el humidificador y la fototerapia; pruebas de arranque; calefactor que no se apaga; habilitación común; bloqueo del calefactor; temporizador de fototerapia | `logic` | Sí | Sí |
| `alarms` | Placa | Detectores, motor de alarmas, zumbador | `logic`, `control` | Sí | Sí |
| `sensing` | Placa | Cadena de la sonda de piel, medida del cargador, velocidad del ventilador | `logic` | Sí | Sí |
| `settings` | Las dos | Configuración guardada, horas de uso, servicio, sobre un almacén de clave y valor | `logic` | Sí | Sí |
| `nvs_kv` | Las dos | El almacén de clave y valor sobre NVS | `settings` | No | Sí |
| `hmi_link` | Placa | Lee las líneas de la pantalla, aplica las órdenes y compone el estado | `settings`, `logic` | Sí | Sí |
| `baby` | Placa | Almacén de perfiles e historial; sesión del bebé | `logic`, `settings` | Sí | Sí (SWR-12) |
| `power` | Placa | Configuración y supervisión del cargador, estado de la batería | `logic`, `sensing` | Sí | No |
| `clock` | Placa | Conserva el reloj en un reinicio en caliente | `logic` | Sí | No |
| `spo2` | Placa | Compone las líneas de pulso, oxígeno y onda | `logic` | Sí | No |
| `net` | Placa | Política de WiFi, zona horaria, ThingsBoard (alta, telemetría, órdenes, actualización, aviso a la familia), informe de fallos, módem, activación de la SIM | `logic` | Sí | No |
| `display_logic` | Pantalla | Lector de líneas, estado de la placa, órdenes, vigilancia del enlace, vista de alarmas, asistentes, tendencia | `logic`, `protocol`, `settings` | Sí | Sí (muestra las alarmas) |
| `i18n` | Pantalla | Textos en los cuatro idiomas | `logic` | Sí | Sí (textos de alarma) |
| `bench` | Las dos | Servidor de banco: estado, registro, actualización por WiFi, órdenes de prueba | ESP-IDF | No | No debe entrar en la imagen de liberación |
| `diag` | Las dos | Registro de la memoria libre | ESP-IDF | No | No |

### 2.2 Código propio de cada imagen (`main/`)

| Carpeta | Qué hay |
| --- | --- |
| `motherBoard/main/modules/` | Las tareas de sensores, alarmas, actuadores, pulsioximetría y bebé: unen los componentes con el hardware |
| `motherBoard/main/drivers/` | ADS1110, BQ25730, INA3221, sensores Sensirion, PWM del calefactor, el ventilador y la lámpara, zumbador |
| `motherBoard/main/system/` | GPIO, I2C, alimentaciones, configuración guardada, reloj, WiFi, ThingsBoard, actualización, módem, activación de la SIM, reinicio remoto, informe de fallos, prueba de hardware |
| `motherBoard/main/tasks/` | La tarea del enlace con la pantalla |
| `Display_HMI/main/tasks/` | La tarea de la interfaz y la del enlace |
| `Display_HMI/main/ui/` | Las pantallas |
| `Display_HMI/main/drivers/` | Panel táctil GT911, panel LCD, reloj PCF8563, microcontrolador auxiliar STC8 (luz de fondo y zumbador) |
| `Display_HMI/main/system/` | Sistema de ficheros, I2C, configuración guardada, tendencia de 24 h |

Nada de `main/` tiene pruebas en el PC: se verifica en el banco.

### 2.3 Software de terceros

Está en [lista_soup.md](lista_soup.md).

## 3. Tareas

### 3.1 Placa base

| Tarea | Prioridad | Pila (bytes) | Periodo o qué la despierta | Qué hace | Vigilante |
| --- | --- | --- | --- | --- | --- |
| `spo2` | 8 | 4096 | 20 ms | Copia los datos del AFE4490 | No |
| `control` | 6 | 6144 | 10 ms | Decide y escribe todas las salidas | **Sí** |
| `alarms` | 6 | 4096 | 5 ms | Motor de alarmas, banderas de corte, zumbador | **Sí** |
| `rrestart` | 6 | 4096 | Una orden de reinicio remoto | Reinicia la pantalla y luego la placa | No |
| `comm` | 5 | 8192 | 10 ms de espera de la UART | Enlace con la pantalla, aplica las órdenes, temporizador de fototerapia, módulo del bebé, reloj | **Sí** |
| `net_verify` | 5 | 3072 | Primer arranque de una imagen nueva | Acepta la imagen o vuelve a la anterior | No |
| `sensors` | 4 | 6144 | 200 ms (el sensor de aire, cada 1 s) | Lee todos los sensores | **No** (PRB-142) |
| `net` | 4 | 8192 | Cola, 500 ms | WiFi, hora por SNTP, zona horaria | No |
| `modem` | 4 | 6144 | Bucle por pasos | SIM800C y PPP | No |
| `hw_test` | 4 | 8192 | A petición | Prueba de hardware | No |
| `tb` | 3 | 6144 | Bucle | ThingsBoard: telemetría, órdenes, actualización | No |
| `act_aux`, `alm_aux` | 2 | 4096 | Colas | Escriben en NVS y en el registro lo que piden control y alarmas | No |

Además: las tareas de la biblioteca `incunest_afe4490` (la principal con prioridad 11), la del cliente MQTT, la de `esp_modem` y, si entra, la del servidor de banco. Sus pilas y prioridades las fijan las bibliotecas y no se han comprobado una a una.

Rutinas de interrupción propias: el tacómetro del ventilador. Al apagar o reiniciar por software, `shutdownOutputs` baja las salidas.

«Vigilante» es el vigilante de tareas de ESP-IDF, configurado para reiniciar el equipo (`CONFIG_ESP_TASK_WDT_PANIC`). El vigilante externo TPS3431 no está montado en la placa actual.

Por qué las tareas `act_aux` y `alm_aux`: escribir en la memoria flash puede tardar decenas de milisegundos, así que control y alarmas no escriben nunca; lo piden por una cola.

### 3.2 Pantalla

| Tarea | Prioridad | Pila (bytes) | Periodo | Qué hace | Vigilante |
| --- | --- | --- | --- | --- | --- |
| `comm` | 6 | 6144 | 10 ms de espera de la UART | Lee el enlace, manda las órdenes y el latido, hace sonar el aviso de enlace perdido | **Sí** |
| `ui` | 2 | 12288, núcleo 1 | 5 ms | Panel, toques, LVGL, ficheros y tendencia | No |
| `store` | 2 | 4096 | Cola | Escribe en NVS y en el reloj | No |

La tarea `ui` no está bajo el vigilante de tareas: si se cuelga, lo detecta la placa, porque el latido que manda la pantalla lleva un contador de vueltas de la interfaz.

## 4. Interfaces entre elementos dentro de la placa

Ninguna tarea lee variables de otra directamente. Cada módulo publica una copia de su estado, protegida, y los demás la piden con una función.

| Dato | Quién lo escribe | Quién lo lee | Cómo | Funciones |
| --- | --- | --- | --- | --- |
| Lecturas de los sensores | `sensors` | `control`, `alarms`, `comm`, `tb` | Copia bajo cerrojo | `sensorsSnapshot()`, `sensorReadingFresh()` |
| Estado de las alarmas y banderas de corte | `alarms` | `control`, `comm`, `tb` | Copia en sección crítica | `alarmsStatus()` |
| Peticiones a las alarmas | `comm`, `control` | `alarms` | Cola de 16 | `alarmsSilence()`, `alarmsResetLatched()`, `alarmsStartTest()`, `alarmsDeclare()` |
| Estado de los actuadores | `control` | `comm`, `alarms`, `tb`, `net` | Copia en sección crítica | `actuatorsStatus()` |
| Órdenes del usuario y estado del enlace | `comm` | `control`, `alarms`, `tb` | Copia en sección crítica | `CommunicationHost_Status()` |
| Órdenes de la prueba de hardware y del banco | `hw_test`, servidor de banco | `control` | Cola de 4 | `actuatorsBenchCommand()` |
| Pulso y oxígeno | `spo2` | `comm` | Copia en sección crítica | `spo2Reading()` |
| Hora de la red y zona horaria | `net`, `modem` | `comm` | Copia en sección crítica | `wifiManagerTakeNtpTime()`, `modemManagerTakeNetworkTime()` |
| Trozos de la imagen de actualización | Tarea de MQTT | `tb` | Cola | `tbOtaOnMqttData()`, `tbOtaStep()` |
| Buses I2C | Varias | — | Un cerrojo por bus | `i2cBus*` |

Dos módulos se llaman en los dos sentidos: `alarms` lee el estado de los actuadores y `control` lee el estado de las alarmas y les declara alarmas propias. No hay bloqueo posible porque cada uno sólo copia el estado del otro, pero la dependencia es circular.

## 5. Interfaces externas

### 5.1 Enlace entre la placa y la pantalla

UART a 115 200 baudios, 8N1. Líneas de texto acabadas en salto de línea, con los campos separados por comas; 256 caracteres como mucho. No lleva suma de comprobación. El formato es el del protocolo del firmware anterior con los añadidos apuntados en [diferencias_ard_dc.md](diferencias_ard_dc.md).

- De la placa a la pantalla: estado (`CTRL,STATE`, 24 campos, cada segundo), alarmas, telemetría, potencia de las salidas, hora, red, servicio, perfiles e historial de pesos, pulso, oxígeno y onda, y la prueba de hardware.
- De la pantalla a la placa: la orden completa del usuario (`HMI,…`: qué se enciende, modo, consignas, fototerapia, silencio, idioma), el latido (`HMI,HB`, cada segundo), la hora, las credenciales de WiFi, las órdenes de alarmas, los perfiles y la prueba de hardware.

Cada lado da el enlace por perdido a los 5 s sin mensajes. La placa lo anuncia con una alarma; la pantalla, con su propio zumbador.

### 5.2 Sensores y actuadores

| Qué | Cómo |
| --- | --- |
| Corrientes y tensiones (calefactor, ventilador, lámpara, placa) | Dos INA3221 por I2C (0x40 y 0x41) |
| Sonda de piel | ADS1110 por I2C (0x48) |
| Aire y humedad de la incubadora | SHTC3 (0x70) y dos STS35 (0x4A, y 0x4B el redundante) en el segundo bus I2C |
| Aire de la sala | SHT4x (0x44) |
| Cargador | BQ25730 por I2C (0x6B) |
| Pulso y oxígeno | AFE4490 por SPI |
| Velocidad del ventilador | Entrada de tacómetro |
| Calefactor | PWM de 400 Hz, 8 bits |
| Ventilador | PWM de la alimentación y PWM de control en drenador abierto |
| Lámpara de fototerapia | PWM de 10 kHz, 8 bits |
| Humidificador | Una salida que habilita su alimentación (TPS2553) y una entrada de fallo |
| Habilitación común de los actuadores | Una salida |
| Zumbador | PWM |

Los números de patilla están en `motherBoard/main/config/board.h`.

En la pantalla: panel LCD en paralelo RGB de 16 bits, panel táctil GT911, reloj PCF8563 y el STC8, los tres últimos por I2C.

### 5.3 Red

- **WiFi**, sólo como estación. Hora por SNTP y zona horaria por HTTPS.
- **2G** por el módem SIM800C (UART, PPP). Se usa cuando el WiFi lleva un rato sin estar.
- **Servidor** (ThingsBoard) por MQTT sobre TLS: alta del equipo, telemetría, atributos, órdenes remotas (reiniciar, cambiar el WiFi, buscar actualización, capturar la onda) y actualización.
- **Activación de la SIM** por HTTPS, sólo desde la prueba de hardware.

Módem y servidor entran en la imagen sólo con sus opciones de compilación (`CONFIG_INCUNEST_DC_MODEM`, `CONFIG_INCUNEST_DC_TB`).

### 5.4 Actualización del firmware

- Por el servidor: la imagen llega en trozos de 512 bytes por MQTT, se comprueba su resumen SHA-256 y su firma RSA, y no se reinicia sola. Sólo por WiFi.
- Por el servidor de banco (`POST /update`), mientras ese servidor exista.
- Por cable.

Hay dos particiones de aplicación. Una imagen nueva tiene que demostrar que arranca y se conecta; si no, el cargador vuelve a la anterior. En la placa esa vuelta atrás se retrasa mientras haya salidas encendidas.

### 5.5 Servidor de banco

Servidor HTTP con contraseña para las pruebas: estado, registro, captura de pantalla, inyección de líneas, órdenes a los actuadores y actualización. Lo gobierna `CONFIG_INCUNEST_DC_BENCH_NET`. No es parte del producto y la imagen de liberación tiene que compilarse sin él; las condiciones están en [liberacion_primera_version.md](liberacion_primera_version.md).

## 6. Cadena de seguridad

### 6.1 Del sensor a la salida

1. **`sensors`** lee cada sensor y publica el valor con la hora de la lectura. Una lectura que falla no se publica como 0 °C: se marca como no válida (SWR-05).
2. **`alarms`** toma las lecturas y el estado de los actuadores y pasa los detectores (cortes térmicos, desviaciones, sensores, alimentación, corriente del calefactor, enlace, ventilador, lámpara). De las alarmas activas salen cuatro banderas de corte:
   - cortar el ventilador: tensión baja, calefactor que no se apaga, o fallo del calefactor sin confirmación del ventilador;
   - cortar el calefactor: cualquier alarma de las que lo cortan según la política, o que haya que cortar el ventilador;
   - cortar el humidificador: que haya que cortar el ventilador, fallo del ventilador, o un corte térmico de aire o de piel;
   - cortar la lámpara: lo mismo que el humidificador.

   El corte térmico de aire usa la mayor de las dos lecturas de aire.
3. **`control`** toma las órdenes del usuario, las lecturas y las banderas, calcula cada salida y la escribe. Antes de escribir aplica, por este orden, los cortes del apartado 6.2.

Los cálculos de los pasos 2 y 3 están en los componentes `alarms` y `control`, sin hardware, y se prueban en el PC. Lo que los une al hardware (`alarms_module.cpp`, `actuators_module.cpp`, `sensors_module.cpp`) se prueba en el banco.

### 6.2 Qué puede apagar una salida aunque el regulador pida encenderla

| Mecanismo | A qué afecta | Dónde |
| --- | --- | --- |
| Banderas de corte de las alarmas | Las cuatro salidas | `alarm_engine.cpp` |
| La tarea de alarmas no está en marcha | Calefactor, humidificador y lámpara | `actuators_module.cpp` |
| Lectura demasiado vieja: aire, piel y humedad a los 5 s; corriente de la lámpara a 1 s | La salida que depende de ella | `control` |
| Habilitación común: se abre si no hay orden de ventilador, si el calefactor o la lámpara no obedecen, si el calefactor no se apaga (SWR-01), con el bloqueo del calefactor, si hay que cortar el ventilador, o al apagar | Todas las salidas de potencia | `common_enable.h` |
| Bloqueo del calefactor, guardado en NVS: sobrevive al apagado (SWR-06) | Calefactor | `heater_lock.h` |
| Pruebas de arranque del ventilador y del calefactor sin pasar | Calefactor | `fan_selftest`, `heater_cold_test.h` |
| Tope de potencia según la alimentación | Calefactor | `control` |
| Corriente de la lámpara por encima de 2,0 A (SWR-09) | Lámpara | `phototherapy_control` |
| Fallo de la alimentación del humidificador (TPS2553) | Humidificador | `humidifier_control` |
| Fin del tiempo de fototerapia | Lámpara | Tarea `comm` |
| Vigilante de tareas: reinicia si se cuelgan `control`, `alarms` o `comm` | Todas | ESP-IDF |
| Arranque: todas las patillas de actuador se ponen a nivel bajo antes de arrancar las tareas del producto, y un PWM no se arranca si su patilla ya se lee alta | Todas | `initGPIO`, controladores de PWM |
| Apagado y reinicio por software | Todas | `shutdownOutputs` |
| Hardware: limitación de corriente | Todas | Fuera del software |

Lo que **no** hay, y por qué importa, está en [seguridad_software.md](seguridad_software.md): no hay corte térmico por hardware independiente ni vigilante externo montado. Mientras sea así, la seguridad térmica descansa en esta cadena de software.

### 6.3 Separación

La IEC 62304 pide decir cómo se separan los elementos que afectan a la seguridad de los que no (apartado 5.3.5, citado de memoria). El estado real es éste:

- **No hay separación física ni de memoria.** Todo el software de la placa corre en el mismo ESP32-S3, en el mismo espacio de memoria y sobre el mismo FreeRTOS. Un fallo de memoria en la red o en la pulsioximetría puede corromper el control. Lo que hay son medidas de reducción: el vigilante de tareas sobre las tres tareas críticas, el reinicio ante un fallo del procesador, y que un reinicio deja las salidas apagadas.
- **Separación por diseño.** Las tareas de control y alarmas no esperan nunca a la red, al sistema de ficheros ni a la memoria flash; sus escrituras van por colas a tareas auxiliares. Sólo intercambian copias de estado.
- **Prioridades.** Control y alarmas (6) están por encima del enlace (5), los sensores (4) y la red (3 y 4). Por encima de ellas quedan la copia de la pulsioximetría (8) y la tarea de la biblioteca del AFE4490 (11), que no son de seguridad; y a su misma altura, el reinicio remoto (6).
- **La pantalla no decide.** Un fallo de la pantalla no puede encender una salida por sí solo, pero sus órdenes sí encienden: lo que la placa acepta de ella está acotado por SWR-04 (rangos de consigna).

Dependencias de la cadena de seguridad sobre elementos que no son sólo de seguridad:

- Las órdenes del usuario y el fin del tiempo de fototerapia pasan por la tarea `comm`, que también atiende los perfiles de bebé (con escrituras en ficheros), el reloj y la prueba de hardware. Está bajo el vigilante.
- La tarea `sensors` no está bajo el vigilante (PRB-142).
- Una orden remota puede reiniciar el equipo. Antes comprueba que no haya terapia en marcha.
- La prueba de hardware manda sobre los actuadores por la misma cola que el servidor de banco: ese camino forma parte del producto aunque el servidor no entre.

## 7. Datos que se guardan y arranque

### 7.1 Datos

| Dónde | Qué |
| --- | --- |
| NVS de la placa | Configuración (`mb_cfg`: idioma, número de serie, modo, consignas, cortes térmicos, parámetros del ventilador), calibración (`mb_cal`), WiFi (`mb_wifi`), alta en el servidor (`mb_gprs`), horas de uso y servicio (`mb_rt`), estado para reanudar (`mb_state`: qué estaba encendido, fototerapia, bloqueo del calefactor), historial de alarmas, perfiles de bebé, batería |
| Ficheros de la placa (LittleFS) | Historial de bebés y ficheros de pesos |
| NVS de la pantalla | Idioma, humedad habilitada, aviso de servicio, zona horaria |
| Ficheros de la pantalla (LittleFS) | Tendencia de 24 h |
| Memoria que sobrevive a un reinicio en caliente | Registro de fallos, reloj, contador de arranques de la pantalla |
| Partición de volcado | El volcado del último fallo, en las dos placas |

### 7.2 Qué se reanuda

La regla es una: se reanuda sólo si el reinicio **no** fue un encendido ni una caída de tensión.

- **Reinicio en caliente** (vigilante, fallo, actualización): se reanuda el control de temperatura y la fototerapia con su tiempo. La humedad no. No se repiten las pruebas de arranque.
- **Arranque en frío**: no se reanuda nada, se hacen las pruebas de arranque del ventilador y del calefactor, y si había una terapia guardada se anuncia (SWR-11). El bloqueo del calefactor se mantiene siempre (SWR-06).

### 7.3 Orden de arranque

Placa: retener la alimentación → informe de fallos → patillas a estado seguro → alimentaciones → I2C → sensores de placa → reloj → configuración → tarea de sensores → tarea del enlace → tarea de control → tarea de alarmas → pulsioximetría → WiFi → servidor → módem → servidor de banco.

Pantalla: I2C → STC8 (zumbador apagado, luz de fondo) → configuración → interfaz → tarea de escritura → enlace → servidor de banco.

## 8. Requisitos de seguridad: dónde se cumplen y dónde se prueban

| Requisito | Elementos | Pruebas en el PC |
| --- | --- | --- |
| SWR-01 | `control` (`heater_stuck`), `actuators_module.cpp`, política de alarmas | `test_dc_heater_stuck`, `test_dc_alarm_engine`, `test_alarm_policy` |
| SWR-02 | `alarms` (alimentación), `control` (habilitación común) | `test_dc_alarm_detectors`, `test_dc_heater_lock` |
| SWR-03 | `settings` | `test_dc_settings` |
| SWR-04 | `hmi_link`, `settings` | `test_dc_hmi_link`, `test_dc_settings` |
| SWR-05 | `alarms` (lecturas retenidas) | `test_dc_alarm_detectors`, `test_dc_alarm_bench` |
| SWR-06 | `control` (`heater_lock.h`), `actuators_module.cpp` | `test_dc_heater_lock`, `test_dc_fan_control` |
| SWR-07 | `alarms` (monitor del calefactor), `sensors_module.cpp` | `test_dc_alarm_detectors`, `test_dc_alarm_engine`, `test_dc_alarm_bench` |
| SWR-08 | `control` (`fan_selftest`), `alarms` (velocidad del ventilador) | `test_dc_fan_selftest`, `test_dc_alarm_engine` |
| SWR-09 | `control` (`phototherapy_control`) | `test_dc_phototherapy_control` |
| SWR-10 | `hmi_link`, tarea `comm` | `test_dc_hmi_link` |
| SWR-11 | `hmi_link`, tarea `comm`, política de alarmas | `test_alarm_policy`, `test_dc_alarm_engine`, `test_dc_hmi_link` |
| SWR-12 | `baby` (sesión), tarea `comm` | `test_dc_baby_session`, `test_alarm_policy`, `test_dc_alarm_engine` |

Las pruebas del PC cubren la lógica. La unión con el hardware de cada requisito se comprueba en el banco; lo que ya se ha comprobado y lo que no está en [seguridad_software.md](seguridad_software.md) y en [liberacion_primera_version.md](liberacion_primera_version.md).

## 9. Qué falta

1. **Revisión** por alguien que no lo haya escrito, contra el código.
2. **Clasificar cada elemento** (apartado 4.3 de la norma, citado de memoria). Hoy todo el software hereda la clase del sistema, porque no hay separación que permita rebajar ningún elemento (apartado 6.3).
3. **Decidir sobre lo que ha salido al escribirlo:**
   - la tarea de sensores fuera del vigilante de tareas (PRB-142);
   - que el ventilador sea la única salida que no se corta cuando la tarea de alarmas no está en marcha. Parece querido (mejor aire moviéndose que parado junto a un calefactor caliente), pero no está escrito en ningún sitio;
   - las prioridades por encima de control y alarmas (pulsioximetría) y a su misma altura (reinicio remoto);
   - los tiempos que están definidos dos veces, una en cada lado del enlace (enlace perdido, lectura vieja, margen de arranque);
   - las dos comprobaciones de «imagen nueva aceptada», una en la placa y otra en el servidor de banco, que no se comportan igual.
4. **Lo que no se ha podido establecer** leyendo: pilas y núcleos de las tareas de las bibliotecas, y las patillas del enlace en la pantalla.
5. **Diseño detallado** de los elementos de seguridad (apartado 5.4 de la norma), que hoy son los comentarios del código y las pruebas.
6. **Diagramas** de verdad en lugar del dibujo de texto del apartado 1.

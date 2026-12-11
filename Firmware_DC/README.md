# Firmware_DC: firmware de IncuNest-DC

IncuNest-DC (*Design Control*) es el proyecto para llegar a una versión
certificable de IncuNest. Esta carpeta contiene su firmware. El producto sigue
llamándose IncuNest.

El firmware actual vive en `Firmware/` y no se toca desde aquí.

## Estado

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
  estado que la placa le envía. Lleva el WiFi de banco. **Compila; sin probar
  en placa todavía.**

## Reglas

- Solo ESP-IDF, con `idf.py` y CMake. Sin Arduino, sin PlatformIO y sin una capa
  propia que imite a Arduino (ninguna clase ni función con nombre o forma de
  Arduino). La CI lo comprueba con `tools/check_no_arduino.sh`.
- Versión de ESP-IDF fijada: **6.0.1**, la misma que `Firmware/SensorBoard_v2`.
  Está en `main/idf_component.yml` de cada placa y en su `dependencies.lock`;
  con otra versión la compilación se detiene.
- El código propio en C++ se compila como C++17 (`cmake/incunest_dc_cxx.cmake`).
- Comentarios y documentación dentro del código, en inglés.
- Carpetas, ficheros e identificadores con guion bajo: `incunest_dc_`,
  `INCUNEST_DC`.

## Estructura

| Carpeta | Contenido |
|---|---|
| `motherBoard/` | Proyecto ESP-IDF de la placa base (V19: ESP32-S3-WROOM-1-N8R2) |
| `Display_HMI/` | Proyecto ESP-IDF de la pantalla (CrowPanel 7.0, ESP32-S3) |
| `components/` | Código común a las dos placas |
| `cmake/` | Ajustes de CMake comunes |
| `tools/` | Comprobaciones que usa la CI |

Las tablas de particiones son iguales a las del firmware actual, para que una
placa del banco pueda pasar de un firmware a otro sin perder sus datos.

## Compilar

En Windows, en PowerShell, con ESP-IDF 6.0.1 instalado en `C:\esp\v6.0.1`:

```powershell
. C:\esp\v6.0.1\esp-idf\export.ps1
idf.py -C Firmware_DC\motherBoard build
idf.py -C Firmware_DC\Display_HMI build
```

`sdkconfig` se genera a partir de `sdkconfig.defaults` y no se versiona. Si
cambias `sdkconfig.defaults`, borra `sdkconfig` antes de compilar y pasa después
esta comprobación: Kconfig descarta sin avisar las opciones que no conoce.

```powershell
python Firmware_DC\tools\check_sdkconfig_defaults.py Firmware_DC\motherBoard Firmware_DC\Display_HMI
```

## Memoria

El intento anterior de quitar Arduino (septiembre de 2026) se paró por falta de
memoria interna. Por eso cada placa escribe desde el primer arranque una línea
con la etiqueta `MEM`: memoria interna libre, mayor bloque contiguo y mínimo
desde el arranque, y lo mismo para la PSRAM, siempre por separado.

## WiFi de banco (ayuda de desarrollo)

Componente `components/incunest_dc_bench`, tras la opción
`CONFIG_INCUNEST_DC_BENCH_NET`. No forma parte del producto y tiene que quedar
apagada en las compilaciones de liberación.

La placa se une a la red WiFi que el firmware actual dejó guardada en la NVS
(espacio `mb_wifi`, solo lectura) y sirve, con autenticación básica HTTP:

| Petición | Qué hace |
|---|---|
| `GET /debug/state` | JSON con versión, partición, memoria, WiFi y estado de la placa |
| `GET /debug/log` | El registro reciente (16 KB); `?from=<n>` continúa desde la posición que dio la cabecera `X-Log-Next` |
| `POST /update` | Graba la imagen enviada como cuerpo de la petición y reinicia |
| `POST /restart` | Reinicio por software |

Grabar por WiFi (la IP se busca por MAC con `arp -a`):

```
curl -u incunest:changeme -X POST -H "Content-Type: application/octet-stream" --data-binary @build/incunest_dc_motherboard.bin http://<ip>/update
```

Protecciones de la actualización: solo acepta una imagen del mismo proyecto
(la de la pantalla se rechaza en la placa base y al revés) y, si la imagen
nueva no consigue dirección IP en 120 s en su primer arranque, el cargador
vuelve a la anterior (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`).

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

## Medidas

- Memoria interna libre: [docs/memoria_interna.md](docs/memoria_interna.md).

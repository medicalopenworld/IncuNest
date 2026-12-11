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
  esta etapa ningún actuador se puede activar. Compila; sin probar en placa.
- **Pantalla:** esqueleto. Arranca, se identifica y escribe la memoria libre
  cada 10 s. Compila; sin probar en placa.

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

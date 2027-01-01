# IncuNest-DC: especificación de requisitos del software

**Estado: borrador del 2026-12-30, sin revisar ni aprobar.** Es la primera redacción de los requisitos del software de DC. No se ha escrito antes que el código: se ha deducido del código tal como está, con la placa base 0.4.6 y la pantalla 0.3.2 (rama `incunest-dc-release-prep`, sobre el commit `ea46d299` de `incunest-dc`); el arreglo de PRB-149 es de la 0.4.7. Dice, por tanto, lo que el software hace hoy, no lo que debería hacer; lo que se sabe que falta o que no cumple una norma está en los apartados 5 y 7.

Responde al apartado 5.2 de la IEC 62304 (análisis de los requisitos del software). El texto completo de esa norma no está disponible en el proyecto: sus apartados se citan de memoria y hay que comprobarlos antes de una auditoría. Las cláusulas de la IEC 60601-2-19 sí se han leído en la norma.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un peligro (*hazard*; antes P-nn), SWR-nn un requisito del software (*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*; antes H-nnn). DIF-nnn es una diferencia de comportamiento con el firmware anterior, apuntada en [diferencias_ard_dc.md](diferencias_ard_dc.md).

## 1. Alcance y forma de leerlo

- **Qué cubre.** El software de `Firmware_DC/`: la imagen de la placa base V19 y la de la pantalla. La biblioteca de pulsioximetría `incunest_afe4490` y el resto del software de terceros entran por lo que DC les exige, que está en el apartado 5 de [lista_soup.md](lista_soup.md).
- **Qué no cubre.** Los requisitos del sistema (la incubadora entera, con su electrónica y su mecánica) y el uso previsto. Esos documentos no existen todavía: cuando existan, cada requisito de aquí tendrá que colgar de uno de ellos.
- **Numeración.** SWR-01 a SWR-12 son los requisitos de seguridad ya escritos, con sus límites y sus pruebas, en [seguridad_software.md](seguridad_software.md). No se repiten aquí. Este documento sigue la misma serie desde SWR-13. Un identificador no se reutiliza, aunque su requisito se retire.
- **Cada fila** dice qué debe hacer el software, de dónde sale (una cláusula de la norma, una diferencia DIF, un hallazgo PRB o «ARD» cuando es el comportamiento heredado del firmware anterior) y qué prueba de PC lo comprueba. «Ninguna» quiere decir que no hay prueba de PC, no que no se haya visto funcionar.
- **Las pruebas en el banco** no están repartidas todavía requisito por requisito: lo probado y lo que falta está en [liberacion_primera_version.md](liberacion_primera_version.md) y en las listas `e1_*_lista_de_comprobaciones.md`. Es una de las cosas que faltan (apartado 7).
- **Los valores** son los del código. Muchos vienen de ARD sin una justificación escrita; los que se sabe que son provisionales lo dicen.
- **Nombres.** «La placa» es la placa base; «la pantalla» es la placa de la pantalla táctil; «el enlace» es la línea serie entre las dos. «Arranque en frío» es un encendido o un reinicio por caída de tensión; cualquier otro reinicio (por software, por el vigilante, por un fallo) es un «reinicio en caliente».

## 2. Vista general

El software gobierna una incubadora neonatal: mide la temperatura del aire, la de la piel del bebé y la humedad; regula el calefactor, el ventilador, el humidificador y la lámpara de fototerapia; vigila sus propias medidas y sus salidas y avisa con alarmas; enseña todo en una pantalla táctil desde la que el operador da las órdenes; guarda los datos de los bebés atendidos, y envía datos a un servidor. La descripción de sus partes está en [arquitectura_software.md](arquitectura_software.md).

Entradas: los sensores de aire (STS35 y SHTC3), la sonda de piel (NTC con el convertidor ADS1110), el sensor ambiente (SHT4x), los medidores de tensión y corriente (dos INA3221), el cargador de la batería (BQ25730), el tacómetro del ventilador, la sonda de pulsioximetría (AFE4490), la pantalla táctil y el servidor. Salidas: el calefactor, el ventilador, el humidificador, la lámpara, la habilitación común de los actuadores, el zumbador de la placa, el de la pantalla, la pantalla y el servidor.

## 3. Requisitos

### 3.1 Medidas

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-13 | La placa debe leer cada 200 ms la sonda de piel, las tensiones y corrientes de sus cuatro raíles (placa, calefactor, ventilador y lámpara) y la presencia de la red; y cada 1 s los sensores de aire, el cargador de la batería y el sensor ambiente | ARD | Ninguna |
| SWR-14 | La temperatura de aire debe ser la media de los STS35 que contestan; si no contesta ninguno, la del SHTC3. La humedad debe ser la del SHTC3. Cuando la temperatura de aire viene de un STS35, la del SHTC3 debe darse aparte, como segunda temperatura de aire | ARD; IEC 60601-2-19, 201.12.1.105 | Ninguna |
| SWR-15 | Una lectura de un sensor de aire sólo debe darse por buena si su suma de comprobación es correcta y su temperatura está entre 5 °C y 60 °C, sin incluirlos; si la temperatura del SHTC3 se descarta, se descarta su humedad. Una lectura sin temperatura de aire válida debe repetirse una vez tras reiniciar el bus de los sensores de aire | ARD; PRB-147, DIF-231 | Ninguna |
| SWR-16 | Los sensores de aire deben buscarse al arrancar, con hasta 3 intentos separados 50 ms. Con la placa en marcha, un sensor que falta debe buscarse cada 10 lecturas (10 s) pidiéndole una medida, nunca con el sondeo del controlador I2C. Si al arrancar no contesta ninguno, no se buscan más en esa sesión | DIF-44; PRB-127, PRB-147 | Ninguna |
| SWR-17 | La temperatura de piel debe obtenerse de la resistencia de la sonda (NTC de la serie YSI 400) con una tabla de 4 °C a 51 °C, pasar por un filtro paso bajo de 0,5 Hz y recibir la calibración de dos puntos y el ajuste fino guardados en la unidad. Una resistencia menor de 800 Ω debe tomarse como sonda en corto y una mayor de 6000 Ω como sonda abierta o sin enchufar: en los dos casos no hay temperatura de piel. Un coeficiente de calibración guardado que no es un número deja la sonda sin calibrar | ARD; DIF-41, DIF-45; IEC 60601-2-19, 201.12.3.102 | `test_dc_skin_chain`, `test_dc_butterworth`, `test_dc_settings` |
| SWR-18 | Una medida de aire, de humedad o de piel debe valer como actual hasta 5 s después de su última lectura buena. Pasado ese tiempo debe viajar a la pantalla como «no disponible», y la pantalla no debe enseñar la última cifra como si fuera actual (SWR-66) | DIF-42; PRB-134 | `test_dc_disp_board_state` (lado de la pantalla) |
| SWR-19 | Una lectura fallida de un medidor de tensión y corriente debe conservar el último valor junto con el momento en que se leyó, para que quien lo use conozca su antigüedad. La corriente total de la placa es la que usan la rampa y el límite del calefactor y el requisito SWR-01 | ARD | Ninguna |
| SWR-20 | La velocidad del ventilador debe medirse con su tacómetro: debe darse por 0 rpm tras 1 s sin pulsos, y un periodo que corresponda a más de 10 000 rpm debe descartarse | DIF-50; PRB-39 | `test_dc_fan_speed`, `test_fan_tach` |
| SWR-21 | La presencia de la red debe decidirse con dos fuentes, el estado que da el cargador BQ25730 y su patilla CHRG_OK: hay red sólo si todas las fuentes que contestan lo dicen. La patilla debe ignorarse durante 1,5 s después de cada escritura en el cargador | ARD | `test_mains_detector` |
| SWR-22 | El sensor ambiente (SHT4x) debe leerse cada 1 s y usarse sólo para el envío de datos al servidor: no entra en el control ni en las alarmas. Tras 5 lecturas fallidas seguidas debe darse por perdido y buscarse cada 10 s | DIF-43; PRB-38 | Ninguna |

### 3.2 Regulación de temperatura

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-23 | Con el control de temperatura encendido, la placa debe regular el calefactor en el modo ordenado: en modo aire, por la temperatura de aire; en modo piel, por la de la sonda de piel. El regulador debe calcular cada 4 s una salida de 0 a 255 y sólo debe trabajar el del modo en uso; al cambiar de modo, el nuevo empieza por la rampa del requisito SWR-25 | ARD; DIF-51; IEC 60601-2-19, 201.3.201 y 201.3.204 | `test_dc_heater_control`, `test_dc_pid_v1` |
| SWR-24 | La pantalla sólo debe dejar elegir una consigna de aire de 30,0 °C a 37,0 °C, en pasos de 0,2 °C. La consigna de piel es fija, 36,5 °C. La pantalla no ofrece consignas de aire por encima de 37 °C. Lo que la placa admite por el enlace está en SWR-04 | DIF-25, DIF-09; IEC 60601-2-19, 201.15.4.2.2.101, 201.15.4.2.2.102 y 201.7.4.2 | `test_dc_disp_command` |
| SWR-25 | Al empezar a regular, y al terminar un corte del calefactor por una alarma, la potencia permitida debe partir de 1 de 255 y subir 3 de 255 cada 3 lecturas de la corriente total (unos 0,6 s), es decir, unos 51 s hasta la plena potencia | ARD; DIF-55 | `test_dc_heater_control` |
| SWR-26 | La corriente total de la placa no debe pasar del máximo guardado en la unidad (9,5 A por defecto; se admiten de 1,0 A a 12,0 A): si lo supera, la potencia permitida del calefactor baja; vuelve a subir cuando la corriente queda más de 1,0 A por debajo. Sin lecturas nuevas de corriente la potencia permitida no se mueve | ARD | `test_dc_heater_control`, `test_runtime_config` |
| SWR-27 | La potencia del calefactor debe limitarse según la alimentación: el 100 % con el adaptador de red (red presente y más de 18 V a la entrada, leídos hace menos de 15 s), el 80 % con batería y el 50 % con alimentación de coche o desconocida | DIF-171; Pablo, 2026-12-22 | `test_heater_supply_limit` |
| SWR-28 | El control no debe calentar si el sensor del modo en uso lleva 5 s sin dar una lectura buena, o no la ha dado nunca | DIF-56; IEC 60601-2-19, 201.12.3.102 | `test_dc_heater_control` |
| SWR-29 | El calefactor sólo debe recibir potencia con el ventilador alimentado, con la habilitación común de los actuadores cerrada desde el ciclo anterior y fuera de la prueba de arranque del ventilador | PRB-01; IEC 60601-2-19, 201.12.3.101 | Ninguna |
| SWR-30 | Mientras esté presente una alarma de las que cortan el calefactor (columna «Corta» del anexo A), el calefactor debe estar a cero aunque el regulador pida potencia. Al terminar la alarma, el control vuelve a calentar solo, por la rampa de SWR-25 | DIF-59; PRB-55; IEC 60601-2-19, 201.15.4.2.1 | `test_alarm_policy`, `test_dc_alarm_engine` |
| SWR-31 | En un arranque en frío, pasada la prueba del ventilador, la placa debe probar el calefactor: lo pone a plena potencia hasta que su corriente se estabiliza, 8 s como mucho, y si la corriente queda fuera de 1,5 A a 13,0 A, o no hay lecturas, declara el fallo del calefactor (SWR-06). Si la prueba no llega a hacerse, el control no calienta, y la prueba se repite cuando no hay ningún corte y el ventilador lleva 3 s girando a 3000 rpm o más | ARD; DIF-57; PRB-125 | `test_dc_heater_selftest`, `test_dc_heater_lock` |
| SWR-32 | La habilitación común de los actuadores sólo debe cerrarse si hay orden de ventilador y no se da ninguna de estas condiciones: la salida del calefactor o la de la lámpara se lee activa cuando se manda a cero, hay un bloqueo del calefactor guardado (SWR-06), una alarma corta el ventilador (SWR-02), una salida no se puede gobernar o hay un apagado en curso. Si al arrancar la salida del calefactor se lee activa con la orden a cero, el calefactor queda sin uso en esa sesión | Arquitectura, 6.2; SWR-01, SWR-02, SWR-06 | `test_dc_heater_lock` (la regla) |
| SWR-33 | Sin la tarea de alarmas en marcha no deben alimentarse el calefactor, el humidificador ni la lámpara. Antes de un reinicio por software la placa debe apagar el calefactor, la lámpara, el humidificador y la habilitación común | DIF-57, DIF-58 | Ninguna |

### 3.3 Ventilador

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-34 | El ventilador debe funcionar siempre que haya un control de temperatura, de humedad o una fototerapia ordenados, y durante la prueba del calefactor. Si el enlace con la pantalla se pierde, la última orden sigue en vigor: los actuadores no se paran por ello | ARD | Ninguna |
| SWR-35 | El ventilador debe arrancar con la potencia guardada en la unidad (130 de 255 por defecto) y, 6 s después, pasar a regular su velocidad a 4000 rpm, con una potencia entre 100 y 255 de 255 | ARD | `test_dc_fan_control`, `test_dc_pid_v1` |
| SWR-36 | En un arranque en frío la placa debe probar el ventilador antes que el calefactor: su corriente debe estabilizarse entre 0,03 A y 0,8 A (8 s como mucho) y, 2 s después, debe girar a 3000 rpm o más (SWR-08). Luego regula la velocidad durante 2 s y, si necesita más de 220 de 255, declara la salida de aire obstruida | ARD; DIF-49; IEC 60601-2-19, 201.12.3.101 | `test_dc_fan_selftest` |

### 3.4 Humedad

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-37 | Con el control de humedad encendido, la placa debe regular la humedad relativa encendiendo y apagando el humidificador en ventanas de 5 s, con un tiempo encendido del 0 % al 95 % de la ventana. La pantalla deja elegir una consigna del 20 % al 90 %, en pasos del 5 %; por defecto, el 60 % | ARD; DIF-65, DIF-66 | `test_dc_humidifier_control`, `test_dc_disp_command` |
| SWR-38 | El humidificador debe apagarse si la humedad lleva 5 s sin una lectura buena, y mientras esté presente una alarma de las que lo cortan (anexo A). Si el conector del humidificador señala sobrecarga con el humidificador encendido, debe apagarse, declararse su alarma y seguir parado hasta que el operador apague y encienda el control de humedad | DIF-61, DIF-62, DIF-63, DIF-202 | `test_dc_humidifier_control`, `test_dc_alarm_engine` |

### 3.5 Fototerapia

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-39 | Con la fototerapia encendida, la placa debe regular la corriente de la lámpara a 0,45 A ± 0,02 A. Empieza con la potencia que dio esa corriente la última vez o, si no la hay, con el 40 %; no corrige ni juzga durante los 3 primeros segundos; después corrige cada 1 s, subiendo 1 de 255 como mucho y bajando hasta 20 de 255 | ARD; DIF-68, DIF-69, DIF-70 | `test_dc_phototherapy_control`, `test_photo_slew` |
| SWR-40 | La fototerapia debe durar el tiempo elegido en la pantalla, de 120 min a 600 min en pasos de 20 min, que no se puede cambiar con la lámpara encendida. La cuenta la lleva la placa: al terminar apaga la lámpara y lo guarda sin depender de la pantalla. El tiempo que queda se guarda al empezar y cada 60 s, para seguir tras un reinicio en caliente | DIF-26, DIF-30 | `test_dc_phototherapy_timer`, `test_photo_expiry_latch`, `test_dc_disp_command` |
| SWR-41 | Con la lámpara ordenada, menos de 0,05 A, o ninguna medida de su corriente, durante 5 s debe declarar el fallo de lámpara, que no la apaga y se retira con 0,08 A o más. Las alarmas que cortan la lámpara son las del anexo A; al terminar, la lámpara vuelve sola. El exceso de corriente está en SWR-09 | DIF-67, DIF-71 | `test_photo_fault`, `test_dc_alarm_engine` |
| SWR-42 | Antes de encender la fototerapia la pantalla debe enseñar el aviso de protección de los ojos del bebé y pedir su confirmación; para apagarla debe pedir otra confirmación | DIF-19; IEC 60601-2-50 (cláusula por determinar) | Ninguna |

### 3.6 Alimentación y batería

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-43 | Al arrancar, y cada vez que vuelve el adaptador de red, la placa debe escribir la configuración del cargador BQ25730 y releerla: corriente de entrada máxima 8000 mA, tensión mínima del sistema 11 000 mV, corriente de carga 1920 mA y tensión de carga 14 400 mV. Si falla, debe reintentarlo, a los 5 s la primera vez y doblando la espera hasta 5 min; sin la configuración hecha no se aplican las reglas de SWR-44 | ARD; DIF-74, DIF-75, DIF-76 | `test_dc_charger_config`, `test_dc_charger_supervisor` |
| SWR-44 | Con el adaptador, la carga de la batería debe seguir estas reglas: por encima de 15,0 V de batería no se carga (hasta bajar de 14,7 V); por debajo de 10,5 V se carga a 512 mA (hasta subir de 11,0 V); en otro caso, a 1920 mA. Cuando la corriente de carga lleva 60 s por debajo de 320 mA, la tensión de carga baja a la de mantenimiento, 13 648 mV | ARD; DIF-73; PRB-79 | `test_charge_policy`, `test_dc_charger_supervisor` |
| SWR-45 | La placa debe estimar el porcentaje de carga de la batería: sin red, por su tensión (de 10,50 V, el 0 %, a 12,73 V, el 100 %), y sólo puede bajar; con red, sumando la carga que entra sobre una capacidad de 9000 mAh. El porcentaje se guarda cada 5 puntos y se recupera al arrancar. **El indicador de batería y la alarma de batería baja están desactivados en esta versión** (apartado 5) | ARD | `test_battery_gauge`, `test_dc_battery_persist` |

### 3.7 Pulsioximetría

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-46 | La placa debe obtener de la biblioteca `incunest_afe4490` el estado de la sonda, el pulso, la saturación de oxígeno (SpO2), el índice de perfusión y la onda. Sólo con la sonda puesta en el paciente debe enviar a la pantalla la onda, 50 veces por segundo, y las cifras, 1 vez por segundo: pulso de 0 a 300 latidos por minuto, SpO2 de 0 % a 100 % e índice de perfusión de 0 % a 100 %, donde 0 quiere decir «sin valor». Una muestra con más de 1 s se toma como «sin lectura» | ARD; DIF-85 | `test_dc_spo2_link`, `test_vitals_out`, `test_afe_watchdog` |
| SWR-47 | La pantalla debe enseñar el pulso, la SpO2, el índice de perfusión y la onda (5 s) sólo con la sonda puesta y el enlace vivo, y sólo en su pantalla de bloqueo. Una cifra sin valor, o recibida hace más de 3 s, debe verse como «--». **El software no da ninguna alarma por los valores de SpO2 o de pulso** | DIF-13, DIF-16, DIF-17 | `test_dc_disp_vitals` |

### 3.8 Alarmas

La lista de las alarmas, con su prioridad, cuándo se declaran, cuándo se retiran y qué cortan, está en el anexo A, que forma parte de estos requisitos.

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-48 | La placa debe vigilar las condiciones del anexo A y, para cada una, declarar su alarma, retirarla y cortar las salidas como dice su fila. Los cortes térmicos y el calefactor que no se apaga nunca esperan a ninguna ventana | IEC 60601-2-19, 201.12.3 y 201.15.4.2.1; IEC 60601-1-8 | `test_dc_alarm_detectors`, `test_dc_alarm_engine`, `test_alarm_policy`, `test_alarms` |
| SWR-49 | Las alarmas de desviación de temperatura tienen una ventana de estabilización de 30 min, que empieza al arrancar y cada vez que se pasa de todo apagado a algún control encendido; cambiar la consigna o el modo no la abre de nuevo. Dentro de la ventana, una desviación baja no se evalúa; una desviación alta se declara, corta el calefactor y se ve en la pantalla, pero no suena hasta que la ventana termina. La desviación de humedad tiene su propia ventana de 30 min, que empieza cada vez que se enciende el control de humedad. Tras un reinicio que reanuda la terapia, las ventanas se dan por terminadas | ARD; DIF-199, DIF-200; IEC 60601-2-19, 201.15.4.2.1 dd) y ee) | `test_dc_alarm_detectors`, `test_alarm_window` |
| SWR-50 | El operador debe poder pausar el sonido de una alarma presente, de cualquier prioridad, durante 10 min. La pausa es de esa alarma sola: su señal visual sigue, el sonido vuelve solo al acabar la pausa y el operador puede reanudarlo antes. Una alarma nueva suena aunque haya otras en pausa. Mientras hay una pausa, la pantalla enseña que el sonido está pausado y el tiempo que queda | IEC 60601-2-19, 201.12.3.104; IEC 60601-1-8 | `test_alarms`, `test_alarm_policy` |
| SWR-51 | Una alarma enclavada (anexo A) debe seguir señalada, aunque su causa desaparezca, hasta que el operador la rearma en la pantalla. El rearme es de una alarma concreta y sólo se admite cuando su causa ha desaparecido; mientras la causa sigue, la pantalla no lo ofrece | DIF-159; IEC 60601-2-19, 201.15.4.2.1 aa) y bb) | `test_dc_alarm_engine`, `test_dc_hmi_alarms` |
| SWR-52 | El zumbador de la placa debe sonar con un patrón por prioridad, repetido mientras la alarma pide sonido: prioridad alta, 10 pulsos cada 10 s; media, 3 pulsos cada 25 s; baja, 1 pulso cada 30 s; cada pulso dura 150 ms. Con varias alarmas suena el patrón de la prioridad más alta de las que no están en pausa. Un sonido empezado dura al menos 1450 ms (alta) o 1000 ms (media y baja) aunque la causa desaparezca antes, salvo que el operador lo pause o rearme la alarma | DIF-46; IEC 60601-1-8 (señales sonoras) | `test_dc_alarm_buzzer`, `test_alarm_audio_pattern`, `test_alarms` |
| SWR-53 | La pantalla debe señalar las alarmas con una banda que queda por encima de cualquier pantalla y de cualquier diálogo: roja y parpadeando a 2 Hz la prioridad alta, ámbar y parpadeando a 0,67 Hz la media, cian y fija la baja, con «!!!», «!!» o «!» delante del título. Con varias alarmas, la banda enseña la de mayor prioridad (a igual prioridad, la que lleva más tiempo) y cuántas hay | DIF-21, DIF-32, DIF-33, DIF-34; IEC 60601-1-8 (señales visuales) | `test_dc_disp_alarm_view`, `test_dc_hmi_alarms` |
| SWR-54 | Al tocar la banda, la pantalla debe abrir la lista de las alarmas presentes y el registro de las anteriores. Cada alarma debe tener un título y un texto con lo que hay que hacer, en el idioma del equipo, y un solo botón según su estado: pausar el sonido, reanudarlo o rearmarla. Sin un estado actual de la placa no se ofrece ningún botón | DIF-32; IEC 60601-1-8 | `test_dc_disp_alarm_view`, `test_dc_hmi_alarms`, `test_alarm_text` |
| SWR-55 | La placa debe guardar en memoria no volátil las 10 últimas activaciones de alarma, con su hora de inicio y de fin (si hay hora) y, cuando existen, el límite y el valor que la hicieron saltar. Tras un reinicio, las que quedaron abiertas se cierran sin hora de fin | DIF-35 | `test_alarm_history`, `test_dc_alarm_engine` |
| SWR-56 | El operador debe poder probar las señales de alarma: la prueba hace sonar los tres patrones (baja, media y alta, 6,8 s en total) y enseña la banda en la pantalla, sin mover ningún actuador. No se admite con una alarma señalada y se interrumpe si aparece una | IEC 60601-2-19, 201.12.3.105 | `test_alarm_test`, `test_dc_alarm_engine` |
| SWR-57 | Si la placa deja de recibir señales de vida de la pantalla durante más de 5 s (o no ha recibido ninguna a los 15 s de arrancar), debe declarar la alarma de enlace perdido y sonar con su zumbador; las terapias siguen como estaban. Como señal de vida sólo vale un latido de la pantalla cuyo contador avanza, de modo que una pantalla con la interfaz parada también dispara la alarma | DIF-86 | `test_dc_alarm_detectors`, `test_dc_hmi_link` |
| SWR-58 | Si la pantalla deja de recibir un estado válido de la placa durante más de 5 s (15 s al arrancar), debe enseñar una banda propia de enlace perdido, hacer sonar su zumbador con el patrón de prioridad media, dejar de enseñar medidas como actuales («--») y desactivar los botones de las terapias. El operador puede pausar ese sonido 10 min; la pausa termina sola o al volver el enlace | DIF-23 | `test_dc_disp_link_watch`, `test_dc_disp_link_buzzer` |

### 3.9 Enlace entre la placa y la pantalla

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-59 | La placa y la pantalla deben hablarse por una línea serie a 115 200 baudios, con líneas de texto de campos separados por comas. Una línea demasiado larga (más de 255 caracteres en la placa, más de 1536 en la pantalla) o que no empieza por el prefijo esperado debe descartarse entera. **La línea no lleva suma de comprobación** (límite conocido de SWR-04) | ARD; DIF-90 | `test_dc_hmi_link`, `test_dc_disp_line_reader` |
| SWR-60 | La placa debe enviar a la pantalla su estado completo y la lista de alarmas señaladas cada 1 s, y sin esperar cuando cambian las alarmas, la terapia o el bebé; las medidas y la potencia real del calefactor y del humidificador, cada 1 s; la hora, cada 10 s y cuando cambia | ARD; DIF-53, DIF-181 | `test_dc_hmi_link` |
| SWR-61 | La placa sólo debe aceptar una orden de la pantalla que traiga exactamente sus diez campos y todos dentro de su rango; si no, la descarta entera. La pantalla sólo debe aceptar un estado de la placa con sus 24 campos, todos dentro de su rango; si no, lo descarta entero y sigue con el anterior hasta que caduque | DIF-204, DIF-221; PRB-123 | `test_dc_hmi_link` (23 líneas dañadas), `test_dc_disp_board_state` |
| SWR-62 | La pantalla no debe enviar ninguna orden antes de conocer el estado de la placa: hasta entonces sólo lo pide, cada 1 s. Una orden sólo sale cuando el operador toca, se construye sobre un estado recibido hace 2 s como mucho y cambia sólo lo tocado; se repite cada 1 s hasta que el estado de la placa la refleja y se abandona a los 10 s, avisando al operador de que no se ha aplicado | DIF-24, DIF-29 | `test_dc_disp_command` |

### 3.10 Interfaz de usuario

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-63 | La pantalla principal debe enseñar la hora y la fecha, el bebé al que se atiende, el estado de las alarmas y tres secciones: temperatura (aire y piel), fototerapia y humedad. Cada sección encendida enseña su medida, su consigna y, en temperatura, el modo que regula y la potencia del calefactor | DIF-07, DIF-18, DIF-22; IEC 60601-2-19, 201.12.2.101 y 201.12.2.102 | Ninguna |
| SWR-64 | La pantalla debe bloquearse sola tras 20 s sin tocarla, y cuando el operador pulsa el candado. Para desbloquearla hay que mantener pulsado 2 s. Bloqueada, enseña siempre las temperaturas de aire y de piel, la humedad, la consigna del modo que regula, el estado de las alarmas, el tiempo de fototerapia que queda, la hora y el bebé, y no deja actuar sobre la terapia | DIF-14, DIF-15, DIF-149; IEC 60601-2-19, 201.12.2.101 | `test_dc_disp_autolock` |
| SWR-65 | Encender la temperatura, la humedad o la fototerapia debe pasar por el asistente del bebé, que pregunta a qué bebé se atiende (uno registrado o uno nuevo) y propone la consigna de aire; el operador puede saltárselo y encender en manual, o cancelar sin encender nada. Con una alarma de prioridad alta no hay asistente: la terapia se enciende directamente. La temperatura y la humedad se apagan con un toque | DIF-01, DIF-02, DIF-05, DIF-116 | `test_dc_disp_wizard` |
| SWR-66 | Una medida no válida, o recibida hace más de 5 s, debe verse como «--», nunca con su última cifra. Sin hora, la pantalla enseña «--:--» | DIF-128 | `test_dc_disp_board_state` (la lectura) |
| SWR-67 | El modo piel sólo debe poder elegirse si está habilitado en los ajustes y la sonda de piel da una lectura válida; si no, la pantalla lo rechaza y avisa. La pantalla nunca cambia de modo por su cuenta | DIF-04, DIF-10, DIF-121, DIF-122; IEC 60601-2-19, 201.12.2.102 | `test_dc_disp_command` |
| SWR-68 | La pantalla debe decir al operador qué pasa con cada orden: que se está enviando, que se ha hecho o que la placa la ha rechazado o no contesta | DIF-24 | Ninguna |
| SWR-69 | La interfaz debe estar en español, inglés, francés y portugués, con el inglés por defecto, incluidos los textos de las alarmas. El idioma se elige en los ajustes y lo guarda la pantalla, que se lo repite a la placa cuando ésta informa de otro | DIF-127, DIF-132, DIF-133 | `test_dc_i18n`, `test_dc_disp_settings` |
| SWR-70 | El operador debe poder poner la fecha y la hora en la pantalla, con su huso horario (de UTC−12:00 a UTC+14:00, en cuartos de hora), para años de 2021 a 2099. La pantalla dice si la placa la ha aceptado, la ha rechazado o no contesta en 3 s | DIF-87, DIF-134 | `test_dc_disp_time_entry`, `test_dc_hmi_link` |
| SWR-71 | Los ajustes deben enseñar la versión de las dos imágenes, el número de serie y el estado de la conexión. El control de humedad puede ocultarse en los ajustes, pero no con la humedad en marcha, y una humedad en marcha se ve siempre | DIF-125, DIF-126, DIF-137, DIF-181 | `test_dc_disp_settings` |
| SWR-72 | La pantalla debe guardar la tendencia de las últimas 24 h de la temperatura de aire, la de piel y la humedad, con una muestra cada 10 s y las marcas de las alarmas, y enseñarla en una gráfica de 4 h, 12 h o 24 h. La tendencia es del bebé al que se atiende: se vacía al cambiar de bebé. La gráfica se cierra si aparece una alarma o se pierde el enlace | DIF-145 a DIF-152 | `test_dc_disp_trend_store`, `test_dc_disp_trend_policy`, `test_dc_disp_trend_events`, `test_dc_disp_trend_feed` |
| SWR-73 | La placa debe contar las horas de uso del calefactor, el ventilador, el humidificador y la lámpara, y la pantalla debe recordar al operador el mantenimiento cuando pasan de su límite (5000 h, 10 000 h, 2000 h y 10 000 h). Anotar un mantenimiento pide confirmación y sólo se da por hecho si la placa lo confirma | DIF-93, DIF-95, DIF-141, DIF-143, DIF-144 | `test_dc_usage_hours`, `test_service_calc`, `test_dc_disp_service` |

### 3.11 Bebés y sus datos

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-74 | La placa debe guardar hasta 3 bebés registrados a la vez, cada uno con su número, nombre (23 caracteres como mucho), semanas de gestación, sexo, último peso, hora de ingreso y de salida, y los minutos de control de temperatura, de humedad y de fototerapia que ha recibido. Con las 3 plazas ocupadas, la pantalla no deja registrar un cuarto | DIF-03, DIF-77 | `test_baby_profile`, `test_dc_baby_store`, `test_baby_protocol`, `test_dc_disp_profile` |
| SWR-75 | El bebé elegido en la pantalla pasa a ser el bebé al que se atiende cuando se ordena una terapia; no se cambia por otro con una terapia en marcha, y deja de serlo al apagarse la última. Los minutos de cada terapia se suman a ese bebé y se guardan cada 10 min, al parar y al cambiar de bebé; la fototerapia sólo cuenta con la lámpara encendida de verdad | DIF-78, DIF-79, DIF-94 | `test_dc_baby_session`, `test_dc_baby_store` |
| SWR-76 | Al apagarse la última terapia de un bebé, tras 5 s o más encendida y sin una alarma de prioridad alta, la pantalla debe ofrecer una vez anotar la salida: con la madre (el bebé sigue registrado) o el alta, con su desenlace. El alta anota la hora, pasa el bebé al historial y deja libre su plaza | DIF-11 | `test_dc_disp_wizard`, `test_dc_baby_session`, `test_baby_protocol` |
| SWR-77 | La placa debe conservar un historial de los últimos 1000 bebés dados de alta y, de cada bebé, su curva de peso (hasta 1000 pesadas con su hora). Las curvas de los bebés dados de alta ocupan como mucho 600 KiB y 128 ficheros: al pasar el límite se borra la más antigua. La pantalla enseña el historial de 10 en 10, del más reciente al más antiguo, y la curva de peso con 50 puntos como mucho | DIF-12, DIF-84 | `test_dc_baby_store`, `test_baby_profile` |
| SWR-78 | Al arrancar, la placa debe reparar un alta que un reinicio dejó a medias (devuelve el bebé a su plaza) y no debe dar a un bebé nuevo un número ya usado. Un fichero de datos con un formato o un tamaño que no es el esperado no se usa. Si el sistema de ficheros no se puede abrir, se formatea, con lo que el historial y las curvas se pierden, y queda apuntado como error | DIF-81, DIF-83, DIF-84 | `test_dc_baby_store` |

### 3.12 Ajustes guardados

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-79 | Los ajustes de la unidad (número de serie, modo, consignas, cortes térmicos, calibración de la sonda de piel, parámetros del ventilador, límite de corriente, horas de uso y los demás) deben guardarse en la memoria no volátil con los mismos nombres y tipos que usa ARD, para que una unidad pueda pasar de un firmware al otro sin perderlos. Al leerlos, un valor que no es válido o está fuera de su rango se sustituye por su valor por defecto y se apunta en el registro; los cortes térmicos se llevan al rango de 34 °C a 40 °C. Si la memoria no se puede leer, la placa trabaja con los valores por defecto sin borrar ni escribir nada | Arquitectura, 7.1; PRB-132 | `test_dc_settings`, `test_runtime_config` |
| SWR-80 | La orden de terapia en vigor (qué está encendido, modo, consignas y tiempo de fototerapia) debe guardarse cuando cambia, para poder reanudarla (SWR-83); si la escritura falla, se reintenta cada 1 s. La pantalla sólo guarda en su memoria el idioma, si el control de humedad está a la vista, el aplazamiento del recordatorio de mantenimiento y el huso de su reloj: no guarda consignas, ni el estado de la terapia, ni nombres de bebés | PRB-128; DIF-06, DIF-27, DIF-131 | `test_dc_hmi_link`, `test_dc_disp_settings` |

### 3.13 Reloj

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-81 | La placa sólo debe aceptar una hora entre el 2021-01-01 y el 2100-01-01. Una hora nueva sustituye a la que hay sólo si su fuente es de igual o mayor rango, en este orden creciente: la red móvil, el reloj de la pantalla, el servidor de hora de internet y la puesta a mano por el operador. Un huso puesto a mano no lo cambia ninguna fuente automática. Sin hora, la placa lo dice y la pantalla enseña «--:--» | DIF-87, DIF-187 | `test_time_source`, `test_tz_source`, `test_civil_time` |
| SWR-82 | La hora debe sobrevivir a un apagado gracias al reloj de la pantalla (PCF8563): la pantalla lo pone en hora con la de la placa y se la ofrece cuando la placa no tiene, salvo que ese reloj marque que perdió su alimentación o dé una fecha imposible. Tras un reinicio en caliente la placa recupera la hora que tenía, si se guardó hace menos de 10 min | DIF-91, DIF-92, DIF-139; PRB-80 | `test_dc_clock_keep`, `test_dc_disp_rtc_policy`, `test_dc_disp_rtc_codec` |

### 3.14 Arranque, reinicios y vigilancia

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-83 | Al arrancar, la placa debe dejar todas las salidas apagadas antes de hacer nada más. Tras un arranque en frío no se enciende nada que la pantalla no ordene en esa sesión (SWR-10, SWR-11) y se hacen las pruebas del ventilador y del calefactor (SWR-36, SWR-31). Tras un reinicio en caliente se reanudan el control de temperatura y la fototerapia que estaban en marcha, con su consigna y su tiempo, sin repetir las pruebas de arranque; la humedad no se reanuda | PRB-63; Arquitectura, 7.2 y 7.3; IEC 60601-2-19, 201.11.8 | `test_dc_settings`, `test_dc_hmi_link` |
| SWR-84 | Las tareas de control de los actuadores, de alarmas y de enlace de la placa deben estar bajo el vigilante de tareas: si una de ellas deja de dar señales durante 5 s, la placa se reinicia. **La tarea de los sensores no está vigilada** (PRB-142) | DIF-96; IEC 60601-1, 14 | Ninguna |
| SWR-85 | Tras un reinicio por un fallo del programa, por el vigilante o por una caída de tensión, la placa debe preparar un informe con el motivo, cuántos reinicios lleva desde el encendido, las últimas líneas de su registro y, si lo hay, qué tarea falló y dónde. Debe enviarlo al servidor cuando haya conexión y conservarlo, mientras no se apague, hasta que el servidor confirma que lo ha recibido | DIF-163, DIF-226; PRB-137 | `test_dc_crash_report` (el formato) |

### 3.15 Conexión y servidor

Nada de este apartado interviene en el control térmico ni en las alarmas: sin red, el equipo trabaja igual.

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-86 | La placa debe conectarse por WiFi con las credenciales guardadas en la unidad; no hay ninguna red escrita en el programa, y la contraseña nunca se escribe en el registro. Sin conexión lo intenta cada 30 s. Una red nueva se prueba primero y sólo se guarda si la placa consigue unirse; tras 3 intentos fallidos vuelve a la que tenía | DIF-97 a DIF-101 | `test_dc_wifi_policy` |
| SWR-87 | Si la imagen se compila con el módem 2G, la placa debe usar el WiFi siempre que lo tenga y pasar al 2G cuando lleva 30 s sin él. Si el módem no consigue conexión, se apaga y lo reintenta con esperas crecientes, de 30 s a 30 min. El estado del 2G (sin tarjeta SIM, sin cobertura y los demás) se enseña en los ajustes, sin alarma. **En esta versión el 2G está apagado por defecto y sin terminar** | DIF-172 a DIF-184; decisión de Alex (sin alarma) | `test_dc_modem_link`, `test_gprs_boot_policy` |
| SWR-88 | La conexión con el servidor debe ir cifrada (MQTT sobre TLS), comprobando el certificado y el nombre del servidor. Un equipo sin credencial propia se da de alta solo, con el nombre `IncuNest-` y su número de serie, y guarda la credencial que recibe. Una conexión que no se abre se abandona (40 s por WiFi, 90 s por 2G) y se reintenta | DIF-104, DIF-105; PRB-109 | `test_dc_tb_provision`, `test_dc_tb_telemetry` |
| SWR-89 | La placa debe enviar al servidor, cada 5 s por WiFi (por 2G: cada 60 s con el control encendido, 180 s con sólo fototerapia y 3600 s en reposo), las medidas, el estado de las terapias, las consignas, las horas de uso y el estado de cada alarma, y, al conectar, la identificación del equipo: número de serie, versión y motivo del último reinicio. Una medida sin valor no se envía. Lo que no se puede enviar no se guarda para después | DIF-106, DIF-183, DIF-186 | `test_dc_tb_telemetry`, `test_therapy_off_edge` |
| SWR-90 | La placa sólo debe aceptar del servidor cuatro órdenes: reiniciar, cambiar la red WiFi, volver a mirar si hay una actualización y enviar una muestra de la onda de pulsioximetría. **Ninguna orden del servidor cambia una consigna, un modo ni enciende o apaga una salida.** La de cambiar la red WiFi sólo se acepta con un nombre de 1 a 32 bytes y una contraseña de 8 a 63 caracteres ASCII imprimibles (desde la placa base 0.4.7). La de reiniciar se rechaza con cualquier terapia en marcha o cualquier salida alimentada; si se acepta, la placa espera 3 s, lo vuelve a comprobar, reinicia también la pantalla y no reanuda ninguna terapia | DIF-97; DIF-232 | `test_dc_tb_rpc`, `test_remote_restart_policy` |

### 3.16 Actualización del firmware

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-91 | La placa sólo debe descargar una imagen de actualización que el servidor le asigne con el nombre de su modelo de placa y una versión distinta de la que está en marcha, por WiFi, y nunca con un control o la fototerapia ordenados: si se ordena una terapia a mitad de la descarga, la abandona y la empieza de nuevo cuando la terapia termina | DIF-162, DIF-185, DIF-224 | `test_dc_tb_ota` |
| SWR-92 | Antes de dar por buena una imagen descargada, la placa debe comprobar que es de este proyecto, que su resumen SHA-256 es el anunciado y que su firma es válida. La placa no se reinicia sola tras descargarla: la imagen nueva entra en el siguiente arranque. Una imagen que ha fallado, o de la que ya se volvió atrás, no se intenta otra vez | DIF-161, DIF-162; Arquitectura, 5.4 | `test_dc_tb_ota` (proyecto y resumen; la firma no) |
| SWR-93 | Una imagen nueva de la placa debe confirmarse sola si la placa obtiene dirección por WiFi en los 120 s siguientes a su primer arranque; si no, la placa vuelve a la imagen anterior, esperando antes a que los actuadores estén apagados. **La pantalla no tiene actualización remota en esta versión** | README; Arquitectura, 5.4 | Ninguna |

### 3.17 Test de hardware

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-94 | El test de hardware debe pedirse desde la pantalla (mantenimiento), que antes pregunta si la incubadora está vacía, y sólo con los controles y la fototerapia apagados. Debe terminar, apagándolo todo, si el operador lo interrumpe, si la pantalla se bloquea o deja de contestar 5 s, si llega una orden de terapia o si dura más de 6 min | DIF-166, DIF-170 | `test_dc_disp_hw_test` |
| SWR-95 | El test debe hacer los pasos del anexo B, primero los que no encienden ninguna salida, y dar para cada uno un resultado (pasa, falla, aviso o no aplicable) y un recuento final. El calefactor y la lámpara sólo se prueban si antes pasa el ventilador. El resultado de un test completo se envía al servidor | DIF-167, DIF-168, DIF-169, DIF-180, DIF-230 | `test_dc_hw_test` |

### 3.18 Construcción de la imagen

| Id | Requisito | Origen | Prueba de PC |
| --- | --- | --- | --- |
| SWR-96 | El servidor de pruebas del banco (lectura del estado, grabación por WiFi, inyección de mensajes, medidas y alarmas fingidas, mando directo de actuadores) sólo debe existir en una imagen compilada con su opción. Una imagen de producto se compila sin ella. Con la opción puesta, el servidor no arranca si su contraseña está vacía o es la de ejemplo | Arquitectura, 5.5; liberación, apartado 2 | Ninguna |
| SWR-97 | Cada imagen debe anunciar su versión `mayor.menor.parche`: la placa, como `DC-` y su versión, a la pantalla y al servidor, y la pantalla la enseña junto con la suya | README, «Versiones» | Ninguna |

## 4. Lo que pide el apartado 5.2.2 de la IEC 62304 y dónde está

| Tipo de requisito | Dónde |
| --- | --- |
| Funcionales y de capacidad | Apartados 3.1 a 3.7 |
| Entradas y salidas del sistema | Apartado 2 y apartados 3.1 a 3.6; el detalle eléctrico, en el apartado 5.2 de la arquitectura |
| Interfaces con otros sistemas | Apartados 3.9 (pantalla), 3.15 (servidor) y 3.16 (actualización) |
| Alarmas, avisos y mensajes al operador | Apartado 3.8 y anexo A; SWR-68 |
| Seguridad de la información | SWR-86, SWR-88, SWR-90, SWR-92 y SWR-96. Los hallazgos abiertos de este tipo sólo se citan por su identificador (PRB-115, PRB-119, PRB-129, PRB-130, PRB-141, PRB-143): el repositorio es público |
| Interfaz de usuario | Apartado 3.10. **No hay todavía un expediente de aptitud de uso** (IEC 62366-1) |
| Datos y su almacenamiento | Apartados 3.11 y 3.12 |
| Instalación y aceptación en el lugar de uso | SWR-94 y SWR-95 (test de hardware). **Falta el procedimiento de grabación de fábrica** |
| Funcionamiento y mantenimiento | SWR-73, SWR-85, SWR-91 a SWR-93 |
| Red informática | Apartado 3.15 |
| Mantenimiento por el usuario | SWR-73 |
| Reglamentarios | Las cláusulas citadas en la columna «Origen» y el apartado 5 |
| Medidas de control del riesgo hechas con software (5.2.3) | SWR-01 a SWR-12, en [seguridad_software.md](seguridad_software.md), y SWR-28 a SWR-33, SWR-48 a SWR-58. **Sin el expediente de riesgos no se puede decir que estén todas** |

## 5. Lo que las normas piden y este software no hace, o hace de otro modo

Lista de trabajo, no una evaluación de conformidad. Las cláusulas son de la IEC 60601-2-19:2020 salvo que se diga otra cosa.

| Cláusula | Qué pide | Qué hace DC | Estado |
| --- | --- | --- | --- |
| 201.15.4.2.1 aa) | Corte térmico independiente del regulador, que actúe con la temperatura de la incubadora en 38 °C como mucho | El corte de aire está en 40,0 °C por defecto, lo hace el mismo ESP32-S3 que regula y, sin un STS35 montado, lee el mismo sensor (PRB-04) | **No cumple.** La placa V19 no tiene corte por hardware; ver el apartado 1 de [seguridad_software.md](seguridad_software.md) |
| 201.15.4.2.1 bb) | En modo piel, corte independiente a 40 °C como mucho | El mismo corte de aire de 40,0 °C, no independiente | **No cumple** la independencia |
| 201.15.4.2.1 dd) | Alarma con más de ±3 °C de desviación del aire; calefactor apagado con +3 °C | Alarma y corte con más de 1,0 °C (anexo A, alarmas 8 y 9) | Más estricto que la norma; heredado de ARD, sin justificación escrita |
| 201.15.4.2.2.101 | Consigna de aire por encima de 37 °C sólo con una acción especial del operador, con aviso luminoso y un segundo corte a 40 °C | La pantalla no pasa de 37,0 °C (SWR-24), pero la placa admite por el enlace hasta 39 °C (SWR-04) | Sin riesgo con esta pantalla; el rango de la placa queda más ancho que lo que nadie puede pedir |
| 201.7.4.2 | Paso de la consigna de piel de 0,25 °C como mucho | La consigna de piel es fija (36,5 °C) | Decisión de diseño (DIF-09); por confirmar |
| 201.12.1.105 | Indicación de la temperatura de la incubadora por un medio independiente del que regula | La segunda temperatura de aire (SWR-14) sólo existe con un STS35 montado y no se enseña en la pantalla | **Falta** |
| 201.12.2.101 | La temperatura de piel, a la vista de forma continua | Bloqueada, la pantalla la enseña siempre (SWR-64). Desbloqueada y con el control de temperatura apagado, la sección de temperatura oculta sus medidas (DIF-18, DIF-22) | Por valorar |
| 201.12.3.103 | Alarma sonora y visible al faltar la alimentación, durante 10 min | Alarma 7 (anexo A), de prioridad media. Depende de la batería y del cargador | Sin probar con un corte real de la red |
| 201.11.8 | Tras un corte de hasta 10 min no cambian la consigna ni los valores preajustados | Las consignas se conservan; la terapia vuelve apagada y con una alarma (SWR-11) | Por confirmar que el estado encendido o apagado no cuenta como valor preajustado |
| 201.12.1.101, .104, .106, .107 y .108 | Estabilidad (0,5 °C), exactitud (1,5 °C en aire; 0,7 °C en piel), tiempo de calentamiento y sobreimpulso (2 °C) | No hay requisitos de software con esas cifras: el regulador es el de ARD | **Falta** el requisito y la prueba del sistema en una incubadora |
| 201.12.1.103 y 201.12.1.109 | Exactitud de la temperatura de piel (±0,3 °C) y de la humedad (±10 % de humedad relativa) | La cadena de medida de SWR-17 y el SHTC3, sin un cálculo de error escrito | **Falta** la justificación |
| 201.9.6.2.1.102 | Nivel del sonido de alarma: 65 dB(A) a 3 m, que el operador puede bajar hasta 50 dB(A) | El volumen es fijo (SWR-52) | Hay que medirlo; es del sistema |
| IEC 60601-1-8 | Sistema de alarmas: prioridades justificadas con el riesgo, y qué pasa si el propio sistema de alarmas falla | Las prioridades son las heredadas de ARD. No hay alarma por fallo del zumbador de la placa, ni por la pérdida del medidor de la corriente total | **Falta** la justificación de las prioridades (expediente de riesgos) y la revisión cláusula a cláusula |
| IEC 60601-2-50 | Fototerapia | Sólo SWR-39 a SWR-42 y SWR-09 | **Sin revisar** contra la norma |

Además, sin norma que lo pida pero con efecto en el uso: la alarma de batería baja y el indicador de batería están desactivados (SWR-45); no hay alarmas de SpO2 ni de pulso (SWR-47); la tarea de los sensores no está bajo el vigilante (SWR-84); el aviso a la familia que llega del servidor no se enseña en la pantalla; la pantalla no tiene forma de dar una red WiFi a la placa (un equipo nuevo usa la red ya guardada), y el 2G está sin terminar (SWR-87).

## 6. Trazabilidad

- **De cada requisito a su prueba de PC:** la última columna de cada tabla. De los 85 requisitos de este documento, 16 no tienen ninguna: son los que viven en el código que une la lógica con el hardware (`main/`), que no se prueba en el PC.
- **De cada requisito a su prueba en el banco:** falta (apartado 7).
- **De cada requisito de seguridad a su peligro:** sólo para SWR-01 a SWR-12, en [seguridad_software.md](seguridad_software.md). Los requisitos de este documento no cuelgan todavía de un peligro ni de una medida de control, porque el expediente de riesgos no existe.
- **De cada requisito a un requisito del sistema:** no hay requisitos del sistema escritos.
- **De cada requisito al código:** por el nombre de las pruebas y por el apartado 2 de [arquitectura_software.md](arquitectura_software.md). No hay una tabla requisito a fichero para SWR-13 en adelante.

## 7. Qué falta y qué queda abierto

1. **Revisión por una persona.** Este documento lo ha escrito el mismo asistente que el código, leyendo el código. Tiene que leerlo alguien que conozca el equipo y decir qué requisito es de verdad el querido y cuál es sólo «lo que hace».
2. **Requisitos del sistema y uso previsto**, de los que estos deben colgar.
3. **Repartir las pruebas del banco** requisito por requisito y escribir el protocolo de la prueba del sistema.
4. **Las cifras sin justificar.** Casi todos los umbrales y tiempos vienen de ARD. Los marcados como provisionales en [seguridad_software.md](seguridad_software.md) (10 V y 60 s de la subtensión, 15 min del control apagado con bebé, 2,0 A de la lámpara) siguen siéndolo.
5. **Lo que no cumple** del apartado 5.
6. **Numeración.** La serie SWR-nn tiene dos cifras y este documento llega a SWR-97. Para caber, varios requisitos juntan más de un comportamiento, y lo correcto es uno por requisito. Hay que decidir si la serie pasa a tres cifras antes de partirlos.
7. **Hallazgos que han salido al escribirlo** (en el registro de hallazgos):
   - PRB-148: la alarma de fallo del cargador (anexo A, alarma 24) no saltaba si el BQ25730 dejaba de contestar mientras su patilla CHRG_OK seguía dando lectura, que es lo normal: no hacía lo que dice DIF-201. **Arreglado en la placa base 0.4.6**, con su prueba de PC (`test_dc_charger_silence`). En el banco (2026-12-31) la 0.4.6 no da la alarma con el cargador contestando; el caso del cargador mudo no se ha provocado.
   - PRB-149: la orden remota de cambiar la red WiFi no pasaba las mismas comprobaciones que la que llega por el enlace. **Arreglado en la placa base 0.4.7** (DIF-232, aprobada por Alex el 2026-12-31), con su prueba de PC; sin probar en el banco con una orden real del servidor.
   - PRB-150: el calor que pide el test de hardware o el banco no espera a la prueba de arranque del calefactor cuando está pendiente (SWR-31) ni pasa por el tope de la alimentación (SWR-27); el control sí. El test usa el 40 %, por debajo de cualquier tope, así que el tope sólo se salta desde el servidor de banco.
8. **Comentarios y documentos atrasados** que esta lectura ha encontrado y que hay que poner al día: el apartado 5.1 de la arquitectura (longitud de la línea y qué cuenta como señal de vida), su apartado 5.2 (cuál es el sensor redundante), el README de `incunest_dc_control` (parte integral del modo piel; duración de la prueba del calefactor) y el apartado «Funciones de ARD que DC todavía no tiene» de las diferencias (el test de hardware ya está).

## Anexo A. Alarmas

Prioridades: alta, media y baja. «Enclavada»: sigue señalada, aunque su causa desaparezca, hasta que el operador la rearma (SWR-51). «Corta»: C, el calefactor; V, el ventilador y la habilitación común; H, el humidificador; L, la lámpara; B, además retiene el control de temperatura, que vuelve solo al terminar la alarma (SWR-10). Las alarmas 18, 19 y 22 existen en la lista por compatibilidad con ARD y en DC no tienen quien las declare.

| Id | Alarma | Prioridad | Se declara cuando | Se retira cuando | Enclavada | Corta | Requisito o cláusula |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | Corte térmico por aire | Alta | La mayor de las temperaturas de aire supera el corte (40,0 °C por defecto; de 34 °C a 40 °C). Sin espera | Baja a 39,0 °C o menos (o al corte menos 0,5 °C, si es menor) y el operador la rearma | Sí | C; H y L mientras dura la causa | SWR-05; 201.15.4.2.1 aa) y bb) |
| 2 | Corte térmico por piel | Alta | La temperatura de piel supera el corte (38,0 °C por defecto). Sin espera | Baja al corte menos 0,2 °C y el operador la rearma | Sí | C; H y L mientras dura la causa | SWR-03, SWR-05 |
| 3 | Fallo del sensor de aire | Alta | Más de 5 s sin una lectura buena de aire, con o sin control encendido | Llega una lectura buena | No | C | SWR-05 |
| 4 | Fallo de la sonda de piel en modo piel | Alta | Control encendido en modo piel y más de 5 s sin lectura de la sonda | Llega una lectura buena, se apaga el control o se pasa a modo aire | No | C | 201.12.3.102 |
| 5 | Fallo del ventilador | Alta | Ventilador alimentado, pasados 6 s de su arranque, por debajo de 3000 rpm durante 5 s; o prueba de arranque fallida | Gira a 3300 rpm o más; la declarada en marcha, también al dejar de alimentarlo | No | C, H, L, B | SWR-08; 201.12.3.101 |
| 6 | Salida de aire obstruida | Alta | Regulando la velocidad, la potencia del ventilador pasa de 220 de 255 durante 5 s; o lo ve la prueba de arranque | La potencia baja a 200 de 255 o menos, o el ventilador se para | No | C | 201.12.3.101 |
| 7 | Corte de la red | Media | 2 lecturas seguidas sin red (0,4 s), si antes se vio la red | 10 lecturas seguidas con red (2 s) | No | Nada | 201.12.3.103 |
| 8 | Aire por encima de la consigna | Media | Control en modo aire y aire más de 1,0 °C por encima de la consigna. Corta sin espera; no suena dentro de la ventana de estabilización | La desviación baja a 0,95 °C, se apaga el control o se cambia de modo | No | C | 201.15.4.2.1 dd) |
| 9 | Aire por debajo de la consigna | Media | Control en modo aire, fuera de la ventana, y aire más de 1,0 °C por debajo de la consigna | Igual que la 8 | No | Nada | 201.15.4.2.1 dd) |
| 10 | Piel por encima de la consigna | Media | Como la 8, en modo piel y con la sonda de piel | Igual que la 8 | No | C | 201.15.4.2.1 ee) |
| 11 | Piel por debajo de la consigna | Media | Como la 9, en modo piel | Igual que la 8 | No | Nada | 201.15.4.2.1 ee) |
| 12 | Fallo del calefactor | Media | La prueba de arranque del calefactor falla (SWR-31), o el fallo estaba guardado de antes de un reinicio | No se retira hasta un arranque en frío con la prueba pasada | Sí | C, B | SWR-06 |
| 13 | Subtensión | Media | Tensión de alimentación por debajo de 8,0 V | 60 s seguidos en 10,0 V o más | No | C, V, H, L, B | SWR-02 |
| 14 | Enlace con la pantalla perdido | Media | Más de 5 s sin señal de vida de la pantalla (15 s al arrancar) | Llega una señal de vida | No | Nada | SWR-57 |
| 15 | Fallo de la sonda de piel en modo aire | Baja | Control en modo aire y una sonda que leía deja de hacerlo más de 5 s | Llega una lectura buena, se apaga el control o se cambia de modo | No | Nada | 201.12.3.102 |
| 16 | Desviación de humedad | Baja | Control de humedad encendido, fuera de su ventana, y más de 10 % de humedad relativa de diferencia con la consigna | La diferencia baja a 5 % o se apaga el control | No | Nada | — |
| 17 | Fallo del medidor de corriente del calefactor | Media | 10 lecturas fallidas seguidas (2 s) | 60 s contestando sin un fallo | No | C | SWR-07 |
| 20 | Fallo de la lámpara | Media | Lámpara ordenada con menos de 0,05 A o sin medida durante 5 s; o exceso de corriente (SWR-09) | 0,08 A o más, o se apaga la fototerapia | No | Nada (el exceso apaga la lámpara) | SWR-09, SWR-41 |
| 21 | Batería baja | Alta | **Desactivada en esta versión.** Batería descargándose con el 10 % o menos | — | No | Nada | SWR-45 |
| 23 | Calefactor que no se apaga | Alta | Calefactor mandado a cero y más de 3,0 A de corriente total (SWR-01), o guardada de antes de un reinicio | No se retira hasta apagar y encender | Sí | C, V, H, L, B | SWR-01, SWR-06 |
| 24 | Fallo del cargador | Baja | El cargador lleva 30 s sin contestar, o pasan 30 s sin ninguna lectura válida de la red, o falla la configuración del cargador al volver la red | Deja de cumplirse | No | Nada | DIF-201 |
| 25 | Sobrecarga del humidificador | Baja | El conector del humidificador señala sobrecarga con el humidificador encendido | Se apaga el control de humedad | No | Nada (el control ya lo apaga) | SWR-38 |
| 26 | Terapia interrumpida | Media | Arranque en frío con una terapia guardada como en marcha | El operador la rearma o enciende una terapia | Sí | Nada | SWR-11 |
| 27 | Control apagado con bebé | Media | Control de temperatura apagado 15 min con un bebé registrado y sin salida anotada | Se enciende el control, se anota la salida o el operador la rearma | Sí | Nada | SWR-12 |

## Anexo B. Pasos del test de hardware

«No aplicable» son los pasos de una placa de sensores que DC no gobierna; se conservan para que la lista sea la misma que la de ARD.

| Id | Paso | Qué comprueba |
| --- | --- | --- |
| 0 | Información del sistema | Memoria interna libre al pedir el test: 40 KiB o más |
| 1 | Medidores de corriente | Contestan los dos INA3221 |
| 2 | Consumo en reposo | Corriente total de 1,0 A como mucho, media de 2 s |
| 3 | Cargador | El BQ25730 ha contestado en los últimos 3 s |
| 4 | Fuente de alimentación | No aplicable en DC |
| 5 | Sonda de piel | Lectura reciente entre 1 °C y 60 °C |
| 6 | Sensor de aire | Lectura válida |
| 7 a 11 | Placa de sensores | No aplicable en DC |
| 12 | Actuadores | Ventilador: de 0,03 A a 0,8 A y sin obstrucción. Si pasa: calefactor al 40 % durante 4 s, con una corriente de 0,6 A a 6,5 A; lámpara al 10 % durante 3 s, con 0,05 A o más |
| 13 | Velocidad del ventilador | 3000 rpm o más |
| 14 | Humidificador | Encendido 3 s: la corriente total sube entre 0,020 A y 0,800 A, sin sobrecarga del conector |
| 15 | Zumbador | Suena la prueba de alarmas y el operador contesta si lo ha oído; sin respuesta en 60 s, aviso |
| 16 | Pulsioxímetro | Llegan muestras del AFE4490 en 0,5 s |
| 17 | Sonda de pulsioximetría | Señal válida; sin dedo o sin sonda, aviso |
| 18 | Enlace con la pantalla | La pantalla contesta |
| 19 a 22 | Módem 2G | El SIM800C contesta, la tarjeta SIM está lista, hay señal y hay conexión; con el 2G apagado, no aplicable |
| 23 | WiFi | Unida a la red; si no, aviso |
| 24 | Alta en el servidor | El equipo tiene su credencial; si no, aviso |
| 25 | Hora | Hay alguna fuente de hora; si no, aviso |
| 26 | Memoria de ajustes | Quedan entradas libres |
| 27 | Sistema de ficheros | Está montado |
| 28 | Activación de la tarjeta SIM | Consulta la tarjeta SIM al proveedor y la activa sólo si está inactiva; por WiFi |

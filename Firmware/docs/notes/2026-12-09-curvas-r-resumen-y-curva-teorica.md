# Resumen de las curvas R y dónde encaja la curva teórica sin calibración

Lista corta de las curvas R que estamos comparando, puestas en una misma
escala, y el sitio que ocupa la curva teórica calculada el 2026-12-09 con el
espectro real de las sondas Medle ST-S0163.

Esta nota no cambia nada en el código. Es un resumen para orientarse; el
detalle está en:

- Registro completo de curvas: `PulseNest/docs/spo2_r_curves.md`.
- Medidas del espectrómetro: `2026-11-23-espectrometro-sondas-y-error-spo2.md`
  (en esta carpeta).
- Cálculo de la curva teórica: `rcurve.py` y `rcurve.txt`, fuera de Git, en
  `C:\PRJ\MOW\Misc\Equipments\Spectral_Analyzer_MSC15\analysis_2026-11-19\`.

## 1. Cómo se comparan

Los coeficientes de una recta SpO2 = a − b·R no se pueden comparar entre
curvas: la R depende de las longitudes de onda, de la geometría de la sonda y
de cómo se calcula. Lo que sí se compara es **qué R corresponde a cada
saturación**.

## 2. Las curvas

| # | Curva | Qué es | R al 100 % | 95 % | 90 % | 85 % |
|---|---|---|---|---|---|---|
| | **A. Nuestras, medidas con la sonda Medle** | | | | | |
| 1 | Neonatal, 123,98 − 39,13·R | La que usa la librería. Pie de neonato, contra el monitor Mindray con módulo Nellcor | 0,61 | 0,74 | 0,87 | 1,00 |
| 2 | Simulador MS100, 121,06 − 39,11·R | Nuestra sonda en el simulador con su tabla "Nellcor" | 0,54 | 0,67 | 0,79 | 0,92 |
| 3 | Dedo de adulto | Solo diagnóstico, rango 93–99 %. Unos 3 puntos por debajo de la 1, cerca de la 2 | ~0,53 | ~0,66 | — | — |
| | **B. Tablas del simulador MS100, leídas en su pantalla** | | | | | |
| 4 | Nellcor | | 0,46 | 0,64 | 0,78 | 0,90 |
| 5 | Masimo | | 0,48 | 0,66 | 0,81 | 0,94 |
| 6 | Nihon-Kohden | | 0,49 | 0,66 | 0,82 | 0,96 |
| 7 | Ohmeda | | 0,50 | 0,69 | 0,86 | 1,01 |
| | **C. Publicadas** | | | | | |
| 8 | Clásica, 110 − 25·R | Convenio de libro (TI TIDA-00301), 660/940 nm; sin estudio medido detrás | 0,40 | 0,60 | 0,80 | 1,00 |
| 9 | Blaney 2026, 116,73 − 32,53·R | La única ajustada con sangre arterial y datos abiertos; dedo, 660/910 nm | 0,51 | 0,67 | 0,82 | 0,98 |
| | **D. Teóricas, sin calibración** | | | | | |
| 10 | Beer-Lambert, rojo en 665 nm | Una sola longitud de onda, caminos ópticos iguales | 0,25 | 0,37 | 0,50 | 0,62 |
| 11 | **Beer-Lambert, espectro real de nuestras sondas** | Calculada el 2026-12-09 con el espectro medio del lote | 0,28 | 0,41 | 0,54 | 0,68 |
| 12 | Beer-Lambert modificada (Blaney 2024), 108 − 23·R | Teoría más un parámetro ajustado: camino del IR 0,65 veces el del rojo | 0,35 | 0,57 | 0,78 | 1,00 |

Para leer la tabla:

- Las curvas 1 a 3 usan el método R-METHOD-2 de la librería.
- Las tablas 4 a 7 están en la escala de la pantalla del simulador; nuestra R
  sale un 4,5 % más alta que esa.
- La curva 3 se da con la pendiente de la 1 (39,13); su rango es demasiado
  estrecho para ajustar una pendiente propia.
- Las curvas 10 y 11 usan los coeficientes de Prahl y el IR de la hoja de
  datos (905 nm, línea única). Con los 65 nm de anchura del IR, la 11 sube un
  2 % (0,29 / 0,42 / 0,56 / 0,70).
- El registro tiene más curvas publicadas (Maxim, Stubán, Life Meter,
  Reynolds). Se dejan fuera: son de otros sensores y no cambian la conclusión.
- Ninguna de las nuestras es una calibración según ISO 80601-2-61 (hipoxia
  controlada contra cooxímetro).

## 3. Dónde encaja la curva teórica (la 11)

![Curvas R principales: SpO2 frente a R](2026-12-09-curvas-r-principales.png)

La gráfica dibuja las curvas 1, 2, 3, 8, 9, 11 y 12 de la tabla. La genera
`plot_rcurves.py`, junto a `rcurve.py`.

- **Es la más baja de todas.** Las curvas empíricas, nuestras o ajenas, dan
  una R entre 1,4 y 2,2 veces mayor a la misma saturación.
- **Usada tal cual, leería de 11 a 12 puntos de menos.** Con la R que la
  curva neonatal asigna a cada saturación:

  | Saturación según la curva 1 | R | Lectura con la curva 11 |
  |---|---|---|
  | 100 % | 0,61 | 87,5 % |
  | 95 % | 0,74 | 82,9 % |
  | 90 % | 0,87 | 78,6 % |
  | 85 % | 1,00 | 74,4 % |

- **La diferencia no es un factor fijo.** El cociente entre la R de la curva
  1 y la de la 11 vale 2,2 al 100 %, 1,8 al 95 %, 1,6 al 90 % y 1,5 al 85 %.
  No basta con multiplicar la teórica por una constante.
- **La 12 es el puente.** Es la misma teoría con el cociente de caminos
  ópticos ajustado, y ya cae en la zona de la clásica (la 8). Es lo que hacen
  en la práctica los métodos "sin calibración" que funcionan: vuelven a
  ajustar algo con datos.
- **Lo que la 11 aporta que las demás no:** es la única que dice cuánto
  cambia la R al cambiar el espectro del LED. Sirve para las sensibilidades
  (de sonda a sonda y de lote a lote), no para dar la SpO2.
- **El espectro real importa.** La 11 queda un 10 % por encima de la 10: el
  rojo se comporta como una línea en 656 a 658 nm, no en su pico (665) ni en
  su centro (663). Tratar el rojo como una línea en 665 nm equivale a leer de
  menos 1,4 puntos al 97 % y 2,6 al 80 %.

## 4. Límites de la curva teórica

- No tiene en cuenta la dispersión del tejido (Beer-Lambert puro).
- Supone el mismo camino óptico para el rojo y el infrarrojo.
- Depende de la tabla de coeficientes de extinción que se use (aquí, Prahl).
- La cola del espectro rojo por debajo de 640 nm lleva el 6,5 % de la
  potencia y puede ser en parte ensanchamiento del espectrómetro (10 nm de
  ancho de banda óptico). Sin ella, la R al 97 % baja de 0,357 a 0,340.
- El espectro del IR no está medido: el MSC15 llega a 830 nm.

## 5. Lo que sigue sin explicar

No tiene que ver con la curva teórica: la curva neonatal (la 1) está unos
3 puntos por encima de la del simulador y la del dedo de adulto (la 2 y la
3), con la misma pendiente. Los candidatos están en el rationale de la
librería (§18) y en `PulseNest/docs/spo2_r_curves.md`.

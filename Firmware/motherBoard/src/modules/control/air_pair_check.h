#pragma once

// Vigilancia de la pareja de sensores de aire de la V19
// (ALARM_AIR_SENSORS_CHECK), separada del hardware.
//
// La V19 tiene dos sensores y no hay tercero que arbitre: cuando dejan de
// coincidir no se sabe cual miente, y cuando queda uno solo no hay con que
// contrastarlo. En los dos casos el equipo sigue calentando (con el mas
// caliente, o con el que quede: ver sb_env_fusion.h) y alguien tiene que
// revisarlo.
//
// QUEDARSE CON UNO TAMBIEN AVISA a proposito. Si de dos que discrepan se cae
// el bueno, el que queda es el que miente: retirar el aviso en ese momento
// seria callar justo cuando ya nada lo contrasta.
//
// REGLAS
//  1. Muestra mala: una sola posicion, o dos que difieren mas de
//     AIR_PAIR_TRIP_DIFF_C. Declara tras AIR_PAIR_ON_HOLD_MS seguidos.
//  2. Muestra buena: tres posiciones, o dos que difieren menos de
//     AIR_PAIR_CLEAR_DIFF_C. Retira tras AIR_PAIR_OFF_HOLD_MS seguidos.
//  3. Entre los dos umbrales no cambia nada (histeresis).
//  4. Sin muestras durante AIR_PAIR_STALE_MS se retira: que no haya medida lo
//     avisa ALARM_AIR_SENSOR_FAULT.
//
// HILOS: air_pair_check_sample() la llama UN solo hilo (la tarea de sensores);
// air_pair_check_condition() es const y la llama securityCheck().

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Limites decididos por Pablo el 2027-01-02 con lo medido en una V19 a 12 V
// (2027-01-01): los dos sensores sanos difieren 0,5-1,2 C en reposo y
// 0,1-0,7 C con el ventilador en marcha, hasta unos 26 C de aire. Con 1,0 C
// avisaria sin averia. Calentando de 23 a 37 C con fototerapia (2027-01-02):
// 0,7 C como maximo. PROVISIONALES: falta medir con 24 V y en sala fria.
// Son independientes de SB_AIR_PAIR_MAX_DIFF_C, donde el control empieza a
// pasar de la media al sensor mas caliente (sb_env_fusion.h).
#define AIR_PAIR_TRIP_DIFF_C 1.5f
#define AIR_PAIR_CLEAR_DIFF_C 1.2f
#define AIR_PAIR_ON_HOLD_MS 30000u
#define AIR_PAIR_OFF_HOLD_MS 30000u
#define AIR_PAIR_STALE_MS 15000u

typedef struct {
  bool raised;
  bool have;
  uint32_t last_ms;
  bool bad_run;
  uint32_t bad_since;
  bool good_run;
  uint32_t good_since;
} AirPairCheck;

#define AIR_PAIR_CHECK_INITIALIZER {false, false, 0u, false, 0u, false, 0u}

void air_pair_check_sample(AirPairCheck *c, uint8_t used, float spread,
                           uint32_t now_ms);

bool air_pair_check_condition(const AirPairCheck *c, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

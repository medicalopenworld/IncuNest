#pragma once
// Tope del duty del calefactor segun la fuente de alimentacion (motherBoard V19).
//
// Hardware/Electronics/Motherboard/CHANGELOG.md, "Cambios de firmware para
// V19", punto 6: con el calefactor a 10 A y el resto a ~2 A, V_SYS llega a
// ~12 A, y la V19 tiene cuellos de botella por debajo de eso (J9 de 10 A, R59
// en 1206, pistas del calefactor de 2,54 mm). Hasta la V20:
//
//   fuente                                  duty maximo
//   adaptador de 24 V (CHRG_OK=1, VBUS>18V)  100 %
//   coche (CHRG_OK=1, VBUS<16V)              ~50 %  (12 V x 8 A ~ 96 W; por
//                                                    encima completa la bateria)
//   solo bateria (CHRG_OK=0)                 ~80 %  (unos 7 A de V_SYS)
//
// Con CHRG_OK=1 y VBUS desconocido o en la franja 16-18 V se aplica el tope de
// coche: ante la duda, el lado que no sobrecarga J9.
//
// Bateria al 80 % desde 2026-12-21 (el firmware actual lleva el 40 %): con el
// 40 % el calefactor da 33 W y la incubadora no llega a 36 C; al 60 % se
// queda en 33,4 C con la sala a 19 C. El 80 % da 79 W con 6,7 a 7,0 A de
// V_SYS, por debajo de los 10 A de J9, medido en la INC 00375 el 2026-12-20
// (50 min seguidos, sin cortes). Del 90 % al 100 % sigue fuera: la corriente
// se embala al calentarse el calefactor. La rampa de corriente (limite
// guardado, 9,5 A) sigue actuando por encima de este tope.
//
// Logica pura (sin Arduino) para poder probarla en host: test_heater_supply_limit.

#include <stdint.h>

typedef enum {
  HEATER_SUPPLY_ADAPTER = 0,
  HEATER_SUPPLY_CAR = 1,
  HEATER_SUPPLY_BATTERY = 2,
} HeaterSupply;

#define HEATER_SUPPLY_ADAPTER_MIN_MV 18000u
#define HEATER_SUPPLY_CAR_PCT 50u
#define HEATER_SUPPLY_BATTERY_PCT 80u
// Lectura de VBUS mas vieja que esto no cuenta (el BQ se lee cada 1 s).
#define HEATER_SUPPLY_VBUS_MAX_AGE_MS 15000u

// chrg_ok: pin CHRG_OK del BQ25730 (IO42). vbus_valid: hay una lectura de VBUS
// del ADC del BQ25730 reciente. vbus_mv: esa lectura.
HeaterSupply heater_supply_classify(bool chrg_ok, bool vbus_valid,
                                    uint16_t vbus_mv);

// Duty maximo (en cuentas de 0..pwm_max) para esa fuente. Redondea hacia abajo.
uint16_t heater_supply_max_pwm(HeaterSupply supply, uint16_t pwm_max);

const char *heater_supply_name(HeaterSupply supply);

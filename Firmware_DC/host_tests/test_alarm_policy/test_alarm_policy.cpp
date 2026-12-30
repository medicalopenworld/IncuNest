#include <unity.h>
#include "alarm_ids.h"
#include "alarm_policy.h"

void setUp(void) {}
void tearDown(void) {}

// IEC 60601-1-8 Tabla 1: muerte o lesion irreversible con onset "prompt" -> ALTA.
void test_high_priority_set(void) {
  const AlarmId high[] = {
      ALARM_AIR_THERMAL_CUTOUT,  ALARM_SKIN_THERMAL_CUTOUT,
      ALARM_AIR_SENSOR_FAULT,    ALARM_SKIN_SENSOR_FAULT_SKIN_MODE,
      ALARM_FAN_FAILURE,         ALARM_AIR_OUTLET_BLOCKED,
      // Al agotarse la bateria se apaga TODO, sistema de alarmas incluido.
      ALARM_BATTERY_LOW};
  for (unsigned i = 0; i < sizeof(high) / sizeof(high[0]); ++i) {
    TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, alarm_priority(high[i]));
  }
}

// Lesion reversible con onset "prompt" -> MEDIA.
void test_medium_priority_set(void) {
  const AlarmId medium[] = {
      ALARM_AIR_TEMP_DEVIATION_HIGH,  ALARM_AIR_TEMP_DEVIATION_LOW,
      ALARM_SKIN_TEMP_DEVIATION_HIGH, ALARM_SKIN_TEMP_DEVIATION_LOW,
      ALARM_HEATER_FAULT,             ALARM_SUPPLY_UNDERVOLTAGE,
      ALARM_HMI_LINK_LOST,            ALARM_SENSORBOARD_LINK_LOST,
      // Terapia indicada que no se da: ver alarm_priority().
      ALARM_PHOTO_LAMP_FAULT,
      // En bateria sigue calentando: onset diferido (decision 2026-10-26).
      ALARM_MAINS_INTERRUPTION};
  for (unsigned i = 0; i < sizeof(medium) / sizeof(medium[0]); ++i) {
    TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_MEDIUM, alarm_priority(medium[i]));
  }
}

// Lesion menor o molestia con onset "delayed" -> BAJA.
void test_low_priority_set(void) {
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_LOW,
                        alarm_priority(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_LOW,
                        alarm_priority(ALARM_HUMIDITY_DEVIATION));
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_LOW,
                        alarm_priority(ALARM_SENSORBOARD_DOOR_FAULT));
  // Ruido ambiental: molestia y estres del bebe, sin lesion inmediata.
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_LOW, alarm_priority(ALARM_NOISE_HIGH));
  // La lampara de fototerapia NO esta aqui: es MEDIA (test_medium_priority_set).
  TEST_ASSERT_NOT_EQUAL(ALARM_PRIORITY_LOW,
                        alarm_priority(ALARM_PHOTO_LAMP_FAULT));
}

// El fallo de lampara es solo un aviso: no corta el calefactor, no es
// latching, y su id va al final del enum (indice de bit del protocolo).
void test_photo_lamp_fault_is_notify_only(void) {
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_PHOTO_LAMP_FAULT));
  TEST_ASSERT_FALSE(alarm_is_latching(ALARM_PHOTO_LAMP_FAULT));
  TEST_ASSERT_FALSE(alarm_announces_immediately(ALARM_PHOTO_LAMP_FAULT));
  TEST_ASSERT_EQUAL_INT(20, ALARM_PHOTO_LAMP_FAULT);
}

// Bateria baja y ruido elevado: al final del enum (indice de bit del
// protocolo), avisos que no cortan nada ni se enclavan.
void test_battery_low_and_noise_are_appended_notify_only(void) {
  TEST_ASSERT_EQUAL_INT(21, ALARM_BATTERY_LOW);
  TEST_ASSERT_EQUAL_INT(22, ALARM_NOISE_HIGH);
  const AlarmId ids[] = {ALARM_BATTERY_LOW, ALARM_NOISE_HIGH};
  for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i) {
    TEST_ASSERT_FALSE(alarm_cuts_heater(ids[i]));
    TEST_ASSERT_FALSE(alarm_is_latching(ids[i]));
    TEST_ASSERT_FALSE(alarm_announces_immediately(ids[i]));
  }
}

// A heater that takes current while ordered off (finding PRB-86, IncuNest-DC
// only): at the end of the enum, HIGH, announced at once, latched, and
// nothing may order heat while it is on.
void test_heater_stuck_on_is_appended_high_immediate_and_latched(void) {
  TEST_ASSERT_EQUAL_INT(23, ALARM_HEATER_STUCK_ON);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, alarm_priority(ALARM_HEATER_STUCK_ON));
  TEST_ASSERT_TRUE(alarm_cuts_heater(ALARM_HEATER_STUCK_ON));
  TEST_ASSERT_TRUE(alarm_is_latching(ALARM_HEATER_STUCK_ON));
  TEST_ASSERT_TRUE(alarm_announces_immediately(ALARM_HEATER_STUCK_ON));
  TEST_ASSERT_TRUE(alarm_is_silenceable(ALARM_HEATER_STUCK_ON));
}

// El reparto declarado en la spec: 6 ALTA / 11 MEDIA / 3 BAJA.
//
// La MEDIA subio de 7 a 8 al separar ALARM_HEATER_SENSOR_FAULT de
// ALARM_HEATER_FAULT: son averias distintas (calefactor frente a su sensor de
// corriente) con acciones distintas para el operador, pero la misma urgencia.
//
// El SensorBoard anadio una a cada extremo: perder su enlace USB es MEDIA por
// el mismo criterio que ALARM_HMI_LINK_LOST (se cae una placa periferica
// entera), y su hall de puerta sospechoso es BAJA, como el resto de sensores
// auxiliares averiados que no tocan el control termico.
//
// El corte de red bajo de ALTA a MEDIA el 2026-10-26 (onset diferido: en
// bateria el equipo sigue calentando; ver alarm_priority()).
// The two technical notices of IncuNest-DC (findings PRB-07 and PRB-66): at the
// end of the enum, LOW, and they cut nothing, latch nothing and wait their
// turn to be announced.
void test_charger_and_humidifier_notices_are_appended_low_notify_only(void) {
  TEST_ASSERT_EQUAL_INT(24, ALARM_CHARGER_FAULT);
  TEST_ASSERT_EQUAL_INT(25, ALARM_HUMIDIFIER_OVERLOAD);
  const AlarmId ids[] = {ALARM_CHARGER_FAULT, ALARM_HUMIDIFIER_OVERLOAD};
  for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i) {
    TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_LOW, alarm_priority(ids[i]));
    TEST_ASSERT_FALSE(alarm_cuts_heater(ids[i]));
    TEST_ASSERT_FALSE(alarm_is_latching(ids[i]));
    TEST_ASSERT_FALSE(alarm_announces_immediately(ids[i]));
    TEST_ASSERT_TRUE(alarm_is_silenceable(ids[i]));
  }
}

// The notice of an interrupted therapy (finding PRB-78): at the end of the
// enum, MEDIUM, and it latches because it tells a past event. It cuts nothing.
void test_therapy_interrupted_is_appended_medium_and_latched(void) {
  TEST_ASSERT_EQUAL_INT(26, ALARM_THERAPY_INTERRUPTED);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_MEDIUM, alarm_priority(ALARM_THERAPY_INTERRUPTED));
  TEST_ASSERT_TRUE(alarm_is_latching(ALARM_THERAPY_INTERRUPTED));
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_THERAPY_INTERRUPTED));
  TEST_ASSERT_FALSE(alarm_announces_immediately(ALARM_THERAPY_INTERRUPTED));
  TEST_ASSERT_TRUE(alarm_is_silenceable(ALARM_THERAPY_INTERRUPTED));
}

// The temperature control off with a registered baby (decision of
// 2026-12-22): at the end of the enum, MEDIUM, told once (it latches). It
// cuts nothing.
void test_baby_control_off_is_appended_medium_and_latched(void) {
  TEST_ASSERT_EQUAL_INT(27, ALARM_BABY_CONTROL_OFF);
  TEST_ASSERT_EQUAL_INT(ALARM_BABY_CONTROL_OFF + 1, ALARM_COUNT);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_MEDIUM, alarm_priority(ALARM_BABY_CONTROL_OFF));
  TEST_ASSERT_TRUE(alarm_is_latching(ALARM_BABY_CONTROL_OFF));
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_BABY_CONTROL_OFF));
  TEST_ASSERT_FALSE(alarm_announces_immediately(ALARM_BABY_CONTROL_OFF));
  TEST_ASSERT_TRUE(alarm_is_silenceable(ALARM_BABY_CONTROL_OFF));
}

void test_priority_distribution(void) {
  int counts[3] = {0, 0, 0};
  for (int id = ALARM_NONE + 1; id < ALARM_COUNT; ++id) {
    counts[alarm_priority((AlarmId)id)]++;
  }
  // 2026-10-27: +1 ALTA (bateria baja) y +1 BAJA (ruido elevado).
  // 2026-12-26: +1 HIGH (heater stuck on, finding PRB-86).
  // 2026-12-26: +2 LOW (charger fault and humidifier overload, PRB-07, PRB-66).
  TEST_ASSERT_EQUAL_INT(6, counts[ALARM_PRIORITY_LOW]);
  // 2026-12-26: +1 MEDIUM (therapy interrupted, PRB-78).
  // 2026-12-26: +1 MEDIUM (temperature control off with a registered baby).
  TEST_ASSERT_EQUAL_INT(13, counts[ALARM_PRIORITY_MEDIUM]);
  TEST_ASSERT_EQUAL_INT(8, counts[ALARM_PRIORITY_HIGH]);
}

// Las dos averias de calefactor comparten urgencia y comparten corte, pero no
// identidad: son alarmas separadas para que el operador sepa que revisar.
void test_heater_and_its_sensor_are_separate_conditions(void) {
  TEST_ASSERT_NOT_EQUAL(ALARM_HEATER_FAULT, ALARM_HEATER_SENSOR_FAULT);
  TEST_ASSERT_EQUAL_INT(alarm_priority(ALARM_HEATER_FAULT),
                        alarm_priority(ALARM_HEATER_SENSOR_FAULT));
  // Sin medida de consumo no se deja calentar sin vigilancia: separar las
  // alarmas no puede relajar el corte que ya habia.
  TEST_ASSERT_TRUE(alarm_cuts_heater(ALARM_HEATER_SENSOR_FAULT));
  // Ninguna de las dos es latching: solo lo son los cortes termicos.
  TEST_ASSERT_FALSE(alarm_is_latching(ALARM_HEATER_SENSOR_FAULT));
}

// Un id fuera de rango no debe devolver basura: se degrada a la mas urgente,
// porque equivocarse hacia arriba es seguro y hacia abajo no.
void test_out_of_range_defaults_to_high(void) {
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, alarm_priority(ALARM_COUNT));
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, alarm_priority((AlarmId)999));
}

// Latching: the heater current fault (its wiring is checked with the unit
// OFF) and the two thermal cut-outs, whose alarm goes on until it is reset by
// hand while the heater comes back by itself (201.15.4.2.1 aa)/bb), DIF-159).
// And the heater that takes current while ordered off (finding PRB-86): a
// repair, with the unit off. And the notice of an interrupted therapy (finding
// PRB-78): a past event, told until somebody has seen it.
void test_only_the_heater_fault_and_the_cutouts_latch(void) {
  for (int id = ALARM_NONE + 1; id < ALARM_COUNT; ++id) {
    const bool expected = id == ALARM_HEATER_FAULT ||
                          id == ALARM_AIR_THERMAL_CUTOUT ||
                          id == ALARM_SKIN_THERMAL_CUTOUT ||
                          id == ALARM_HEATER_STUCK_ON ||
                          id == ALARM_THERAPY_INTERRUPTED ||
                          id == ALARM_BABY_CONTROL_OFF;
    TEST_ASSERT_EQUAL(expected, alarm_is_latching((AlarmId)id));
  }
}

// ENCLAVAMIENTO Y ANUNCIO INMEDIATO SON POLITICAS DISTINTAS.
//
// Estuvieron en la misma funcion, y colaba mientras las unicas latching eran
// los cortes termicos. Al separarlas quedaron cruzadas a proposito: el corte
// termico se anuncia sin esperar pero NO se enclava, y el fallo de corriente
// del calefactor se enclava pero SI respeta su retardo. Este test existe para
// que nadie vuelva a fundirlas: si alguien sustituye una por la otra, se
// retrasa el aviso de un corte termico o se enclava lo que no debe.
void test_latching_and_immediate_announcement_are_independent(void) {
  TEST_ASSERT_TRUE(alarm_announces_immediately(ALARM_AIR_THERMAL_CUTOUT));

  TEST_ASSERT_TRUE(alarm_is_latching(ALARM_HEATER_FAULT));
  TEST_ASSERT_FALSE(alarm_announces_immediately(ALARM_HEATER_FAULT));

  // Y solo los cortes termicos se anuncian sin esperar, with the heater that
  // takes current while ordered off (finding PRB-86).
  for (int id = ALARM_NONE + 1; id < ALARM_COUNT; ++id) {
    if (id == ALARM_AIR_THERMAL_CUTOUT || id == ALARM_SKIN_THERMAL_CUTOUT ||
        id == ALARM_HEATER_STUCK_ON) {
      TEST_ASSERT_TRUE(alarm_announces_immediately((AlarmId)id));
    } else {
      TEST_ASSERT_FALSE(alarm_announces_immediately((AlarmId)id));
    }
  }
}

// 201.12.3.101 (ventilador y salida obstruida), 201.12.3.102 (sonda de piel),
// 201.15.4.2.1 dd)/ee) (desviacion por el lado caliente).
void test_conditions_that_must_cut_the_heater(void) {
  const AlarmId cuts[] = {
      ALARM_AIR_THERMAL_CUTOUT,       ALARM_SKIN_THERMAL_CUTOUT,
      ALARM_AIR_SENSOR_FAULT,         ALARM_SKIN_SENSOR_FAULT_SKIN_MODE,
      ALARM_FAN_FAILURE,              ALARM_AIR_OUTLET_BLOCKED,
      ALARM_AIR_TEMP_DEVIATION_HIGH,  ALARM_SKIN_TEMP_DEVIATION_HIGH,
      ALARM_HEATER_FAULT};
  for (unsigned i = 0; i < sizeof(cuts) / sizeof(cuts[0]); ++i) {
    TEST_ASSERT_TRUE(alarm_cuts_heater(cuts[i]));
  }
}

// dd) y ee) son explicitas: por el lado frio el calefactor DEBE seguir
// encendido. Cortarlo ahi enfriaria a un bebe que ya esta por debajo.
void test_cold_side_deviation_never_cuts_the_heater(void) {
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_AIR_TEMP_DEVIATION_LOW));
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_SKIN_TEMP_DEVIATION_LOW));
}

// El corte de red no corta el calefactor: no hay condicion fisica que cortar,
// y cortarlo en bateria solo enfriaria al bebe. Todas las ALTA cortan salvo
// la bateria baja, por el mismo motivo: cortar con poca bateria adelantaria el
// enfriamiento que la alarma intenta evitar.
void test_mains_interruption_does_not_cut_the_heater(void) {
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_MAINS_INTERRUPTION));
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_BATTERY_LOW));
  for (int id = ALARM_NONE + 1; id < ALARM_COUNT; ++id) {
    if (alarm_priority((AlarmId)id) != ALARM_PRIORITY_HIGH) continue;
    if (id == ALARM_BATTERY_LOW) continue;
    TEST_ASSERT_TRUE(alarm_cuts_heater((AlarmId)id));
  }
}

// Ninguna condicion queda fuera del silencio (ver alarm_is_silenceable()).
void test_every_condition_is_silenceable_by_policy(void) {
  for (int id = ALARM_NONE + 1; id < ALARM_COUNT; ++id) {
    TEST_ASSERT_TRUE(alarm_is_silenceable((AlarmId)id));
  }
}

void test_notify_only_conditions_do_not_cut_the_heater(void) {
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_SUPPLY_UNDERVOLTAGE));
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_HMI_LINK_LOST));
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_HUMIDITY_DEVIATION));
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));
  // Nada de lo que trae el SensorBoard gobierna el calefactor: ni perder su
  // enlace ni sospechar de su hall de puerta puede tocar la calefaccion.
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_SENSORBOARD_LINK_LOST));
  TEST_ASSERT_FALSE(alarm_cuts_heater(ALARM_SENSORBOARD_DOOR_FAULT));
}

// El corte por aire se topa en 40 C. OJO: 201.15.4.2.1 aa) dice 38 C, asi que
// esto NO es conforme — es la desviacion consciente del 2026-09-14 para poder
// subir la consigna a 39 C. El porque y lo que costaria hacerlo bien estan en
// shared/include/alarm_policy.h, sobre el #define. Este test fija el numero
// que hay, no el que deberia haber: si se vuelve a 38, se cambia aqui tambien.
void test_air_cutout_is_capped_at_40(void) {
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.0f, alarm_clamp_air_cutout(45.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.0f, alarm_clamp_air_cutout(40.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 38.0f, alarm_clamp_air_cutout(38.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.5f, alarm_clamp_air_cutout(36.5f));
}

// La consigna maxima tiene que quedar por debajo del corte: si se cruzan, el
// equipo no puede alcanzar lo que se le pide sin disparar el corte termico.
// Es la invariante que hace que subir la consigna a 39 exigiera tocar tambien
// el corte, y la que un "ajuste" futuro de cualquiera de los dos numeros va a
// romper primero.
void test_air_setpoint_ceiling_stays_below_the_cutout(void) {
  TEST_ASSERT_TRUE(ALARM_AIR_SETPOINT_MAX_C < ALARM_AIR_CUTOUT_MAX_C);
  // Y por encima del suelo, o no se podria configurar ningun corte valido por
  // encima de la consigna.
  TEST_ASSERT_TRUE(ALARM_AIR_SETPOINT_MAX_C > ALARM_CUTOUT_MIN_C);
}

// 201.15.4.2.1 bb): el corte de piel no puede exceder 40 C.
void test_skin_cutout_is_capped_at_40(void) {
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.0f, alarm_clamp_skin_cutout(50.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 37.5f, alarm_clamp_skin_cutout(37.5f));
}

// Un valor absurdo por abajo dejaria el equipo alarmando siempre; se acota a
// un minimo clinicamente util.
void test_cutouts_have_a_floor(void) {
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 34.0f, alarm_clamp_air_cutout(0.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 34.0f, alarm_clamp_skin_cutout(-5.0f));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_high_priority_set);
  RUN_TEST(test_medium_priority_set);
  RUN_TEST(test_low_priority_set);
  RUN_TEST(test_photo_lamp_fault_is_notify_only);
  RUN_TEST(test_battery_low_and_noise_are_appended_notify_only);
  RUN_TEST(test_heater_stuck_on_is_appended_high_immediate_and_latched);
  RUN_TEST(test_charger_and_humidifier_notices_are_appended_low_notify_only);
  RUN_TEST(test_therapy_interrupted_is_appended_medium_and_latched);
  RUN_TEST(test_baby_control_off_is_appended_medium_and_latched);
  RUN_TEST(test_priority_distribution);
  RUN_TEST(test_heater_and_its_sensor_are_separate_conditions);
  RUN_TEST(test_out_of_range_defaults_to_high);
  RUN_TEST(test_only_the_heater_fault_and_the_cutouts_latch);
  RUN_TEST(test_latching_and_immediate_announcement_are_independent);
  RUN_TEST(test_conditions_that_must_cut_the_heater);
  RUN_TEST(test_cold_side_deviation_never_cuts_the_heater);
  RUN_TEST(test_mains_interruption_does_not_cut_the_heater);
  RUN_TEST(test_every_condition_is_silenceable_by_policy);
  RUN_TEST(test_notify_only_conditions_do_not_cut_the_heater);
  RUN_TEST(test_air_cutout_is_capped_at_40);
  RUN_TEST(test_air_setpoint_ceiling_stays_below_the_cutout);
  RUN_TEST(test_skin_cutout_is_capped_at_40);
  RUN_TEST(test_cutouts_have_a_floor);
  return UNITY_END();
}

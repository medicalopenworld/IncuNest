#include "alarm_policy.h"

AlarmPriority alarm_priority(AlarmId id) {
  switch (id) {
    case ALARM_AIR_THERMAL_CUTOUT:
    case ALARM_SKIN_THERMAL_CUTOUT:
    case ALARM_AIR_SENSOR_FAULT:
    case ALARM_SKIN_SENSOR_FAULT_SKIN_MODE:
    case ALARM_FAN_FAILURE:
    case ALARM_AIR_OUTLET_BLOCKED:
    // PROVISIONAL hasta el expediente de riesgos (2026-10-27). A diferencia
    // del corte de red (MEDIA, onset diferido), aqui quedan ~10-15 min antes
    // de que se apague el equipo entero, sistema de alarmas incluido: despues
    // ya no habra aviso del enfriamiento. Es la unica ALTA que NO corta el
    // calefactor (alarm_cuts_heater): cortarlo adelantaria ese enfriamiento.
    case ALARM_BATTERY_LOW:
    // A heater at full power that no duty can stop (finding PRB-86): the harm
    // is serious and it starts at once.
    case ALARM_HEATER_STUCK_ON:
      return ALARM_PRIORITY_HIGH;

    // Decision del responsable del producto (2026-10-26), a revisar en el
    // expediente de riesgos. En bateria el equipo sigue calentando: el dano
    // (enfriamiento) solo empieza al agotarse la bateria, asi que el onset es
    // DIFERIDO y la Tabla 1 da MEDIA. 201.12.3.103 pide el aviso, no su
    // prioridad. En ALTA, un corte de horas era un zumbido que el personal
    // acaba ignorando o apagando con el equipo.
    case ALARM_MAINS_INTERRUPTION:

    case ALARM_AIR_TEMP_DEVIATION_HIGH:
    case ALARM_AIR_TEMP_DEVIATION_LOW:
    case ALARM_SKIN_TEMP_DEVIATION_HIGH:
    case ALARM_SKIN_TEMP_DEVIATION_LOW:
    case ALARM_HEATER_FAULT:
    case ALARM_HEATER_SENSOR_FAULT:
    case ALARM_SUPPLY_UNDERVOLTAGE:
    case ALARM_HMI_LINK_LOST:
    case ALARM_SENSORBOARD_LINK_LOST:
    // PROVISIONAL hasta el expediente de riesgos. Tabla 1 de IEC 60601-1-8:
    // no dar una fototerapia indicada puede acabar en kernicterus (lesion
    // irreversible) con aparicion DIFERIDA (horas), y esa celda da MEDIA. Se
    // empezo en BAJA por analogia con los avisos de funciones auxiliares, que
    // aqui no vale: la fototerapia es terapia, no telemetria. No corta nada:
    // una lampara sin corriente no hace dano por si misma.
    case ALARM_PHOTO_LAMP_FAULT:
    // The baby may be without heat since the unit came back (finding PRB-78):
    // somebody has to come soon, and nothing gets worse by the second.
    case ALARM_THERAPY_INTERRUPTED:
    // A baby that may be in the unit without heat (decision of 2026-12-22).
    case ALARM_BABY_CONTROL_OFF:
      return ALARM_PRIORITY_MEDIUM;

    case ALARM_SKIN_SENSOR_FAULT_AIR_MODE:
    case ALARM_HUMIDITY_DEVIATION:
    case ALARM_SENSORBOARD_DOOR_FAULT:
    // Ruido ambiental sostenido: estres y alteracion del sueno del bebe, sin
    // lesion inmediata. Un aviso para bajar el ruido de la sala.
    case ALARM_NOISE_HIGH:
    // Technical notices of IncuNest-DC (findings PRB-07 and PRB-66): an auxiliary
    // function is not working and somebody has to know, with no harm that
    // starts soon. The humidifier is already stopped by its own control.
    case ALARM_CHARGER_FAULT:
    case ALARM_HUMIDIFIER_OVERLOAD:
      return ALARM_PRIORITY_LOW;

    default:
      return ALARM_PRIORITY_HIGH;
  }
}

// QUE ALARMA OBLIGA A INTERVENIR ANTES DE SEGUIR.
//
// Una alarma latching no se retira aunque su causa desaparezca: hace falta un
// acto humano. Eso solo esta justificado cuando lo que hay que revisar NO se
// puede comprobar con el equipo funcionando.
//
// **The thermal cut-outs DO latch** since 2026-12-17 (DC, DIF-159).
// IEC 60601-2-19 201.15.4.2.1 aa)/bb) allows either a cut-out that does not
// reset by itself, or one that resets by itself between 34 and 39 C with the
// alarm going on until it is reset by hand. DC takes the second: the heater
// comes back by itself when the air cools (alarm_machine_heater_must_cut()
// looks at the present condition, not at the latch), but the alarm stays
// until someone resets it on the display. From 2026-09-11 to 2026-12-17 (and
// in ARD) the alarm went away by itself and was left only in the alarm log:
// at night an overheating could go by without anybody knowing.
//
// **ALARM_HEATER_FAULT latches too**, for another reason. Only the start-up
// self-test (`initHardware.cpp`) raises it, when the heater current is out of
// range: the mark of a badly wired heater. Checking that wiring needs the unit
// OFF, so the right instruction is to switch off, check and switch on again,
// and the next start-up measures again. Its condition never goes away while
// the unit stays on, so the manual reset refuses it by itself: no button can
// make it disappear, which is what is wanted.
//
// **ALARM_HEATER_STUCK_ON latches** for the same reason (finding PRB-86): a
// heater switch that failed short is a repair, and the unit has opened the
// common enable of its actuators, so the current that gave it away is gone.
// Nothing measured from then on says that the heater is safe again.
bool alarm_is_latching(AlarmId id) {
  // ALARM_THERAPY_INTERRUPTED latches because it tells a past event (finding
  // PRB-78): there is no condition that lasts, only somebody who has to see it.
  return id == ALARM_HEATER_FAULT || id == ALARM_AIR_THERMAL_CUTOUT ||
         id == ALARM_SKIN_THERMAL_CUTOUT || id == ALARM_HEATER_STUCK_ON ||
         id == ALARM_THERAPY_INTERRUPTED ||
         // Told once per switching off: if it were a condition, a control left
         // off on purpose would sound every ten minutes for ever.
         id == ALARM_BABY_CONTROL_OFF;
}

// ANUNCIO INMEDIATO: sin retardo, pase lo que pase.
//
// Es una politica DISTINTA de alarm_is_latching(), aunque durante un tiempo
// fueran la misma funcion. La maquina preguntaba "es latching?" para decidir
// tambien si podia esperar el retardo de anuncio, y colaba porque las unicas
// latching eran los cortes termicos, que son justo las que no pueden esperar.
// Al dejar de ser latching (2026-09-11) ese atajo habria RETRASADO el aviso de
// un corte termico, que es una regresion de seguridad y no un efecto
// secundario aceptable. Lo cazo test_thermal_cutout_ignores_any_delay.
//
// Un corte termico es la ultima barrera antes del dano: cuando salta, la
// temperatura YA se ha ido de rango con el calefactor cortado. No hay nada que
// confirmar esperando, asi que no espera.
//
// A heater on by itself does not wait either: its detector has already seen
// the current for a second (heater_stuck.h), and the fan has just stopped.
bool alarm_announces_immediately(AlarmId id) {
  return id == ALARM_AIR_THERMAL_CUTOUT || id == ALARM_SKIN_THERMAL_CUTOUT ||
         id == ALARM_HEATER_STUCK_ON;
}

bool alarm_is_silenceable(AlarmId id) {
  (void)id;
  return true;
}

bool alarm_cuts_heater(AlarmId id) {
  switch (id) {
    case ALARM_AIR_THERMAL_CUTOUT:
    case ALARM_SKIN_THERMAL_CUTOUT:
    case ALARM_AIR_SENSOR_FAULT:
    case ALARM_SKIN_SENSOR_FAULT_SKIN_MODE:
    case ALARM_FAN_FAILURE:
    case ALARM_AIR_OUTLET_BLOCKED:
    case ALARM_AIR_TEMP_DEVIATION_HIGH:
    case ALARM_SKIN_TEMP_DEVIATION_HIGH:
    case ALARM_HEATER_FAULT:
    // Corta igual que ALARM_HEATER_FAULT, del que se separo. Sin el sensor de
    // corriente no hay forma de saber lo que consume el calefactor, y dejarlo
    // calentando sin vigilancia seria relajar la seguridad: la separacion
    // sirve para decirle al operador QUE revisar, no para actuar distinto.
    case ALARM_HEATER_SENSOR_FAULT:
    // The duty is what the stuck heater does not obey, but nothing may order
    // heat either while it is on.
    case ALARM_HEATER_STUCK_ON:
      return true;
    default:
      return false;
  }
}

static float clamp_range(float v, float lo, float hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

float alarm_clamp_air_cutout(float celsius) {
  return clamp_range(celsius, ALARM_CUTOUT_MIN_C, ALARM_AIR_CUTOUT_MAX_C);
}

float alarm_clamp_skin_cutout(float celsius) {
  return clamp_range(celsius, ALARM_CUTOUT_MIN_C, ALARM_SKIN_CUTOUT_MAX_C);
}

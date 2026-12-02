#include "CommTask.h"
#include "main.h"
#include "modules/util/tz_source.h"
// La cola de inyeccion del modo depuracion la drena ESTA tarea; ver
// modules/debug/debug_mode.h para por que no la drena el manejador HTTP.
extern "C" bool debug_inject_take(char *out, size_t out_len);
#include "civil_time.h"
#include "modules/util/system_clock.h"
#include "modules/util/time_protocol.h"
#include "modules/util/vitals_out.h"
#include "tasks/PID.h"
#include "DriveUpload.h"
#include <LittleFS.h>
#include <Preferences.h>

#include "alarm_text.h"
#include "modules/control/alarm_history.h"
#include "modules/control/alarm_machine.h"
#include "modules/control/alarm_test.h"
#include "modules/control/photo_expiry_latch.h"
#include "modules/debug/debug_mode.h"
#include "modules/service/service_hours.h"
#include "modules/config/runtime_config.h"
#include "modules/family/family_state.h"
#include "family_proto.h"
#include "modules/baby_profile/baby_profile_protocol.h"
#include "modules/baby_profile/baby_profile_store.h"
#include "nte_table.h"
#include "alarm_policy.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "modules/factory_test/factory_test_api.h"
#include "modules/sensorboard_comm/sb_env_report.h"
#include "modules/sensorboard_comm/sensorboard_comm.h"
#include "modules/sensors/sensor_source.h"
#include <cstdio>
#include <cstring>
#include <time.h>

static const char *TAG __attribute__((unused)) = "COMM_HOST";
extern SemaphoreHandle_t log_mutex;
extern char pendingSSID[64];
extern char pendingPass[64];
extern IncuNest_parameters in3;
extern double HeaterPIDOutput;
extern double humidityControlPIDOutput;
extern int    humidifierTimeCycle;

// ======================================================
//  GLOBAL DATA
// ======================================================
TelemetryMessage ctrl_tel_msg = {0, 0, 0, 0};
HMI_CommandMessage hmi_cmd_msg = {0, 0, 0, 0, 0, 0, 0, 0, false};
static HMI_CommandMessage g_last_cmd = {0, 1, 0, 0, 0, 0, 0, 1, 0, 0, false};

static char rxBuffer[256];
static int rxIndex = 0;
static SemaphoreHandle_t hmi_state_req_sem;

static HardwareSerial &hmiSerial = Serial1;

// Cola de TX hacia el HMI para la tarea FTEST (design.md D3). Items de
// tamano fijo FTEST_TX_LINE_MAX; solo Communication_Task la drena y escribe
// en hmiSerial, para no entrelazar bytes con la telemetria periodica.
static QueueHandle_t s_ftestTxQueue = NULL;

// PPG transport scale: wire LSBs per unit of ppg_disp. Since lib v0.116 ppg_disp
// arrives already scaled for a screen (AFE4490PPGDispMode::NORM_PI, selected in
// initSPO2(); spec §5.9): zero-centred, in [-1, +1], with the envelope tracked by
// the library and the amplitude following the perfusion index. The byte on the
// wire is 128 + ppg_disp x 127, so 128 is the baseline and ±1 land on 1 / 255.
// The library's 15 % headroom means a normal beat spans about 17..239.
//
// Nothing to tune here any more: gain, headroom and warm-up (0 while the probe
// is not applied) live in the library. Still no adaptive scaling outside it —
// the rule is unchanged, the library now owns the gain.
//
// History: v0.69..v0.115 delivered A/A (OT domain, ~1e-6) and this file divided
// by a fixed 1.6e-8 derived from the spec and never measured; before v0.69, ADC
// counts at 16 per LSB (bench, 2026-08-13).
static constexpr float PPG_DISP_LSB_PER_UNIT = 127.0f;

// ---- Phototherapy Timer (Motherboard is source of truth) ----
static bool photoTimerActive = false;

// Cerrojo "el temporizador caduco, esperando un photo=0 del display" (logica en
// modules/control/photo_expiry_latch.h). Lo arma getRemainingPhotoTime() y lo
// consulta el parser de tramas del display, que pueden correr en tareas
// distintas: de ahi el spinlock (dos accesos de un bool, sin llamadas dentro).
static PhotoExpiryLatch s_photoExpiry;
static portMUX_TYPE s_photoExpiryMux = portMUX_INITIALIZER_UNLOCKED;
static unsigned long photoTimerStartMs = 0;
static int photoTimerMinutes = 0;
// Modo de fototerapia del mandato anterior del HMI. Sirve para detectar el
// FLANCO de arranque de una sesion CONTINUA (sin temporizador), que no lo
// detecta ninguna de las dos ramas del if de abajo.
static bool photoPrevMode = false;

// ======================================================
//  USB-ONLY HELPERS
// ======================================================
void parse_line(const char *line);

// ---- Baby-profile wizard flow state (one wizard at a time) ----
// seq selected by the current wizard (PROFILE_NEW/PROFILE_SELECT) and the
// weight answered for it (0 = SKIP). Used to compute CTRL,PROFILE_RANGE and
// to stamp activeSeq when control turns on.
static uint32_t s_wizardSeq = 0;
static uint16_t s_wizardGrams = 0;

// ---- Per-baby therapy-time accounting (phototherapy, thermo, humidity) ----
// All three counters share this: accumulate in RAM, flush to NVS only on the
// OFF edge or every THERAPY_FLUSH_INTERVAL_MS. A slot write per elapsed minute
// would wear the flash for no benefit.
static const uint32_t THERAPY_FLUSH_INTERVAL_MS = 10u * 60u * 1000u;

// Plain aggregate on purpose (no default member initialisers): those would
// make it non-aggregate and break the brace-init below on this toolchain.
struct TherapyAccumulator {
  bool wasOn;
  uint32_t sinceMs;   // start of the un-credited stretch
  uint32_t creditSeq; // baby the stretch belongs to
  bool (*commit)(uint32_t, uint32_t);
};

static TherapyAccumulator s_photoAcc{false, 0, 0,
                                     babyStore_addPhototherapyMinutes};
static TherapyAccumulator s_thermoAcc{false, 0, 0, babyStore_addThermoMinutes};
static TherapyAccumulator s_humidityAcc{false, 0, 0,
                                        babyStore_addHumidityMinutes};

// Credits whole elapsed minutes and rebases, keeping the sub-minute
// remainder so repeated flushes never round it away.
static void flushTherapy(TherapyAccumulator &a) {
  if (a.creditSeq == 0) return;
  uint32_t minutes = (millis() - a.sinceMs) / 60000u;
  if (minutes == 0) return;
  a.commit(a.creditSeq, minutes);
  a.sinceMs += minutes * 60000u;
}

static void updateTherapyAccounting(TherapyAccumulator &a, bool on) {
  if (on && !a.wasOn) {
    a.creditSeq = babyStore_getActiveSeq();
    a.sinceMs = millis();
  } else if (!on && a.wasOn) {
    flushTherapy(a);
    a.creditSeq = 0;
  } else if (on && millis() - a.sinceMs >= THERAPY_FLUSH_INTERVAL_MS) {
    flushTherapy(a);
  }
  a.wasOn = on;
}

// Builds and sends CTRL,PROFILE_RANGE for the current wizard flow.
static void sendProfileRange(uint32_t seq, bool ageKnown, uint16_t ageDays) {
  const BabyProfile *p = babyStore_findBySeq(seq);
  NteRange r = {-1.0f, -1.0f, -1.0f, true};
  if (p && s_wizardGrams > 0 && ageKnown) {
    r = calculateNteRange(s_wizardGrams, p->gestWeeks, ageDays);
  }
  char buf[96];
  if (baby_proto_build_range(buf, sizeof(buf), seq, ageKnown, ageDays, &r) >
      0) {
    hmiSerial.print(buf);
  }
}

// Handles one already-validated HMI,PROFILE_*/HMI,WEIGHT_HISTORY_REQ line.
// Malformed lines are discarded with an error log (never partial data).
// Response scratch buffers are static, NOT stack: COMM_TASK only has a 4 KB
// stack and the PROFILE_WEIGHT path is the deepest in this file (LittleFS
// write + float formatting in the range builder both need hundreds of bytes
// below this frame). A 1 KB local here was enough to run it out of stack.
// Safe: parse_line runs only on COMM_TASK and one wizard flow at a time.
// 1280: worst-case CTRL,PROFILE_HISTORY is 10 entries x 10 fields plus the
// name, with every field at max width (~1110 chars). Sized with margin so a
// full page can never silently fail to build. The HMI's COMM_RX_BUFFER_SIZE
// is the same 1280 — keep both in step if a field is ever added.
static char s_babyRespBuf[1280];
static BabyProfile s_babyHistPage[10];
static BabyWeightPoint s_babyWeightPts[BABY_WEIGHT_HISTORY_MAX_OUT];

static void handleBabyLine(const char *line) {
  BabyProtoMsg m;
  if (baby_proto_parse(line, &m) == BABY_MSG_NONE) {
    if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      ESP_LOGE(TAG, "PROFILE line discarded (malformed)");
      xSemaphoreGiveRecursive(log_mutex);
    }
    return;
  }

  char *buf = s_babyRespBuf;
  const size_t bufLen = sizeof(s_babyRespBuf);
  switch (m.type) {
    case BABY_MSG_LIST_REQ: {
      BabyProfile slots[BABY_ACTIVE_SLOTS];
      babyStore_getSlots(slots);
      if (baby_proto_build_list(buf, bufLen, slots) > 0) {
        hmiSerial.print(buf);
      }
      break;
    }
    case BABY_MSG_NEW: {
      uint32_t seq = babyStore_createProfile(m.name, m.gestWeeks);
      if (seq != 0) {
        s_wizardSeq = seq;
        s_wizardGrams = 0;
      }
      snprintf(buf, bufLen, "CTRL,PROFILE_ACK,%u\n", (unsigned)seq);
      hmiSerial.print(buf);
      break;
    }
    case BABY_MSG_SELECT: {
      const BabyProfile *p = babyStore_findBySeq(m.seq);
      uint32_t ack = 0;
      if (p) {
        s_wizardSeq = m.seq;
        s_wizardGrams = 0;
        ack = m.seq;
      }
      snprintf(buf, bufLen, "CTRL,PROFILE_ACK,%u\n", (unsigned)ack);
      hmiSerial.print(buf);
      break;
    }
    case BABY_MSG_WEIGHT: {
      if (!babyStore_recordWeight(m.seq, m.grams)) break;  // unknown seq
      s_wizardSeq = m.seq;
      s_wizardGrams = m.grams;
      uint16_t ageDays = 0;
      bool ageKnown = babyStore_deriveAgeDays(m.seq, &ageDays);
      sendProfileRange(m.seq, ageKnown, ageDays);
      break;
    }
    case BABY_MSG_AGE_MANUAL: {
      if (m.seq != s_wizardSeq) break;  // stale/out-of-flow answer
      sendProfileRange(m.seq, true, m.ageDays);
      break;
    }
    case BABY_MSG_DISCHARGE: {
      bool ok = babyStore_discharge(m.seq, m.outcome, m.cause);
      if (ok) family_state_on_discharge();
      snprintf(buf, bufLen, "CTRL,PROFILE_ACK,%u\n",
               ok ? (unsigned)m.seq : 0u);
      hmiSerial.print(buf);
      break;
    }
    case BABY_MSG_KANGAROO: {
      // Baby out with the mother: counted, never archived, and activeSeq is
      // deliberately left alone so the profile keeps its FIFO protection
      // while it is out of the incubator.
      bool ok = babyStore_recordKangaroo(m.seq);
      snprintf(buf, bufLen, "CTRL,PROFILE_ACK,%u\n",
               ok ? (unsigned)m.seq : 0u);
      hmiSerial.print(buf);
      break;
    }
    case BABY_MSG_SEX: {
      // No reply: the HMI fires it after PROFILE_ACK and moves on to the
      // weight step, which already waits for its own CTRL,PROFILE_RANGE.
      if (!babyStore_setSex(m.seq, m.sex) &&
          xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGW(TAG, "PROFILE_SEX for unknown seq=%u", (unsigned)m.seq);
        xSemaphoreGiveRecursive(log_mutex);
      }
      break;
    }
    case BABY_MSG_HISTORY_REQ: {
      uint32_t total = 0;
      uint32_t n = babyStore_readHistoryPage(m.page, 10, s_babyHistPage, &total);
      if (baby_proto_build_history(buf, bufLen, m.page, total, s_babyHistPage,
                                   n) > 0) {
        hmiSerial.print(buf);
      }
      break;
    }
    case BABY_MSG_WEIGHT_HISTORY_REQ: {
      uint32_t n = babyStore_readWeightHistory(m.seq, s_babyWeightPts,
                                               BABY_WEIGHT_HISTORY_MAX_OUT);
      if (baby_proto_build_weight_history(buf, bufLen, m.seq, s_babyWeightPts, n) >
          0) {
        hmiSerial.print(buf);
      }
      break;
    }
    default:
      break;
  }

  // Diagnostic: this task's worst-case free stack. The baby-profile paths are
  // the deepest in COMM_TASK, so if headroom is ever going to run out it will
  // show here first. Logged as a warning below 1 KB so it is impossible to
  // miss on the serial monitor.
  UBaseType_t freeStack = uxTaskGetStackHighWaterMark(nullptr);
  if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    if (freeStack < 1024) {
      ESP_LOGW(TAG, "PROFILE msg=%d handled, COMM_TASK stack free=%u B (LOW)",
               (int)m.type, (unsigned)freeStack);
    } else {
      ESP_LOGI(TAG, "PROFILE msg=%d handled, COMM_TASK stack free=%u B",
               (int)m.type, (unsigned)freeStack);
    }
    xSemaphoreGiveRecursive(log_mutex);
  }
}

// ======================================================
//  PHOTOTHERAPY TIMER
// ======================================================

// Persistencia del restante del temporizador, en el espacio NVS "photo".
//
// Lo lee initEEPROM() (EEPROM.cpp) en un arranque con restoreState para volver
// a armar el temporizador tras una caida. Como in3.phototherapy se guarda en el
// instante en que se pulsa, tras un crash la lampara SIEMPRE vuelve encendida:
// lo unico que decide si ademas vuelve con su cuenta atras es lo que haya aqui.
// De ahi que las dos funciones existan y que se llamen en TODAS las
// transiciones, no solo en algunas.
static void photoTimerPersist(int remaining_mins) {
  if (remaining_mins < 1) remaining_mins = 1;
  Preferences p;
  p.begin("photo", false);
  p.putBool("active", true);
  p.putInt("mins", remaining_mins);
  p.end();
}

// Borra el restante guardado. Comprueba antes si hay algo que borrar: esto se
// llama en cada mandato del HMI (~1 Hz) y un clear() incondicional seria una
// escritura de flash por segundo.
static void photoTimerForget() {
  Preferences p;
  p.begin("photo", false);
  if (p.getBool("active", false)) {
    p.clear();
  }
  p.end();
}

// Verdadero UNA vez por caducidad del temporizador: hay que guardar
// KEY_PHOTO_ACTIVE=0. getRemainingPhotoTime() se invoca desde dos tareas (el
// bucle de Communication_Receiver en main.cpp y send_state_to_hmi) y no debe
// escribir NVS ella misma (ruta caliente de 1 ms, y duplicaria la escritura):
// solo arma la bandera, y UNA tarea (Communication_Receiver) la consume aqui.
// Sin esto, el 0 solo llegaria a NVS con la siguiente trama del display, y una
// caida entre medias arrancaria en fototerapia continua sin limite.
bool photoExpiryTakePersistOff(void) {
  portENTER_CRITICAL(&s_photoExpiryMux);
  const bool pendiente = photo_expiry_latch_take_persist_off(&s_photoExpiry);
  portEXIT_CRITICAL(&s_photoExpiryMux);
  return pendiente;
}

double getRemainingPhotoTime() {
  double remainingTime = 0.0;
  if (photoTimerActive) {
    unsigned long elapsed = millis() - photoTimerStartMs;
    long totalSeconds = (long)photoTimerMinutes * 60;
    long remaining = totalSeconds - (long)(elapsed / 1000);

    if (remaining <= 0) {
      photoTimerActive = false;
      g_last_cmd.phototherapyMode = 0;
      g_last_cmd.photoMinutesRemaining = 0;
      remainingTime = 0.0;

      in3.phototherapy = false;
      // Si hay una prueba de depuracion activa, el temporizador es una orden de
      // apagado de la placa que tiene que ganar al soltarla (la prueba sigue
      // forzando ON hasta entonces).
      debug_photo_note_order(false);
      // ... y ninguna trama rezagada con photo=1 sin minutos puede reencenderla
      // (dentro y fuera de la prueba). Ver photo_expiry_latch.h.
      portENTER_CRITICAL(&s_photoExpiryMux);
      photo_expiry_latch_expire(&s_photoExpiry);
      portEXIT_CRITICAL(&s_photoExpiryMux);
      photoPwmRefresh();
      turnFans(bool(in3.phototherapy || in3.actuation));
      photoTimerForget();

      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGI(TAG, "Phototherapy timer expired. Hardware turned OFF.");
        xSemaphoreGiveRecursive(log_mutex);
      }
    } else {
      int mins = remaining / 60;
      int secs = remaining % 60;
      remainingTime = mins + (secs / 100.0);
    }
  }
  return remainingTime;
}

// ======================================================
//  LINK COVERAGE (heading connectivity indicator)
// ======================================================
// Umbrales de RSSI vistos en banco (ESP32 WiFi tipico): >=-55 dBm excelente,
// <=-85 dBm apenas hay enlace. No hay estandar universal para esta escala
// (a diferencia de CSQ, que si lo define 3GPP), asi que son un reparto lineal
// razonable en 4 tramos, igual que la barra de senal de un movil.
static int LinkBarsFromWifiRssi(long rssiDbm) {
  if (rssiDbm >= -55) return 4;
  if (rssiDbm >= -65) return 3;
  if (rssiDbm >= -75) return 2;
  if (rssiDbm >= -85) return 1;
  return 0;
}

// AT+CSQ (3GPP TS 27.007): 0-31 escala real, 99 = no se puede medir. GPRS.CSQ
// ya lo actualiza GPRSUpdateCSQ() periodicamente; aqui solo se traduce a
// barras. -1 (no 0) para "no se sabe": 0 barras es una lectura real de
// cobertura pesima, no lo mismo que "el modem no ha contestado".
static int LinkBarsFromGprsCsq(int csq) {
  if (csq < 0 || csq == 99) return -1;
  if (csq >= 20) return 4;
  if (csq >= 15) return 3;
  if (csq >= 10) return 2;
  if (csq >= 1) return 1;
  return 0;
}

// ======================================================
//  SEND STATE TO HMI
// ======================================================
static void send_state_to_hmi() {
  // 224 y no 192 (ni 160): el campo silencedBitmask anadio hasta 11 caracteres
  // y el peor caso (fwVer de 20, tres bitmask/contadores al ancho maximo) se
  // quedaba al filo. activeSeq anade otros 11 (coma + un uint32 de hasta 10
  // digitos): el peor caso razonable de la linea completa ronda los 183 bytes,
  // a 9 del limite de 192, y con 224 quedan ~40 de holgura. Truncar aqui no da
  // error, da una linea que el HMI descarta entera y una pantalla que deja de
  // refrescarse.
  char msg[224];
  int alarmCount = getActiveAlarmCount();
  double remainingTime = getRemainingPhotoTime();

  // Un bit por AlarmId, tal cual lo produce la maquina de alarmas.
  const uint32_t alarmBitmask = alarm_machine_bitmask();

  // Estado REAL del audio, no el eco del comando del display.
  //
  // Este campo devolvia g_last_cmd.muteAlarm, es decir, lo ultimo que el
  // propio HMI habia pedido: no aportaba nada y ademas mentia. La pausa de
  // audio caduca sola a los 2 min (6.8.3) y el zumbador vuelve; el display se
  // quedaba creyendo que seguia silenciada y no volvia a ofrecer el boton de
  // silencio, dejando al operador con una alarma sonando que ya no podia
  // callar. Ahora se manda si queda algo silenciable, que es la pregunta que
  // el display necesita responder.
  const int audioSilenced =
      (alarmBitmask != 0 && !alarm_machine_any_silenceable()) ? 1 : 0;

  // Que condiciones concretas estan en AUDIO PAUSED. 6.8.1 exige que el
  // operador pueda determinar CUALES estan inactivadas, no solo que "algo" lo
  // esta, y 201.12.3.104 que cada alarma silenciada mantenga su indicacion
  // visual. Con un booleano global eso es indistinguible.
  const uint32_t silencedBitmask = alarm_machine_silenced_bitmask();

  // Prioridad que reproduce la prueba de funcionamiento, o ALARM_TEST_IDLE.
  // El display la necesita para pintar el banner con el color y el parpadeo de
  // esa prioridad: sin eso la prueba solo verificaria el zumbador, y
  // 201.12.3.105 pide comprobar las alarmas "audible AND visual".
  const int almTest = (int)alarm_test_priority();

  // Segundos que faltan para que vuelva el audio de la pausa que expira
  // antes, o 0 si no hay ninguna silenciada. El display lo pinta junto al
  // icono de AUDIO PAUSED: la norma recomienda esa cuenta atras justamente
  // para distinguir el estado TEMPORIZADO del permanente (racional de 6.8.5).
  const int silenceLeftS =
      (int)((alarm_machine_silence_remaining_ms(millis()) + 999u) / 1000u);

  // Derive probe state from skin temperature: >0.1°C means probe is physically connected
  int skinProbeState = (in3.temperature[SKIN_SENSOR] > 0.1f) ? SKIN_PROBE_VALID
                                                              : SKIN_PROBE_NOT_CONNECTED;

  // Alarmas ENCLAVADAS esperando reconocimiento: siguen avisando aunque su
  // condicion ya se haya ido. Solo con esto puede el display ofrecer el reset
  // manual que pide 201.15.4.2.1 aa)/bb) —y ofrecerlo SOLO cuando sirve de
  // algo, en vez de un boton que unas veces hace efecto y otras no. La placa
  // sigue siendo la duena de la decision: HMI,ALM_RESET pasa por
  // alarm_machine_reset(), que rechaza lo que no proceda.
  uint32_t latchedBitmask = 0;
  for (int a = ALARM_NONE + 1; a < ALARM_COUNT; a++) {
    if (alarm_machine_is_latched((AlarmId)a)) {
      latchedBitmask |= (1u << a);
    }
  }

  // Estado REAL de la lampara (lo aplicado, in3.phototherapy), no el eco de lo
  // que pidio el display (g_last_cmd.phototherapyMode). Mismo fallo que el
  // audio de arriba: el eco no aportaba nada y ademas mentia (known_issues
  // #20). Entre que el operador toca el switch y la placa aplica la orden este
  // campo sale con el valor anterior unas decenas de ms; el display mantiene su
  // valor local hasta que la placa lo confirma (localCmdHoldsLocal), asi que no
  // hay rebote.
  //
  // UNICA EXCEPCION: durante una prueba de fototerapia de depuracion (PHOTO,1)
  // se emite la ORDEN DEL DISPLAY, no el ON forzado. El display ADOPTA este
  // campo y lo devuelve en su keepalive; si adoptase el ON de la prueba, al
  // soltar habria que neutralizar un 1 rancio, y ningun plazo ni confirmacion
  // aguanto (ver la historia en photo_override.h). El ON de la prueba se ve en
  // /debug/state (ctl.photo_dbg) y en el log.
  //
  // Actuacion, modo de control y consignas siguen siendo ecos A PROPOSITO: no
  // tienen un valor "real" de una linea (la placa guarda una unica consigna
  // segun el modo, y in3.actuation/controlMode se asignan literalmente del
  // comando). Ver openspec mb-photo-current-check, design D2.
  const int photoApplied = debug_photo_state_field(in3.phototherapy) ? 1 : 0;

  snprintf(msg, sizeof(msg),
           "CTRL,STATE,%d,%d,%.2f,%.2f,%.0f,%d,%d,%d,%d,%c,%s,%d,%d,%d,%.2f,%d,%d,0x%X,0x%X,%d,%d,%d,0x%X,%u\n",
           (int)g_last_cmd.actuation, (int)g_last_cmd.controlMode,
           (double)g_last_cmd.desiredAirTemperature,
           (double)g_last_cmd.desiredSkinTemperature,
           (double)g_last_cmd.desiredHumidity, photoApplied,
           audioSilenced, ctrl_tel_msg.serialNumber, HW_NUM,
           HW_REVISION, FWversion, alarmCount, (int)g_last_cmd.skinModeEnabled,
           (int)ctrl_tel_msg.serverCommStatus, remainingTime, in3.language,
           skinProbeState, alarmBitmask, silencedBitmask, almTest,
           silenceLeftS, (int)ctrl_tel_msg.linkBars, latchedBitmask,
           (unsigned)babyStore_getActiveSeq());


  ESP_LOGI(TAG, "Sending state to HMI: %s", msg);
  CommunicationHost_Send(msg);

  if (alarmCount > 0) {
    resendActiveAlarms();
  }
}

// ======================================================
//  SEND WIFI CREDENTIALS TO HMI
// ======================================================
void sendWifiToHMI(const char* ssid, const char* pass) {
  char msg[160];
  snprintf(msg, sizeof(msg), "CTRL,WIFI,%s,%s\n", ssid, pass);
  CommunicationHost_Send(msg);
}

// ======================================================
//  HMI PANIC CAPTURE
//
//  The HMI board's UART0 (boot/panic output) is wired to this motherboard's
//  hmiSerial. Regular protocol lines start with "HMI,"/"CTRL," etc., but when
//  the HMI panics the ESP32 ROM dumps register/backtrace text we want to keep.
//  We buffer those lines into LittleFS and hand them off to the Drive uploader.
// ======================================================
#define HMI_CRASH_BUF_SIZE    4096
#define HMI_CRASH_TIMEOUT_MS  10000UL

static char     hmi_crash_buf[HMI_CRASH_BUF_SIZE];
static int      hmi_crash_len        = 0;
static bool     hmi_crash_capturing  = false;
static uint32_t hmi_crash_last_ms    = 0;
static uint32_t hmi_crash_start_ms   = 0;

static bool lineStartsCrash(const char *line) {
  return strncmp(line, "Guru Meditation", 15) == 0 ||
         strncmp(line, "abort() was called", 18) == 0 ||
         strncmp(line, "Stack canary", 12) == 0 ||
         strstr(line, "Task watchdog got triggered") != NULL ||
         strncmp(line, "Debug exception", 15) == 0 ||
         strstr(line, "assert failed") != NULL ||
         strncmp(line, "PC      :", 9) == 0 ||
         strncmp(line, "Backtrace:", 10) == 0 ||
         strstr(line, "LoadProhibited") != NULL ||
         strstr(line, "StoreProhibited") != NULL;
}

static bool lineEndsCrash(const char *line) {
  // Boot ROM banner signals the HMI has rebooted past the panic.
  return strncmp(line, "rst:", 4) == 0 || strncmp(line, "ets ", 4) == 0;
}

static void hmiCrashFlush() {
  if (hmi_crash_len <= 0) {
    hmi_crash_capturing = false;
    hmi_crash_len       = 0;
    return;
  }

  char path[48];
  snprintf(path, sizeof(path), "/crash_hmi_%lu.log",
           (unsigned long)hmi_crash_start_ms);

  File f = LittleFS.open(path, "w", true);
  if (!f) {
    logDrive(String("HMI crash: cannot open ") + path);
    hmi_crash_capturing = false;
    hmi_crash_len       = 0;
    return;
  }
  f.printf("=== IncuNest display_HMI panic capture ===\n");
  f.printf("Captured by motherboard FW %s (SN %d)\n", FWversion,
           (int)in3.serialNumber);
  f.printf("Capture window: %lu ms\n",
           (unsigned long)(hmi_crash_last_ms - hmi_crash_start_ms));
  f.printf("-- begin --\n");
  f.write((const uint8_t *)hmi_crash_buf, hmi_crash_len);
  f.printf("\n-- end --\n");
  f.close();

  char drive_name[64];
  time_t now;
  time(&now);
  if (now > 1609459200UL) {
    struct tm t;
    gmtime_r(&now, &t);
    char tsbuf[32];
    strftime(tsbuf, sizeof(tsbuf), "%Y_%m_%d_%H_%M_%S", &t);
    snprintf(drive_name, sizeof(drive_name), "%s_%d_crash_hmi.log", tsbuf,
             (int)in3.serialNumber);
  } else {
    snprintf(drive_name, sizeof(drive_name), "boot_%d_crash_hmi_%lu.log",
             (int)in3.serialNumber, (unsigned long)hmi_crash_start_ms);
  }

  if (!driveEnqueueLogUpload(path, drive_name)) {
    logDrive("HMI crash enqueue failed");
  } else {
    logDrive(String("HMI crash captured (") + hmi_crash_len + " bytes) -> " +
             drive_name);
  }

  hmi_crash_capturing = false;
  hmi_crash_len       = 0;
}

// Returns true when the line was consumed by the crash FSM and must not be
// processed further as a protocol frame.
static bool hmiCrashAppend(const char *line) {
  uint32_t now = millis();

  if (hmi_crash_capturing && now - hmi_crash_last_ms > HMI_CRASH_TIMEOUT_MS) {
    // Stream stalled — flush what we have before re-evaluating this line.
    hmiCrashFlush();
  }

  if (!hmi_crash_capturing) {
    if (!lineStartsCrash(line))
      return false;
    hmi_crash_capturing = true;
    hmi_crash_len       = 0;
    hmi_crash_start_ms  = now;
    logDrive(String("HMI crash capture armed: ") + line);
  }

  size_t n = strlen(line);
  if (hmi_crash_len + (int)n + 1 < HMI_CRASH_BUF_SIZE) {
    memcpy(hmi_crash_buf + hmi_crash_len, line, n);
    hmi_crash_len += n;
    hmi_crash_buf[hmi_crash_len++] = '\n';
  }
  hmi_crash_last_ms = now;

  if (lineEndsCrash(line)) {
    hmiCrashFlush();
  }
  return true;
}

// ======================================================
//  LINE PARSER (common to UART and USB)
// ======================================================
// Instante de la ultima linea valida recibida del display, y si se ha visto
// alguna vez. Los lee checkHmiLink() (security.cpp).
//
// g_hmiEverSeen existe porque sin el, el arranque declararia el enlace perdido
// durante los primeros segundos: la placa arranca antes que el display y su
// primera trama tarda en llegar. Un enlace que nunca ha existido no es un
// enlace caido.
uint32_t g_lastHmiLineMs = 0;
bool g_hmiEverSeen = false;

// CTRL,SERVICE (horas desde servicio, ver modules/service). Se manda al
// arrancar el enlace (HMI,UI_READY), bajo peticion, al registrar un servicio y
// cada hora; el flag lo levanta parse_line() y lo consume el bucle de
// Communication_Task, que es el mismo hilo, asi que no hace falta sincronizar.
static bool s_serviceSendPending = false;

// CTRL,PROBE on request. The probe state goes out when it changes and is not
// repeated while the probe is applied (CTRL,VIT travels instead), so a display
// that starts, or asks for the state again, with the probe already on the
// patient never heard of it: its pulse-oximetry panel stayed hidden until the
// probe was taken off and put back. Raised by parse_line() on HMI,UI_READY and
// HMI,REQ,STATE, consumed by the loop of Communication_Task (same thread).
static bool s_probeSendPending = false;
// Reenviar el aviso de familia (CTRL,FAMILY) aunque no haya cambiado: el
// display acaba de arrancar o lo pide. Misma vida que s_probeSendPending.
static bool s_familySendPending = false;
constexpr uint32_t SERVICE_BCAST_PERIOD_MS = 3600UL * 1000UL;

static void sendServiceToHMI() {
  ServiceReport rep;
  ServiceHours_BuildReport(&rep);
  char msg[128];
  if (service_proto_build_report(msg, sizeof(msg), &rep) == 0) {
    // No deberia ocurrir (el peor caso son ~112 B), pero una linea a medias es
    // peor que ninguna.
    ESP_LOGE(TAG, "CTRL,SERVICE no cabe en el buffer, no se envia");
    return;
  }
  CommunicationHost_Send(msg);
}

// HMI,RESTART_ACK recibido desde el ultimo CommunicationHost_HmiRestartAckClear().
static volatile bool s_hmiRestartAcked = false;

void CommunicationHost_HmiRestartAckClear(void) { s_hmiRestartAcked = false; }
bool CommunicationHost_HmiRestartAcked(void) { return s_hmiRestartAcked; }

void parse_line(const char *line) {
  // HMI panic output arrives as plain ROM/ESP_LOG text, so intercept it
  // before the protocol-prefix filter discards everything without "HMI,".
  if (hmiCrashAppend(line))
    return;

  if (strncmp(line, EXPECTED_PREFIX, strlen(EXPECTED_PREFIX)) != 0) {
    return;
  }

  // Latido del display. Se marca AQUI, con el prefijo ya validado y antes de
  // cualquier rama: sirve igual una trama de estado que un comando suelto, y
  // ponerlo en cada rama se olvidaria en la siguiente que se anada. Lo que se
  // vigila es que el display siga HABLANDO, no lo que diga.
  g_lastHmiLineMs = millis();
  g_hmiEverSeen = true;

  // Respuesta del display a CTRL,RESTART (reinicio remoto, ver
  // modules/control/remote_restart_policy.h): lo espera la tarea del reinicio.
  if (strcmp(line, "HMI,RESTART_ACK") == 0) {
    s_hmiRestartAcked = true;
    return;
  }

  if (strncmp(line, "HMI,BOOT,", 9) == 0) {
    int rst = 0, cnt = 0;
    if (sscanf(line, "HMI,BOOT,%d,%d", &rst, &cnt) == 2) {
      g_hmiLastRst = rst;
      g_hmiBootCount = cnt;
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGW(TAG, "[DIAG] HMI boot count=%d lastRst=%d", cnt, rst);
        xSemaphoreGiveRecursive(log_mutex);
      }
    }
    return;
  }

  if (strcmp(line, "HMI,UI_READY") == 0 || strcmp(line, "HMI,REQ,STATE") == 0) {
    if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      ESP_LOGI(TAG, "HMI %s (Queued)", strcmp(line, "HMI,UI_READY") == 0 ? "UI_READY" : "REQ,STATE");
      xSemaphoreGiveRecursive(log_mutex);
    }
    setHMIConnected(true);
    xSemaphoreGive(hmi_state_req_sem);
    s_probeSendPending = true;
    s_familySendPending = true;
    // Solo el UI_READY (el display acaba de arrancar): REQ,STATE se repite y
    // no necesita el estado de servicio cada vez.
    if (strcmp(line, "HMI,UI_READY") == 0) s_serviceSendPending = true;
    return;
  }

  if (strncmp(line, "CTRL,TEL", 8) == 0) {
    double air, skin;
    int hum;
    if (sscanf(line, "CTRL,TEL,%lf,%lf,%d", &air, &skin, &hum) == 3) {
      ctrl_tel_msg.detectedAirTemperature = air;
      ctrl_tel_msg.detectedSkinTemperature = skin;
      ctrl_tel_msg.detectedHumidity = hum;
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGI(TAG, "TEL OK air=%.1f skin=%.1f hum=%d", air, skin, hum);
        xSemaphoreGiveRecursive(log_mutex);
      }
    } else {
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGE(TAG, "TEL parse error");
        xSemaphoreGiveRecursive(log_mutex);
      }
    }
    return;
  }

  if (strncmp(line, "CTRL,ALM", 8) == 0) {
    if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      ESP_LOGW(TAG, "ALARM: %s", line);
      xSemaphoreGiveRecursive(log_mutex);
    }
    return;
  }

  const char *wifiPtr = strstr(line, "HMI,WIFI");
  if (wifiPtr != NULL) {
    if (sscanf(wifiPtr, "HMI,WIFI,%63[^,],%63s", pendingSSID, pendingPass) == 2) {
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGI(TAG, "Received WiFi credentials: SSID=%s, PASS=%s.", pendingSSID, pendingPass);
        xSemaphoreGiveRecursive(log_mutex);
      }
      extern void wifiInit(void);
      wifiInit();
    } else {
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGE(TAG, "WIFI parse error");
        xSemaphoreGiveRecursive(log_mutex);
      }
    }
    return;
  }

  if (strncmp(line, "HMI,RTC_TIME,", 13) == 0) {
    // Semilla del PCF8563 del HMI. Es la unica pieza del equipo que conserva
    // la hora con la alimentacion cortada, asi que en una unidad desplegada
    // sin cobertura es la unica que puede decir que dia es. Rango RTC: gana a
    // NITZ, pierde contra NTP y contra la hora puesta a mano.
    //
    // A diferencia de HMI,SET_TIME esto NO se contesta con un ACK: el HMI ya
    // ve el resultado en el siguiente CTRL,TIME, que le llega cada 10 s de
    // todas formas. Un ACK seria trafico periodico evitable (known_issues #2).
    uint32_t epoch = 0;
    int tzq = 0, tzsrc = 0;
    if (!time_protocol_parse_rtc_seed(line, &epoch, &tzq, &tzsrc)) {
      // Descarte silencioso, como el resto del parseo del enlace.
      return;
    }
    const bool applied = systemClockSet(epoch, PROTO_TIME_SOURCE_RTC);
    if (applied && tzsrc != TZ_SOURCE_NONE) {
      // El huso viaja aparte y con su propia politica: tz_source_set() decide
      // si este origen gana al vigente. Solo se ofrece si el reloj se acepto,
      // para no quedarnos con la zona de una semilla que se rechazo.
      tz_source_set(tzq, (TzSource)tzsrc);
    }
    if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      if (applied) {
        ESP_LOGI(TAG, "Clock seeded from HMI RTC, epoch %u, tzq %d",
                 (unsigned)epoch, tzq);
      } else {
        ESP_LOGI(TAG, "HMI RTC seed declined, better source already set");
      }
      xSemaphoreGiveRecursive(log_mutex);
    }
    return;
  }

  if (strncmp(line, "HMI,SET_TIME,", 13) == 0) {
    // Mismo contrato que /config,set_time (Wifi_OTA.cpp): lo que llega es la
    // hora LOCAL vista por el operador, sin zona -> offset 0 y
    // systemClockSetManual(), para que ninguna fuente automatica la desplace
    // hasta el siguiente reinicio. Unica diferencia: esto llega por UART, no
    // por WiFi, asi que funciona en un equipo GPRS puro sin NITZ fiable.
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    uint32_t epoch = 0;
    bool ok = sscanf(line, "HMI,SET_TIME,%d,%d,%d,%d,%d", &y, &mo, &d, &h,
                     &mi) == 5 &&
              civil_to_unix_utc(y, (unsigned)mo, (unsigned)d, (unsigned)h,
                                (unsigned)mi, 0, 0, &epoch) &&
              systemClockSetManual(epoch);
    hmiSerial.print(ok ? "CTRL,TIME_ACK,0\n" : "CTRL,TIME_ACK,1\n");
    if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      if (ok) {
        ESP_LOGI(TAG, "Clock set manually from HMI, epoch %u",
                (unsigned)epoch);
      } else {
        ESP_LOGE(TAG, "HMI,SET_TIME rejected: %s", line);
      }
      xSemaphoreGiveRecursive(log_mutex);
    }
    return;
  }

  if (strncmp(line, "/config", 7) == 0) {
    char param[32];
    // Valor EN CRUDO, no con %f: sscanf("%f") acepta "nan", "inf", hexadecimales
    // y se queda con el prefijo de "12abc". runtime_config lo lee estricto.
    char raw[32];
    bool success = false;
    char cfgMsg[96] = "";
    // runtime_config_parse_console_line() rechaza la linea si hay CUALQUIER
    // texto despues del valor: "/config,AIR_TMAX,38 99" no aplica 38.
    if (runtime_config_parse_console_line(line, param, sizeof(param), raw,
                                          sizeof(raw))) {
      success = true;
      if (strcmp(param, "BABY_WIPE") == 0) {
        // Destructive and irreversible, so it needs an explicit magic value
        // rather than any truthy number: /config,BABY_WIPE,1234
        float code = 0.0f;
        if (runtime_config_parse_number(raw, &code) && (int)code == 1234) {
          int n = babyStore_wipeAll();
          if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            ESP_LOGW(TAG, "BABY_WIPE done, %d files removed", n);
            xSemaphoreGiveRecursive(log_mutex);
          }
        } else {
          success = false;  // wrong confirmation code: do nothing
        }
      } else {
        // Los nueve parametros pasan por runtime_config con la regla del
        // origen USB: nombres en MAYUSCULAS exactas (como siempre), valor en
        // crudo, y los cortes fuera de 34..40 C se RECHAZAN en vez de
        // recortarse. El modulo deja su propia linea de log con origen, valor
        // pedido y valor aplicado.
        success = runtime_config_apply_text(RCFG_ORIGIN_USB, param, raw, cfgMsg,
                                            sizeof(cfgMsg));
      }
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (success)
          ESP_LOGI(TAG, "Config updated: %s = %s", param, raw);
        else
          ESP_LOGE(TAG, "Config not applied: %s", cfgMsg[0] ? cfgMsg : param);
        xSemaphoreGiveRecursive(log_mutex);
      }
    } else {
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (line[7] == ',') {
          ESP_LOGE(TAG, "Config line malformed, nothing applied");
        }
        ESP_LOGI(TAG, "FAN_SUPPLY_PWM:%d FAN_CTL_PWM:%d HEATER_AMPS:%.2f SKIN_TMAX:%.2f AIR_TMAX:%.2f",
                 in3.fanPwrSupplyPWM, in3.fanCtlPWM, in3.heaterMaxPowerAmps, in3.skinTemperatureSetMax,
                 in3.airTemperatureSetMax);
        xSemaphoreGiveRecursive(log_mutex);
      }
    }
    return;
  }

  if (strncmp(line, "HMI,PROFILE_", 12) == 0 ||
      strncmp(line, "HMI,WEIGHT_HISTORY_REQ", 22) == 0) {
    handleBabyLine(line);
    return;
  }

  // Avisos de servicio por horas de uso. La respuesta a ambos es el mismo
  // CTRL,SERVICE; el de SERVICE_DONE ya lleva el valor nuevo, asi que hace de
  // confirmacion. Id invalido o linea mala: se descarta sin efecto.
  if (service_proto_is_req(line)) {
    s_serviceSendPending = true;
    return;
  }
  if (strncmp(line, "HMI,SERVICE_DONE", 16) == 0) {
    uint8_t id = 0;
    if (service_proto_parse_done(line, &id)) {
      if (ServiceHours_MarkDone(id, babyStore_nowEpoch())) {
        s_serviceSendPending = true;
      }
    } else {
      ESP_LOGW(TAG, "HMI,SERVICE_DONE malformada, descartada");
    }
    return;
  }

  // Registro de alarmas (IEC 60601-1-8 6.12.2). Solo bajo demanda, nunca en la
  // telemetria periodica: known_issues.md #2 documenta una inundacion de UART
  // real por trafico periodico evitable.
  //
  // El titulo viaja RESUELTO, no el id para que el display lo traduzca: la
  // motherBoard es la dueña de la informacion y el display se limita a
  // pintarla. Cuesta linea, pero mantiene toda la logica de alarmas —
  // identidad, prioridad e idioma — en un solo lado.
  if (strncmp(line, "HMI,ALM_HISTORY_REQ", 19) == 0) {
    char msg[ALARM_HISTORY_LINE_BUF_SIZE];
    const Language lang = (Language)in3.language;
    const size_t n = alarm_history_count();
    int off = snprintf(msg, sizeof(msg), "CTRL,ALM_HISTORY,%u", (unsigned)n);
    for (size_t i = 0; i < n && off > 0 && off < (int)sizeof(msg); ++i) {
      const AlarmHistoryEntry *e = alarm_history_get(i);
      if (!e) {
        break;
      }
      off += snprintf(msg + off, sizeof(msg) - off,
                      ",%u,%u,%u,%lu,%lu,%d,%d,%.*s", (unsigned)e->id,
                      (unsigned)e->priority, (unsigned)e->resolved,
                      (unsigned long)e->raisedEpoch,
                      (unsigned long)e->clearedEpoch, (int)e->limitCenti,
                      (int)e->valueCenti, ALARM_TITLE_MAX_CHARS,
                      alarm_title_text((AlarmId)e->id, lang));
    }
    if (off > 0 && off < (int)sizeof(msg)) {
      snprintf(msg + off, sizeof(msg) - off, "\n");
      CommunicationHost_Send(msg);
    } else {
      // Truncada: mandar una linea a medias es peor que no mandarla, porque el
      // display la parsearia parcialmente. Se descarta con log, como el resto
      // del protocolo (.claude/rules/security.md).
      logE("[ALARM] historial no cabe en la linea, no se envia");
    }
    return;
  }

  // Prueba de funcionamiento de las senales de alarma (201.12.3.105).
  //
  // Se rechaza si hay CUALQUIER condicion senalizando. No es una comodidad:
  // arrancar una secuencia de prueba con una alarma real en curso pisaria el
  // patron de esa alarma con otro distinto, que es lo contrario de lo que
  // busca 6.3.2.2.2 — el operador dejaria de poder identificar que suena.
  if (strncmp(line, "HMI,ALM_TEST", 12) == 0) {
    if (alarm_machine_any_signalling()) {
      // logAlarm: logE esta compilado a nada (LOG_ERRORS false en main.h), asi
      // que este rechazo llevaba siendo invisible desde que se escribio.
      logAlarm("[ALARM] prueba rechazada: bitmask=0x" +
               String(alarm_machine_bitmask(), HEX));
      return;
    }
    alarm_test_start(millis());
    logAlarm("[ALARM] prueba de funcionamiento arrancada");
    return;
  }

  // Silencio / cancelacion de silencio de UNA condicion.
  //
  // 6.8.1 permite que la inactivacion se aplique a una condicion individual y
  // exige que no afecte a las demas, que es justo lo que hace
  // alarm_machine_silence(). 6.8.4 exige poder TERMINAR cualquier estado de
  // inactivacion: eso es on=0.
  if (strncmp(line, "HMI,ALM_SILENCE,", 16) == 0) {
    unsigned id = 0;
    int on = 0;
    if (sscanf(line + 16, "%u,%d", &id, &on) != 2 || id >= ALARM_COUNT) {
      logE("[ALARM] ALM_SILENCE malformada, descartada");
      return;
    }
    const uint32_t now = millis();
    if (on) {
      alarm_machine_silence((AlarmId)id, ALARM_AUDIO_PAUSE_MS, now);
    } else {
      alarm_machine_unsilence((AlarmId)id, now);
    }
    // Se deja registrado: silenciar es una accion del operador sobre una
    // alarma y conviene que quede rastro. logAlarm y no logI/logE porque esas
    // dos estan compiladas a nada (LOG_INFORMATION/LOG_ERRORS a false en
    // main.h) — y es ademas la categoria que corresponde.
    logAlarm("[ALARM] ALM_SILENCE id=" + String(id) + " on=" + String(on) +
             " -> estado=" + String((int)alarm_machine_state((AlarmId)id)));
    return;
  }

  // Reset manual de una alarma enclavada.
  //
  // 201.15.4.2.1 aa)/bb) piden que el corte termico —que REARMA SOLO en cuanto
  // baja la temperatura— siga avisando "hasta reset manual". Por eso los dos
  // cortes termicos son latching (alarm_is_latching, shared/): si la senal se
  // borrase sola al enfriarse, un episodio de sobretemperatura no dejaria
  // ningun rastro que el operador pudiera ver.
  //
  // LO QUE FALTABA ERA EL RESET. alarm_machine_reset() existia desde el
  // principio y no lo llamaba NADIE: la unica forma de quitar un corte termico
  // ya enfriado era reiniciar la placa. Encontrado en banco el 2026-09-11
  // simulando el corte con el modo depuracion. Un aviso que no se puede
  // reconocer no es una alarma enclavada, es una alarma atascada.
  //
  // La maquina se encarga de rechazarlo si no procede: alarm_machine_reset()
  // devuelve false cuando la alarma no es latching o cuando SU CONDICION SIGUE
  // PRESENTE, que es justo lo que impide que el operador haga desaparecer un
  // aviso vivo pulsando un boton. Aqui no se duplica ninguna de esas dos
  // comprobaciones a proposito: la politica vive en un sitio solo.
  //
  // Sin id, o con id 0, resetea todas las que se dejen.
  if (strncmp(line, "HMI,ALM_RESET", 13) == 0) {
    const uint32_t now = millis();
    unsigned id = 0;
    const bool one = (line[13] == ',') && (sscanf(line + 14, "%u", &id) == 1) &&
                     id > ALARM_NONE && id < ALARM_COUNT;
    int done = 0, refused = 0;
    for (int a = ALARM_NONE + 1; a < ALARM_COUNT; a++) {
      if (one && (unsigned)a != id) {
        continue;
      }
      if (!alarm_machine_is_latched((AlarmId)a)) {
        continue; // no esta enclavada esperando reconocimiento
      }
      if (alarm_machine_reset((AlarmId)a, now)) {
        done++;
      } else {
        refused++;
      }
    }
    logAlarm("[ALARM] ALM_RESET" + (one ? (" id=" + String(id)) : String("")) +
             " -> reseteadas=" + String(done) +
             " rechazadas=" + String(refused));
    // El display repinta con el siguiente CTRL,STATE/CTRL,ALM; forzamos el
    // envio para que el boton no parezca que no ha hecho nada.
    if (done > 0) {
      xSemaphoreGive(hmi_state_req_sem);
    }
    return;
  }

  // Descripcion de una alarma concreta, bajo demanda.
  //
  // No viaja dentro de CTRL,ALM_HISTORY porque no cabe: 10 entradas x (29 de
  // titulo + 99 de descripcion + campos) desborda ALARM_HISTORY_LINE_BUF_SIZE,
  // y una linea truncada se descarta entera. El display la pide solo cuando el
  // operador abre el detalle de una entrada, que es una accion humana y
  // esporadica — sin riesgo de inundar la UART (known_issues.md #2).
  //
  // Sigue siendo la placa quien resuelve texto e idioma: el display manda un
  // id y recibe el par titulo/descripcion ya listo para pintar.
  if (strncmp(line, "HMI,ALM_DESC_REQ,", 17) == 0) {
    unsigned id = 0;
    if (sscanf(line + 17, "%u", &id) != 1 || id >= ALARM_COUNT) {
      logE("[ALARM] ALM_DESC_REQ con id invalido, descartada");
      return;
    }
    const Language lang = (Language)in3.language;
    char msg[ALARM_LINE_BUF_SIZE];
    snprintf(msg, sizeof(msg), "CTRL,ALM_DESC,%u,%.*s,%.*s\n", id,
             ALARM_TITLE_MAX_CHARS, alarm_title_text((AlarmId)id, lang),
             ALARM_DESC_MAX_CHARS, alarm_action_text((AlarmId)id, lang));
    CommunicationHost_Send(msg);
    return;
  }

  // Test de fabrica (design.md D2/D4, mb-factory-test). ANTES del catch-all
  // de mas abajo: "HMI,FTEST,..." tambien empieza por "HMI,".
  if (strncmp(line, "HMI,FTEST,", 10) == 0) {
    FtestHmiCmd cmd;
    if (!ftest_parse_hmi_cmd(line + 10, &cmd)) {
      logE("[FTEST] comando FTEST malformado, descartado");
      return;
    }

    const unsigned checkId =
        (cmd.type == FTEST_CMD_RUN) ? (unsigned)cmd.id : (unsigned)FTEST_ID_NONE;
    switch (cmd.type) {
      case FTEST_CMD_START:
      case FTEST_CMD_RUN: {
        const int reject = factoryTestPrecheck(checkId);
        bool started = false;
        if (reject < 0) {
          started = (cmd.type == FTEST_CMD_START)
                        ? factoryTestStart()
                        : factoryTestRunSingle(cmd.id);
        }
        if (reject >= 0 || !started) {
          const FtestReject r =
              (reject >= 0) ? (FtestReject)reject : FTEST_REJECT_BUSY;
          char rline[FTEST_TX_LINE_MAX];
          if (ftest_format_reject(rline, sizeof(rline), r) > 0) {
            CommunicationHost_Enqueue(rline);
          }
        }
        break;
      }
      case FTEST_CMD_ABORT:
        factoryTestAbort();
        break;
      case FTEST_CMD_CONFIRM:
        // BUZZER (2026-10-06): el display contesta si su microfono oyo el
        // zumbador, o lo que respondio el operario si no tiene microfono.
        factoryTestConfirm(cmd.id, cmd.ok);
        break;
    }
    return;
  }

  if (strncmp(line, "HMI,", 4) == 0) {
    int act, skinE, mode, photo, mute, lang;
    int photoMin = 0;  // el campo 10 es opcional: sin inicializar seria basura
    double air, skin, hum;

    int parsed = sscanf(line,
                        "HMI,%d,%d,%d,%lf,%lf,%lf,%d,%d,%d,%d",
                        &act, &skinE, &mode, &air, &skin, &hum, &photo,
                        &mute, &lang, &photoMin);
    // `photo` es un booleano (0/1) y `photoMin` va de 0 a PHOTO_TIMER_MAX_MINUTES
    // (10 h): se emiten tal cual en CTRL,STATE, se guardan en NVS y arman el
    // temporizador. Cualquier otro valor es una trama corrupta (sin CRC, ver
    // known_issues #2) y se descarta ENTERA en vez de actuar sobre la lampara.
    if (parsed >= 9 && photo_hmi_fields_valid(photo, photoMin)) {
      // Tras la caducidad del temporizador de fototerapia se IGNORA un photo=1
      // sin minutos hasta ver un photo=0: es una trama que el display tenia en
      // vuelo (o retenida por localCmdHoldsLocal, 10 s) de ANTES de adoptar el
      // apagado, y reencenderia la lampara que acaba de caducar. Va lo primero:
      // todo lo que sigue (activeSeq, contabilidad, temporizador, orden aplicada
      // y guardada) usa el valor ya filtrado. Ver photo_expiry_latch.h.
      portENTER_CRITICAL(&s_photoExpiryMux);
      photo = photo_expiry_latch_filter(&s_photoExpiry, photo != 0, photoMin) ? 1 : 0;
      const bool avisarFiltrada = photo_expiry_latch_take_filter_log(&s_photoExpiry);
      portEXIT_CRITICAL(&s_photoExpiryMux);
      // Un solo log por episodio (la trama retenida llega muchas veces), y fuera
      // de la seccion critica.
      if (avisarFiltrada) {
        ESP_LOGW(TAG, "HMI photo=1 sin minutos ignorado tras caducar el "
                 "temporizador de fototerapia (hasta ver photo=0)");
      }
      // activeSeq protection: stamp the wizard-selected baby while ANY
      // therapy is running, and only clear it once every therapy is off.
      // Phototherapy counts: the HMI now runs the baby-data wizard for it
      // too, and a lamp-only session still has a baby in the incubator whose
      // profile must keep its FIFO protection (and receive the phototherapy
      // minutes accounted below).
      bool anyTherapyNow = (act != 0) || (photo != 0);
      bool anyTherapyBefore = (hmi_cmd_msg.actuation != 0) ||
                              (hmi_cmd_msg.phototherapyMode != 0);
      if (anyTherapyNow && !anyTherapyBefore && s_wizardSeq != 0) {
        babyStore_setActiveSeq(s_wizardSeq);
      } else if (!anyTherapyNow && anyTherapyBefore) {
        babyStore_setActiveSeq(0);
      }

      // Per-baby therapy exposure. Accumulated in RAM and only written to NVS
      // on the OFF edge or every THERAPY_FLUSH_INTERVAL — a slot write per
      // minute would wear the flash for no benefit.
      // Solo cuenta exposicion REAL: la lampara esta aplicada (in3.phototherapy,
      // no solo pedida), no es una prueba de depuracion en curso o por
      // confirmar (el display adopta el ON de PHOTO,1 y lo devuelve en su
      // keepalive, y eso no es un bebe tratado) y no hay un fallo de lampara
      // declarado (sin corriente o sin medida, la terapia no esta garantizada).
      const bool photoExposure =
          photo != 0 && in3.phototherapy && !debug_photo_active() &&
          alarm_machine_state(ALARM_PHOTO_LAMP_FAULT) == ALARM_STATE_INACTIVE;
      updateTherapyAccounting(s_photoAcc, photoExposure);
      updateTherapyAccounting(s_thermoAcc,
                              act == ACTUATION_TEMPERATURE ||
                                  act == ACTUATION_TEMP_AND_HUMIDITY);
      updateTherapyAccounting(s_humidityAcc,
                              act == ACTUATION_HUMIDITY ||
                                  act == ACTUATION_TEMP_AND_HUMIDITY);

      // El display mantiene muteAlarm a nivel alto mientras el operador siga
      // en estado "muteado" (se lee desde alarmsMuted en su UITask, no un
      // pulso), y la trama HMI llega periodicamente: disparar en cada ciclo
      // reiniciaria la ventana de silencio (ALARM_AUDIO_PAUSE_MS,
      // security.cpp) eternamente. Por eso se detecta el flanco de subida
      // contra el valor previo, no el nivel.
      bool muteRisingEdge = (hmi_cmd_msg.muteAlarm == 0) && (mute != 0);

      hmi_cmd_msg.actuation = act;
      hmi_cmd_msg.skinModeEnabled = skinE;
      hmi_cmd_msg.controlMode = mode;
      hmi_cmd_msg.desiredAirTemperature = air;
      hmi_cmd_msg.desiredSkinTemperature = skin;
      hmi_cmd_msg.desiredHumidity = hum;
      hmi_cmd_msg.phototherapyMode = photo;
      hmi_cmd_msg.muteAlarm = mute;
      hmi_cmd_msg.language = lang;
      hmi_cmd_msg.photoMinutesRemaining = photoMin;
      hmi_cmd_msg.newCommand = true;

      if (muteRisingEdge) {
        silenceActiveAlarmsFromDisplayMute();
      }

      if (in3.language != lang) {
        in3.language = lang;
        extern void resendActiveAlarms();
        resendActiveAlarms();
      }

      g_last_cmd = hmi_cmd_msg;
      g_last_cmd.newCommand = false;

      if (hmi_cmd_msg.phototherapyMode && hmi_cmd_msg.photoMinutesRemaining > 0) {
        // Minutos que quedan AHORA, redondeando hacia arriba igual que el
        // guardado periodico. La comparacion tiene que ser contra esto, no
        // contra photoTimerMinutes: photoTimerMinutes es la duracion con la
        // que se armo, y tras un rearme pasa a valer el restante, con lo que
        // los dos conceptos se confunden.
        int restante_ahora = 0;
        if (photoTimerActive) {
          long transcurrido = (long)((millis() - photoTimerStartMs) / 1000);
          restante_ahora = ((long)photoTimerMinutes * 60 - transcurrido + 59) / 60;
          if (restante_ahora < 0) restante_ahora = 0;
        }
        // Un mandato del HMI solo rearma si es una sesion nueva o si el
        // operador ha cambiado de verdad la duracion. Lo demas es el ECO de
        // nuestra propia emision y NO debe tocar el temporizador.
        //
        // Sin esta guarda habia un trinquete: la placa emite el restante en
        // formato MM.SS, que justo por debajo del minuto entero vale 14.59; el
        // HMI lo trunca a 14 y lo devuelve; la placa veia 14 != 15, lo tomaba
        // por una duracion nueva y reiniciaba la cuenta desde 14. Cada ida y
        // vuelta se comia un minuto entero. Medido en banco el 2026-09-23 tras
        // restaurar un temporizador: de 15 a 1 minutos en 26 SEGUNDOS.
        //
        // No se veia en produccion porque hacia falta que el temporizador se
        // restaurase, y hasta el arreglo de la caida eso no pasaba nunca.
        //
        // La tolerancia de 1 minuto es exactamente el margen de ese truncado.
        const int delta = hmi_cmd_msg.photoMinutesRemaining - restante_ahora;
        const bool sesion_nueva = !photoTimerActive;
        const bool cambio_real  = (delta > 1) || (delta < -1);
        if (sesion_nueva || cambio_real) {
          photoTimerActive = true;
          photoTimerMinutes = hmi_cmd_msg.photoMinutesRemaining;
          photoTimerStartMs = millis();
          // Se guarda YA, no en el primer guardado periodico. El periodico es
          // cada 60 s, asi que una caida dentro del primer minuto dejaba el
          // espacio "photo" vacio: al rearrancar, in3.phototherapy volvia a 1
          // (se guarda al pulsar) pero sin cuenta atras, y la lampara quedaba
          // encendida indefinidamente. Sobretratamiento silencioso.
          photoTimerPersist(photoTimerMinutes);
          if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            ESP_LOGI(TAG, "Phototherapy timer started: %d minutes", photoTimerMinutes);
            xSemaphoreGiveRecursive(log_mutex);
          }
        }
      } else if (!hmi_cmd_msg.phototherapyMode) {
        // Fototerapia APAGADA.
        //
        // Antes el clear() de NVS solo lo hacia la expiracion natural del
        // temporizador. Con eso, apagar a mano una sesion temporizada dejaba
        // "active=true, mins=N" en el espacio "photo"; si luego se arrancaba
        // fototerapia CONTINUA y habia una caida, la restauracion resucitaba
        // aquel temporizador cancelado y la lampara se apagaba sola a los N
        // minutos sin que nadie lo hubiera pedido.
        //
        // El olvido va fuera del if: tambien hay que limpiar cuando se apaga
        // sin temporizador vivo, que es como se barre un resto ya existente.
        if (photoTimerActive) {
          photoTimerActive = false;
          photoTimerMinutes = 0;
          if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            ESP_LOGI(TAG, "Phototherapy timer stopped");
            xSemaphoreGiveRecursive(log_mutex);
          }
        }
        photoTimerForget();
      } else {
        // Encendida y photoMin == 0. Es AMBIGUO y no se puede tratar como
        // "continua" sin mirar el estado: el HMI manda tambien photoMin=0
        // durante el ULTIMO MINUTO de una sesion temporizada, porque los
        // segundos viajan en su propio campo (Display_HMI/CommTask.cpp:1571).
        //
        // Con temporizador vivo es ese ultimo minuto: no se toca nada y se le
        // deja expirar. Sin temporizador vivo y viniendo de apagada, es el
        // arranque de una sesion continua, que no debe heredar un restante.
        if (!photoTimerActive && !photoPrevMode) {
          photoTimerForget();
        }
      }
      photoPrevMode = hmi_cmd_msg.phototherapyMode;

      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGI(TAG, "HMI CMD stored (lang=%d)", lang);
        xSemaphoreGiveRecursive(log_mutex);
      }
      setHMIConnected(true);
    } else {
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGE(TAG, "HMI parse error");
        xSemaphoreGiveRecursive(log_mutex);
      }
    }
    return;
  }

  if (strlen(line) == 0)
    return;

  if (line[0] == '[' || strncmp(line, "I (", 3) == 0 ||
      strncmp(line, "E (", 3) == 0 || strncmp(line, "W (", 3) == 0 ||
      strncmp(line, "D (", 3) == 0 || strncmp(line, "PC      :", 9) == 0 ||
      strncmp(line, "Backtrace:", 10) == 0 ||
      strncmp(line, "Guru Meditation", 15) == 0 ||
      strncmp(line, "rst:", 4) == 0 || strncmp(line, "boot:", 5) == 0 ||
      strstr(line, "SHA256:") != NULL) {
    return;
  }

  if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    ESP_LOGD(TAG, "Unknown line: %s", line);
    xSemaphoreGiveRecursive(log_mutex);
  }
}

// ¿Se sigue leyendo este sensor?
//
// Misma fuente y misma ventana que checkStatusOfSensor() (security.cpp) usa
// para levantar las alarmas de fallo de sensor: si se separasen, el display
// podria pintar una cifra mientras la alarma dice que ese sensor no responde.
//
// lastSuccesfullSensorUpdate == 0 es "no se ha leido NUNCA" (el centinela que
// usa applyNTCResult), y cuenta como no disponible: es el caso de la sonda de
// piel ausente en modo aire, donde lo honesto es un "--" y no un 0.0.
static const uint32_t TEL_SENSOR_STALE_MS = 5000u;

static bool sensorReadingFresh(byte sensor) {
  extern long lastSuccesfullSensorUpdate[SENSOR_TEMP_QTY];
  if (lastSuccesfullSensorUpdate[sensor] == 0) return false;
  return (uint32_t)(millis() - (uint32_t)lastSuccesfullSensorUpdate[sensor]) <=
         TEL_SENSOR_STALE_MS;
}

// ======================================================
//  SEND DATA TO HMI
// ======================================================
void CommunicationHost_Send(const char *msg) {
  hmiSerial.print(msg);
}

// Contador de lineas perdidas por cola llena. No es solo diagnostico: es lo
// unico que distingue "la placa no emitio el resultado" de "lo emitio y se
// perdio antes de llegar al cable" cuando en banco un test se queda sin
// cerrar en el display (banco 2026-09-07).
static volatile unsigned s_ftestTxDrops = 0;

unsigned CommunicationHost_TxDrops(void) { return s_ftestTxDrops; }

static bool ftest_tx_enqueue(const char *line, uint32_t timeout_ms) {
  if (s_ftestTxQueue == NULL || line == NULL) return false;
  char buf[FTEST_TX_LINE_MAX];
  strncpy(buf, line, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  if (xQueueSend(s_ftestTxQueue, buf, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
    return true;
  }
  s_ftestTxDrops++;
  logE("[FTEST] cola TX llena, linea descartada (total " +
       String(s_ftestTxDrops) + "): " + String(line));
  return false;
}

void CommunicationHost_Enqueue(const char *line) {
  // Nunca se bloquea a quien llama (design.md D3): esta version la usa
  // parse_line(), que corre DENTRO de Communication_Task -- la tarea que
  // drena esta misma cola. Esperar aqui seria esperarse a si mismo.
  (void)ftest_tx_enqueue(line, 0);
}

bool CommunicationHost_EnqueueWait(const char *line, uint32_t timeout_ms) {
  return ftest_tx_enqueue(line, timeout_ms);
}

bool CommunicationHost_HmiAlive(uint32_t max_silence_ms) {
  if (!g_hmiEverSeen) return true;
  return (uint32_t)(millis() - g_lastHmiLineMs) <= max_silence_ms;
}

// ======================================================
//  INITIALIZATION
// ======================================================
void CommunicationHost_Init() {
  hmi_state_req_sem = xSemaphoreCreateBinary();
  s_ftestTxQueue = xQueueCreate(FTEST_TX_QUEUE_LEN, FTEST_TX_LINE_MAX);
  babyStore_init();

  hmiSerial.begin(115200, SERIAL_8N1, UART_MB_RX_PIN, UART_MB_TX_PIN);
  ESP_LOGI(TAG, "UART comm initialized on RX=%d TX=%d",
           UART_MB_RX_PIN, UART_MB_TX_PIN);
}

// ======================================================
//  COMMUNICATION TASK
// ======================================================
void Communication_Task(void *pvParameters) {
  // ---- UART path ----
  uint32_t last_tel_time = 0;
  // Force the first CTRL,TIME immediately rather than 10 s into the session.
  uint32_t last_time_bcast = (uint32_t)(0 - 10001);
  uint32_t last_ppg_seq = 0; // sample of the AFE already sent as CTRL,PPG
  static unsigned long last_probe_status_time = 0;
  static ProbeState    prev_probe_state       = ProbeState::PROBE_DISCONNECTED;
  // CTRL,ENV (puerta, luz, ruido de la SensorBoard): ver el bloque tras STATE.
  SbEnvPacer env_pacer;
  sb_env_pacer_init(&env_pacer);
  uint32_t last_env_poll_ms = 0;
  // CTRL,BATT (indicador de bateria): ver el bloque tras ENV.
  uint32_t last_batt_sent = 0;      // ultimo g_batt_report enviado
  uint32_t last_batt_sent_ms = 0;
  bool batt_sent_once = false;
  ESP_LOGI(TAG, "UART communication task started");

  if (g_restore_photo_minutes > 0) {
    photoTimerMinutes  = g_restore_photo_minutes;
    photoTimerActive   = true;
    photoTimerStartMs  = millis();
    g_restore_photo_minutes = 0;
    ESP_LOGW(TAG, "[RESTORE] photo timer resumed: %d min", photoTimerMinutes);
  }

  for (;;) {
    // Lineas inyectadas por el modo depuracion. Se tratan AQUI, en la tarea
    // Comm y con la misma llamada a parse_line() que una linea real, para que
    // lo que se prueba sea el camino de produccion entero. Con el modo apagado
    // la cola esta vacia y esto no cuesta nada.
    {
      char injected[192];
      while (debug_inject_take(injected, sizeof(injected))) {
        ESP_LOGW(TAG, "[DEBUG] linea inyectada: %s", injected);
        parse_line(injected);
      }
    }

    // --- RX: drain Serial1 into line buffer ---
    while (hmiSerial.available()) {
      char c = (char)hmiSerial.read();
      if (c == '\r')
        continue;
      if (c == '\n') {
        rxBuffer[rxIndex] = '\0';
        parse_line(rxBuffer);
        rxIndex = 0;
      } else if (rxIndex < (int)sizeof(rxBuffer) - 1) {
        rxBuffer[rxIndex++] = c;
      }
    }

    // One whole copy of the AFE sample per turn of the loop: the probe state,
    // the waveform and the vitals below all belong to the same instant.
    // afe_seq changes when the sample does (50 times a second).
    uint32_t afe_seq = 0;
    const AFE4490Data afe_s = spo2Snapshot(&afe_seq);

    // The probe state changed: tell the display now, whatever the new state.
    // Until 18.62.0 only the change to APPLIED went out at once; any other
    // waited for the 1 Hz block below (up to 1 s when the probe came off, up
    // to 2 s between two states without contact). incunest_afe4490 already
    // debounces the state (0.2 s), so this cannot flood the link. The repeat
    // every 2 s of that block counts from this line.
    // Since 18.63.0 it also goes out when the display asks for the state
    // (s_probeSendPending), whatever the state is: the display decides by the
    // state it receives, not by edges, so a repeated line changes nothing.
    {
      const ProbeState cur = afe_s.probe_state;
      if (cur != prev_probe_state || s_probeSendPending) {
        s_probeSendPending = false;
        char probe_msg[20];
        snprintf(probe_msg, sizeof(probe_msg), "CTRL,PROBE,%u\n", (uint8_t)cur);
        hmiSerial.print(probe_msg);
        last_probe_status_time = millis();
      }
      prev_probe_state = cur;
    }

    // --- STATE: periodico (1 Hz) y ademas bajo peticion ---
    //
    // Antes SOLO salia bajo peticion, y el display deja de pedirlo en cuanto
    // se sincroniza. Resultado: CTRL,STATE se emitia unas pocas veces al
    // arrancar y nunca mas, asi que todo lo que viaja en el se quedaba
    // congelado con el valor del arranque — silencedBitmask, la cuenta atras
    // de la pausa de audio y la prioridad de la prueba de alarmas incluidos.
    // El sintoma era que la campana de AUDIO PAUSED solo aparecia si ya habia
    // una alarma silenciada al encender, y que el temporizador nunca bajaba.
    //
    // PROTOCOL.md ya decia "Enviado cada 1 segundo o bajo peticion": era el
    // codigo el que no cumplia su propio contrato. 1 Hz es la misma cadencia
    // que CTRL,TEL, con el que se intercala.
    static uint32_t last_state_time = 0;
    const bool stateRequested =
        (xSemaphoreTake(hmi_state_req_sem, 0) == pdTRUE);
    if (stateRequested || (millis() - last_state_time >= 1000)) {
      send_state_to_hmi();
      last_state_time = millis();
    }

    // --- ENV: puerta, luz y ruido de la SensorBoard (CTRL,ENV) ---
    //
    // Solo informativo para el display; ni la puerta ni el ruido entran en el
    // lazo de control. Mensaje propio y no campos de CTRL,STATE: esa linea va
    // al filo de su buffer y PROTOCOL.md exige que todo campo suyo aguante
    // 1 Hz, y esto no lo necesita. Cadencia: al instante si cambia el enlace o
    // la puerta, y cada PROTO_ENV_PERIOD_MS si no (sb_env_report.h).
    //
    // Solo en equipos con SensorBoard: en los antiguos (I2C2) no existe el
    // modulo y no hay nada que contar; el display, al no recibir la linea, no
    // pinta nada.
    //
    // El snapshot se copia cada 200 ms y no en cada pasada (esta tarea itera
    // cada 1 ms): la latencia de la puerta queda por debajo de 200 ms y no se
    // pelea por el mutex con la tarea del SensorBoard.
    if (sensorSourceGet() == SENSOR_SOURCE_SENSORBOARD) {
      // Un display que acaba de arrancar pide STATE: se le re-envia tambien el
      // entorno, en vez de hacerle esperar un periodo entero.
      if (stateRequested) {
        sb_env_pacer_init(&env_pacer);
        last_env_poll_ms = (uint32_t)(millis() - 200u);
      }
      const uint32_t env_now = millis();
      if ((uint32_t)(env_now - last_env_poll_ms) >= 200u) {
        last_env_poll_ms = env_now;
        SbSnapshot env_snap;
        sensorboard_get_snapshot(&env_snap);
        SbEnvReport env_report;
        sb_env_report_make(&env_report, &env_snap, env_now);
        if (sb_env_pacer_due(&env_pacer, &env_report, env_now)) {
          char env_msg[PROTO_ENV_LINE_MAX + 2];
          if (sb_env_report_format(env_msg, sizeof(env_msg), &env_report) >
              0) {
            hmiSerial.print(env_msg);
            sb_env_pacer_sent(&env_pacer, &env_report, env_now);
          } else {
            // No debe pasar (la cota esta en protocol.h y la prueba el test),
            // pero un informe que no cabe no se reintenta cada 200 ms.
            ESP_LOGE(TAG, "CTRL,ENV no cabe en el buffer");
            sb_env_pacer_sent(&env_pacer, &env_report, env_now);
          }
        }
      }
    }

    // --- BATT: indicador de bateria (CTRL,BATT) ---
    //
    // Solo informativo; lo estima sensors_Task (battery_gauge). Al instante
    // si cambian el estado o las rayas, cada PROTO_BATT_PERIOD_MS si no, y de
    // nuevo cuando un display recien arrancado pide STATE. Sin cargador el
    // estado es UNKNOWN y no se envia nada: el display no pinta indicador.
    {
      extern volatile uint32_t g_batt_report;
      const uint32_t report = g_batt_report;
      const uint8_t state = (uint8_t)((report >> 16) & 0xFF);
      const uint32_t now = millis();
      // Estado y rayas, sin el porcentaje: un punto arriba o abajo no merece
      // una linea fuera de su periodo.
      const bool changed =
          !batt_sent_once || ((report ^ last_batt_sent) & 0xFFFF00u) != 0;
      // Apagado con PROTO_BATT_ENABLED = 0 (ver protocol.h): sin la linea el
      // display no pinta indicador.
      if (PROTO_BATT_ENABLED && state != PROTO_BATT_STATE_UNKNOWN &&
          (changed || stateRequested ||
           (uint32_t)(now - last_batt_sent_ms) >= PROTO_BATT_PERIOD_MS)) {
        char batt_msg[PROTO_BATT_LINE_MAX + 2];
        snprintf(batt_msg, sizeof(batt_msg), "CTRL,BATT,%u,%u,%u\n",
                 (unsigned)state, (unsigned)((report >> 8) & 0xFF),
                 (unsigned)(report & 0xFF));
        hmiSerial.print(batt_msg);
        last_batt_sent = report;
        last_batt_sent_ms = now;
        batt_sent_once = true;
      }
    }

    // --- SERVICE: bajo peticion y cada hora (no 1 Hz: known_issues #2) ---
    {
      static uint32_t last_service_time = 0;
      if (s_serviceSendPending ||
          (millis() - last_service_time >= SERVICE_BCAST_PERIOD_MS)) {
        s_serviceSendPending = false;
        last_service_time = millis();
        sendServiceToHMI();
      }
    }

    // --- FAMILY: aviso "Coge mi mano" (solo al cambiar o bajo peticion) ---
    // Hay que llamarlo en CADA pasada: es donde se ve el vencimiento del aviso.
    {
      FamilyMsg fm;
      if (family_state_take_msg(millis(), s_familySendPending, &fm)) {
        char fbuf[FAMILY_URL_MAX + 24];
        if (family_proto_build(fbuf, sizeof(fbuf), &fm) == 0) {
          ESP_LOGE(TAG, "CTRL,FAMILY no cabe en el buffer, no se envia");
        } else {
          CommunicationHost_Send(fbuf);
        }
        s_familySendPending = false;
      }
    }

    // --- PPG waveform (50 Hz: one CTRL,PPG per sample of the AFE) ---
    // 25 Hz until 18.57.0 (a round number from the first CTRL,PPG, never
    // revisited). 50 Hz: Nyquist 25 Hz, so the library's display band-pass
    // (f_high 20 Hz, see initSPO2()) stays below it; the systolic upstroke
    // (100-150 ms) gets 5-7 samples instead of 2-4; and 25 mm/s on the HMI is
    // 2.6 px per sample instead of 5.2. The HMI derives its point count from
    // this rate (ElementsCreation.h). 13 B x 50 = 650 B/s on the 115200 link.
    //
    // Since 18.59.0 the cadence is SPO2_Task's: it reads the library 50 times
    // a second (SPO2_TASK_PERIOD_MS) and one line goes out for each sample it
    // publishes, told by the sequence number. Until 18.58.0 this loop had its
    // own 20 ms timer and sent the latest of 500 samples a second. With the
    // sample itself arriving every 20 ms, a second timer of the same period
    // would slide against it and send a sample twice or skip one. A turn of
    // this loop that lasts more than 20 ms skips a sample, as it did before.
    if (afe_seq != last_ppg_seq) {
      last_ppg_seq = afe_seq;
      // Transport only: the library owns the gain (NORM_PI), this maps [-1, +1]
      // to a byte. The waveform is NOT gated on spo2_sqi — the library restarts an
      // 18 s SpO2 warmup on every probe application (_spo2_update: EMAs reset
      // while not APPLIED), while ppg_disp is valid within ~1 s. Gating the trace
      // on SpO2 validity flat-lined it for 19 s.
      if (afe_s.probe_state == ProbeState::PROBE_APPLIED) {
        // A non-finite value would make lroundf() undefined, so it collapses to
        // the baseline instead of emitting a garbage byte. Keeping the line
        // flowing (rather than skipping the send) preserves the 50 Hz cadence
        // the HMI trace expects. |ppg_disp| <= 1 by the library's contract, so
        // constrain() is a guard, not the clipping it used to be.
        float ppg = afe_s.ppg_disp;
        long ppg_scaled = isfinite(ppg)
                              ? 128L + lroundf(ppg * PPG_DISP_LSB_PER_UNIT)
                              : 128L;
        uint8_t ppg_byte = (uint8_t)constrain(ppg_scaled, 0L, 255L);
        char ppg_msg[16];
        snprintf(ppg_msg, sizeof(ppg_msg), "CTRL,PPG,%u\n", ppg_byte);
        hmiSerial.print(ppg_msg);
      }
    }

    // --- Persist phototherapy timer to NVS every 60 s ---
    {
      static unsigned long last_photo_save = 0;
      if (photoTimerActive && millis() - last_photo_save > 60000) {
        long elapsed = (long)((millis() - photoTimerStartMs) / 1000);
        int remaining_mins = ((long)photoTimerMinutes * 60 - elapsed + 59) / 60;
        photoTimerPersist(remaining_mins);
        last_photo_save = millis();
      }
    }

    // --- FTEST: drena la cola de lineas hacia el HMI (design.md D3) ---
    // Justo antes de la telemetria periodica y a cada vuelta del bucle
    // (1 ms): la tarea FTEST encola, nunca escribe en hmiSerial ella misma.
    {
      char line[FTEST_TX_LINE_MAX];
      int drained = 0;
      while (drained < FTEST_TX_QUEUE_LEN &&
             xQueueReceive(s_ftestTxQueue, line, 0) == pdTRUE) {
        hmiSerial.print(line);
        drained++;
      }
    }

    // --- Periodic telemetry + vitals (every 1 s) ---
    if (millis() - last_tel_time > 1000) {
      int status = COMM_STATUS_NONE;
      int linkBars = -1;
      if (WIFIIsConnected()) {
        status = WIFIIsConnectedToServer() ? COMM_STATUS_WIFI_SERVER
                                           : COMM_STATUS_WIFI_ONLY;
        linkBars = LinkBarsFromWifiRssi(WiFi.RSSI());
      } else if (GPRSIsAttached()) {
        status = GPRSIsConnectedToServer() ? COMM_STATUS_GPRS_SERVER
                                           : COMM_STATUS_GPRS_ONLY;
        linkBars = LinkBarsFromGprsCsq(GPRS.CSQ);
      }
      ctrl_tel_msg.serverCommStatus = status;
      ctrl_tel_msg.linkBars = linkBars;

      // Una medida que la placa ya no esta consiguiendo leer NO se manda como
      // 0: se manda como centinela de "no disponible" y el display la pinta
      // "--". Se decide aqui, en la via de presentacion, y NO tocando
      // in3.temperature[]: ese array alimenta el PID y las alarmas, y cambiar
      // su convencion para arreglar una etiqueta de pantalla seria meter mano
      // en el control de un actuador por un motivo cosmetico.
      //
      // Misma ventana de silencio que usa checkStatusOfSensor() para levantar
      // las alarmas de fallo de sensor, para que el "--" y la alarma aparezcan
      // a la vez y no se contradigan en pantalla.
      // sensorReadingFresh() sola no bastaba: mide cuanto ha pasado desde la
      // ULTIMA lectura buena, pero sensors_module.cpp pone in3.temperature[]/
      // in3.humidity[] a 0 en el mismo ciclo (~200 ms) en que falla la
      // lectura, mucho antes de que expiren los 5 s de esa ventana. Resultado
      // observado en banco: la cifra se veia en "0.0°C" varios segundos antes
      // de pasar a "--" — exactamente el valor plausible-y-alarmante que este
      // centinela existe para evitar.
      //
      // 0.0 nunca es una lectura real aqui (ambas magnitudes se clampan a el
      // SOLO en fallo, sensors_module.cpp), asi que un raw > 0 se exige
      // ademas de la frescura: lo primero en fallar de las dos condiciones
      // dispara el "--", sin esperar a la mas lenta.
      const bool airFresh = sensorReadingFresh(ROOM_DIGITAL_TEMP_SENSOR) &&
                            ctrl_tel_msg.detectedAirTemperature > 0.0;
      const bool skinFresh = sensorReadingFresh(SKIN_SENSOR) &&
                             ctrl_tel_msg.detectedSkinTemperature > 0.0;
      // La humedad y la temperatura de aire vienen del MISMO sensor digital de
      // camara, asi que su frescura es la misma medida.
      const bool humFresh = sensorReadingFresh(ROOM_DIGITAL_TEMP_SENSOR) &&
                            ctrl_tel_msg.detectedHumidity > 0.0;

      const double telAir =
          airFresh ? ctrl_tel_msg.detectedAirTemperature
                   : PROTO_TEL_TEMP_UNAVAILABLE;
      const double telSkin =
          skinFresh ? ctrl_tel_msg.detectedSkinTemperature
                    : PROTO_TEL_TEMP_UNAVAILABLE;
      const int telHum = humFresh ? (int)ctrl_tel_msg.detectedHumidity
                                  : PROTO_TEL_HUM_UNAVAILABLE;

      char msg[64];
      snprintf(msg, sizeof(msg), "CTRL,TEL,%.1f,%.1f,%d,%d\n", telAir, telSkin,
               telHum, ctrl_tel_msg.serverCommStatus);
      hmiSerial.print(msg);

      {
        // Mirrors the same 0..PWM_MAX_VALUE scale and ongoingCriticalAlarm()
        // gating that PIDHandler() actually writes via ledcWrite(), so the
        // HMI bar never disagrees with the log or with the real hardware duty.
        int temp_duty = ongoingCriticalAlarm() ? 0 : (int)(HeaterPIDOutput + 0.5);
        if (temp_duty < 0)               temp_duty = 0;
        if (temp_duty > PWM_MAX_VALUE)   temp_duty = PWM_MAX_VALUE;

        int hum_duty = (humidifierTimeCycle > 0)
            ? (int)(humidityControlPIDOutput / humidifierTimeCycle * PWM_MAX_VALUE + 0.5)
            : 0;
        if (hum_duty < 0)             hum_duty = 0;
        if (hum_duty > PWM_MAX_VALUE) hum_duty = PWM_MAX_VALUE;

        char duty_msg[DUTY_MSG_BUF_SIZE];
        snprintf(duty_msg, sizeof(duty_msg), "CTRL,DUTY,%d,%d\n", temp_duty, hum_duty);
        hmiSerial.print(duty_msg);
      }

      if (afe_s.probe_state != ProbeState::PROBE_APPLIED) {
        // Probe not on patient — send status every 2 s, suppress vitals
        if (millis() - last_probe_status_time >= 2000) {
          char probe_msg[20];
          snprintf(probe_msg, sizeof(probe_msg), "CTRL,PROBE,%u\n",
                   (uint8_t)afe_s.probe_state);
          hmiSerial.print(probe_msg);
          last_probe_status_time = millis();
        }
      } else {
        // Probe applied: send the display quantities of incunest_afe4490 (its
        // spec 2.1.2, v0.124), the number a monitor shows: finite, or NaN for
        // dashes. hr_disp is HR2 and HR3 in agreement, their SQI-weighted
        // mean; until 18.58.0 this task applied that rule itself, counting
        // turns of its 1 Hz block (2 good ones to show, 3 bad ones to ask for
        // them again), and the library applies it in time (more than 1 s, more
        // than 2 s). spo2_disp and pi_disp are the library's spo2 and pi as
        // they are, for now.
        //
        // Nothing here looks at an SQI. spo2_sqi is NOT a validity flag: it is
        // a ramp of the PI between 0.5 and 2 %, so a valid SpO2 with
        // PI <= 0.5 % comes with spo2_sqi == 0, and gating on it showed "--"
        // on a poorly perfused baby while the HR and the waveform stayed on
        // screen. 0 and 0.00 = no value for the HMI
        // (modules/util/vitals_out.h).
        const uint16_t hr_bpm = vitals_hr_bpm(afe_s.hr_disp);
        const uint16_t spo2_pct = vitals_spo2_pct(afe_s.spo2_disp);
        const float pi_val = vitals_pi_pct(afe_s.pi_disp);
        char vit_msg[32];
        snprintf(vit_msg, sizeof(vit_msg), "CTRL,VIT,%u,%u,%.2f\n",
                 hr_bpm, spo2_pct, (double)pi_val);
        hmiSerial.print(vit_msg);
      }

      last_tel_time = millis();
    }

    // Wall-clock broadcast. La motherBoard es la unica AUTORIDAD de hora: es
    // la que arbitra entre manual, NTP, RTC y NITZ. El HMI tiene un PCF8563
    // con pila, pero no decide nada — solo conserva la hora entre apagados y
    // escribe lo que llegue por aqui. Cada 10 s y no con el bloque de 1 Hz:
    // el HMI solo la necesita para pintar fechas, y known_issues #2 avisa
    // contra el trafico UART periodico evitable. epoch 0 = aun sin sincronizar.
    if (millis() - last_time_bcast > 10000) {
      last_time_bcast = millis();
      // El epoch sigue siendo UTC. La zona viaja aparte porque son dos datos
      // distintos: el instante es medible, la hora local es una convencion que
      // alguien de fuera (NITZ o la consulta por IP) tiene que comunicarnos.
      //
      // tzsrc no es redundante con tzq: sin el, "offset 0 porque estamos en
      // Togo" y "offset 0 porque no lo sabemos" son indistinguibles, y el
      // display no puede decidir si pintar la hora o el aviso.
      //
      // `src` es el rango de la fuente que fijo el EPOCH, y no tiene nada que
      // ver con tzsrc, que es el origen del HUSO. No coinciden ni en valores
      // ni en orden: NITZ es la peor fuente de hora y la mejor de zona. El HMI
      // necesita `src` para decidir si lo que recibe merece escribirse en su
      // RTC, que es lo unico que sobrevive a un corte de alimentacion.
      char tmsg[56];
      snprintf(tmsg, sizeof(tmsg), "CTRL,TIME,%lu,%d,%d,%d\n",
               (unsigned long)babyStore_nowEpoch(),
               (int)tz_source_quarters(), (int)tz_source_origin(),
               (int)systemClockSource());
      hmiSerial.print(tmsg);
      // Se registra como ya se registra cada CTRL,STATE, y por el mismo
      // motivo: sin esto, la unica forma de saber que reloj y que fuente cree
      // tener el equipo es deducirlo de lo que haga el HMI. Va a la consola de
      // la motherBoard, que NO es el cable del enlace, y a 0,1 Hz frente al
      // 1 Hz que ya emite el log de CTRL,STATE.
      if (xSemaphoreTakeRecursive(log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGI(TAG, "Sending time to HMI: %s", tmsg);
        xSemaphoreGiveRecursive(log_mutex);
      }
    }

    vTaskDelay(pdMS_TO_TICKS(COMMUNICATION_TASK_PERIOD_MS));
  }
}

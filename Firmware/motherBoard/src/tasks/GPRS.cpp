/*
  MIT License

  Copyright (c) 2022 Medical Open World, Pablo Sánchez Bergasa

  Permission is hereby granted, free of charge, to any person obtaining a copy
  of this software and associated documentation files (the "Software"), to deal
  in the Software without restriction, including without limitation the rights
  to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
  copies of the Software, and to permit persons to whom the Software is
  furnished to do so, subject to the following conditions:

  The above copyright notice and this permission notice shall be included in all
  copies or substantial portions of the Software.

  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
  SOFTWARE.

*/

#include "GPRS.h"

#include <Arduino.h>
#include <Preferences.h>

#include "modules/service/service_hours.h"
#include "modules/baby_profile/baby_cloud.h"
#include "modules/baby_profile/baby_profile_store.h"
#include "civil_time.h"
#include "modules/util/system_clock.h"
#include "modules/util/therapy_off_edge.h"
#include "modules/util/time_source.h"
#include "modules/util/tz_source.h"
#include <sys/time.h>

#include "CommTask.h"
#include "fw_guarded_updater.h"
#include "modules/sensorboard_comm/sensorboard_comm.h"
#include "PpgSnapshot.h"
#include "PpgSnapshotPublish.h"
#include "SPO2.h"
#include "Wifi_OTA.h"
#include "main.h"
#include "modules/config/runtime_config_tb.h"
#include "modules/family/family_tb.h"
#include "tasks/CrashReporter.h"
#include "system/power_rails.h"
#include "system/remote_restart.h"
#include "modules/comm/gprs_boot_policy.h"
#include "modules/comm/tb_credentials.h"
#include "modules/control/modem_power_cycle.h"
#include "modules/factory_test/sim_active_store.h"

// Initialize GSM modem
TinyGsm modem(modemSerial);

// Initialize GSM client
TinyGsmClient client(modem);

// Initalize the Mqtt client instance
Arduino_MQTT_Client mqttClientGPRS(client);

// El keepalive lo fija platformio.ini (-D MQTT_KEEPALIVE=120). Si ese flag se
// pierde, PubSubClient vuelve a su defecto de 15 s y el modem emite un ping
// cada 15 s en reposo: zumbido en el audio y datos de pago (known_issues #30).
static_assert(MQTT_KEEPALIVE >= 60,
              "MQTT_KEEPALIVE debe venir de platformio.ini (120 s)");

// Initialize ThingsBoard instance
// ThingsBoardSized<THINGSBOARD_BUFFER_SIZE, THINGSBOARD_FIELDS_AMOUNT>
// tb(client);

// Initialize ThingsBoard client provision instance
ThingsBoard tb(mqttClientGPRS, MAX_MESSAGE_SIZE);

StaticJsonDocument<JSON_OBJECT_SIZE(THINGSBOARD_FIELDS_AMOUNT)> GPRS_JSON;

// Flanco de apagado de fototerapia/control -> publicacion adelantada. Solo lo
// toca la tarea GPRS. A cero equivale a therapy_off_edge_init().
static TherapyOffEdge s_offEdge = {};
JsonObject addVariableToTelemetryGPRSJSON = GPRS_JSON.to<JsonObject>();

// Cuando el pool se llena, ArduinoJson deja de anadir claves SIN error y
// sendTelemetryJson() sigue devolviendo true: la publicacion sale truncada y
// nadie se entera. Asi se estuvieron perdiendo SpO2 y HR en el ciclo en que se
// barren las 17 alarmas. Esta comprobacion es la unica forma de verlo.
static void warnIfGprsTelemetryTruncated(const char *what) {
  if (GPRS_JSON.overflowed()) {
    logModemData(String("[GPRS] -> TELEMETRIA TRUNCADA en ") + what +
                 ": el JSON no cabe en THINGSBOARD_FIELDS_AMOUNT y se han "
                 "descartado campos");
  }
}

unsigned long previous_processing_time;
extern bool ambientSensorPresent;

extern IncuNest_parameters in3;
extern PID fanControlPID;
extern double fanControlPIDOutput;

GPRSstruct GPRS;
Credentials credentials;
// Ver fw_guarded_updater.h. Este es el camino de actualizacion de las
// unidades desplegadas: si el binario que llega no lleva la marca de la
// motherBoard, no se confirma la particion.
FwGuardedUpdater updater_GPRS(kFwBoardTag);

// Tried in order on each attach failure; onomondo first.
static const char *const GPRS_APN_LIST[] = {APN_ONOMONDO, APN_TM,
                                            APN_TRUPHONE};
static constexpr size_t GPRS_APN_COUNT =
    sizeof(GPRS_APN_LIST) / sizeof(GPRS_APN_LIST[0]);

// Statuses for updating
bool currentFWSent = false;
// updateRequestSent se ha retirado: nunca se asignaba, asi que la guarda que
// dependia de ella no guardaba nada. Ver GPRSCheckOTA().

extern double ReferenceTemperatureRange, ReferenceTemperatureLow;

extern double RawTemperatureLow[SENSOR_TEMP_QTY],
    RawTemperatureRange[SENSOR_TEMP_QTY];

void GPRSCheckOTA();  // defined below; forced by the checkOta RPC

// ── RPC handlers ─────────────────────────────────────────────────────────────
// Reinicio remoto de motherBoard + display, solo sin tratamiento activo (ver
// system/remote_restart.h). Antes era un ESP.restart() incondicional DENTRO del
// callback: el SDK publica la respuesta despues de volver de aqui, asi que el
// "restarting" no salia nunca y ThingsBoard daba el RPC por caducado.
static void rpc_restart_cb(JsonVariantConst const & /*data*/,
                           JsonDocument & response) {
  logModemData("[RPC] restart command received");
  const RemoteRestartVerdict v = remoteRestartRequest("2G");
  if (v == REMOTE_RESTART_OK) {
    response["status"] = "restarting";
  } else {
    response["status"] = "refused";
    response["reason"] = remote_restart_reason(v);
  }
}

static void rpc_diag_cb(JsonVariantConst const & /*data*/,
                        JsonDocument & response) {
  response["boot_count"]    = g_bootCount;
  response["free_heap"]     = (uint32_t)ESP.getFreeHeap();
  response["min_free_heap"] = (uint32_t)ESP.getMinFreeHeap();
  response["uptime_s"]      = (uint32_t)(millis() / 1000);
  response["gprs_kill"]     = g_gprsKillCount;
  response["mon_kill"]      = g_monKillCount;
#if (HW_NUM >= 19)
  response["gsm_power_cycles"] = gsmPowerCycles();
#endif
  response["modem_resets"]  = GPRS.modemResets;
  response["modem_reset_reason"] = GPRS.lastResetReason.c_str();
  response["hmi_boots"]     = g_hmiBootCount;
  response["hmi_last_rst"]  = g_hmiLastRst;
}

static void rpc_setwifi_cb(JsonVariantConst const & data,
                           JsonDocument & response) {
  const char* ssid = data["ssid"];
  const char* pass = data["password"];
  if (!ssid || !pass || ssid[0] == '\0' || pass[0] == '\0' ||
      strlen(ssid) > 63 || strlen(pass) > 63) {
    // Nunca registrar ssid/password: son credenciales.
    logModemData("[RPC] setWifi: invalid ssid or password");
    response["status"] = "invalid";
    return;
  }
  logModemData("[RPC] setWifi received, applying credentials");
  applyWifiCredentials(ssid, pass);
  response["status"] = "ok";
}

// Aqui vivia rpc_wipe_babies_cb(): borrar el historial clinico de una unidad
// con un RPC desde el cuadro de mando. Retirado a proposito. El codigo de
// confirmacion (1234) limitaba los accidentes, pero no cambiaba quien tenia
// la capacidad: cualquiera con permiso de RPC sobre el dispositivo podia
// dejar sin registros a una incubadora en produccion, desde fuera del
// hospital y sin tocarla. El borrado sigue existiendo por la via de
// servicio, "/config,BABY_WIPE,1234" por el cable entre placas
// (CommTask.cpp), que exige acceso fisico al equipo.
//
// No lo vuelvas a registrar en rpc_callbacks[] sin una decision explicita.

static void rpc_check_ota_cb(JsonVariantConst const & /*data*/,
                             JsonDocument & response) {
  GPRSCheckOTA();  // real implementation earlier in this file
                   // (handles currentFWSent bookkeeping)
  response["status"] = "checking";
  logModemData("[RPC] OTA check forced");
}

#if TX_FEATURE_PPG_SNAPSHOT_GPRS
// Gemelo del capturePPG de Wifi_OTA.cpp. La captura la hace el mismo módulo
// compartido; lo único propio del transporte es por dónde sale el resultado.
static void rpc_capture_ppg_gprs_cb(JsonVariantConst const & /*data*/,
                                    JsonDocument & response) {
  const AFE4490Data afe_s = spo2Snapshot();
  PpgSnapshotStatus st = ppgSnapshotRequestCapture(
      afe_s.probe_state == ProbeState::PROBE_APPLIED, afe_s.rsqi, millis());
  switch (st) {
    case PpgSnapshotStatus::STARTED:
      response["status"] = "started";
      break;
    case PpgSnapshotStatus::BUSY:
      response["status"] = "busy";
      break;
    case PpgSnapshotStatus::SIGNAL_NOT_READY:
      response["status"] = "signal_not_ready";
      break;
  }
}
#endif

// El tercer argumento es el tamano del documento de respuesta y NO es
// opcional: su defecto es JSON_OBJECT_SIZE(Default_RPC_Amount) con
// Default_RPC_Amount = 0 (Constants.h del SDK), o sea capacidad CERO. Con
// THINGSBOARD_ENABLE_DYNAMIC=1 el SDK monta TBJsonDocument(0), el primer
// response[...] desborda y ThingsBoard.h hace break SIN enviar la respuesta:
// el handler corre, pero el servidor se queda esperando y da 504. Aqui va el
// numero exacto de campos que escribe cada callback; si anades uno, sube la
// cuenta. Claves y literales son const char* (cero copia), asi que
// JSON_OBJECT_SIZE(n) basta.
static RPC_Callback rpc_callbacks[] = {
    RPC_Callback("restart", rpc_restart_cb, JSON_OBJECT_SIZE(2)),
    RPC_Callback("getDiag", rpc_diag_cb, JSON_OBJECT_SIZE(10)),
    RPC_Callback("setWifi", rpc_setwifi_cb, JSON_OBJECT_SIZE(1)),
    RPC_Callback("checkOta", rpc_check_ota_cb, JSON_OBJECT_SIZE(1)),
#if TX_FEATURE_PPG_SNAPSHOT_GPRS
    RPC_Callback("capturePPG", rpc_capture_ppg_gprs_cb, JSON_OBJECT_SIZE(1)),
#endif
};
static constexpr size_t RPC_CB_COUNT = sizeof(rpc_callbacks) / sizeof(rpc_callbacks[0]);

static void subscribeRPCHandlers() {
  for (size_t i = 0; i < RPC_CB_COUNT; i++) {
    tb.RPC_Subscribe(rpc_callbacks[i]);
  }
}
// ─────────────────────────────────────────────────────────────────────────────

// Download progress, 0-100. Published as telemetry so an OTA can be watched
// from the dashboard instead of only from a serial log nobody is attached to
// while the unit is in the field. -1 = no OTA in flight.
volatile int g_otaProgressPct = -1;

// Una imagen ya descargada y a la espera de arrancar. Solo la borra el
// reinicio, que es justo lo que se quiere: vive en RAM a proposito.
//
// Hace falta porque el modelo de OTA de ThingsBoard da por terminada la
// actualizacion cuando el equipo REPORTA la version nueva, y este equipo no
// reinicia al acabar (ver updatedCallback: el esp_restart() esta comentado a
// conciencia, no se reinicia una incubadora con un nino dentro). Asi que el
// servidor sigue viendo 18.35 con objetivo 18.36, vuelve a lanzar la
// actualizacion, y Update.begin() ya falla porque la particion esta escrita:
//
//     [TB] Failed to initalize flash updater, ensure that the partition
//          scheme has two app sections
//
// A partir de ahi el SDK entra en RETRY_UPDATE sin fin --Request_First_
// Firmware_Packet() vuelve a poner m_retries a Get_Chunk_Retries() en cada
// vuelta, asi que la cuenta de reintentos no baja NUNCA-- y machaca al
// servidor a ~7 peticiones por segundo hasta que la unidad cae. Es lo que
// reinicio las siete unidades de la tanda del 2026-09-21 con PANIC, y lo que
// se reprodujo en banco el 2026-09-22 (ver known_issues.md #14).
volatile bool g_otaPendingReboot = false;

void progressCallback(const uint32_t &currentChunk,
                      const uint32_t &totalChuncks) {
  if (totalChuncks > 0) {
    g_otaProgressPct = (int)((currentChunk * 100U) / totalChuncks);
  }
  if (LOG_MODEM_DATA) {
    char buffer[50]; // Create a buffer to hold the formatted string
    snprintf(buffer, sizeof(buffer), "Progress %.2f%%",
             static_cast<float>(currentChunk * 100U) / totalChuncks);
    logModemData(String(buffer)); // Pass the formatted string to logModemData
  }
  GPRS.OTAInProgress = true;
}

void updatedCallback(const bool &success) {
  g_otaProgressPct = -1;
  if (success) {
    logModemData("[GPRS] -> Done, OTA will be implemented on next boot");
    g_otaPendingReboot = true;
    // esp_restart();
  } else {
    logModemData("[GPRS] -> No new firmware");
  }
  GPRS.OTAInProgress = false;
}

const OTA_Update_Callback OTAcallback(&progressCallback, &updatedCallback,
                                      CURRENT_FIRMWARE_TITLE, FWversion,
                                      &updater_GPRS, FIRMWARE_FAILURE_RETRIES,
                                      FIRMWARE_PACKET_SIZE,
                                      WAIT_FAILED_OTA_CHUNKS);

void clearGPRSBuffer() {
  memset(GPRS.buffer, 0, sizeof(GPRS.buffer));
  GPRS.charToRead = false;
  GPRS.bufferWritePos = false;
}

int checkSerial(const char *success, const char *error) {
  if (strstr(GPRS.buffer, success)) {
    GPRS.process++;
    clearGPRSBuffer();
    return true;
  }
  if (strstr(GPRS.buffer, error)) {
    logE("[GPRS] -> GPRS error: " + String(error));
    clearGPRSBuffer();
    return -1;
  }
  return false;
}

// La politica vive en modules/comm/gprs_boot_policy.* con su propia copia de
// esp_reset_reason_t; si el IDF reordenase el enum, esto no compila.
static_assert(GPRS_BOOT_RST_SW == (int)ESP_RST_SW, "esp_reset_reason_t");
static_assert(GPRS_BOOT_RST_PANIC == (int)ESP_RST_PANIC, "esp_reset_reason_t");
static_assert(GPRS_BOOT_RST_INT_WDT == (int)ESP_RST_INT_WDT,
              "esp_reset_reason_t");
static_assert(GPRS_BOOT_RST_TASK_WDT == (int)ESP_RST_TASK_WDT,
              "esp_reset_reason_t");
static_assert(GPRS_BOOT_RST_WDT == (int)ESP_RST_WDT, "esp_reset_reason_t");
static_assert(GPRS_BOOT_RST_BROWNOUT == (int)ESP_RST_BROWNOUT,
              "esp_reset_reason_t");

void initGPRS() {
  // Solo las caidas (PANIC, watchdogs) dejan la sesion sin 2G. Un reinicio
  // deliberado (ESP_RST_SW: RPC `restart`, subida por WiFi, heap critico) ya no:
  // cortaba el unico enlace de una unidad que solo tiene 2G. Ver
  // gprs_boot_policy.h.
  esp_reset_reason_t reason = esp_reset_reason();
  if (gprs_boot_policy_disable_gprs((int)reason)) {
    logModemData("[GPRS] -> Crash reset detected (" + String(reason) +
                 "), deleting GPRS task this session");
    {
      Preferences p;
      p.begin("diag", false);
      g_gprsKillCount = p.getUInt("gprs_kill", 0) + 1;
      p.putUInt("gprs_kill", g_gprsKillCount);
      p.end();
    }
    // Delete the *current* task (i.e. GPRS_Task)
    vTaskDelete(NULL);
    // Note: control never returns here
  }

  // Normal power‑up path:
  Serial2.begin(MODEM_BAUD, SERIAL_8N1, GSM_UART_TX_PIN, GSM_UART_RX_PIN);
  GPRS.powerUp = true;
#if GPRS_PWRKEY_PRESENT
  digitalWrite(GPRS_PWRKEY, HIGH);
#endif
}

bool GPRSCheckNewEvent() {
  bool retVal = false;
  bool isGPRSConnected = GPRS.post;
  bool serverConnectionStatus = false;
  if (isGPRSConnected) {
    serverConnectionStatus = GPRS.serverConnectionStatus;
  }
  if (serverConnectionStatus != GPRS.lastServerConnectionStatus ||
      isGPRSConnected != GPRS.lastGPRSConnectionStatus) {
    retVal = true;
  }
  GPRS.lastGPRSConnectionStatus = isGPRSConnected;
  GPRS.lastServerConnectionStatus = serverConnectionStatus;
  return (retVal);
}

bool GPRSIsAttached() { return (GPRS.post); }

bool GPRSIsConnectedToServer() { return (GPRS.serverConnectionStatus); }

void GPRS_get_triangulation_location() {
  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int min = 0;
  int sec = 0;
  modem.getGsmLocation(&GPRS.longitud, &GPRS.latitud, &GPRS.accuracy, &year,
                       &month, &day, &hour, &min, &sec);
}

// Refreshes GPRS.longitud/latitud/accuracy at most once per
// GPRS_TRIANGULATION_INTERVAL. Requires an active GPRS/PDP context
// (GPRS.post), which the modem keeps up even while WiFi carries the
// telemetry, purely so location stays available on that path too.
void GPRSUpdateLocationIfDue() {
  if (!GPRS.post) {
    return;
  }
  if (millis() - GPRS.lastTriangulationUpdate > GPRS_TRIANGULATION_INTERVAL) {
    GPRS_get_triangulation_location();
    GPRS.lastTriangulationUpdate = millis();
  }
}

// Cellular wall-clock sync. Until now the only time source was WiFi NTP
// (DriveUpload/Wifi_OTA), so a unit deployed on GPRS alone never knew the
// date and every baby profile had to have its age typed in by hand.
//
// Two sources, cheapest first:
//   1. The modem's own RTC (AT+CCLK? via TinyGSM). TinyGSM already enables
//      NITZ (AT+CLTS=1) at init, so the operator sets this for free, with no
//      data traffic — but not every network sends it.
//   2. NTP over the PDP context (AT+CNTP), which needs an attached context.
//
// Success sets the ESP32 system clock, which is the single integration
// point: babyStore_nowEpoch() and the CTRL,TIME broadcast both read
// time(nullptr), so age derivation starts working with no further changes.
// Puesto a true cuando el reloj se sincroniza por el fallback NTP-sobre-PDP
// de mas abajo, que fuerza AT+CNTP="...",0: ese comando reescribe el
// registro de zona horaria del propio modem con UTC+0, asi que una lectura
// posterior de AT+CCLK? (GPRSEnsureTimeZoneSynced) se encontraria ese mismo
// 0 puesto por nosotros y lo confundiria con un dato NITZ real de la red.
static bool s_timeSyncedViaNtpFallback = false;

void GPRSEnsureTimeSynced() {
  static bool s_synced = false;
  static uint32_t s_lastAttemptMs = 0;
  if (s_synced) return;

  // Ya hay una hora de fiar (NTP, manual o NITZ): no hay nada que hacer aqui.
  //
  // El mensaje decia "(WiFi NTP)" y era una suposicion, no un dato: esta rama
  // salta con el reloj puesto por CUALQUIER fuente. Se vio en banco el
  // 2026-09-16 anunciando WiFi NTP con la hora tecleada a mano en /config, y
  // otra vez con la hora sembrada desde el RTC del HMI. Mando a dos personas a
  // buscar un SNTP que nunca habia ocurrido. Ahora que time_source sabe de
  // verdad quien puso el reloj, se dice el rango y se acabo la adivinanza.
  //
  // "Puesto" ya no es "time() >= 2021": una semilla del RTC del HMI pone hora
  // al arrancar y con aquella condicion esta funcion no hacia nada nunca mas,
  // aunque el chip trajese ~2 h de mas (IncuNest 353, 2026-11-25). Sobre una
  // semilla se sigue buscando NTP sobre PDP (NITZ no puede pisarla, rango
  // menor). Con NITZ ya puesto se para, como antes: forzar NTP sobre PDP
  // borraria la zona NITZ del modem (ver s_timeSyncedViaNtpFallback), y el
  // SNTP por WiFi, si lo hay, ya lo mejora.
  const Proto_TimeSource origin = systemClockSource();
  if (!time_source_should_seek_ntp(origin) ||
      origin == PROTO_TIME_SOURCE_NITZ) {
    s_synced = true;
    logModemData("[GPRS] -> clock already set, source rank " +
                 String((int)systemClockSource()));
    return;
  }

  if (s_lastAttemptMs != 0 &&
      millis() - s_lastAttemptMs < GPRS_TIME_SYNC_RETRY_INTERVAL) {
    return;
  }
  s_lastAttemptMs = millis();

  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
  float tz = 0.0f;
  uint32_t epoch = 0;
  bool got = false;
  // De que rama sale `epoch`. Las dos acababan en el mismo settimeofday() y
  // eran indistinguibles, pero NO valen lo mismo: AT+CCLK? devuelve la hora
  // que anuncia la red (NITZ), que muchos operadores no emiten o emiten con
  // minutos de error, mientras que el fallback habla con pool.ntp.org. Son el
  // ultimo y el segundo rango de la jerarquia. Confundirlas dejaria un NTP
  // bueno degradado a NITZ, y entonces la semilla del RTC del HMI —que esta
  // por encima de NITZ— podria pisarlo.
  Proto_TimeSource src = PROTO_TIME_SOURCE_NONE;

  // tz llega en HORAS (TinyGSM ya divide por 4); civil_to_unix_utc() quiere
  // CUARTOS. Antes se pasaba (int)tz: en CEST restaba 30 min en vez de 2 h.
  int tzq = 0;
  // NITZ solo si puede ganar: sobre una semilla del RTC seria rechazado igual.
  if (time_source_accepts(PROTO_TIME_SOURCE_NITZ) &&
      modem.getNetworkTime(&year, &month, &day, &hour, &minute, &second, &tz)) {
    got =
        tz_quarters_from_modem_hours(tz, &tzq) &&
        civil_to_unix_utc(year, (unsigned)month, (unsigned)day, (unsigned)hour,
                          (unsigned)minute, (unsigned)second, tzq, &epoch);
    if (got) {
      src = PROTO_TIME_SOURCE_NITZ;
    } else {
      // Expected when the operator sends no NITZ: the SIM800 reports its
      // 2004 default, which civil_to_unix_utc() rejects outright.
      logModemData("[GPRS] -> NITZ clock not valid yet");
    }
  }

  if (!got && GPRS.post) {
    // Fall back to NTP over the PDP context; only possible once attached.
    if (modem.NTPServerSync("pool.ntp.org", 0) == 1 &&
        modem.getNetworkTime(&year, &month, &day, &hour, &minute, &second,
                             &tz)) {
      got = tz_quarters_from_modem_hours(tz, &tzq) &&
            civil_to_unix_utc(year, (unsigned)month, (unsigned)day,
                              (unsigned)hour, (unsigned)minute,
                              (unsigned)second, tzq, &epoch);
      if (got) {
        // Esta hora viene de pool.ntp.org, no de la red movil, aunque se lea
        // por el mismo AT+CCLK?: el CNTP de arriba acaba de reescribir el
        // reloj del modem con ella. Rango NTP, no NITZ.
        src = PROTO_TIME_SOURCE_NTP;
        // El sync solo se da por bueno si esta linea se alcanza: un intento
        // fallido (CCLK/CNTP con error, timeout de red...) no debe dejar la
        // zona marcada como contaminada para siempre — sin esto un fallo
        // puntual del modem paraba los reintentos de zona de por vida, sin
        // que el reloj llegara a sincronizarse nunca.
        s_timeSyncedViaNtpFallback = true;
      }
    }
    if (!got) logModemData("[GPRS] -> NTP over PDP failed");
  }

  if (!got) return;

  if (!systemClockSet(epoch, src)) {
    // Una fuente mejor gano la carrera (hora puesta a mano, o SNTP por WiFi
    // que llego entre la comprobacion de arriba y esta linea). No es un
    // error: el reloj ya esta bien. Se marca sincronizado para no seguir
    // gastando comandos AT en algo resuelto.
    s_synced = true;
    logModemData("[GPRS] -> cellular clock declined, better source already set");
    return;
  }
  s_synced = true;
  logModemData("[GPRS] -> clock synced from cellular, epoch " + String(epoch) +
               ", src " + String((int)src));
}

// Zona horaria desde la red movil (NITZ), separada de la puesta en hora.
//
// Son dos cosas distintas y estaban en la misma funcion: el RELOJ lo puede
// poner el NTP por WiFi, pero la ZONA solo la sabe el modem. Como
// GPRSEnsureTimeSynced() sale antes cuando el reloj ya esta puesto, en toda
// unidad donde el WiFi ganase la carrera nunca se llegaba a preguntar por la
// zona, asi que esta funcion tiene su propio ritmo de reintento y se ejecuta
// aunque la hora ya este resuelta.
//
// No hay latch permanente: una vez resuelta la zona se sigue revisando cada
// GPRS_TZ_REFRESH_INTERVAL (ver esa constante) para que un cambio de horario
// de verano/invierno no se quede pillado en un equipo que lleve semanas sin
// reiniciar.
//
// getNetworkTime() entrega la hora LOCAL de la antena junto a su offset; aqui
// solo interesa el offset, porque el instante ya lo tiene el sistema.
void GPRSEnsureTimeZoneSynced() {
  static uint32_t s_lastTzAttemptMs = 0;

  // Mientras no haya ninguna zona resuelta se reintenta cada poco (2 min);
  // una vez resuelta (por esta vía o por IP) se refresca una vez al dia para
  // que un cambio de horario de verano/invierno no se quede pillado en un
  // equipo que lleve semanas sin reiniciar.
  uint32_t interval =
      tz_source_known() ? GPRS_TZ_REFRESH_INTERVAL : GPRS_TIME_SYNC_RETRY_INTERVAL;
  if (s_lastTzAttemptMs != 0 && millis() - s_lastTzAttemptMs < interval) {
    return;
  }
  s_lastTzAttemptMs = millis();

  if (s_timeSyncedViaNtpFallback) {
    // El reloj se puso en hora vía AT+CNTP, que ya dejó el registro de zona
    // del módem en 0: una lectura de AT+CCLK? aquí solo devolvería ese eco,
    // no un dato NITZ real. GPRSEnsureTimeSynced() no vuelve a intentar la
    // vía directa una vez sincronizado, así que esto no va a cambiar sin
    // reiniciar — se cede el paso a la geolocalización por IP en vez de fijar
    // una zona falsa que la bloquearía para siempre (tz_source_set() nunca
    // deja que IP pise a NITZ). Se sigue registrando cada vez que toca (según
    // el intervalo de arriba) por si un día empieza a llegar IP y conviene
    // verlo en el log, no porque se espere que esto cambie solo.
    logModemData("[GPRS] -> NITZ timezone unavailable: cellular clock came "
                 "from NTP fallback (forces UTC)");
    return;
  }

  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
  float tz = 0.0f;
  if (!modem.getNetworkTime(&year, &month, &day, &hour, &minute, &second,
                            &tz)) {
    // Sin esto, un AT+CCLK? que nunca contesta y un operador que si contesta
    // pero sin NITZ eran INDISTINGUIBLES en el log: los dos se veian como
    // silencio total. Round de banco (2026-08-31): "Attached" en el log pero
    // ni una linea de zona, en ningun sentido — este era el hueco que lo
    // ocultaba.
    logModemData("[GPRS] -> NITZ: getNetworkTime() failed (modem not "
                 "answering AT+CCLK?)");
    return;
  }
  // Sin NITZ el SIM800 contesta con su fecha por defecto de 2004 y un tz que
  // no significa nada. Se valida la FECHA para decidir si creerse el offset.
  // tz en HORAS (TinyGSM divide por 4); aqui todo va en CUARTOS. Antes se
  // pasaba (int)tz: CET (+04 cuartos) se guardaba como 1 cuarto, UTC+0:15.
  int tzq = 0;
  uint32_t epochProbe = 0;
  if (!tz_quarters_from_modem_hours(tz, &tzq) ||
      !civil_to_unix_utc(year, (unsigned)month, (unsigned)day, (unsigned)hour,
                         (unsigned)minute, (unsigned)second, tzq,
                         &epochProbe)) {
    logModemData("[GPRS] -> NITZ timezone not valid yet");
    return;
  }

  if (tzq == 0) {
    // Visto en banco con Movistar (2026-08-31): fecha/hora validas, pero el
    // campo de zona llega en 0. No es un dato de zona fiable, es lo que
    // mandan varios operadores cuando no rellenan ese campo — aceptarlo como
    // NITZ bloquearia IP para siempre (tz_source_set() nunca deja que IP
    // pise a NITZ) y dejaria la hora local mal en cualquier huso distinto de
    // UTC+0 mientras dure la sesion. Se descarta explicitamente y se deja el
    // paso libre a la geolocalizacion por IP; un NITZ con cualquier otro
    // valor sigue aceptandose tal cual.
    logModemData("[GPRS] -> NITZ timezone ignored: operator reports UTC+0, "
                 "usually means no real zone data");
    return;
  }

  if (tz_source_set(tzq, TZ_SOURCE_NITZ)) {
    logModemData("[GPRS] -> timezone from NITZ: " + String(tzq) +
                 " quarter-hours");
  }
}

void GPRS_get_SIM_info() {

  GPRS.IMSI = modem.getIMSI();

  GPRS.COP = modem.getOperator();

  GPRS.IP = modem.localIP();

  logModemData("[GPRS] -> IMSI is: " + GPRS.IMSI);
  logModemData("[GPRS] -> COP is: " + GPRS.COP);
}

void GPRSUpdateCSQ() {
  GPRS.CSQ = modem.getSignalQuality();
  logModemData("[GPRS] -> CSQ is: " + String(GPRS.CSQ));
}

void readGPRSData() {
  while (Serial2.available()) {
    GPRS.buffer[GPRS.bufferWritePos] = Serial2.read();
    if (LOG_MODEM_DATA) {
      debugSerial.print(GPRS.buffer[GPRS.bufferWritePos]);
    }
    GPRS.bufferWritePos++;
    if (GPRS.bufferWritePos >= RX_BUFFER_LENGTH) {
      GPRS.bufferWritePos = 0;
      logModemData("[GPRS] -> Buffer overflow");
    }
    GPRS.charToRead++;
  }
}

// Apaga el modulo y devuelve la maquina de estados a powerUp, para que el
// siguiente ciclo reintente el adjunto desde cero. Comun a dos disparadores:
// el timeout de arranque/conexion de mas abajo, y GPRSVerifyStillAttached()
// cuando el adjunto se pierde ya en estado estable (SIM retirada, sin
// cobertura). Un solo sitio para esta secuencia evita que ambos disparadores
// diverjan con el tiempo.
void GPRSForceReset(const String &reason) {
  // Por logModemData y no logE: LOG_ERRORS esta a false, y con logE el motivo
  // no salia nunca por el serie. En la prueba de banco de 18.52.1 se vio el
  // "powering module down" pero no por que.
  logModemData("[GPRS] -> reset: " + reason);
  GPRS.modemResets++;
  GPRS.lastResetReason = reason;
  GPRS.timeOut = false;
  GPRS.process = false;
  GPRS.post = false;
  GPRS.connect = false;
  GPRS.powerUp = true;
  GPRS.serverConnectionStatus = false;
  GPRS.tbConnectFailures = 0;
  // Una OTA que estuviera en curso muere con el modem: sin esto el flag se
  // quedaba a true para siempre y GPRSCheckOTA() no volvia a lanzarse.
  GPRS.OTAInProgress = false;
#if (HW_NUM >= 19)
  // HW19. El PWRKEY va a GND: el SIM800C solo arranca al APLICAR VBAT. Un
  // AT+CPOWD=1 sin corte de VBAT lo dejaria apagado hasta el siguiente corte,
  // asi que se distinguen dos casos (politica en modem_power_cycle.*):
  //   - racha de reinicios suaves fallidos y backoff cumplido: AT+CPOWD=1 y
  //     corte REAL de GSM_PWR_EN pasado el margen de apagado ordenado, de nuevo
  //     alimentado >= 2 s despues. No bloquea: GPRSPowerUp() caso 0 espera a que
  //     termine consultando gsmPowerCycleBusy().
  //   - resto: AT+CFUN=1,1 (el modem se reinicia el mismo y conserva VBAT).
  //     A CONFIRMAR EN BANCO V19 que el SIM800C reinicia asi y vuelve a
  //     contestar AT en unos segundos.
  // No se espera el URC "NORMAL POWER DOWN" antes de cortar: se da un margen
  // fijo (MODEM_PC_SHUTDOWN_GRACE_MS). Esperar el URC con timeout queda como
  // mejora opcional.
  logModemData("[GPRS] -> resetting module...");
  if (gsmSoftFailure(MODEM_PC_SHUTDOWN_GRACE_MS)) {
    Serial2.print("AT+CPOWD=1\n");
  } else {
    Serial2.print("AT+CFUN=1,1\n");
  }
#else
  logModemData("[GPRS] -> powering module down...");
  Serial2.print("AT+CPOWD=1\n");
#endif
  GPRS.packetSentenceTime = millis();
  GPRS.processTime = millis();
}

void GPRSStatusHandler() {
  if (GPRS.process) {
    if (GPRS.powerUp || GPRS.connect) {
      readGPRSData();
      if (millis() - GPRS.processTime > GPRS_TIMEOUT) {
        GPRSForceReset("timeOut " + String(GPRS.powerUp) +
                        String(GPRS.connect) + String(GPRS.post) +
                        String(GPRS.process));
      }
    }
  }
  if (!GPRS.powerUp && !GPRS.connect && !GPRS.post) {
    GPRS.powerUp = true;
  }
}

// Reverifica el adjunto de red (AT+CREG?) mientras GPRS.post ya esta en
// estado estable. GPRS.post se fija a true una sola vez, en GPRSPowerUp()
// caso 2, y nada lo volvia a comprobar despues: retirar la SIM o perder
// cobertura del todo con el modem ya enganchado se quedaba sin deteccion
// para siempre, y el heading del HMI (commStatus/linkBars, ver CommTask.cpp)
// se quedaba pegado en "2G" en vez de caer a "sin enlace".
void GPRSVerifyStillAttached() {
  if (!GPRS.post) return; // solo aplica en estado estable
  static uint32_t s_lastCheckMs = 0;
  uint32_t now = millis();
  if (s_lastCheckMs != 0 && now - s_lastCheckMs < GPRS_ATTACH_RECHECK_INTERVAL)
    return;
  s_lastCheckMs = now;

  if (!modem.isNetworkConnected()) {
    GPRSForceReset("network attach lost (SIM retirada o sin cobertura)");
    return;
  }
  // Estar registrado en la red (CREG) no es tener sesion de datos. Si el
  // contexto PDP se cae (+PDP: DEACT) el modem sigue registrado, CREG sigue
  // diciendo 1/5 y el HMI seguia pintando "2G" mientras tb.connect() fallaba
  // para siempre: el equipo no aparecia en ThingsBoard ni en el portal de
  // Onomondo hasta reiniciar la placa (visto en banco, 2026-10-20).
  // isGprsConnected() mira CGATT y que el modem conserve IP (AT+CIFSR).
  if (!modem.isGprsConnected()) {
    GPRSForceReset("data session lost (CREG ok, sin CGATT/IP)");
  }
}

void GPRSPowerUp() {
  switch (GPRS.process) {
  case 0:
    // HW19: power-cycle del modem en curso (ver GPRSForceReset()). No se
    // avanza hasta que GSM_PWR_EN vuelve a estar a nivel alto. Mientras
    // GPRS.process sea 0, GPRSStatusHandler() no corre el temporizador de
    // GPRS_TIMEOUT, asi que esta espera no la mata el timeout. No-op (false)
    // en HW < 19.
    if (gsmPowerCycleBusy()) {
      break;
    }
    GPRS.processTime = millis();
#if GPRS_PWRKEY_PRESENT
    digitalWrite(GPRS_PWRKEY, LOW);
#endif
    GPRS.process++;
    GPRS.packetSentenceTime = millis();
    logModemData("[GPRS] -> powering up GPRS");
    break;
  case 1:
#if GPRS_PWRKEY_PRESENT
    if (millis() - GPRS.packetSentenceTime > 1000) {
      digitalWrite(GPRS_PWRKEY, HIGH);
      logModemData("[GPRS] -> GPRS powered");
    }
#endif
    GPRS.process++;
    break;
  case 2:
    if (millis() - GPRS.packetSentenceTime > 1000) {
      clearGPRSBuffer();
      logModemData("[GPRS] -> Sending AT command");
      Serial2.print(SIMCOM800_ASK_CPIN);
      GPRS.packetSentenceTime = millis();
    }
    if (strstr(GPRS.buffer, AT_CPIN_SIM_PIN)) {
      // El modem ha contestado algo a un AT, aunque sea "pideme el PIN": es
      // respuesta valida para el factory test (ftest_gsm_at).
      GPRS.modemResponded = true;
      if (!GPRS.pinAttempted) {
        logModemData("[GPRS] -> SIM PIN required, unlocking...");
        Serial2.print(SIMCOM800_ENTER_PIN);
        GPRS.pinAttempted = true;
      } else {
        // Already tried once this boot and the SIM is still asking for the
        // PIN: stop retrying instead of risking a PUK lock after 3 wrong
        // attempts. The outer GPRS_TIMEOUT will keep cycling powerUp, but we
        // will never send SIMCOM800_ENTER_PIN again until the board reboots.
        logE("[GPRS] -> SIM still requesting PIN after one attempt, giving up");
      }
      clearGPRSBuffer();
      GPRS.packetSentenceTime = 0; // force re-query after 1 s
    }
    // checkSerial() ya hace process++ y limpia el buffer en cuanto encuentra
    // un match: se captura el retorno ANTES de decidir nada con el, porque
    // llamarlo dos veces (una para el flag, otra para el log) consultaria un
    // buffer ya vaciado por la primera llamada.
    {
      const int cpinResult = checkSerial(AT_CPIN_READY, AT_ERROR);
      if (cpinResult != 0) {
        // true (READY) o -1 (ERROR) son ambos "el modem ha respondido a un
        // AT" para el factory test -- un ERROR de CPIN es tan valido como un
        // OK a la hora de saber si hay modem al otro lado del UART.
        GPRS.modemResponded = true;
      }
      if (cpinResult == -1) {
        logE("[GPRS] -> CPIN query failed, SIM may be missing or damaged");
      }
    }
    break;
  case 3:
    logModemData("[GPRS] -> Power up success");
    GPRS.modemResponded = true;
    GPRS.simReady = true;
    GPRS.CCID = modem.getSimCCID();
    // El ICCID va ENTERO. Antes se le quitaba siempre el ultimo caracter y se
    // publicaban 19 digitos (a 89457300000051200304 le faltaba el 4). Ademas,
    // 19 digitos caben en un int64 y ThingsBoard, que convierte en numero los
    // strings que lo parecen, lo guardaba como long; su web lo pintaba como
    // double y salia 8945730000005120000. Con 20 digitos (>= 8.9e19) no cabe
    // y ThingsBoard lo guarda como string, exacto.
    // Solo se quita la 'F' de relleno con la que el modem completa un ICCID
    // de 19 digitos.
    if (GPRS.CCID.endsWith("F") || GPRS.CCID.endsWith("f")) {
      GPRS.CCID.remove(GPRS.CCID.length() - 1);
    }
    GPRS.IMEI = modem.getIMEI();
    logModemData("[GPRS] -> CCID is: " + GPRS.CCID);
    logModemData("[GPRS] -> IMEI is: " + GPRS.IMEI);
    if (GPRS.firstPowerUp) {
      // buzzerTone(3, buzzerStandbyToneDuration, buzzerStandbyTone);
      GPRS.firstPowerUp = false;
    }
    GPRS.powerUp = false;
    GPRS.connect = true;
    GPRS.process = false;
    GPRS.apnIndex = 0; // always try onomondo first
    GPRS.APN = GPRS_APN_LIST[GPRS.apnIndex];
    break;
  }
}

void GPRSStablishConnection() {
  switch (GPRS.process) {
  case 0:
    logModemData("[GPRS] -> Stablishing connection...");
    GPRS.processTime = millis();
    GPRS.packetSentenceTime = millis();
    GPRS.process++;
    break;
  case 1:
    logModemData("[GPRS] -> Connecting...");
    if (modem.gprsConnect(GPRS.APN.c_str(), GPRS_USER, GPRS_PASS)) {
      logModemData("[GPRS] -> Attached");
      // gprsConnect() blocks for the whole attach handshake, which can by
      // itself exceed GPRS_TIMEOUT on slow networks. Refresh processTime here
      // so GPRSStatusHandler() doesn't see stale elapsed time and kill a
      // connection that just succeeded before case 2 gets to run.
      GPRS.processTime = millis();
      GPRS.process++;
    } else {
      logModemData("[GPRS] -> Attach FAIL, retrying with different APN...");
      GPRS.apnIndex = (GPRS.apnIndex + 1) % GPRS_APN_COUNT;
      GPRS.APN = GPRS_APN_LIST[GPRS.apnIndex];
      logModemData("[GPRS] -> New APN: " + GPRS.APN);
      vTaskDelay(GPRS_RECONNECT_INTERVAL / portTICK_PERIOD_MS);
    }
    break;
  case 2:
    GPRS_get_SIM_info();
    GPRS.connect = false;
    GPRS.process = false;
    GPRS.post = true;
    gsmNoteConnected(); // vacia la racha de reinicios fallidos y el backoff (HW19)
    // La red ha aceptado la sesion de datos: esta SIM esta activada. Lo usa el
    // test SIM_ACT cuando no puede preguntar a la API.
    sim_active_remember(GPRS.CCID.c_str());
    break;
  }
}

void GPRSSetPostPeriod() {
  if (GPRS.firstPublish) {
    if (in3.actuation == ACTUATION_TEMPERATURE ||
        in3.actuation == ACTUATION_HUMIDITY ||
        in3.actuation == ACTUATION_TEMP_AND_HUMIDITY) {
      GPRS.sendPeriod = in3.actuating_gprs_period;
    } else if (in3.phototherapy) {
      GPRS.sendPeriod = in3.phototherapy_gprs_period;
    } else {
      GPRS.sendPeriod = in3.standby_gprs_period;
    }
  } else {
    GPRS.sendPeriod = false;
  }
}

void GPRSProvisionResponse(const JsonObjectConst &data) {
  logModemData("[GPRS] -> Received device provision response");
  const size_t jsonSize = Helper::Measure_Json(data);
  char buffer[jsonSize];
  serializeJson(data, buffer, jsonSize);
  // logModemData("[GPRS] -> " + String(buffer));
  if (strncmp(data["status"], "SUCCESS", strlen("SUCCESS")) != 0) {
    tb_credentials_release(TB_LINK_GPRS);
    GPRS.provision_retry_count++;
    if (GPRS.provision_retry_count <= PROVISION_MAX_RETRIES) {
      logModemData("[GPRS] -> Provision failed: " + data["errorMsg"].as<String>() +
                   " - retrying as IncuNest-" + String(in3.serialNumber) + "_" + String(GPRS.provision_retry_count));
      GPRS.provision_request_sent = false;
    } else {
      logModemData(
          "[GPRS] -> provisioning AGOTADO: IncuNest-" +
          String(in3.serialNumber) + " y sus _1.._" +
          String(PROVISION_MAX_RETRIES) +
          " ya existen en el servidor. No se reintenta hasta reiniciar; hay "
          "que borrarlos en ThingsBoard o dar otro numero de serie.");
    }
    return;
  }

  if (strncmp(data[CREDENTIALS_TYPE], ACCESS_TOKEN_CRED_TYPE,
              strlen(ACCESS_TOKEN_CRED_TYPE)) == 0) {

    credentials.client_id = "";
    credentials.username = data[CREDENTIALS_VALUE].as<std::string>();
    credentials.password = "";
  } else if (strncmp(data[CREDENTIALS_TYPE], MQTT_BASIC_CRED_TYPE,
                     strlen(MQTT_BASIC_CRED_TYPE)) == 0) {
    auto credentials_value = data[CREDENTIALS_VALUE].as<JsonObjectConst>();
    credentials.client_id = credentials_value[CLIENT_ID].as<std::string>();
    credentials.username = credentials_value[CLIENT_USERNAME].as<std::string>();
    credentials.password = credentials_value[CLIENT_PASSWORD].as<std::string>();
  } else {
    logModemData("[GPRS] -> Unexpected provision credentialsType");
    tb_credentials_release(TB_LINK_GPRS);
    return;
  }
  if (!tb_credentials_store(credentials.username.c_str(), GPRS.device_token)) {
    tb_credentials_release(TB_LINK_GPRS);
    return;
  }
  GPRS.provisioned = true;
  logModemData("[GPRS] -> Device provisioned successfully");
  if (tb.connected()) {
    tb.disconnect();
  }
  GPRS.provision_request_processed = true;
}

void TBProvision() {
  if (!tb.connected()) {
    logModemData("[GPRS] -> Connecting for provision to: " +
                 String(THINGSBOARD_SERVER));
    if (!tb.connect(THINGSBOARD_SERVER, "provision", THINGSBOARD_PORT)) {
      logModemData("Failed to connect");
      return;
    }
  }
  // Conectar por 2G puede tardar decenas de segundos: si entre tanto la WiFi ha
  // conseguido el token o el turno, esta peticion ya no debe salir.
  if (!tb_credentials_claim(TB_LINK_GPRS)) {
    return;
  }
  // Connect to the ThingsBoard
  logModemData("[GPRS] -> Sending provision request to: " +
               String(THINGSBOARD_SERVER));
  String baseName = "IncuNest-" + String(in3.serialNumber);
  String deviceName = (GPRS.provision_retry_count == 0)
      ? baseName
      : baseName + "_" + String(GPRS.provision_retry_count);
  logModemData("[GPRS] -> Provisioning as: " + deviceName);
  const Provision_Callback provisionCallback(
      Access_Token(), &GPRSProvisionResponse, PROVISION_DEVICE_KEY,
      PROVISION_DEVICE_SECRET, deviceName.c_str());
  GPRS.provision_request_sent = tb.Provision_Request(provisionCallback);
}

void addIntVariableToTelemetryJSON(JsonObject &json, const char *key,
                                   const int &value) {
  if (value != 0) {
    json[key] = value;
  }
}

void GPRSCheckOTA() {
  logModemData("Checking GPRS firwmare Update...");
  if (!currentFWSent) {
    // Firmware state send at the start of the firmware, to inform the cloud
    // about the current firmware and that it was installed correctly,
    // especially important when using OTA update, because the OTA update sends
    // the last firmware state as UPDATING, meaning the device is restarting if
    // the device restarted correctly and has the new given firmware title and
    // version it should then send thoose to the cloud with the state UPDATED,
    // to inform any end user that the device has successfully restarted and
    // does actually contain the version it was flashed too
    currentFWSent = tb.Firmware_Send_Info(CURRENT_FIRMWARE_TITLE, FWversion) &&
                    tb.Firmware_Send_State(FW_STATE_UPDATED);
  }
  // La guarda es GPRS.OTAInProgress (la pone progressCallback y la quita
  // updatedCallback), no la antigua updateRequestSent, que se declaraba a
  // false y NO SE ASIGNABA EN NINGUN SITIO: la condicion era siempre cierta.
  //
  // Sin guarda, cada pasada periodica --cada GPRS_OTA_CHECK_INTERVAL, 10 min--
  // volvia a llamar a Start_Firmware_Update() sobre una descarga ya en curso y
  // la reiniciaba desde el trozo 0. Por 2G la descarga completa no cabe en esa
  // ventana, asi que la OTA no podia terminar NUNCA: banco 2026-09-20, la
  // barra llegaba a ~22.7% (trozo 688 de 2916) a los ~570 s y volvia a empezar,
  // una y otra vez, sin un solo error por debajo. El unico rastro era un
  // "Received chunk (688), not the same as requested chunk (0)" por vuelta.
  // g_otaPendingReboot: ya hay una imagen escrita esperando arranque. Volver a
  // empezar no puede salir bien --Update.begin() falla-- y deja al SDK
  // reintentando sin fin. Ver el comentario de la bandera.
  if (!GPRS.OTAInProgress && !g_otaPendingReboot) {
    tb.Start_Firmware_Update(OTAcallback);
  }
}

void switchAlarmTelemetryGPRS(int alarm, bool value) {
  // const char*, no String: ArduinoJson COPIA la clave al pool cuando es un
  // String (274 B las 17 alarmas juntas) y solo la ENLAZA cuando es un
  // literal. Esa copia dejaba el pool en 46 claves utiles y descartaba en
  // silencio las ultimas insertadas, que son SpO2 y HR.
  const char *alarmKey = nullptr;
  switch (alarm) {
  case ALARM_AIR_THERMAL_CUTOUT:
    alarmKey = ALARM_AIR_THERMAL_CUTOUT_KEY;
    break;
  case ALARM_SKIN_THERMAL_CUTOUT:
    alarmKey = ALARM_SKIN_THERMAL_CUTOUT_KEY;
    break;
  case ALARM_AIR_SENSOR_FAULT:
    alarmKey = ALARM_AIR_SENSOR_FAULT_KEY;
    break;
  case ALARM_SKIN_SENSOR_FAULT_SKIN_MODE:
    alarmKey = ALARM_SKIN_SENSOR_FAULT_SKIN_MODE_KEY;
    break;
  case ALARM_FAN_FAILURE:
    alarmKey = ALARM_FAN_FAILURE_KEY;
    break;
  case ALARM_AIR_OUTLET_BLOCKED:
    alarmKey = ALARM_AIR_OUTLET_BLOCKED_KEY;
    break;
  case ALARM_MAINS_INTERRUPTION:
    alarmKey = ALARM_MAINS_INTERRUPTION_KEY;
    break;
  case ALARM_AIR_TEMP_DEVIATION_HIGH:
    alarmKey = ALARM_AIR_TEMP_DEVIATION_HIGH_KEY;
    break;
  case ALARM_AIR_TEMP_DEVIATION_LOW:
    alarmKey = ALARM_AIR_TEMP_DEVIATION_LOW_KEY;
    break;
  case ALARM_SKIN_TEMP_DEVIATION_HIGH:
    alarmKey = ALARM_SKIN_TEMP_DEVIATION_HIGH_KEY;
    break;
  case ALARM_SKIN_TEMP_DEVIATION_LOW:
    alarmKey = ALARM_SKIN_TEMP_DEVIATION_LOW_KEY;
    break;
  case ALARM_HEATER_FAULT:
    alarmKey = ALARM_HEATER_FAULT_KEY;
    break;
  case ALARM_SUPPLY_UNDERVOLTAGE:
    alarmKey = ALARM_SUPPLY_UNDERVOLTAGE_KEY;
    break;
  case ALARM_HMI_LINK_LOST:
    alarmKey = ALARM_HMI_LINK_LOST_KEY;
    break;
  case ALARM_SKIN_SENSOR_FAULT_AIR_MODE:
    alarmKey = ALARM_SKIN_SENSOR_FAULT_AIR_MODE_KEY;
    break;
  case ALARM_HUMIDITY_DEVIATION:
    alarmKey = ALARM_HUMIDITY_DEVIATION_KEY;
    break;
  case ALARM_HEATER_SENSOR_FAULT:
    alarmKey = ALARM_HEATER_SENSOR_FAULT_KEY;
    break;
  case ALARM_SENSORBOARD_LINK_LOST:
    alarmKey = ALARM_SENSORBOARD_LINK_LOST_KEY;
    break;
  case ALARM_SENSORBOARD_DOOR_FAULT:
    alarmKey = ALARM_SENSORBOARD_DOOR_FAULT_KEY;
    break;
  case ALARM_PHOTO_LAMP_FAULT:
    alarmKey = ALARM_PHOTO_LAMP_FAULT_KEY;
    break;
  case ALARM_BATTERY_LOW:
    alarmKey = ALARM_BATTERY_LOW_KEY;
    break;
  case ALARM_NOISE_HIGH:
    alarmKey = ALARM_NOISE_HIGH_KEY;
    break;
  case ALARM_AIR_SENSORS_CHECK:
    alarmKey = ALARM_AIR_SENSORS_CHECK_KEY;
    break;
  default:
    return;
  }
  addVariableToTelemetryGPRSJSON[alarmKey] = value;
}

void addAlarmTelemetriesToGPRSJSON() {
  int alarmReported = 0;
  for (int i = NO_ALARMS + 1; i < NUM_ALARMS; i++) {
    if (in3.alarmToReport[i]) {
      switchAlarmTelemetryGPRS(i, true);
      alarmReported = true;
      in3.previousAlarmReport = true;
    }
  }
  if (!alarmReported) {
    if (in3.previousAlarmReport) {
      in3.previousAlarmReport = false;
      for (int i = NO_ALARMS + 1; i < NUM_ALARMS; i++) {
        switchAlarmTelemetryGPRS(i, false);
      }
    }
  }
}

void addConfigTelemetriesToGPRSJSON() {
  addAlarmTelemetriesToGPRSJSON();
  addVariableToTelemetryGPRSJSON[SN_KEY] = in3.serialNumber;
  addVariableToTelemetryGPRSJSON[SYSTEM_RESET_REASON] = in3.resetReason;
#if TX_GROUP_DIAG_GPRS // grupo DIAG — config/transport_policy.h
  addVariableToTelemetryGPRSJSON[BOOT_COUNT_KEY] = g_bootCount;
  addVariableToTelemetryGPRSJSON[GPRS_KILL_COUNT_KEY] = g_gprsKillCount;
  addVariableToTelemetryGPRSJSON[GPRS_MON_KILL_COUNT_KEY] = g_monKillCount;
#if (HW_NUM >= 19)
  addVariableToTelemetryGPRSJSON[GSM_POWER_CYCLES_KEY] = gsmPowerCycles();
#endif
  addVariableToTelemetryGPRSJSON[AFE_DIAG_KEY] = afeDiagCode();
  addVariableToTelemetryGPRSJSON[AFE_STALLS_KEY] = afeStallCount();
  addVariableToTelemetryGPRSJSON[FREE_HEAP_KEY] = (uint32_t)ESP.getFreeHeap();
  addVariableToTelemetryGPRSJSON[MIN_FREE_HEAP_KEY] = (uint32_t)ESP.getMinFreeHeap();
  addVariableToTelemetryGPRSJSON[UPTIME_S_KEY] = (uint32_t)(millis() / 1000);
  addVariableToTelemetryGPRSJSON[HMI_BOOT_COUNT_KEY] = g_hmiBootCount;
  addVariableToTelemetryGPRSJSON[HMI_LAST_RST_KEY] = g_hmiLastRst;
  addVariableToTelemetryGPRSJSON[CHARGER_COMM_FAULT_KEY] = g_charger_comm_fault;
  addVariableToTelemetryGPRSJSON[SVC_HEATER_H_KEY] =
      ServiceHours_SinceHours(SVC_HEATER);
  addVariableToTelemetryGPRSJSON[SVC_FAN_H_KEY] =
      ServiceHours_SinceHours(SVC_FAN);
  addVariableToTelemetryGPRSJSON[SVC_HUM_H_KEY] =
      ServiceHours_SinceHours(SVC_HUMIDIFIER);
  addVariableToTelemetryGPRSJSON[SVC_PHOTO_H_KEY] =
      ServiceHours_SinceHours(SVC_PHOTO);
#endif
  addVariableToTelemetryGPRSJSON[HW_NUM_KEY] = HW_NUM;
  addVariableToTelemetryGPRSJSON[HW_REV_KEY] = String(HW_REVISION);
  addVariableToTelemetryGPRSJSON[FW_VERSION_KEY] = FWversion;
  addVariableToTelemetryGPRSJSON[CCID_KEY] = GPRS.CCID.c_str();

  // Causa de la ultima caida. Solo cuando la hubo: en un arranque limpio no se
  // manda nada. Cuesta ~220 B una unica vez, y es la diferencia entre ver "se
  // reinicio" y ver por que.
  if (crashReportPending()) {
    addVariableToTelemetryGPRSJSON[CRASH_REASON_KEY] = crashReportReason();
    addVariableToTelemetryGPRSJSON[CRASH_REBOOTS_KEY] = crashReportReboots();
    addVariableToTelemetryGPRSJSON[CRASH_LOG_KEY] = crashReportTail();
  }
#if TX_GROUP_CELLULAR_GPRS // grupo CELLULAR — config/transport_policy.h
  addVariableToTelemetryGPRSJSON[IMEI_KEY] = GPRS.IMEI.c_str();
  addVariableToTelemetryGPRSJSON[APN_KEY] = GPRS.APN.c_str();
  addVariableToTelemetryGPRSJSON[COP_KEY] = GPRS.COP.c_str();
#endif

  addVariableToTelemetryGPRSJSON[SYS_CURR_STANDBY_TEST_KEY] =
      roundSignificantDigits(in3.system_current_standby_test,
                             TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[HEATER_CURR_TEST_KEY] =
      roundSignificantDigits(in3.heater_current_test, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[FAN_CURR_TEST_KEY] =
      roundSignificantDigits(in3.fan_current_test, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[FAN_FEEDBACK_PRESENT_KEY] =
      in3.fanHasSpeedFeedback;
  addVariableToTelemetryGPRSJSON[PHOTOTHERAPY_CURR_KEY] =
      roundSignificantDigits(in3.phototherapy_current_test,
                             TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[PHOTOTHERAPY_PWM_KEY] =
      roundSignificantDigits(in3.phototherapy_intensity, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[HUMIDIFIER_CURR_KEY] =
      roundSignificantDigits(in3.humidifier_current_test, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[BUZZER_CURR_TEST_KEY] =
      roundSignificantDigits(in3.buzzer_current_test, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[HW_TEST_KEY] = in3.HW_test_error_code;

  addVariableToTelemetryGPRSJSON[UI_LANGUAGE_KEY] = in3.language;
  addVariableToTelemetryGPRSJSON[CALIBRATED_SENSOR_KEY] = !in3.calibrationError;
  addVariableToTelemetryGPRSJSON[GPRS_CONNECTIVITY_KEY] = true;
  addVariableToTelemetryGPRSJSON[WIFI_CONNECTIVITY_KEY] = false;

#if TX_GROUP_CALIBRATION_GPRS // grupo CALIBRATION — config/transport_policy.h
  addVariableToTelemetryGPRSJSON[CALIBRATION_REFERENCE_TEMPERATURE_RANGE_KEY] =
      roundSignificantDigits(ReferenceTemperatureRange, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[CALIBRATION_REFERENCE_TEMPERATURE_LOW_KEY] =
      roundSignificantDigits(ReferenceTemperatureLow, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[CALIBRATION_SKIN_FINETUNE_KEY] =
      roundSignificantDigits(in3.fineTuneSkinTemperature, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[CALIBRATION_AIR_FINETUNE_KEY] =
      roundSignificantDigits(in3.fineTuneAirTemperature, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[CALIBRATION_RAW_TEMPERATURE_RANGE_SKIN_KEY] =
      roundSignificantDigits(RawTemperatureRange[SKIN_SENSOR],
                             TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[CALIBRATION_RAW_TEMPERATURE_LOW_SKIN_KEY] =
      roundSignificantDigits(RawTemperatureLow[SKIN_SENSOR],
                             TELEMETRIES_DECIMALS);
#endif // TX_GROUP_CALIBRATION_GPRS
}

void addTelemetriesToGPRSJSON() {
  addAlarmTelemetriesToGPRSJSON();
  if (GPRS.longitud || GPRS.latitud) {
    addVariableToTelemetryGPRSJSON[LOCATION_LONGTITUD_KEY] = GPRS.longitud;
    addVariableToTelemetryGPRSJSON[LOCATION_LATITUD_KEY] = GPRS.latitud;
    addVariableToTelemetryGPRSJSON[TRI_ACCURACY_KEY] = GPRS.accuracy;
    // Siempre "gsm" por este transporte: por GPRS no hay otra fuente. Se
    // publica igualmente para que la clave no dependa del transporte —el
    // aproximado por IP solo existe por WiFi, TX_FEATURE_IP_GEOLOC_*— y una
    // consulta que la lea no tenga que tratar su ausencia como un caso mas.
    addVariableToTelemetryGPRSJSON[LOCATION_SOURCE_KEY] = "gsm";
  }
  addVariableToTelemetryGPRSJSON[SKIN_TEMPERATURE_KEY] = roundSignificantDigits(
      in3.temperature[SKIN_SENSOR], TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[AIR_TEMPERATURE_KEY] = roundSignificantDigits(
      in3.temperature[ROOM_DIGITAL_TEMP_SENSOR], TELEMETRIES_DECIMALS);
  if (in3.airTemperatureRedundantSensor) {
    addVariableToTelemetryGPRSJSON[AIR_TEMPERATURE_REDUNDANT_KEY] =
        roundSignificantDigits(in3.airTemperatureRedundantSensor,
                               TELEMETRIES_DECIMALS);
  }
  if (in3.temperature[AMBIENT_DIGITAL_TEMP_SENSOR] &&
      in3.humidity[AMBIENT_DIGITAL_HUM_SENSOR]) {
    addVariableToTelemetryGPRSJSON[AMBIENT_TEMPERATURE_KEY] =
        roundSignificantDigits(in3.temperature[AMBIENT_DIGITAL_TEMP_SENSOR],
                               TELEMETRIES_DECIMALS);
    addVariableToTelemetryGPRSJSON[HUMIDITY_AMBIENT_KEY] =
        roundSignificantDigits(in3.humidity[AMBIENT_DIGITAL_HUM_SENSOR],
                               TELEMETRIES_DECIMALS);
  }
  addVariableToTelemetryGPRSJSON[PHOTOTHERAPY_ACTIVE_KEY] = in3.phototherapy;
  addVariableToTelemetryGPRSJSON[HUMIDIFIER_ACTIVE_KEY] = in3.humidityControl;
  addVariableToTelemetryGPRSJSON[HUMIDITY_ROOM_KEY] = roundSignificantDigits(
      in3.humidity[ROOM_DIGITAL_HUM_SENSOR], TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[SYSTEM_CURRENT_KEY] =
      roundSignificantDigits(in3.system_current, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[SYSTEM_VOLTAGE_KEY] =
      roundSignificantDigits(in3.system_voltage, TELEMETRIES_DECIMALS);
#if TX_GROUP_CELLULAR_GPRS // grupo CELLULAR — config/transport_policy.h
  addVariableToTelemetryGPRSJSON[CELL_SIGNAL_QUALITY_KEY] = GPRS.CSQ;
#endif
#if TX_GROUP_DIAG_GPRS // grupo DIAG — config/transport_policy.h
  // En la telemetria periodica y no en la de configuracion: esa sale una vez
  // por arranque, y estos reinicios ocurren con la placa ya en marcha. Solo
  // si los hubo, para no gastar campos en regimen normal.
  if (GPRS.modemResets > 0) {
    addVariableToTelemetryGPRSJSON[GPRS_MODEM_RESETS_KEY] = GPRS.modemResets;
    addVariableToTelemetryGPRSJSON[GPRS_RESET_REASON_KEY] =
        GPRS.lastResetReason.c_str();
  }
#endif
  addVariableToTelemetryGPRSJSON[V5_CURRENT_KEY] =
      roundSignificantDigits(in3.USB_current, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[V5_VOLTAGE_KEY] =
      roundSignificantDigits(in3.USB_voltage, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[BAT_CURRENT_KEY] =
      roundSignificantDigits(in3.BATTERY_current, TELEMETRIES_DECIMALS);
  addVariableToTelemetryGPRSJSON[BAT_VOLTAGE_KEY] =
      roundSignificantDigits(in3.BATTERY_voltage, TELEMETRIES_DECIMALS);

  if (chargerPresent && g_bq_status_valid &&
      g_bq_status.ac_present && g_bq_status.vbat_mv > 10000) {
    addVariableToTelemetryGPRSJSON[BQ_STATE_KEY] = (int)g_bq_status.state;
    addVariableToTelemetryGPRSJSON[BQ_FAULT_KEY] = g_bq_status.fault;
    addVariableToTelemetryGPRSJSON[BQ_AC_KEY]    = g_bq_status.ac_present;
    addVariableToTelemetryGPRSJSON[BQ_VBAT_KEY]  =
        roundSignificantDigits(g_bq_status.vbat_mv / 1000.0f, 3);
    addVariableToTelemetryGPRSJSON[BQ_VBUS_KEY]  =
        roundSignificantDigits(g_bq_status.vbus_mv / 1000.0f, 3);
    addVariableToTelemetryGPRSJSON[BQ_ICHG_KEY]  = (int)g_bq_status.ichg_ma;
  }

  if (in3.temperatureControl || in3.humidityControl) {
    addVariableToTelemetryGPRSJSON[FAN_CURRENT_KEY] =
        roundSignificantDigits(in3.fan_current, TELEMETRIES_DECIMALS);
    addVariableToTelemetryGPRSJSON[CONTROL_ACTIVE_TIME_KEY] =
        roundSignificantDigits(in3.control_active_time, TELEMETRIES_DECIMALS);
    addVariableToTelemetryGPRSJSON[FAN_ACTIVE_TIME_KEY] =
        roundSignificantDigits(in3.fan_active_time, TELEMETRIES_DECIMALS);
    if (in3.temperatureControl) {
      addVariableToTelemetryGPRSJSON[HEATER_CURRENT_KEY] =
          roundSignificantDigits(in3.heater_current, TELEMETRIES_DECIMALS);
      addVariableToTelemetryGPRSJSON[DESIRED_TEMPERATURE_KEY] =
          in3.desiredControlTemperature;
      addVariableToTelemetryGPRSJSON[HEATER_ACTIVE_TIME_KEY] =
          roundSignificantDigits(in3.heater_active_time, TELEMETRIES_DECIMALS);
    }
    if (in3.humidityControl) {
      addVariableToTelemetryGPRSJSON[DESIRED_HUMIDITY_ROOM_KEY] =
          in3.desiredControlHumidity;
    }
    // Mismo motivo que en Wifi_OTA.cpp: el false sale en cada ciclo, asi que
    // el true tambien tiene que salir siempre o la serie queda coja.
    addVariableToTelemetryGPRSJSON[CONTROL_ACTIVE_KEY] = true;
    if (!GPRS.firstConfigPost) {
      GPRS.firstConfigPost = true;
      if (in3.temperatureControl) {
        if (in3.controlMode == CONTROL_AIR) {
          addVariableToTelemetryGPRSJSON[CONTROL_MODE_KEY] = "AIR";
        } else {
          addVariableToTelemetryGPRSJSON[CONTROL_MODE_KEY] = "SKIN";
        }
        addVariableToTelemetryGPRSJSON[DESIRED_TEMPERATURE_KEY] =
            in3.desiredControlTemperature;
      }
      if (in3.humidityControl) {
        addVariableToTelemetryGPRSJSON[DESIRED_HUMIDITY_ROOM_KEY] =
            in3.desiredControlHumidity;
      }
    }
  } else {
    GPRS.firstConfigPost = false;
    addVariableToTelemetryGPRSJSON[CONTROL_ACTIVE_KEY] = false;
    addVariableToTelemetryGPRSJSON[STANBY_TIME_KEY] =
        roundSignificantDigits(in3.standby_time, TELEMETRIES_DECIMALS);
  }
  if (in3.humidityControl) {
    addVariableToTelemetryGPRSJSON[HUMIDIFIER_CURRENT_KEY] =
        roundSignificantDigits(in3.humidifier_current, TELEMETRIES_DECIMALS);
    addVariableToTelemetryGPRSJSON[HUMIDIFIER_VOLTAGE_KEY] =
        roundSignificantDigits(in3.humidifier_voltage, TELEMETRIES_DECIMALS);
    addVariableToTelemetryGPRSJSON[HUMIDIFIER_ACTIVE_TIME_KEY] =
        roundSignificantDigits(in3.humidifier_active_time,
                               TELEMETRIES_DECIMALS);
    addVariableToTelemetryGPRSJSON[DESIRED_HUMIDITY_ROOM_KEY] =
        in3.desiredControlHumidity;
  }
  if (in3.phototherapy) {
    addVariableToTelemetryGPRSJSON[PHOTOTHERAPY_CURRENT_KEY] =
        roundSignificantDigits(in3.phototherapy_current, TELEMETRIES_DECIMALS);
    addVariableToTelemetryGPRSJSON[PHOTHERAPY_ACTIVE_TIME_KEY] =
        roundSignificantDigits(in3.phototherapy_active_time,
                               TELEMETRIES_DECIMALS);
  }

  if (in3.fanCommandedOn) {
    // Only while an OTA is actually downloading, so the key does not
  // sit at a stale value between updates.
  extern volatile int g_otaProgressPct;
  if (g_otaProgressPct >= 0) {
    addVariableToTelemetryGPRSJSON[OTA_PROGRESS_KEY] = g_otaProgressPct;
  }
  addVariableToTelemetryGPRSJSON[FAN_RPM_KEY] = (int)(in3.fan_rpm + 0.5f);
    addVariableToTelemetryGPRSJSON[FAN_PWM_KEY] =
        fanControlPID.GetMode() == AUTOMATIC ? (int)(fanControlPIDOutput + 0.5)
                                             : in3.fanCtlPWM;
  }

  // Pulse oximeter: SpO2, PI and the three HR, each sent only when the
  // library publishes a value. One function for both transports
  // (drivers/SPO2.cpp).
  spo2AddTelemetry(addVariableToTelemetryGPRSJSON);

#if TX_GROUP_SENSORBOARD_GPRS // grupo SENSORBOARD — config/transport_policy.h
  sensorboard_add_telemetry(addVariableToTelemetryGPRSJSON);
#endif
}


// Publishes queued baby lifecycle events and the current-occupant attributes.
// Peek -> send -> pop: an event is only dropped once the broker accepted it,
// so a publish failure retries on the next cycle instead of losing the
// record (the previous dirty-flag scheme cleared itself while building the
// payload, so any failed send lost the data permanently).
// One event per call keeps a backlog from monopolising the modem.
static void publishBabyCloudDataGPRS() {
  char json[512];

  if (babyStore_attributesDirty()) {
    const BabyProfile *occ = babyStore_currentOccupant();
    const uint32_t total = babyStore_totalRegistered();
    int n = occ ? babyCloud_buildAttributesJson(occ, total, json, sizeof(json))
                : babyCloud_buildEmptyAttributesJson(total, json,
                                                     sizeof(json));
    if (n > 0 && tb.sendAttributeJson(json)) {
      babyStore_clearAttributesDirty();
    }
  }

  BabyCloudEvent e;
  if (babyStore_peekCloudEvent(&e)) {
    int n = babyCloud_buildEventJson(&e, json, sizeof(json));
    if (n <= 0) {
      babyStore_popCloudEvent();  // unbuildable: drop rather than wedge
    } else if (tb.sendTelemetryJson(json)) {
      babyStore_popCloudEvent();
    }
  }
}

// La suscripcion a los atributos compartidos de configuracion se hace UNA vez
// por cliente, no en cada conexion (ver runtime_config_tb.h). Solo la toca la
// tarea GPRS.
static bool s_cfgSubscribed = false;
static RuntimeConfigPubState s_cfgPub = {};

// Aviso "Coge mi mano" (family_tb.h): su propia suscripcion unica por cliente y
// sus dos callbacks (cambio en vivo / respuesta a la peticion de reconexion).
static bool s_familySubscribed = false;
static void family_on_update_gprs(JsonObjectConst const &data) {
  family_state_apply_json(data, false);
}
static void family_on_request_gprs(JsonObjectConst const &data) {
  family_state_apply_json(data, true);
}

void GPRSPost() {
  // Independiente de ThingsBoard a proposito: sin esto, una unidad sin
  // numero de serie (in3.serialNumber == 0) nunca sale del "Waiting for
  // serial number" de mas abajo y jamas llegaba a intentar NITZ, aunque el
  // modem llevara horas enganchado a la red. La hora/zona no le debe nada
  // al aprovisionamiento en la nube.
  GPRSEnsureTimeSynced();
  GPRSEnsureTimeZoneSynced();

  // Alta conseguida por la WiFi con el equipo en marcha: se usa ese token en
  // vez de pedir otro, que acabaria en IncuNest-<sn>_1.
  if (!GPRS.provisioned && tb_credentials_adopt(GPRS.device_token)) {
    GPRS.provisioned = true;
    logModemData("[GPRS] -> Using the token the board already has");
    // Una sesion "provision" abierta no sirve para publicar.
    if (tb.connected()) {
      tb.disconnect();
    }
  }

  if (!GPRS.provisioned) {
    if (in3.serialNumber == 0) {
      // GPRSPost() se llama cada pocos ms: sin limitar la cadencia, esta traza
      // inunda el log mientras el número de serie sigue sin conocerse.
      static uint32_t lastSerialWaitLog = 0;
      uint32_t now = millis();
      if (lastSerialWaitLog == 0 ||
          now - lastSerialWaitLog >= GPRS_SERIAL_WAIT_LOG_PERIOD) {
        lastSerialWaitLog = now;
        logModemData("[GPRS] -> Waiting for serial number before provisioning");
      }
      return;
    }
    if (!GPRS.provision_request_sent && tb_credentials_claim(TB_LINK_GPRS)) {
      TBProvision();
      if (!GPRS.provision_request_sent) {
        tb_credentials_release(TB_LINK_GPRS);
      }
    }
    tb.loop();
  } else {
    if (!tb.connected()) {
      // GPRS.serverConnectionStatus solo se ponia a true al reconectar y
      // nunca se bajaba aqui: si tb.connected() pasaba a false en marcha (el
      // enlace se cae pero el modem sigue adjunto), el commStatus enviado al
      // HMI se quedaba pegado en "+SERVIDOR" indefinidamente. Se pone a false
      // en cuanto se detecta, no solo cuando GPRSForceReset() apaga el modulo
      // entero.
      GPRS.serverConnectionStatus = false;
      if (millis() - GPRS.lastReconnectAttempt < THINGSBOARD_RECONNECT_DELAY) {
        return;
      }
      logModemData(
          "[GPRS] -> Connecting over GPRS to: " + String(THINGSBOARD_SERVER) +
          " with token " + String(GPRS.device_token));

      GPRS.lastReconnectAttempt = millis();
      if (!tb.connect(THINGSBOARD_SERVER, GPRS.device_token.c_str())) {
        GPRS.tbConnectFailures++;
        logModemData("[GPRS] -> Failed to connect (" +
                     String(GPRS.tbConnectFailures) + "/" +
                     String(GPRS_TB_CONNECT_MAX_FAILS) + ")");
        if (GPRS.tbConnectFailures >= GPRS_TB_CONNECT_MAX_FAILS) {
          GPRSForceReset("ThingsBoard inalcanzable por GPRS");
        }
        return;
      } else {
        GPRS.tbConnectFailures = 0;
        logModemData("[GPRS] -> Connected to host");
        GPRS.serverConnectionStatus = true;
        subscribeRPCHandlers();
        // Configuracion remota por atributos compartidos (mb-remote-config).
        // Tras subscribeRPCHandlers() y antes del OTA a proposito: si el
        // fabricante cambio un limite mientras la unidad estaba apagada, hay
        // que recogerlo aunque la comprobacion de firmware se alargue.
        runtime_config_tb_connected(tb, runtime_config_on_update_gprs,
                                  runtime_config_on_request_gprs, &s_cfgSubscribed,
                                  "GPRS");
        family_tb_connected(tb, family_on_update_gprs, family_on_request_gprs,
                            &s_familySubscribed);
        if (ENABLE_GPRS_OTA && !GPRS.OTA_requested) {
          logModemData("[GPRS] -> Requesting OTA");
          GPRSCheckOTA();
          GPRS.OTA_requested = true;
          GPRS.lastOTACheck = millis();
        }
      }
    }
    if (tb.connected()) {
      // Configuracion remota: aplica lo aplazado y publica cfg_rejected, cfg_change
      // y el eco del valor efectivo, fuera de cualquier callback del SDK.
      runtime_config_tb_service(tb, &s_cfgPub);
      // Un apagado de fototerapia o control adelanta la publicacion: si no,
      // en standby (3600 s) ThingsBoard tardaria hasta una hora en verlo.
      // Ver modules/util/therapy_off_edge.h.
      const bool offEdgeDue = therapy_off_edge_due(&s_offEdge, millis());
      if (offEdgeDue ||
          millis() - GPRS.lastSent > secsToMillis(GPRS.sendPeriod)) {
        // Send our firmware title and version
        logModemData("[GPRS] -> sendPeriod is " + String(GPRS.sendPeriod) +
                     " secs");
        if (offEdgeDue) {
          logModemData("[GPRS] -> Publicacion adelantada: apagado de "
                       "fototerapia/control");
        }
        logModemData("[GPRS] -> Posting GPRS data...");

        if (!GPRS.firstPublish) {
          GPRS.firstPublish = true;
          addConfigTelemetriesToGPRSJSON();
          warnIfGprsTelemetryTruncated("telemetria");
          if (tb.sendTelemetryJson(addVariableToTelemetryGPRSJSON,
                                   JSON_STRING_SIZE(measureJson(
                                       addVariableToTelemetryGPRSJSON)))) {
            logModemData("[GPRS] -> GPRS MQTT PUBLISH CONFIG SUCCESS");
          } else {
            logModemData("[GPRS] -> GPRS MQTT PUBLISH CONFIG FAIL");
          }
          GPRS_JSON.clear();
        }
        GPRSUpdateLocationIfDue();
        GPRSUpdateCSQ();
        addTelemetriesToGPRSJSON();
        warnIfGprsTelemetryTruncated("telemetria");
        if (tb.sendTelemetryJson(addVariableToTelemetryGPRSJSON,
                                 JSON_STRING_SIZE(measureJson(
                                     addVariableToTelemetryGPRSJSON)))) {
          logModemData("[GPRS] -> GPRS MQTT PUBLISH TELEMETRIES SUCCESS");
          // Solo si ha salido: un envio fallido deja el apagado pendiente y
          // se reintenta pasada la separacion minima, no a la hora.
          therapy_off_edge_published(&s_offEdge, millis());
        } else {
          logModemData("[GPRS] -> GPRS MQTT PUBLISH TELEMETRIES FAIL");
        }
        GPRS_JSON.clear();
        publishBabyCloudDataGPRS();
#if TX_FEATURE_PPG_SNAPSHOT_GPRS
        // Va después de la telemetría normal a propósito: son ~23 KB por
        // SIM800, así que si algo se va a atascar, que no sea lo clínico.
#if TX_FEATURE_PPG_AUTOCAPTURE_GPRS
        if (millis() - GPRS.lastPpgSnapshotAttempt >
            PPG_SNAPSHOT_AUTO_INTERVAL_MS) {
          GPRS.lastPpgSnapshotAttempt = millis();
          const AFE4490Data afe_s = spo2Snapshot();
          ppgSnapshotRequestCapture(
              afe_s.probe_state == ProbeState::PROBE_APPLIED, afe_s.rsqi,
              millis());
        }
#endif
        // burst: esta tarea solo pasa por aquí una vez por ciclo de
        // publicación; de trozo en trozo tardaría 16 ciclos.
        ppgSnapshotPublish(tb, "GPRS", true);
#endif
        GPRS.process = false;
        GPRS.lastSent = millis();
      }
      if (millis() - GPRS.lastOTACheck > GPRS_OTA_CHECK_INTERVAL) {
        GPRSCheckOTA();
        GPRS.lastOTACheck = millis();
      }
    }
  }
}

void GPRS_TB_Init() {
  GPRS.provisioned = tb_credentials_load(GPRS.device_token);
}

void GPRS_Handler() {
  // En cada vuelta, haya conexion o no: un apagado ocurrido sin enlace queda
  // pendiente y sale al reconectar. Control = el mismo criterio que
  // control_active en addTelemetriesToGPRSJSON().
  therapy_off_edge_observe(&s_offEdge, in3.phototherapy,
                           in3.temperatureControl || in3.humidityControl);
  GPRSStatusHandler();
  if (GPRS.powerUp) {
    GPRSPowerUp();
  }
  // Keep attaching to the cellular network regardless of WiFi status: even
  // when WiFi carries telemetry to ThingsBoard, the GPRS/PDP context is kept
  // up so GSM-based location stays available (see GPRSUpdateLocationIfDue()).
  if (GPRS.connect) {
    GPRSStablishConnection();
  }
  if (WIFIIsConnected()) {
    // WiFi already owns the ThingsBoard connection/publish; don't duplicate
    // it over cellular, just keep location fresh off the existing attach.
    // Los fallos de ThingsBoard por GPRS anteriores a la WiFi no cuentan para
    // cuando se vuelva a GPRS.
    GPRS.tbConnectFailures = 0;
    // Un alta pedida por GPRS justo antes de volver la WiFi: hay que leer la
    // respuesta. Si se pierde, el servidor ya tiene el nombre y la WiFi, que
    // espera el turno, acabaria dada de alta como _1.
    if (GPRS.post && tb_credentials_in_flight(TB_LINK_GPRS)) {
      tb.loop();
    }
    GPRSUpdateLocationIfDue();
    GPRSEnsureTimeSynced();
    GPRSEnsureTimeZoneSynced();
  } else if (GPRS.post) {
    GPRSVerifyStillAttached();
    // GPRSVerifyStillAttached() puede haber devuelto GPRS.post a false en
    // esta misma pasada (adjunto perdido): no seguir con un GPRSPost() sobre
    // un modem que se acaba de apagar.
    if (GPRS.post) {
      GPRSSetPostPeriod();
      GPRSPost();
      tb.loop();
    }
  }
}
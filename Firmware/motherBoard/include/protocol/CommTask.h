#pragma once
#include <Arduino.h>
#include "protocol.h"
#include "control_types.h"
#include "alarm_ids.h"
#include "factory_test.h"

#if IS_HMI
#define EXPECTED_PREFIX "CTRL"
#else
#define EXPECTED_PREFIX "HMI"
#endif

// Skin probe values — now in SkinProbeState enum in protocol.h.
// These aliases maintain backward compatibility with existing MB code.
#define SKIN_PROBE_NOT_CONNECTED  0
#define SKIN_PROBE_VALID          2

#define DUTY_MSG_BUF_SIZE 24

// Backward-compatibility aliases so callers compile unchanged.
// TelemetryMessage and HMI_CommandMessage are the MB-local wrappers
// that add internal flags on top of the shared protocol types.
typedef struct {
  double detectedAirTemperature;
  double detectedSkinTemperature;
  double detectedHumidity;
  int    serverCommStatus;
  int    serialNumber;
  // Barras de cobertura (0-4) del transporte activo en serverCommStatus, o
  // -1 si no hay transporte o el dato de senal (RSSI/CSQ) no es fiable
  // todavia. Se computa junto a serverCommStatus y viaja al HMI por
  // CTRL,STATE (no por CTRL,TEL: ver send_state_to_hmi()).
  int    linkBars;
} TelemetryMessage;

typedef struct {
  int    actuation;
  int    controlMode;
  double desiredAirTemperature;
  double desiredSkinTemperature;
  double desiredHumidity;
  int    phototherapyMode;
  int    muteAlarm;
  int    language;
  int    skinModeEnabled;
  int    photoMinutesRemaining;
  // MB-internal flags (not part of the protocol)
  bool   newCommand;
} HMI_CommandMessage;

extern TelemetryMessage   ctrl_tel_msg;
extern HMI_CommandMessage hmi_cmd_msg;

void   CommunicationHost_Init();
void   Communication_Task(void *pv);
void   CommunicationHost_Send(const char *);
void   setHMIConnected(bool connected);
double getRemainingPhotoTime();
bool   photoExpiryTakePersistOff(void);
void   sendWifiToHMI(const char *ssid, const char *pass);

// Reinicio remoto: el display contesta HMI,RESTART_ACK a CTRL,RESTART. Clear
// antes de mandar la orden; Acked se consulta desde la tarea del reinicio.
void CommunicationHost_HmiRestartAckClear(void);
bool CommunicationHost_HmiRestartAcked(void);

// Cola de lineas hacia el HMI para tareas que no son Communication_Task
// (design.md D3, shared-factory-test): solo Communication_Task escribe en
// hmiSerial, para no entrelazar bytes con CTRL,PPG/CTRL,TEL a 25/1 Hz. Copia
// `line` (debe caber en FTEST_TX_LINE_MAX, incluido el terminador nulo) y
// devuelve enseguida; con la cola llena, la linea se descarta con log de
// error y NUNCA bloquea a quien llama.
void CommunicationHost_Enqueue(const char *line);

// Igual que CommunicationHost_Enqueue() pero esperando hasta `timeout_ms` a
// que haya hueco, y devolviendo si la linea entro o no. Para quien puede
// permitirse bloquear un momento y NO puede permitirse perder la linea: la
// tarea FTEST (prioridad 3, por debajo de Communication_Task, que drena la
// cola cada 1 ms) emite un unico resultado por test, y si ese resultado se
// pierde el display deja ese test "en curso" para siempre. NO la use nadie
// que corra dentro de Communication_Task: se esperaria a si mismo.
bool CommunicationHost_EnqueueWait(const char *line, uint32_t timeout_ms);

// Numero de lineas descartadas por cola TX llena desde el arranque. Es la
// medida directa de "la placa si emitio el resultado pero no salio al cable"
// cuando en banco un test se queda sin cerrar (banco 2026-09-07).
unsigned CommunicationHost_TxDrops(void);

// true si se ha visto alguna vez una linea del HMI y la ultima llego hace
// como mucho `max_silence_ms` (encapsula g_lastHmiLineMs/g_hmiEverSeen,
// parse_line() en CommTask.cpp, para quien necesite un dead-man sin tocar
// esos globales directamente). Devuelve true tambien si nunca se ha visto
// ninguna linea: "nunca conectado" no es lo mismo que "se dejo de hablar",
// mismo criterio que checkHmiLink() (security.cpp). Usada por el dead-man
// del test de fabrica (design.md D4, shared-factory-test).
bool CommunicationHost_HmiAlive(uint32_t max_silence_ms);

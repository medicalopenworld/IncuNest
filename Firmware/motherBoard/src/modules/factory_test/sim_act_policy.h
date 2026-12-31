#pragma once

// Decide el resultado de los tests SIM_ACT y GSM_NET. Separado del hardware
// para poder probarlo en host (test/test_sim_act_policy).
//
// Historia (fabrica, 2026-12-29): con el equipo por WiFi, SIM ACT y Red GSM
// salian siempre en ambar.
//  - SIM_ACT: los paquetes del flasher se compilan sin la clave de Onomondo,
//    asi que la API no se consulta nunca y el resultado era siempre WARN
//    "solo fabrica", aunque la SIM llevara meses activa.
//  - GSM_NET: no miraba la WiFi, al contrario que GSM_SIGNAL.
//
// Ahora la placa recuerda en NVS el ICCID que consta activo (sim_active_store.h)
// y SIM_ACT da PASS si coincide con el de la SIM puesta. Lo que no consta sigue
// en WARN: nunca se pinta en verde una SIM que nadie ha comprobado.

#include <stdbool.h>
#include <stdint.h>

// Sin memoria ni API, lo que se espera a que el modem abra una sesion de datos
// (que demuestra que la SIM esta activa). Y con API pero sin WiFi, lo que se
// espera a la WiFi antes de fiarse de la memoria. Igual que el test WIFI.
#define SIM_ACT_EVIDENCE_TIMEOUT_MS 30000u

typedef enum {
  SIM_ACT_API_IDLE = 0,    // sin preguntar todavia
  SIM_ACT_API_RUNNING,     // peticion en vuelo
  SIM_ACT_API_ACTIVE,      // la API confirma la SIM activada
  SIM_ACT_API_REJECTED,    // la API contesto y la SIM no queda activada
  SIM_ACT_API_UNREACHABLE, // no se pudo consultar
} SimActApi;

typedef struct {
  bool sim_failed;     // GSM_SIM ha dado FAIL
  bool iccid_known;    // el modem ya ha leido el ICCID
  bool is_onomondo;    // el ICCID empieza por ONOMONDO_ICCID_PREFIX
  bool api_available;  // este build lleva la clave de Onomondo
  SimActApi api;       // resultado de la consulta de esta pasada
  bool known_active;   // consta activa la SIM que esta puesta
  bool wifi;           // WiFi conectada
  uint32_t elapsed_ms; // desde que arranco el test
  uint32_t timeout_ms; // plazo total de la consulta a la API
} SimActInputs;

typedef enum {
  SIM_ACT_WAIT = 0,         // RUNNING
  SIM_ACT_ASK_API,          // RUNNING: arrancar ahora la consulta
  SIM_ACT_SKIP_NO_SIM,      // SKIP
  SIM_ACT_SKIP_OTHER_SIM,   // SKIP: no es de Onomondo
  SIM_ACT_PASS_API,         // PASS: lo dice la API
  SIM_ACT_PASS_KNOWN,       // PASS: consta de antes
  SIM_ACT_FAIL_API,         // FAIL: manda sobre lo que conste
  SIM_ACT_WARN_API,         // WARN: con el motivo de la consulta
  SIM_ACT_WARN_UNCONFIRMED, // WARN: build sin clave y nada lo demuestra
  SIM_ACT_WARN_NO_ICCID,    // WARN
  SIM_ACT_WARN_NO_WIFI,     // WARN
  SIM_ACT_WARN_NO_ANSWER,   // WARN: la consulta no acabo a tiempo
} SimActDecision;

SimActDecision sim_act_decide(const SimActInputs *in);

// true si el ICCID guardado es el de la SIM puesta. Vacio o nulo nunca
// coincide: sin ICCID no se sabe que SIM es.
bool sim_iccid_matches(const char *stored, const char *current);

// Aviso del servidor: atributo compartido de ThingsBoard SIM_STATE_KEY, con el
// valor "active:<ICCID>" o "inactive:<ICCID>". Lo escribe el activador de SIM
// de la infraestructura de MOW, que es quien tiene la clave de Onomondo. Lleva
// el ICCID para que el aviso de una SIM no valga para otra.
typedef enum {
  SIM_NOTICE_WAIT = 0, // el modem aun no ha leido la SIM: guardarlo
  SIM_NOTICE_ACTIVE,   // la SIM puesta esta activada
  SIM_NOTICE_INACTIVE, // la SIM puesta se ha dado de baja
  SIM_NOTICE_IGNORE,   // otra SIM o valor que no se entiende
} SimNotice;

SimNotice sim_notice_decide(const char *value, const char *current);

typedef enum {
  GSM_NET_WAIT = 0,
  GSM_NET_SKIP_NO_SIM,
  GSM_NET_SKIP_WIFI, // con WiFi el equipo no depende del 2G
  GSM_NET_PASS,
  GSM_NET_WARN_NO_NET,
} GsmNetDecision;

// Se llama en cada sondeo: si la WiFi entra a mitad del plazo, tambien se omite.
GsmNetDecision gsm_net_decide(bool sim_failed, bool wifi, bool attached,
                              uint32_t elapsed_ms, uint32_t timeout_ms);

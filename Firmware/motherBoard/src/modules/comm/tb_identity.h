#pragma once

// Identidad de la placa en ThingsBoard (el token), compartida por la WiFi y la
// GPRS, y turno para pedir el alta. Logica pura, sin hardware.
//
// Historia. Cada transporte cargaba el token de la misma NVS al arrancar y
// desde ahi trabajaba con su copia. Si el alta llegaba por uno con el equipo en
// marcha, el otro no se enteraba: al tomar el relevo volvia a pedirla, el
// servidor rechazaba el nombre (ya existe) y el reintento creaba
// IncuNest-<sn>_1, cuyo token pisaba el bueno en la NVS. Campo, IncuNest-392
// (V19, 18.72.1), 2026-12-31: alta por WiFi a las 11:08:48, caida de la WiFi y
// IncuNest-392_1 por GPRS a las 11:31:40, sin reiniciar entre medias.
//
// Reglas:
//   - hay UN token por placa. El primero que llega gana y no se pisa;
//   - antes de pedir el alta hay que tener el turno, y no hay turno si ya hay
//     token o si el otro transporte tiene una peticion en vuelo;
//   - el turno caduca: la respuesta pudo perderse con el enlace.
//
// No es segura entre tareas por si sola: tb_credentials.cpp pone el cerrojo.
// Tests: motherBoard/test/test_tb_identity.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ThingsBoard genera tokens de 20 caracteres; el margen es para los puestos a
// mano. Uno que no quepa se rechaza entero, nunca se recorta.
#define TB_IDENTITY_TOKEN_MAX 128

// Mas que el peor alta por 2G: GPRSMonitorTask mata la tarea GPRS si pasa 30 s
// colgada en una llamada.
#define TB_IDENTITY_CLAIM_TIMEOUT_MS 60000u

typedef enum { TB_LINK_WIFI = 0, TB_LINK_GPRS = 1 } TbLink;

typedef enum {
  TB_COMMIT_NEW = 0, // token nuevo: hay que guardarlo en NVS
  TB_COMMIT_KEPT,    // ya habia uno y se conserva
  TB_COMMIT_INVALID, // vacio o demasiado largo: no se guarda
} TbCommitResult;

// Todo a cero es el estado inicial.
typedef struct {
  char token[TB_IDENTITY_TOKEN_MAX + 1]; // "" = sin alta
  bool claimed;
  TbLink owner;
  uint32_t claim_ms;
} TbIdentity;

// El token de la placa, o NULL si todavia no hay.
const char *tb_identity_token(const TbIdentity *id);

// Pide el turno para solicitar el alta. false = no pedirla ahora. Quien ya lo
// tiene lo renueva.
bool tb_identity_claim(TbIdentity *id, TbLink link, uint32_t now_ms);

// Suelta el turno (la peticion no salio, o el servidor la rechazo). Sin efecto
// si el turno es del otro.
void tb_identity_release(TbIdentity *id, TbLink link);

// true si este transporte tiene el turno y no ha caducado.
bool tb_identity_in_flight(const TbIdentity *id, TbLink link, uint32_t now_ms);

// Token recibido del servidor o leido de la NVS.
TbCommitResult tb_identity_commit(TbIdentity *id, const char *token);

#ifdef __cplusplus
} // extern "C"
#endif

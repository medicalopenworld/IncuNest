#pragma once

#include <stdbool.h>
#include <stdint.h>

// Zona horaria vigente del equipo.
//
// La hora UTC es una magnitud medible y cualquier servidor NTP la da igual; la
// hora local NO es medible, es una convencion politica, asi que alguien de
// fuera tiene que comunicarla. Este modulo guarda esa comunicacion y arbitra
// entre las dos fuentes que el equipo tiene.
//
// Logica pura a proposito: sin Arduino, sin red y sin estado global del
// firmware, para que entre en [env:native] y se pruebe de verdad con Unity.
//
// El offset NO altera ningun epoch almacenado ni transmitido: todo se guarda y
// se transmite en UTC y esto solo se aplica al formatear para una persona.

// IncuNest-DC change (see README.md of this component): TzSource is the tzsrc
// field of CTRL,TIME, so it is defined once, in protocol.h (component
// incunest_dc_protocol), with the values it had here: NONE 0 (unknown, not
// UTC+0), NITZ 1, IP 2, MANUAL 3 (the operator typed local time: the epoch is
// already local and the right offset is zero).
#include "protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

// Husos civiles reales, en cuartos de hora: UTC-12:00 .. UTC+14:00.
// Cuartos y no horas porque existen husos no enteros (Nepal, UTC+5:45), y es
// ademas la unidad que ya usa civil_to_unix_utc().
#define TZ_QUARTER_MIN (-48)
#define TZ_QUARTER_MAX (56)

// Vuelve al estado "no se sabe". Existe para los tests.
void tz_source_reset(void);

// Aplica el offset si la politica de prioridad lo permite y el valor es
// valido. Devuelve true solo si el estado ha cambiado.
//
// Politica: MANUAL gana a todo y nada lo desplaza hasta el reinicio, que es
// lo que ya prometia system_clock.h. Por debajo, NITZ gana a IP, siempre. La antena esta fisicamente donde esta el
// equipo; una IP puede ser de una VPN, un enlace satelital o la sede del
// operador en otro pais. Dentro de la misma fuente el valor se refresca, o
// cruzar una frontera dejaria el primer offset congelado de por vida.
//
// Un valor invalido nunca degrada un offset bueno ya obtenido.
bool tz_source_set(int quarterHours, TzSource src);

int8_t tz_source_quarters(void);
TzSource tz_source_origin(void);
bool tz_source_known(void);

// Suelta un huso MANUAL (vuelve a "no se sabe"); NITZ e IP no se tocan. La
// hora manual es hora LOCAL guardada con huso 0: ese 0 solo es verdad
// mientras el epoch siga siendo el tecleado. system_clock lo llama cuando una
// fuente de red (NITZ, NTP) fija el UTC de verdad; sin esto la pantalla se
// quedaba en UTC para siempre, porque nada pisa a MANUAL.
void tz_source_drop_manual(void);

// TinyGSM entrega el huso de AT+CCLK? ya dividido por 4, en HORAS ("+08" ->
// 2.0). Todo lo de aqui trabaja en CUARTOS. Redondea al cuarto mas cercano y
// rechaza lo que se salga de [TZ_QUARTER_MIN, TZ_QUARTER_MAX] sin tocar *out.
bool tz_quarters_from_modem_hours(float hours, int *outQuarterHours);

// Extrae el offset de la respuesta de ip-api.com, donde el campo "offset"
// llega en SEGUNDOS, y lo convierte a cuartos de hora.
//
// Devuelve false ante cualquier duda —campo ausente, consulta fallida, JSON
// truncado, valor fuera de rango fisico— segun la politica de descarte
// silencioso de .claude/rules/security.md: esto parsea texto que viene de la
// red y nunca debe producir un dato a medias.
bool tz_parse_ipapi_offset(const char *json, int *outQuarterHours);

#ifdef __cplusplus
}
#endif

#pragma once
// Diario de la tendencia (/trend.jnl): registros que EXTIENDEN la instantanea
// /trend.bin sin reescribirla. Logica pura sobre buffers; la E/S es de
// trend_persist + hmi_fs.
//
// Por que existe: reescribir la instantanea (~100 KB, 26 bloques) para la cache
// de flash 26 veces seguidas y el panel RGB tiembla ~2 s (LCD screen drift, ver
// lcd_recover.h). Con el diario, cada volcado ANADE solo las ranuras nuevas.
//
// Para no volver nunca a la instantanea en uso normal:
//   - los huecos (equipo apagado, sin enlace) no se escriben: aplicar la muestra
//     siguiente ya los rellena con "sin dato";
//   - un atraso grande (horas con alarma) se anade en trozos separados;
//   - con el diario lleno (~24 h) se RELEVA: /trend.jnl pasa a ser /trend.jn0 y
//     se empieza otro. Entre los dos estan las ultimas ~24 h, asi que la
//     instantanea puede quedarse vieja.
// La instantanea solo se reescribe si lo guardado ya no encaja: cambio de hora,
// fallo, diario roto o sin instantanea.
//
// Registro de 24 B, little-endian explicito, byte a byte:
//   off tam campo
//     0   1  tipo: 1 = muestra, 2 = flanco de alarma
//     1   1  id de alarma        (flanco; 0 en muestra)
//     2   1  prioridad           (flanco; 0 en muestra)
//     3   1  1 = alta, 0 = baja  (flanco; 0 en muestra)
//     4   4  epoch u32 = ranura * 10 (UTC s del inicio de la ranura)
//     8  12  seis series int16 (muestra; 0 en flanco)
//    20   4  CRC-32/IEEE de los bytes 0..19
//
// Un registro con CRC o tipo invalido CORTA el diario: lo que le sigue se
// ignora (nunca se aplica un diario con huecos).

#include "modules/trend/trend_events.h"
#include "modules/trend/trend_store.h"
#include "modules/trend/trend_types.h"

constexpr size_t TREND_JNL_REC_BYTES = 24;
// Relevo: con este numero de registros en el diario (~24 h de ranuras de 10 s,
// ~207 KB) el siguiente anadido empieza un diario nuevo.
constexpr int TREND_JNL_MAX_RECORDS = TREND_CAPACITY;
// Registros por anadido. 30 min de ranuras de 10 s son 180, mas los flancos;
// lo que no cabe (horas sin poder escribir por alarmas) va en el trozo siguiente.
constexpr int TREND_JNL_APPEND_MAX_RECORDS = 340;  // 340 * 24 = 8160 B < 8 KB

// Escribe en `out` los registros de las ranuras (afterSlot, *upTo] en orden
// cronologico: cada ranura, su muestra y sus flancos. *upTo es lastSlot, o la
// ultima ranura que cabe ENTERA en `cap` (el resto, en otra llamada con
// afterSlot = *upTo). Las ranuras sin ningun dato no se escriben, salvo
// lastSlot. Un flanco posterior a lastSlot espera a su muestra. Devuelve los
// bytes escritos, o 0 si no hay nada, no cabe ni una ranura o alguna no es
// representable como epoch u32.
size_t trend_jnl_build(const TrendStore *s, const TrendEvents *e,
                       int64_t afterSlot, uint8_t *out, size_t cap,
                       int64_t *upTo);

// Ranura de la ULTIMA muestra valida del diario, buscando desde el final (un
// registro final roto se salta). false si no hay ninguna.
bool trend_jnl_last_sample_slot(const uint8_t *buf, size_t len, int64_t *slot);

// Aplicacion repartida en pasadas sobre un anillo y unos eventos que ya
// contienen la instantanea (o vacios, con baseSlot = -1, si ya no sirve).
// `baseSlot` = ultima ranura de la instantanea: solo
// entran los flancos POSTERIORES (los anteriores ya estan en ella; un diario
// que sobrevivio a una compactacion no los duplica). Las muestras con
// slot <= lastSlot del anillo se ignoran por la misma razon.
struct TrendJnlApply {
  TrendStore *s;
  TrendEvents *e;
  const uint8_t *buf;
  size_t len;
  size_t off;
  int64_t baseSlot;
  int applied;   // registros validos recorridos
  bool broken;   // se encontro un registro invalido (el resto se ignoro)
};

void trend_jnl_apply_begin(TrendJnlApply *a, TrendStore *s, TrendEvents *e,
                           const uint8_t *buf, size_t len, int64_t baseSlot);
// Recorre como mucho `maxRecords`. MORE mientras quede; DONE al terminar (o al
// cortar en un registro invalido: ver `broken`).
TrendJobStatus trend_jnl_apply_step(TrendJnlApply *a, int maxRecords);

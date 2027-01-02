#include "sb_env_fusion.h"

static float median3(float a, float b, float c) {
  if ((a <= b && b <= c) || (c <= b && b <= a)) return b;
  if ((b <= a && a <= c) || (c <= a && a <= b)) return a;
  return c;
}

SbFusion sb_fuse(const bool valid[3], const float value[3], float lo,
                 float hi) {
  SbFusion out;
  out.valid = false;
  out.value = 0.0f;
  out.used = 0;

  // Gate de plausibilidad por posicion: un valor imposible no es una lectura,
  // aunque el CRC del enlace fuera bueno.
  float ok[3];
  uint8_t n = 0;
  for (int i = 0; i < 3; i++) {
    if (!valid[i]) continue;
    const float v = value[i];
    if (v < lo || v > hi) continue;
    ok[n++] = v;
  }
  if (n == 0) return out;

  out.valid = true;
  out.used = n;
  if (n == 3) {
    out.value = median3(ok[0], ok[1], ok[2]);
  } else if (n == 2) {
    out.value = (ok[0] + ok[1]) * 0.5f;
  } else {
    out.value = ok[0];
  }
  return out;
}

SbAirFusion sb_fuse_air_pair(const bool valid[3], const float value[3]) {
  const SbFusion f =
      sb_fuse(valid, value, SB_ENV_TEMP_MIN_COLD_C, SB_ENV_TEMP_MAX_C);
  SbAirFusion out = {f.valid, f.value, f.value, f.used, 0.0f};
  if (!f.valid) return out;

  float hottest = SB_ENV_TEMP_MIN_COLD_C;
  float coldest = SB_ENV_TEMP_MAX_C;
  for (int i = 0; i < 3; i++) {
    if (!valid[i]) continue;
    const float v = value[i];
    if (v < SB_ENV_TEMP_MIN_COLD_C || v > SB_ENV_TEMP_MAX_C) continue;
    if (v > hottest) hottest = v;
    if (v < coldest) coldest = v;
  }
  out.spread = hottest - coldest;

  if (f.used == 2) {
    out.cutout = hottest;
    if (out.spread >= SB_AIR_PAIR_HOTTEST_DIFF_C) {
      out.value = hottest;
    } else if (out.spread > SB_AIR_PAIR_MAX_DIFF_C) {
      // Lo que le falta a la media para llegar a la mas caliente (medio limite)
      // se reduce en linea recta hasta cero: continuo en los dos extremos.
      const float k = (SB_AIR_PAIR_HOTTEST_DIFF_C - out.spread) /
                      (SB_AIR_PAIR_HOTTEST_DIFF_C - SB_AIR_PAIR_MAX_DIFF_C);
      out.value = hottest - k * SB_AIR_PAIR_MAX_DIFF_C / 2.0f;
    }
  }
  return out;
}

// Lectura del registro de alarmas que guarda la placa (HMI,ALM_HISTORY_REQ).
//
// Distingue "la placa ha contestado que no hay ninguna" de "no ha contestado":
// solo en el primer caso se puede decir que no ha saltado ninguna alarma.
// Logica pura, sin Arduino ni LVGL: test/test_alarm_log_fetch.
#pragma once
#include <stdint.h>

constexpr uint32_t ALARM_LOG_TIMEOUT_MS = 2000;

enum class AlarmLogState : uint8_t { Reading, Read, Failed };
enum class AlarmLogAction : uint8_t {
  None,
  AskAgain, // repetir la peticion a la placa
  GiveUp,   // acaba de pasar a Failed: avisar y repintar
};

struct AlarmLogFetch {
  AlarmLogState state = AlarmLogState::Reading;
  bool retried = false;
  uint32_t deadlineMs = 0;
};

inline void alarm_log_asked(AlarmLogFetch *f, uint32_t now) {
  f->state = AlarmLogState::Reading;
  f->retried = false;
  f->deadlineMs = now + ALARM_LOG_TIMEOUT_MS;
}

// Tambien vale si la respuesta llega despues de haber desistido.
inline void alarm_log_received(AlarmLogFetch *f) {
  f->state = AlarmLogState::Read;
}

inline AlarmLogAction alarm_log_tick(AlarmLogFetch *f, uint32_t now) {
  if (f->state != AlarmLogState::Reading || (int32_t)(now - f->deadlineMs) < 0)
    return AlarmLogAction::None;
  if (!f->retried) {
    f->retried = true;
    f->deadlineMs = now + ALARM_LOG_TIMEOUT_MS;
    return AlarmLogAction::AskAgain;
  }
  f->state = AlarmLogState::Failed;
  return AlarmLogAction::GiveUp;
}

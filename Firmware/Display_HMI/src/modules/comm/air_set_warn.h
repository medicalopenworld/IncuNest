#pragma once
// Aviso de consigna de aire por encima de 37 C (solo V19). Sin LVGL ni Arduino,
// para probarlo en host; el dibujo vive en UITask.cpp (update_labels).
//
// La consigna sigue llegando a ALARM_AIR_SETPOINT_MAX_C (39 C): esto no la
// limita, avisa. NO es el camino de override de 201.15.4.2.1 aa), que ademas
// pide un segundo corte a 40 C independiente del termostato, y la V19 no lo
// tiene. Decision de Pablo Sanchez, 2026-12-31 (docs/alarms_normative_analysis.md
// section 2.4).
#include <stdbool.h>

#define AIR_SET_WARN_C 37.0
// La consigna se acumula de 0,2 en 0,2 en coma flotante: 37,0 puede llegar
// como 37,0000001 y no es "por encima".
#define AIR_SET_WARN_EPS_C 0.05
#define AIR_SET_WARN_MIN_HW 19

// hwNum: el de CTRL,STATE (0 mientras no haya llegado). airControlOn: control
// de temperatura encendido y en modo aire.
bool air_set_warn_active(int hwNum, bool airControlOn, double setpointC);

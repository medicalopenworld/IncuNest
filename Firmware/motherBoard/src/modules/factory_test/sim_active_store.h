#pragma once
#include <stdbool.h>

// Ultimo ICCID de Onomondo que consta ACTIVADO, en NVS (NS_FTEST /
// KEY_FTEST_SIM_OK). Es lo que permite a SIM_ACT dar PASS sin volver a
// preguntar a la API (ver sim_act_policy.h). Solo lo escriben hechos que lo
// demuestran:
//  - la API de Onomondo contesta que la SIM esta activada, o la activa ahora;
//  - el modem abre una sesion de datos con esa SIM. Estar registrado en la red
//    (AT+CREG) NO vale: gprsConnect() exige ademas que la red acepte el
//    contexto PDP (AT+CIICR) y de una IP.
// Y lo borra la API si contesta que la SIM no esta activada.
//
// Limite: si alguien da de baja la SIM desde el portal despues, la placa no se
// entera hasta que un build con la clave vuelva a preguntar.

// Guarda `iccid`. No hace nada si no es de Onomondo o si ya es el guardado, asi
// que en la vida del equipo escribe en flash una vez por SIM.
void sim_active_remember(const char *iccid);

void sim_active_forget(void);

// true si consta activada justo esta SIM.
bool sim_active_is(const char *iccid);

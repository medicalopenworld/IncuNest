#pragma once

// La identidad de ThingsBoard (tb_identity.h) entre las tareas GPRS y WiFi:
// una sola instancia, con cerrojo y con la NVS detras (NS_GPRS, KEY_TOKEN /
// KEY_PROVISIONED). Es el unico sitio que escribe el token.

#include <Arduino.h>

#include "modules/comm/tb_identity.h"

// Arranque de cada transporte. Devuelve KEY_PROVISIONED y, si vale, el token de
// la NVS, que queda disponible tambien para el otro transporte.
bool tb_credentials_load(String &token);

// Si la placa ya tiene token (de la NVS o del otro transporte) lo copia y
// devuelve true. Barata: se puede llamar en cada vuelta.
bool tb_credentials_adopt(String &token);

// Token concedido por el servidor. Lo guarda en NVS si es el primero; si el
// otro transporte ya tenia uno, se conserva ese. `token` es el que hay que
// usar. false = no valido, no se ha guardado nada.
bool tb_credentials_store(const char *granted, String &token);

// Turno para pedir el alta; ver tb_identity.h.
bool tb_credentials_claim(TbLink link);
void tb_credentials_release(TbLink link);
bool tb_credentials_in_flight(TbLink link);

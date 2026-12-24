#pragma once

// Reinicio remoto de motherBoard + display (RPC `restart` de ThingsBoard, por
// 2G y por WiFi). La decision vive en modules/control/remote_restart_policy.*;
// aqui solo la parte que toca hardware y tareas.

#include "modules/control/remote_restart_policy.h"

// Aplica la guarda y, si pasa, arranca la secuencia en una tarea propia y
// vuelve enseguida: el callback del RPC tiene que volver para que el SDK
// publique la respuesta. Devuelve REMOTE_RESTART_OK o el motivo del rechazo
// (remote_restart_reason() da el texto). `transport` solo es para el log.
RemoteRestartVerdict remoteRestartRequest(const char *transport);

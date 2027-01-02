#include "ui/AlarmCenter.h"

#include <cstdio>
#include <cstring>
#include <ctime>

#include "CommTask.h"
#include "UITask.h"
#include "alarm_ids.h"
#include "alarm_policy.h"
#include "main.h"
#include "ui.h"
#include "ui/TelemetryHistory.h"
#include "ui/alarm_log_fetch.h"
#if LCD_PROBE
#include "modules/debug/lcd_probe.h"
#endif

extern ui_lang_t g_lang;
extern Alarm     alarmList[MAX_ALARMS];
extern bool      alarmActive;
extern bool      alarmsMuted;
// Definido en tasks/UITask.cpp. Es el unico camino de silencio del equipo.
extern void MuteAlarm_cb(lv_event_t *e);

namespace {

enum class Step {
  Closed,
  Showing,
  Detail,        // pop-up abierto con la descripcion ya puesta
  LoadingDetail, // pop-up abierto esperando CTRL,ALM_DESC
};

constexpr uint32_t RESP_TIMEOUT_MS = 2000;

Step     s_step = Step::Closed;
uint32_t s_deadlineMs = 0;
int      s_retries = 0;
AlarmLogFetch s_log; // lectura del registro que guarda la placa
uint8_t  s_detailId = 0;
uint32_t s_activeSig = 0;  // conjunto de alarmas activas
uint32_t s_viewSig = 0;    // todo lo que se pinta
// Instante hasta el que se espera la confirmacion de un SILENCIAR/REANUDAR. Si
// vence sin que cambie nada, se repinta igualmente para que el boton no se
// quede en "..." de por vida cuando la orden se pierde.
uint32_t s_silenceWaitUntilMs = 0;

AlarmHistoryMsg s_hist = {0, {}};

lv_obj_t *s_overlay = nullptr;
lv_obj_t *s_card = nullptr;
lv_obj_t *s_content = nullptr;
lv_obj_t *s_dlg = nullptr;      // pop-up de descripcion (hijo del overlay)
lv_obj_t *s_dlgBody = nullptr;  // etiqueta de la descripcion dentro del pop-up

// Marca de prioridad de 6.3.2.2.2. No es politica: es formatear el numero que
// manda la motherBoard en CTRL,ALM. La placa sigue siendo la dueña de decidir
// que prioridad tiene cada alarma; aqui solo se pinta.
const char *prioMark(uint8_t prio) {
  switch (prio) {
    case ALARM_PRIORITY_HIGH:   return "!!!";
    case ALARM_PRIORITY_MEDIUM: return "!!";
    default:                    return "!";
  }
}

const char *prioName(uint8_t prio) {
  switch (prio) {
    case ALARM_PRIORITY_HIGH:   return TR(STR_PRIO_HIGH);
    case ALARM_PRIORITY_MEDIUM: return TR(STR_PRIO_MEDIUM);
    default:                    return TR(STR_PRIO_LOW);
  }
}

// Colores de Tabla 2 (rojo/amarillo/cian), atenuados al tono pastel que usan
// las tarjetas del historial de bebes para que el texto oscuro siga legible.
// Aqui no parpadean: el parpadeo de la senal de 1 m lo hace el banner, y una
// lista entera parpadeando es justo lo que la norma llama fatiga de alarma.
lv_color_t cardFill(uint8_t prio) {
  switch (prio) {
    case ALARM_PRIORITY_HIGH:   return lv_color_hex(0xFFE0E4);
    case ALARM_PRIORITY_MEDIUM: return lv_color_hex(0xFFF0D6);
    default:                    return lv_color_hex(0xDFF3FF);
  }
}

lv_color_t cardBorder(uint8_t prio) {
  switch (prio) {
    case ALARM_PRIORITY_HIGH:   return lv_color_hex(0xD5283C);
    case ALARM_PRIORITY_MEDIUM: return lv_color_hex(0xC98A00);
    default:                    return lv_color_hex(0x2196C4);
  }
}

// epoch (UTC) -> "YYYY-MM-DD HH:MM" en HORA LOCAL, o "--" si no hay hora.
//
// Local y no UTC para no contradecir al reloj de la cabecera: la misma alarma
// fechada a dos horas distintas en dos pantallas del mismo equipo es peor que
// no tener reloj. El epoch guardado no cambia — sigue siendo UTC.
void fmtStamp(uint32_t epoch, char *out, size_t len) {
  if (epoch == 0) {
    snprintf(out, len, "--");
    return;
  }
  time_t t = (time_t)(HMI_HasLocalTime() ? HMI_ToLocal(epoch) : epoch);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  snprintf(out, len, "%04d-%02d-%02d %02d:%02d", tmv.tm_year + 1900,
           tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
}

void clearContent() {
  if (s_content) lv_obj_clean(s_content);
  // El pop-up cuelga de s_overlay, NO de s_content, asi que lv_obj_clean() no
  // lo toca: hay que borrarlo a mano. Limitarse a poner el puntero a nullptr
  // lo dejaria huerfano y vivo, y reaparecia flotando la siguiente vez que se
  // abriera el centro de alarmas.
  if (s_dlg) {
    lv_obj_del(s_dlg);
    s_dlg = nullptr;
  }
  s_dlgBody = nullptr;
}

lv_obj_t *makeTitle(const char *text) {
  lv_obj_t *lbl = lv_label_create(s_content);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(0x0B2E4F), 0);
  lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 6);
  return lbl;
}

lv_obj_t *makeBtn(lv_obj_t *parent, const char *text, lv_event_cb_t cb,
                  lv_color_t bg, void *userData = nullptr) {
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_style_bg_color(btn, bg, LV_PART_MAIN);
  lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
  lv_obj_t *lbl = lv_label_create(btn);
  lv_label_set_text(lbl, text);
  lv_obj_center(lbl);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, userData);
  return btn;
}

// Icono de AUDIO PAUSED: campana con X discontinua.
//
// Es el simbolo IEC 60417-5576 al que remite la Tabla 5 de 60601-1-8, con la
// variante de trazo discontinuo que el propio texto describe para los estados
// TEMPORIZADOS ("in the event of ALARM PAUSED or AUDIO PAUSED, the X becomes a
// dashed-X where the dashed-X means limited duration"). La X continua queda
// reservada a AUDIO OFF, que este equipo no ofrece.
//
// Es la LAMINA de la norma, no un dibujo aproximado: se convierte desde
// assets_src/IEC 60417-5576-2.png a una mascara de 1 bit. Antes se dibujaba a mano
// con la campana de la fuente y dos lv_line discontinuas, con la salvedad
// anotada de que las proporciones no estaban contrastadas contra el documento.
// Ya lo estan.
lv_obj_t *makeAudioPausedIcon(lv_obj_t *parent, lv_color_t color) {
  lv_obj_t *img = lv_img_create(parent);
  lv_img_set_src(img, &ui_img_audio_paused_sym);
  // A TAMAÑO NATIVO: ni lv_obj_set_size() ni lv_img_set_zoom().
  //
  // Estaba escalado de 48 a 28 px con zoom, y no se veia. El motivo es que
  // lv_img transforma alrededor de un PIVOTE que por defecto es el centro de
  // la imagen FUENTE (24,24); con el objeto forzado a 28x28, ese punto cae
  // casi en su esquina y la imagen escalada se dibujaba fuera de su propia
  // caja, donde el recorte se la comia. El icono existia y estaba bien
  // coloreado: simplemente se pintaba donde no se ve.
  //
  // Reducir la lamina a 32 px tampoco vale: las aspas DISCONTINUAS son trazos
  // finos y al bajar de 48 se rompen hasta confundirse con la X continua, que
  // significa justo lo contrario (AUDIO OFF). 48 px es el tamaño al que el
  // simbolo sigue siendo legible.
  // ALPHA_1BIT solo lleva forma: el color sale del estilo, que es lo que
  // permite tenirlo con el de la prioridad de la fila.
  lv_obj_set_style_img_recolor(img, color, 0);
  lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
  return img;
}

// El color de texto explicito es imprescindible: lv_btn pinta su etiqueta en
// blanco por defecto y sobre el relleno claro de la tarjeta quedaria invisible
// (mismo motivo que en BabyHistory.cpp).
lv_obj_t *makeCardLabel(lv_obj_t *card, const char *text, lv_coord_t width) {
  lv_obj_t *lbl = lv_label_create(card);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_color(lbl, lv_color_hex(0x0B2E4F), 0);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, 0);
  lv_obj_set_width(lbl, width);
  lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
  lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 6, 0);
  return lbl;
}

void showList();
void openDetail(uint8_t id, const char *title, const char *desc);

// Huellas para detectar "ha cambiado algo": no se guardan ni se transmiten.
//
// Solo el CONJUNTO de alarmas activas. Cuando esto cambia, el registro que
// guarda la placa ya no es el que tenemos en s_hist y hay que volver a
// pedirlo: una alarma que se resuelve con el centro abierto tiene que bajar
// sola de "Activas" a "Registro".
uint32_t activeIdSignature() {
  uint32_t sig = 1u;
  for (int i = 0; i < MAX_ALARMS; i++) {
    if (alarmList[i].state) {
      sig = sig * 31u + (uint32_t)alarmList[i].id + 1u;
    }
  }
  return sig;
}

// Todo lo que se ve. Ademas del conjunto activo incluye el bitmask de
// silenciadas, que es lo que hace que al pulsar SILENCIAR/REANUDAR la fila se
// repinte en cuanto la placa confirma, y que la caducidad de los 10 min
// devuelva el boton a SILENCIAR sin salir y volver a entrar.
uint32_t viewSignature() {
  // Se ENCADENA, no se hace XOR.
  //
  // Antes era `activeIdSignature() ^ silencedBitmask ^ (alarmsMuted ? 0x8000
  // : 0)` y tenia una colision real: con una sola alarma activa de id N la
  // firma vale 32+N, y al silenciarla se le hacia XOR con (1<<N) y con
  // 0x8000, que se cancelan exactamente cuando N = 15 — o sea
  // ALARM_SKIN_SENSOR_FAULT_AIR_MODE, precisamente la que se provoca
  // desenchufando la sonda. La firma no cambiaba y la lista no se repintaba.
  //
  // Mezclar por multiplicacion en vez de por XOR hace que dos campos
  // distintos no puedan anularse entre si.
  uint32_t sig = activeIdSignature();
  sig = sig * 31u + ctrl_state_msg.silencedBitmask;
  sig = sig * 31u + (alarmsMuted ? 1u : 0u);
  // El boton TENDENCIA se apaga con el enlace caido (y con una alarma activa,
  // que ya entra por activeIdSignature): sin esto la lista no se reconstruia al
  // perder o recuperar el enlace y el boton quedaba en el estado equivocado.
  sig = sig * 31u + (Display_IsBoardLinkLost() ? 1u : 0u);
  return sig;
}

void onRowSilenceTap(lv_event_t *e);
void onRowResetTap(lv_event_t *e);

void closeScreen() {
  if (s_overlay) lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
  clearContent();
  s_step = Step::Closed;
}

void onCloseClicked(lv_event_t *) { closeScreen(); }

// Prueba de funcionamiento de las senales de alarma (60601-2-19 201.12.3.105).
//
// Vive AQUI y no en ajustes, que es donde estuvo primero. El centro de alarmas
// es donde el operador ya esta cuando piensa en alarmas, se llega en un toque
// desde el icono de la barra y esta disponible en cualquier momento — que es
// lo que la clausula pide de un medio "for the OPERATOR". La alternativa que
// se descarto, un gesto oculto durante el arranque, obligaria a apagar la
// incubadora para comprobar las alarmas, con el bebe dentro.
void onAlarmTestClicked(lv_event_t *) {
  // La placa rechaza la prueba si hay cualquier condicion señalizando, y solo
  // lo dejaba en un log: se pulsaba, no pasaba nada y no habia forma de saber
  // por que. Se comprueba aqui para poder explicarlo.
  //
  // alarmBitmask de CTRL,STATE y no alarmList[]: el bitmask es el estado
  // AUTORITATIVO de la placa. La lista local se rellena con los CTRL,ALM que
  // hayan llegado y puede no tener una condicion declarada antes de que el
  // display estuviera escuchando — el autotest de arranque, por ejemplo.
  if (ctrl_state_msg.alarmBitmask != 0 &&
      ctrl_state_msg.alarmBitmask != (uint32_t)-1) {
    UI_ShowToast(TR(STR_ALARM_ACTIVE_NO_TEST), 4000);
    return;
  }
  Communication_SendAlarmTest();
  UI_ShowToast(TR(STR_TESTING_ALARM_SIGNALS), 3000);
}

// Entrada a la tendencia (hmi-trend). El boton de graficos de Main esta oculto
// y el heading no tiene hueco; el centro de alarmas es donde el operador ya
// piensa en alarmas, y las marcas de la tendencia son justo esas alarmas. La
// tendencia se abre ENCIMA (este panel queda debajo): al cerrarla, o cuando
// cede la pantalla por una alarma, se aterriza aqui.
void onTrendClicked(lv_event_t *) { TelemetryHistory_Open(); }

void onMuteClicked(lv_event_t *) {
  // Se delega en MuteAlarm_cb() en vez de repetir aqui la secuencia
  // (alarmsMuted + hmi_msg.muteAlarm + shouldSendData + AlarmSound_Update).
  // Duplicarla seria una segunda fuente de verdad del silencio esperando a
  // desincronizarse, y silenciar es el unico control con el que el operador
  // puede callar una alarma (IEC 60601-1-8 6.10): tiene que haber un solo
  // camino y que ese este probado.
  MuteAlarm_cb(nullptr);
  UI_ShowToast(TR(STR_ALARM_SILENCED), 2500);
  // La lista NO se reconstruye aqui a proposito: hacerlo destruiria, desde
  // dentro de su propio callback, el boton que acaba de recibir el toque.
  // alarmsMuted entra en la firma, asi que AlarmCenter_Poll() la reconstruye
  // en la siguiente pasada, ya fuera del despacho del evento.
}

void requestHistory() {
  Communication_SendAlarmHistoryReq();
  alarm_log_asked(&s_log, millis());
#if LCD_PROBE
  lcd_probe_t_event('Q', 0, 0);
#endif
}

// ---- Payloads de las tarjetas (estaticos: LVGL exige que el user_data
// sobreviva a la pantalla) ----
struct Row {
  uint8_t id;
  uint8_t priority;
  bool    active;    // true = alarma en curso, descripcion ya disponible aqui
  bool    silenced;  // AUDIO PAUSED, tal como lo reporta la placa
  bool    latched;   // sigue avisando pero su condicion ya se fue: admite reset
  char    title[ALARM_TITLE_MAX_CHARS + 1];
  char    desc[ALARM_DESC_MAX_CHARS + 1];
};
Row s_activeRows[MAX_ALARMS];
Row s_histRows[10];

void onRowSilenceTap(lv_event_t *e) {
  auto *r = (Row *)lv_event_get_user_data(e);
  if (!r) return;
  // Se manda el comando y se deja que la placa conteste. No se pinta el estado
  // NUEVO adivinado: la duena del AUDIO PAUSED es la maquina de alarmas, que
  // ademas lo caduca sola a los 10 min, y una version local se desincroniza en
  // cuanto caduque.
  //
  // El acuse de recibo es SOLO apagar el boton, sin cambiarle el texto.
  //
  // Antes ponia "..." mientras esperaba, y confundia: el texto dejaba de
  // decir el estado y, si la confirmacion tardaba, se veia volver a
  // SILENCIAR como si la pulsacion se hubiera perdido. La etiqueta es lo
  // unico que le dice al operador si la alarma esta callada o no, y una
  // etiqueta que a ratos no significa nada es peor que una que tarda.
  //
  // Ahora la etiqueta SIEMPRE refleja el estado real que reporta la placa, y
  // el "estoy en ello" se comunica por otro canal: el boton apagado. El
  // chasquido ya confirmo la pulsacion en el momento del toque.
  Communication_SendAlarmSilence(r->id, !r->silenced);
  s_silenceWaitUntilMs = millis() + RESP_TIMEOUT_MS;

  lv_obj_t *btn = lv_event_get_target(e);
  if (btn) {
    lv_obj_add_state(btn, LV_STATE_DISABLED);
  }
  // El repintado de verdad llega por la firma en AlarmCenter_Poll(): ese rodeo
  // es lo que evita destruir este boton desde dentro de su propio callback.
}

// Reconocer (reset manual) una alarma ENCLAVADA.
//
// Mismo trato que el silencio y por los mismos motivos: se manda el comando,
// se apaga el boton como acuse, y el repintado llega por la firma de
// AlarmCenter_Poll() cuando la placa conteste. Aqui no se adivina el
// resultado, porque la placa PUEDE RECHAZARLO —alarm_machine_reset() se niega
// si la condicion sigue presente— y pintar la fila como reconocida cuando no
// lo esta seria decirle al operador que un aviso vivo se ha ido.
void onRowResetTap(lv_event_t *e) {
  auto *r = (Row *)lv_event_get_user_data(e);
  if (!r) return;
  Communication_SendAlarmReset(r->id);
  s_silenceWaitUntilMs = millis() + RESP_TIMEOUT_MS;
  lv_obj_t *btn = lv_event_get_target(e);
  if (btn) {
    lv_obj_add_state(btn, LV_STATE_DISABLED);
  }
}

void onRowTap(lv_event_t *e) {
  auto *r = (Row *)lv_event_get_user_data(e);
  if (!r) return;
  if (r->active) {
    // La alarma esta sonando ahora: CTRL,ALM ya trajo su descripcion, asi que
    // el pop-up abre instantaneo y sin depender de que la placa responda.
    openDetail(r->id, r->title, r->desc);
  } else {
    // Entrada del registro: la descripcion no viaja en CTRL,ALM_HISTORY (no
    // cabe), se pide a la placa.
    s_detailId = r->id;
    openDetail(r->id, r->title,
               TR(STR_LOADING));
    Communication_SendAlarmDescReq(r->id);
    s_step = Step::LoadingDetail;
    s_deadlineMs = millis() + RESP_TIMEOUT_MS;
    s_retries = 0;
  }
}

void showList() {
  clearContent();
  makeTitle(TR(STR_ALARMS));

  lv_obj_t *close =
      makeBtn(s_content, "X", onCloseClicked, lv_color_hex(0xAA3333));
  lv_obj_set_size(close, 44, 44);
  lv_obj_align(close, LV_ALIGN_TOP_RIGHT, 0, 0);

  // El hueco de la izquierda de la cabecera lo ocupa la prueba de
  // funcionamiento (201.12.3.105). Estuvo en ajustes y se movio aqui: es
  // donde el operador ya esta cuando piensa en alarmas.
  lv_obj_t *test = makeBtn(s_content,
                           TR(STR_TEST_UC),
                           onAlarmTestClicked, lv_color_hex(0x0075EE));
  lv_obj_set_size(test, 130, 44);
  lv_obj_align(test, LV_ALIGN_TOP_LEFT, 0, 0);

  // A la derecha de PROBAR, antes del titulo centrado (120 px: el titulo mas
  // largo, "Alarmas"/"Alarmes", empieza hacia x=277). La tendencia cede la
  // pantalla a cualquier alarma activa (mustYield en TelemetryHistory.cpp),
  // asi que con una en curso el boton se ve apagado en vez de no hacer nada.
  // La lista se reconstruye al cambiar el conjunto de alarmas (firma), asi que
  // el estado se refresca solo.
  lv_obj_t *trend = makeBtn(s_content, TR(STR_TREND_UC), onTrendClicked,
                            lv_color_hex(0x0075EE));
  lv_obj_set_size(trend, 120, 44);
  lv_obj_align(trend, LV_ALIGN_TOP_LEFT, 138, 0);
  if (UI_IsAnyAlarmActive() || Display_IsBoardLinkLost())
    lv_obj_add_state(trend, LV_STATE_DISABLED);

  // AQUI NO HAY BOTON GLOBAL DE SILENCIO, y es deliberado.
  //
  // Hubo uno en la cabecera ademas del de cada fila. Sobraba por dos motivos.
  // El de fondo: silenciaba todas las condiciones activas de golpe sin decir
  // cuales, que es justo lo que 6.8.1 obliga a que el operador pueda
  // determinar. El practico: creaba un segundo camino hacia el mismo estado
  // —uno por hmi_msg.muteAlarm y otro por HMI,ALM_SILENCE— y dos caminos hacia
  // el unico control que calla una alarma es exactamente la clase de duplicado
  // que este proyecto ya ha pagado antes.
  //
  // El silencio se pide fila a fila, mas abajo.

  lv_obj_t *body = lv_obj_create(s_content);
  lv_obj_remove_style_all(body);
  lv_obj_set_size(body, 620, 340);
  lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 44);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(body, 8, 0);

  // --- Activas ---
  lv_obj_t *secA = lv_label_create(body);
  lv_label_set_text(secA, TR(STR_ACTIVE_F));
  lv_obj_set_style_text_font(secA, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(secA, lv_color_hex(0x0B2E4F), 0);

  int nActive = 0;
  for (int i = 0; i < MAX_ALARMS && nActive < MAX_ALARMS; i++) {
    if (!alarmList[i].state) continue;

    Row &r = s_activeRows[nActive++];
    r.id = (uint8_t)alarmList[i].id;
    r.priority = alarmList[i].priority;
    r.active = true;
    r.silenced = (ctrl_state_msg.silencedBitmask & (1u << r.id)) != 0;
    r.latched = (ctrl_state_msg.latchedBitmask & (1u << r.id)) != 0;
    snprintf(r.title, sizeof(r.title), "%s", alarmList[i].type);
    snprintf(r.desc, sizeof(r.desc), "%s", alarmList[i].description);

    lv_obj_t *card = lv_btn_create(body);
    lv_obj_set_size(card, 600, 76);
    lv_obj_set_style_bg_color(card, cardFill(r.priority), LV_PART_MAIN);
    lv_obj_set_style_border_color(card, cardBorder(r.priority), LV_PART_MAIN);
    lv_obj_set_style_border_width(card, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(card, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xBBD9F7),
                              LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(card, onRowTap, LV_EVENT_CLICKED, &r);

    // La CUENTA ATRAS no va en la fila, va junto al icono de la esquina.
    //
    // Meterla aqui obligaria a reconstruir las tarjetas cada segundo para que
    // el numero avanzara, y eso se come el toque del operador a media
    // pulsacion; dejarla sin refrescar seria peor, un numero congelado que
    // miente. La fila dice el ESTADO, que no cambia durante la pausa, y el
    // tiempo lo lleva la esquina, que es ademas donde la norma lo quiere
    // ("adjoining the icon", racional de 6.8.5).
    char buf[192];
    snprintf(buf, sizeof(buf), "%s %s\n%s  -  %s", prioMark(r.priority),
             r.title, prioName(r.priority),
             r.silenced ? TR(STR_AUDIO_PAUSED)
                        : TR(STR_ONGOING));
    // 600 de tarjeta - 190 de boton - 34 del icono: deja sitio a ambos.
    makeCardLabel(card, buf, 366);

    // 6.8.1 pide que el operador pueda determinar QUE condiciones estan
    // inactivadas, y 201.12.3.104 que la alarma silenciada mantenga
    // indicacion visual. El icono va por fila, no en un rincon global, que es
    // la unica forma de distinguir cual de varias esta callada.
    if (r.silenced) {
      lv_obj_t *icon = makeAudioPausedIcon(card, cardBorder(r.priority));
      // 48 px de icono: se corre a la izquierda del boton (190 + 4 de margen).
      lv_obj_align(icon, LV_ALIGN_RIGHT_MID, -200, 0);
    }

    // 6.8.4: "means to terminate any ALARM SIGNAL inactivation state". El
    // mismo control silencia y cancela el silencio, condicion a condicion.
    //
    // Salvo el corte de red, que no se puede silenciar: 201.12.3.103 exige
    // 10 min de aviso y la pausa dura justo eso. El boton sale igualmente,
    // desactivado y diciendo por que: quitarlo dejaria al operador pulsando
    // en el vacio sin entender que pasa. Quien lo impide de verdad es la
    // placa (alarm_machine_silence); esto solo lo explica.
    // UNA fila, UN boton, y cual sea depende de que le hace falta a ESA
    // condicion ahora mismo.
    //
    // Si la alarma esta ENCLAVADA su condicion ya se ha ido —el corte termico
    // rearma solo en cuanto baja la temperatura—, asi que silenciarla no tiene
    // sentido: lo unico que queda por hacer es reconocerla, que es el "reset
    // manual" que pide 201.15.4.2.1 aa)/bb) y que hasta ahora NO EXISTIA en
    // ninguna parte del firmware (la unica salida era reiniciar la placa).
    // Para el resto de condiciones, que siguen vivas, el boton es el de
    // silencio de siempre.
    //
    // Meter los dos a la vez no cabe —la tarjeta son 600 px con icono y
    // etiqueta— y ademas invitaria a silenciar algo que ya no esta sonando por
    // su causa.
    const bool canSilence = alarm_is_silenceable((AlarmId)r.id);
    lv_obj_t *btn;
    if (r.latched) {
      btn = makeBtn(card, TR(STR_ACK_RESET_UC), onRowResetTap,
                    lv_color_hex(0x0075EE), &r);
    } else {
      btn = makeBtn(
          card,
          !canSilence ? TR(STR_CANNOT_SILENCE)
          : r.silenced ? TR(STR_RESUME_UC)
                       : TR(STR_SILENCE_UC), onRowSilenceTap,
          !canSilence  ? lv_color_hex(0x9E9E9E)
          : r.silenced ? lv_color_hex(0x2E7D32)
                       : lv_color_hex(0xE08800),
          &r);
    }
    lv_obj_set_size(btn, 190, 52);
    lv_obj_align(btn, LV_ALIGN_RIGHT_MID, -4, 0);
    if (!r.latched && !canSilence) {
      lv_obj_add_state(btn, LV_STATE_DISABLED);
    }
  }

  if (nActive == 0) {
    lv_obj_t *none = lv_label_create(body);
    lv_label_set_text(none, TR(STR_NO_ACTIVE_ALARMS));
    lv_obj_set_style_text_color(none, lv_color_hex(0x0B2E4F), 0);
  }

  // --- Registro (IEC 60601-1-8 6.12.2) ---
  lv_obj_t *secH = lv_label_create(body);
  char hdr[64];
  // Sin respuesta de la placa no se pone "(0)": no se sabe cuantas hay.
  if (s_hist.count == 0 && s_log.state != AlarmLogState::Read)
    snprintf(hdr, sizeof(hdr), "%s", TR(STR_LOG));
  else
    snprintf(hdr, sizeof(hdr), "%s (%d)", TR(STR_LOG), s_hist.count);
  lv_label_set_text(secH, hdr);
  lv_obj_set_style_text_font(secH, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(secH, lv_color_hex(0x0B2E4F), 0);

  if (s_hist.count == 0) {
    lv_obj_t *none = lv_label_create(body);
    lv_label_set_text(none, s_log.state == AlarmLogState::Reading
                                ? TR(STR_LOADING)
                            : s_log.state == AlarmLogState::Failed
                                ? TR(STR_COULD_NOT_READ_LOG)
                                : TR(STR_NO_ALARMS_RECORDED));
    lv_obj_set_style_text_color(none, lv_color_hex(0x0B2E4F), 0);
  }

  for (int i = 0; i < s_hist.count && i < 10; i++) {
    const AlarmHistoryItem &it = s_hist.items[i];
    Row &r = s_histRows[i];
    r.id = it.id;
    r.priority = it.priority;
    r.active = false;
    r.silenced = false;  // una entrada del registro ya no señaliza nada
    snprintf(r.title, sizeof(r.title), "%s", it.title);
    r.desc[0] = '\0';

    lv_obj_t *card = lv_btn_create(body);
    lv_obj_set_size(card, 600, 76);
    // Resuelta -> verde; sin resolver -> el tono plano del historial de bebes.
    // El verde no es decoracion: es la respuesta a la unica pregunta que se le
    // hace al registro de un vistazo, "esto sigue pasando o ya paso". El
    // borde mantiene el color de PRIORIDAD, que es lo que la senal de alarma
    // codifica por norma y no debe reescribirse aqui.
    lv_obj_set_style_bg_color(
        card, lv_color_hex(it.resolved ? 0xDFF5E1 : 0xEDF3F9), LV_PART_MAIN);
    lv_obj_set_style_border_color(
        card, it.resolved ? lv_color_hex(0x2E7D32) : cardBorder(r.priority),
        LV_PART_MAIN);
    lv_obj_set_style_border_width(card, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(card, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xBBD9F7),
                              LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(card, onRowTap, LV_EVENT_CLICKED, &r);

    char raised[24];
    fmtStamp(it.raisedEpoch, raised, sizeof(raised));
    char buf[192];
    if (!it.resolved) {
      snprintf(buf, sizeof(buf), "%s %s\n%s  -  %s", prioMark(r.priority),
               r.title, raised, TR(STR_UNRESOLVED));
    } else {
      // Resuelta con hora conocida: inicio -> fin. Resuelta pero sin reloj
      // sincronizado: se dice que se resolvio y no se inventa una hora.
      char cleared[24];
      fmtStamp(it.clearedEpoch, cleared, sizeof(cleared));
      snprintf(buf, sizeof(buf), "%s %s\n%s  ->  %s", prioMark(r.priority),
               r.title, raised,
               it.clearedEpoch ? cleared
                               : TR(STR_RESOLVED));
    }
    makeCardLabel(card, buf, 580);
  }

  s_activeSig = activeIdSignature();
  s_viewSig = viewSignature();
  s_step = Step::Showing;
}

// ---------------- Pop-up de descripcion ----------------

void onDetailClose(lv_event_t *) {
  if (s_dlg) {
    lv_obj_del(s_dlg);
    s_dlg = nullptr;
    s_dlgBody = nullptr;
  }
  s_step = Step::Showing;
}

void openDetail(uint8_t id, const char *title, const char *desc) {
  (void)id;
  if (s_dlg) {
    lv_obj_del(s_dlg);
    s_dlg = nullptr;
    s_dlgBody = nullptr;
  }

  s_dlg = lv_obj_create(s_overlay);
  lv_obj_set_size(s_dlg, 520, 320);
  lv_obj_center(s_dlg);
  lv_obj_set_style_radius(s_dlg, 12, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_dlg, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_clear_flag(s_dlg, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_move_foreground(s_dlg);
  // Flex en columna en vez de offsets a mano: es lo que evita que el boton de
  // cerrar acabe solapando el texto cuando la descripcion ocupa varias lineas
  // (mismo fallo ya corregido en el dialogo de alta de BabyHistory.cpp).
  lv_obj_set_style_pad_all(s_dlg, 14, LV_PART_MAIN);
  lv_obj_set_flex_flow(s_dlg, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_dlg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(s_dlg, 10, LV_PART_MAIN);

  lv_obj_t *t = lv_label_create(s_dlg);
  lv_label_set_text(t, title);
  lv_obj_set_style_text_font(t, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(0x0B2E4F), 0);
  lv_obj_set_width(t, 480);
  lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);

  s_dlgBody = lv_label_create(s_dlg);
  lv_label_set_text(s_dlgBody, desc);
  lv_obj_set_style_text_font(s_dlgBody, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(s_dlgBody, lv_color_hex(0x0B2E4F), 0);
  lv_obj_set_width(s_dlgBody, 480);
  lv_obj_set_height(s_dlgBody, 170);
  lv_label_set_long_mode(s_dlgBody, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_dlgBody, LV_TEXT_ALIGN_CENTER, 0);

  lv_obj_t *ok = makeBtn(s_dlg, TR(STR_CLOSE_UC),
                         onDetailClose, lv_color_hex(0x0075EE));
  lv_obj_set_size(ok, 160, 44);

  s_step = Step::Detail;
}

}  // namespace

void AlarmCenter_Init(void) {
  // lv_layer_top() y no una pantalla: asi el centro de alarmas se abre igual
  // desde la principal, desde el bloqueo o desde cualquier menu, sin depender
  // de que cada pantalla lo tenga instanciado.
  s_overlay = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_overlay);
  lv_obj_set_size(s_overlay, DISPLAY_WIDTH, DISPLAY_HEIGHT);
  lv_obj_set_pos(s_overlay, 0, 0);
  lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x000000), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_overlay, LV_OPA_70, LV_PART_MAIN);
  lv_obj_set_style_border_width(s_overlay, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(s_overlay, 0, LV_PART_MAIN);
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);

  s_card = lv_obj_create(s_overlay);
  lv_obj_set_size(s_card, 660, 430);
  lv_obj_center(s_card);
  lv_obj_set_style_radius(s_card, 12, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_card, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_clear_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);

  s_content = lv_obj_create(s_card);
  lv_obj_remove_style_all(s_content);
  lv_obj_set_size(s_content, 640, 410);
  lv_obj_center(s_content);
  lv_obj_clear_flag(s_content, LV_OBJ_FLAG_SCROLLABLE);
}

void AlarmCenter_Open(void) {
  if (!s_overlay || s_step != Step::Closed) return;
  s_hist.count = 0;
  // Una respuesta que llego con el centro ya cerrado no es la de ahora.
  g_pendingAlarmHistory = false;

  // Las alarmas activas ya estan en alarmList: se ensenan desde el primer
  // momento y solo el registro espera a la placa (~0,5 s). Antes se pintaba
  // una tarjeta vacia y luego todo otra vez, y se veia como un parpadeo.
  requestHistory();
  showList();

  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_overlay);
}

void AlarmCenter_Close(void) { closeScreen(); }

bool AlarmCenter_IsOpen(void) { return s_step != Step::Closed; }

void AlarmCenter_Poll(void) {
  if (s_step == Step::Closed) return;

  switch (s_step) {
    case Step::LoadingDetail:
      if (g_pendingAlarmDesc) {
        g_pendingAlarmDesc = false;
        if (g_alarmDesc.id == s_detailId && s_dlgBody) {
          lv_label_set_text(s_dlgBody, g_alarmDesc.desc);
          s_step = Step::Detail;
        }
        // Si el id no cuadra es una respuesta a una peticion anterior: se
        // ignora y se sigue esperando hasta el timeout, en vez de pintar la
        // descripcion de otra alarma.
      } else if (millis() > s_deadlineMs) {
        if (s_retries == 0) {
          s_retries++;
          Communication_SendAlarmDescReq(s_detailId);
          s_deadlineMs = millis() + RESP_TIMEOUT_MS;
        } else if (s_dlgBody) {
          lv_label_set_text(s_dlgBody,
                            TR(STR_DESC_UNAVAILABLE));
          s_step = Step::Detail;
        }
      }
      break;

    case Step::Showing: {
      // Registro recien llegado (pedido al abrir, o tras resolverse algo).
      if (g_pendingAlarmHistory) {
        g_pendingAlarmHistory = false;
        s_hist = g_alarmHistory;
        alarm_log_received(&s_log);
#if LCD_PROBE
        lcd_probe_t_event('A', s_hist.count, s_log.retried);
#endif
        showList();
        break;
      }
      const AlarmLogAction act = alarm_log_tick(&s_log, millis());
#if LCD_PROBE
      if (act != AlarmLogAction::None)
        lcd_probe_t_event(act == AlarmLogAction::GiveUp ? 'Z' : 'K', 0, 0);
#endif
      if (act == AlarmLogAction::AskAgain) {
        Communication_SendAlarmHistoryReq();
      } else if (act == AlarmLogAction::GiveUp) {
        // Lo que hubiera de antes ya no vale: podria dar por "sin resolver"
        // una alarma que se ha ido.
        s_hist.count = 0;
        UI_ShowToast(TR(STR_COULD_NOT_READ_LOG), 3000);
        showList();
        break;
      }

      // La lista se construye una sola vez, asi que sin esto una alarma que
      // salta o se resuelve con el centro abierto no se movería hasta cerrar
      // y volver a entrar. Se compara una firma en vez de reconstruir en cada
      // pasada, que destruiria y recrearia las tarjetas 30 veces por segundo
      // y se comeria el toque del operador a media pulsacion.
      // La orden de silencio se perdio o la placa no la atendio: se repinta
      // para devolver el boton a su estado real en vez de dejarlo en "...".
      if (s_silenceWaitUntilMs &&
          (int32_t)(millis() - s_silenceWaitUntilMs) >= 0) {
        s_silenceWaitUntilMs = 0;
        showList();
        break;
      }

      const uint32_t sig = viewSignature();
      if (sig != s_viewSig) {
        s_viewSig = sig;
        s_silenceWaitUntilMs = 0;  // la placa ha contestado
        // Si lo que cambio es el CONJUNTO de alarmas activas, el registro que
        // tenemos se ha quedado viejo: la que acaba de resolverse ya lleva
        // hora de fin en la placa, y una nueva ni siquiera esta en s_hist.
        // Se vuelve a pedir y la respuesta entra por la rama de arriba; la
        // lista se repinta ya con lo que hay para no dejar la pantalla
        // congelada mientras llega.
        const uint32_t aSig = activeIdSignature();
        if (aSig != s_activeSig) {
          s_activeSig = aSig;
          requestHistory();
        }
        showList();
      }
      break;
    }

    default:
      break;  // Detail es puramente reactivo al toque
  }
}

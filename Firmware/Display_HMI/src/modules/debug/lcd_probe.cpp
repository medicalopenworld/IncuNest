#include "modules/debug/lcd_probe.h"

#if LCD_PROBE
#include <Arduino.h>
#include <string.h>

#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_interface.h"
#include "esp_pm.h"
#include "esp_private/gdma.h"
#include "esp_private/gdma_link.h"
#include "hal/lcd_hal.h"
#include "lvgl.h"
#include "esp_timer.h"

namespace {
constexpr int kRing = 2048;  // lecturas del framebuffer (~2 s)
constexpr int kStrips = 128; // tiras por repintado
constexpr int kFlashRing = 64;
constexpr int kStaleRing = 64;
constexpr int kTearRing = 32;
// Un hueco normal es 1 bounce (24 lineas a 20 MHz = 0,98 ms) mas, una vez por
// fotograma, el vblank (0,82 ms). Por encima de esto el DMA ha repetido datos.
constexpr uint32_t kStaleUs = 2800;

// Cabecera de esp_rgb_panel_t (IDF 5.3.2, esp_lcd_panel_rgb.c) hasta los bounce
// buffers: es privada y hace falta para leer lo que se envia.
struct PanelHead {
  esp_lcd_panel_t base;
  int panel_id;
  lcd_hal_context_t hal;
  size_t data_width, fb_bpp, num_fbs, out_bpp, dma_burst;
  int disp_gpio;
  intr_handle_t intr;
  esp_pm_lock_handle_t pm_lock;
  size_t num_dma_nodes;
  gdma_channel_handle_t dma_chan;
  gdma_link_list_handle_t fb_links[3], bb_link, restart_link;
  uint8_t *fbs[3];
  uint8_t *bounce[2];
  size_t fb_size, bb_size;
};
struct Fill {
  uint32_t t;
  uint16_t frame;
  uint8_t chunk;
  uint8_t fb;
};
struct Strip {
  uint32_t t;
  int16_t y1, y2;
  uint8_t fb;
};
struct FlashOp {
  uint32_t t0, t1, len;
  char kind;
  char task[12];
};
struct Stale {
  uint32_t t0, t1;
};
struct Tear {
  uint32_t t, durUs, changedPx, areaPx;
  int16_t y1, y2;
  uint8_t strips, torn;
};

Fill *s_fill = nullptr;
volatile uint32_t s_fillN = 0;
volatile uint16_t s_frame = 0;
volatile int s_pos = 2;
volatile int s_eofs = 0;
volatile bool s_restart = false;
volatile uint32_t s_lastEof = 0;
int s_lines = 24, s_chunks = 20;

volatile uint32_t s_hist[5]; // <1.2 <2 <2.8 <10 >=10 ms
volatile uint32_t s_shifted = 0;
Stale s_stale[kStaleRing];
volatile uint32_t s_staleN = 0;
uint32_t s_staleLogged = 0;

FlashOp s_flash[kFlashRing];
volatile uint32_t s_flashN = 0;
portMUX_TYPE s_flashMux = portMUX_INITIALIZER_UNLOCKED;

Strip s_strip[kStrips];
int s_stripN = 0;
uint32_t s_changed = 0, s_area = 0, s_t0 = 0;
Tear s_tear[kTearRing];
uint32_t s_tearN = 0, s_tearLogged = 0;
uint32_t s_refr = 0, s_refrChanged = 0, s_refrTorn = 0, s_tornFrames = 0;
uint64_t s_areaSum = 0, s_changedSum = 0;

volatile uint8_t s_curFb = 0, s_readFb = 0;
volatile uint32_t s_writesLive = 0;
volatile bool s_pat = false;
volatile uint32_t s_patFrames = 0, s_patMixed = 0;
int s_patColor = -1;
bool s_patMix = false, s_patSkip = true;
uint32_t s_patUntil = 0, s_patNext = 0;
lv_obj_t *s_patObj = nullptr;

gdma_event_callback_t s_origEof = nullptr;

inline uint32_t IRAM_ATTR now32() { return (uint32_t)esp_timer_get_time(); }

inline void IRAM_ATTR addFill(uint32_t t, int chunk) {
  if (chunk == 0) s_frame = s_frame + 1;
  if (s_fill) s_fill[s_fillN % kRing] = {t, s_frame, (uint8_t)chunk, s_readFb};
  s_fillN = s_fillN + 1;
}

bool IRAM_ATTR eofWrap(gdma_channel_handle_t ch, gdma_event_data_t *ev,
                       void *u) {
  const uint32_t t = now32();
  const uint32_t gap = t - s_lastEof;
  if (s_lastEof) {
    const int b = gap < 1200       ? 0
                  : gap < 2000     ? 1
                  : gap < kStaleUs ? 2
                  : gap < 10000    ? 3
                                   : 4;
    s_hist[b] = s_hist[b] + 1;
    if (gap >= kStaleUs) {
      s_stale[s_staleN % kStaleRing] = {s_lastEof, t};
      s_staleN = s_staleN + 1;
    }
  }
  s_lastEof = t;
  s_eofs = s_eofs + 1;
  const int chunk = s_pos;
  addFill(t, chunk);
  s_pos = (s_pos + 1) % s_chunks;
  const int bb = (s_eofs - 1) % 2;
  const bool y = s_origEof(ch, ev, u);
  if (s_pat) {
    const PanelHead *p = (const PanelHead *)u;
    const uint16_t *px = (const uint16_t *)p->bounce[bb];
    const int last = p->bb_size / 2 - 1;
    if (chunk == 0) {
      if (!s_patSkip) {
        s_patFrames = s_patFrames + 1;
        if (s_patMix) s_patMixed = s_patMixed + 1;
      }
      s_patSkip = false;
      s_patMix = false;
      s_patColor = px[0];
    }
    if (px[0] != s_patColor || px[last] != s_patColor ||
        px[last / 2] != s_patColor)
      s_patMix = true;
  }
  return y;
}

void flashNote(char kind, uint32_t t0, uint32_t len) {
  const uint32_t t1 = now32();
  portENTER_CRITICAL(&s_flashMux);
  FlashOp &f = s_flash[s_flashN % kFlashRing];
  f.t0 = t0;
  f.t1 = t1;
  f.len = len;
  f.kind = kind;
  strlcpy(f.task, pcTaskGetName(NULL), sizeof(f.task));
  s_flashN = s_flashN + 1;
  portEXIT_CRITICAL(&s_flashMux);
}
} // namespace

extern "C" {
esp_err_t __real_gdma_register_tx_event_callbacks(gdma_channel_handle_t,
                                                  gdma_tx_event_callbacks_t *,
                                                  void *);
esp_err_t __wrap_gdma_register_tx_event_callbacks(
    gdma_channel_handle_t ch, gdma_tx_event_callbacks_t *cbs, void *u) {
  // El primer canal TX con on_trans_eof es el del panel (se crea antes que el
  // I2S del microfono, que es RX).
  if (!s_origEof && cbs && cbs->on_trans_eof) {
    s_origEof = cbs->on_trans_eof;
    gdma_tx_event_callbacks_t mine = *cbs;
    mine.on_trans_eof = eofWrap;
    return __real_gdma_register_tx_event_callbacks(ch, &mine, u);
  }
  return __real_gdma_register_tx_event_callbacks(ch, cbs, u);
}
esp_err_t __real_esp_flash_write(esp_flash_t *, const void *, uint32_t,
                                 uint32_t);
esp_err_t __wrap_esp_flash_write(esp_flash_t *c, const void *b, uint32_t a,
                                 uint32_t l) {
  const uint32_t t0 = now32();
  const esp_err_t e = __real_esp_flash_write(c, b, a, l);
  flashNote('W', t0, l);
  return e;
}
esp_err_t __real_esp_flash_erase_region(esp_flash_t *, uint32_t, uint32_t);
esp_err_t __wrap_esp_flash_erase_region(esp_flash_t *c, uint32_t a,
                                        uint32_t l) {
  const uint32_t t0 = now32();
  const esp_err_t e = __real_esp_flash_erase_region(c, a, l);
  flashNote('E', t0, l);
  return e;
}
}

void lcd_probe_init(int bounceLines) {
  s_lines = bounceLines > 0 ? bounceLines : 24;
  s_chunks = 480 / s_lines;
  s_fill = (Fill *)heap_caps_calloc(kRing, sizeof(Fill), MALLOC_CAP_SPIRAM);
}

// Replica lo que hara lcd_rgb_panel_try_restart_transmission() a continuacion.
void IRAM_ATTR lcd_probe_on_vsync(void) {
  const bool restart = s_restart || s_eofs < s_chunks;
  if (!restart && s_pos != 2) s_shifted = s_shifted + 1;
  s_restart = false;
  s_eofs = 0;
  if (restart) {
    const uint32_t t = now32();
    if (s_pos > 2) s_pos = 0;
    while (s_pos < 2) {
      addFill(t, s_pos);
      s_pos = s_pos + 1;
    }
  }
}
void IRAM_ATTR lcd_probe_on_frame_finish(void) { s_readFb = s_curFb; }
void lcd_probe_swap(int fb) { s_curFb = fb; }
void lcd_probe_write(int fb) {
  if (fb == s_readFb) s_writesLive = s_writesLive + 1;
}

void lcd_probe_pattern_start(uint32_t ms) { s_patUntil = millis() + ms; }
void lcd_probe_pattern_tick(void) {
  const uint32_t now = millis();
  if (!s_patUntil) return;
  if (now >= s_patUntil) {
    s_pat = false;
    s_patUntil = 0;
    if (s_patObj) lv_obj_del(s_patObj);
    s_patObj = nullptr;
    Serial.printf("[PATRON] fotogramas=%lu mezclados=%lu\n",
                  (unsigned long)s_patFrames, (unsigned long)s_patMixed);
    s_patFrames = s_patMixed = 0;
    s_patSkip = true;
    return;
  }
  static bool white = false;
  if (!s_patObj) {
    s_patObj = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_patObj);
    lv_obj_set_size(s_patObj, 800, 480);
    lv_obj_set_style_bg_opa(s_patObj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_patObj, lv_color_black(), 0);
    s_patNext = now + 500;
    return;
  }
  if ((int32_t)(now - s_patNext) < 0) return;
  s_pat = true;
  s_patNext = now + 200;
  white = !white;
  lv_obj_set_style_bg_color(s_patObj,
                            white ? lv_color_white() : lv_color_black(), 0);
}
void lcd_probe_on_restart(void) { s_restart = true; }

void lcd_probe_refresh_begin(void) {
  s_stripN = 0;
  s_changed = 0;
  s_area = 0;
  s_t0 = now32();
}

void lcd_probe_strip(int fb, int y1, int y2, uint32_t changedPx,
                     uint32_t areaPx) {
  s_area += areaPx;
  if (y1 > y2) return;
  s_changed += changedPx;
  if (s_stripN < kStrips)
    s_strip[s_stripN++] = {now32(), (int16_t)y1, (int16_t)y2, (uint8_t)fb};
}

void lcd_probe_refresh_end(void) {
  s_refr++;
  s_areaSum += s_area;
  s_changedSum += s_changed;
  if (!s_stripN || !s_fill) return;
  s_refrChanged++;
  // Foto coherente: el bucle de abajo dura milisegundos y la ISR sigue.
  noInterrupts();
  const uint32_t n = s_fillN;
  const int nextChunk = s_pos;
  const int readFb = s_readFb;
  interrupts();
  const uint32_t from = n > (uint32_t)kRing - 32 ? n - (kRing - 32) : 0;
  const uint32_t tFirst = s_strip[0].t;
  // Fotogramas con filas viejas y nuevas a la vez.
  int torn = 0;
  bool anyOld = false, anyNew = false;
  int cur = -1;
  for (uint32_t i = from; i < n; i++) {
    const Fill f = s_fill[i % kRing];
    if ((int)f.frame != cur) {
      if (anyOld && anyNew) torn++;
      cur = f.frame;
      anyOld = anyNew = false;
    }
    if (tFirst - f.t < 0x80000000u && tFirst - f.t > 60000) continue;
    const int a = f.chunk * s_lines, b = a + s_lines - 1;
    for (int k = 0; k < s_stripN; k++) {
      if (s_strip[k].y2 < a || s_strip[k].y1 > b) continue;
      if (f.fb == s_strip[k].fb && (int32_t)(f.t - s_strip[k].t) >= 0)
        anyNew = true;
      else
        anyOld = true;
    }
  }
  // Lo que queda por leer del fotograma en curso ya se leera nuevo.
  if (nextChunk > 0)
    for (int k = 0; k < s_stripN; k++)
      if (s_strip[k].y2 >= nextChunk * s_lines) {
        if (s_strip[k].fb == readFb)
          anyNew = true;
        else
          anyOld = true;
      }
  if (anyOld && anyNew) torn++;
  if (!torn) return;
  s_refrTorn++;
  s_tornFrames += torn;
  int y1 = 480, y2 = 0;
  for (int k = 0; k < s_stripN; k++) {
    y1 = min(y1, (int)s_strip[k].y1);
    y2 = max(y2, (int)s_strip[k].y2);
  }
  s_tear[s_tearN++ % kTearRing] = {
      s_t0,        now32() - s_t0, s_changed,         s_area,
      (int16_t)y1, (int16_t)y2,    (uint8_t)s_stripN, (uint8_t)min(torn, 255)};
}

void lcd_probe_log(void) {
  static uint32_t flashLogged = 0;
  if (s_flashN - flashLogged > (uint32_t)kFlashRing)
    flashLogged = s_flashN - kFlashRing;
  for (; flashLogged < s_flashN; flashLogged++) {
    const FlashOp f = s_flash[flashLogged % kFlashRing];
    if (f.t1 - f.t0 > 900)
      Serial.printf("[FLASH] t=%lu %c len=%lu %.2fms tarea=%s\n",
                    (unsigned long)(f.t0 / 1000), f.kind, (unsigned long)f.len,
                    (f.t1 - f.t0) / 1000.0f, f.task);
  }
  Serial.printf("[PROBE] t=%lu refr=%lu cambian=%lu rotos=%lu "
                "fotogramas_rotos=%lu area=%llu cambiado=%llu | "
                "eof <1.2=%lu <2=%lu <2.8=%lu <10=%lu >=10=%lu desplazados=%lu "
                "escrituras_en_vivo=%lu\n",
                (unsigned long)millis(), (unsigned long)s_refr,
                (unsigned long)s_refrChanged, (unsigned long)s_refrTorn,
                (unsigned long)s_tornFrames, s_areaSum, s_changedSum,
                (unsigned long)s_hist[0], (unsigned long)s_hist[1],
                (unsigned long)s_hist[2], (unsigned long)s_hist[3],
                (unsigned long)s_hist[4], (unsigned long)s_shifted,
                (unsigned long)s_writesLive);
  s_writesLive = 0;
  s_refr = s_refrChanged = s_refrTorn = s_tornFrames = 0;
  s_areaSum = s_changedSum = 0;
  for (int i = 0; i < 5; i++) s_hist[i] = 0;
  s_shifted = 0;
  if (s_tearN - s_tearLogged > (uint32_t)kTearRing)
    s_tearLogged = s_tearN - kTearRing;
  for (; s_tearLogged < s_tearN; s_tearLogged++) {
    const Tear &r = s_tear[s_tearLogged % kTearRing];
    if (r.changedPx < 400) continue;
    Serial.printf("[TEAR] t=%lu dur=%.1fms y=%d-%d tiras=%u area=%lu "
                  "cambian=%lu rotos=%u\n",
                  (unsigned long)(r.t / 1000), r.durUs / 1000.0f, r.y1, r.y2,
                  r.strips, (unsigned long)r.areaPx, (unsigned long)r.changedPx,
                  r.torn);
  }
  if (s_staleN - s_staleLogged > (uint32_t)kStaleRing)
    s_staleLogged = s_staleN - kStaleRing;
  for (; s_staleLogged < s_staleN; s_staleLogged++) {
    const Stale st = s_stale[s_staleLogged % kStaleRing];
    const FlashOp *hit = nullptr;
    int ops = 0;
    for (int i = 0; i < kFlashRing; i++) {
      const FlashOp &f = s_flash[i];
      if (!f.kind || (int32_t)(f.t1 - st.t0) < 0 || (int32_t)(st.t1 - f.t0) < 0)
        continue;
      ops++;
      if (!hit || f.t1 - f.t0 > hit->t1 - hit->t0) hit = &f;
    }
    if (hit)
      Serial.printf("[STALE] t=%lu hueco=%.2fms flash=%c len=%lu op=%.2fms "
                    "ops=%d tarea=%s\n",
                    (unsigned long)(st.t0 / 1000), (st.t1 - st.t0) / 1000.0f,
                    hit->kind, (unsigned long)hit->len,
                    (hit->t1 - hit->t0) / 1000.0f, ops, hit->task);
    else
      Serial.printf("[STALE] t=%lu hueco=%.2fms SIN flash\n",
                    (unsigned long)(st.t0 / 1000), (st.t1 - st.t0) / 1000.0f);
  }
}
#endif

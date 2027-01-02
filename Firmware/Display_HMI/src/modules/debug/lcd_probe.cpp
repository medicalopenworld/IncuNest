#include "modules/debug/lcd_probe.h"

#if LCD_PROBE
#include <Arduino.h>
#include <string.h>

#include "esp_debug_helpers.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_interface.h"
#include "esp_pm.h"
#include "esp_private/gdma.h"
#include "esp_private/gdma_link.h"
#include "hal/gdma_ll.h"
#include "hal/lcd_hal.h"
#include "lvgl.h"
#include "soc/uart_struct.h"
#include "xtensa/xtensa_context.h"
#include "esp_timer.h"

namespace {
constexpr int kRing = 2048;  // lecturas del framebuffer (~2 s)
constexpr int kStrips = 128; // tiras por repintado
constexpr int kFlashRing = 256;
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
// Acumulados desde la ultima lectura: el anillo de arriba se llena de lecturas.
uint32_t s_eraseN = 0, s_eraseUs = 0, s_eraseMax = 0, s_writeN = 0,
         s_writeUs = 0;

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

// --- Traza ligera ---
constexpr int kTrace = 1024;
constexpr int kThumbs = 96, kThumbW = 100, kThumbH = 60;
struct Trace {
  uint32_t t; // us
  uint32_t v[8];
  char kind;
};
struct Thumb {
  uint32_t t;
  uint16_t px[kThumbW * kThumbH];
};
Trace *s_trace = nullptr;
volatile uint32_t s_traceN = 0;
portMUX_TYPE s_traceMux = portMUX_INITIALIZER_UNLOCKED;
Thumb *s_thumb = nullptr;
volatile uint32_t s_thumbN = 0;
uint32_t s_r[8]; // repintado en curso
uint32_t s_rT0 = 0, s_rIn = 0;
volatile int s_rShown = -1; // entrada de traza a la espera de verse
// Al acabar cada relleno, nodos de DMA que faltan para que el DMA llegue al
// buffer recien escrito. 0 = ya lo estaba leyendo: ha enviado lineas viejas.
volatile uint32_t s_slack[12];
// Copia linea a linea del driver (memcpy envuelto): lineas que el DMA ya habia
// enviado cuando se escribieron, o sea, que han salido con contenido viejo.
uint8_t *s_bb[2] = {nullptr, nullptr};
size_t s_bbBytes = 0;
volatile int s_fillBb = -1;
volatile uint32_t s_oldLines = 0, s_lineMax = 0, s_entry = 0;
volatile uint32_t s_oldFills = 0, s_oldTotal = 0;
volatile uint32_t s_entryHist[12];
volatile uint32_t s_fillMax = 0, s_fillSum = 0, s_fillCnt = 0;
int s_dmaCh = -1;

void IRAM_ATTR traceAdd(char kind, uint32_t t, const uint32_t *v, int n) {
  if (!s_trace) return;
  portENTER_CRITICAL_SAFE(&s_traceMux);
  Trace &e = s_trace[s_traceN % kTrace];
  s_traceN = s_traceN + 1;
  e.t = t;
  e.kind = kind;
  for (int i = 0; i < 8; i++) e.v[i] = i < n ? v[i] : 0;
  portEXIT_CRITICAL_SAFE(&s_traceMux);
}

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
  {
    const PanelHead *p = (const PanelHead *)u;
    if (s_dmaCh < 0) gdma_get_channel_id(ch, &s_dmaCh);
    s_bb[0] = p->bounce[0];
    s_bb[1] = p->bounce[1];
    s_bbBytes = p->bb_size;
    // Nodo del otro buffer por el que va el DMA al entrar: retraso de la ISR en
    // pasos de ~0,1 ms.
    const uint32_t buf = ((const uint32_t *)GDMA.channel[s_dmaCh].out.dscr)[1];
    const uint32_t o = (uint32_t)p->bounce[bb ^ 1];
    s_entry = buf >= o && buf < o + p->bb_size ? (buf - o) / 4095 : 11;
    s_entryHist[s_entry] = s_entryHist[s_entry] + 1;
    if (s_entry >= 5) {
      // Quien tenia las interrupciones apagadas: el PC interrumpido cae justo
      // al salir de la seccion critica. El primer campo del TCB es la pila
      // guardada al entrar en la interrupcion.
      TaskHandle_t me = xTaskGetCurrentTaskHandle();
      const XtExcFrame *fr = *(XtExcFrame **)me;
      uint32_t v[8] = {s_entry, (uint32_t)fr->pc};
      esp_backtrace_frame_t bt = {(uint32_t)fr->pc, (uint32_t)fr->a1,
                                  (uint32_t)fr->a0, fr};
      int k = 2;
      while (k < 8 && bt.next_pc && esp_backtrace_get_next_frame(&bt))
        v[k++] = bt.pc;
      traceAdd('B', t, v, 8);
    }
    s_oldLines = 0;
    s_lineMax = 0;
    s_fillBb = bb;
  }
  const bool y = s_origEof(ch, ev, u);
  s_fillBb = -1;
  if (s_oldLines) {
    s_oldFills = s_oldFills + 1;
    s_oldTotal = s_oldTotal + s_oldLines;
  }
  {
    const uint32_t dur = now32() - t;
    s_fillSum = s_fillSum + dur;
    s_fillCnt = s_fillCnt + 1;
    if (dur > s_fillMax) s_fillMax = dur;
    if (dur > 900) {
      // Relleno lento: que tarea corre en el otro nucleo.
      uint32_t v[8] = {dur, s_lineMax, s_entry, s_oldLines};
      const char *nm =
          pcTaskGetName(xTaskGetCurrentTaskHandleForCore(xPortGetCoreID() ^ 1));
      __builtin_memcpy(&v[4], nm, 12);
      traceAdd('S', t, v, 8);
    }
    const PanelHead *p = (const PanelHead *)u;
    const uint32_t d = GDMA.channel[s_dmaCh].out.dscr;
    if (d >= 0x3FC88000 && d < 0x3FD00000) {
      const uint32_t buf = ((const uint32_t *)d)[1];
      const uint32_t mine = (uint32_t)p->bounce[bb],
                     other = (uint32_t)p->bounce[bb ^ 1];
      int left = 11; // fuera de los dos: nodo de rearme
      if (buf >= mine && buf < mine + p->bb_size)
        // El registro da el nodo YA precargado: si es el primero de este
        // buffer, el que se envia es aun el ultimo del otro.
        left = buf == mine ? 1 : 0;
      else if (buf >= other && buf < other + p->bb_size)
        left = 2 + (int)((other + p->bb_size - 1 - buf) / 4095);
      if (left > 11) left = 11;
      s_slack[left] = s_slack[left] + 1;
      if (left == 0) {
        const uint32_t v[7] = {(uint32_t)chunk,     dur,     gap,
                               (buf - mine) / 1600, s_entry, s_lineMax,
                               s_oldLines};
        traceAdd('U', t, v, 7);
      }
    }
  }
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
  if (kind == 'E') {
    s_eraseN++;
    s_eraseUs += t1 - t0;
    if (t1 - t0 > s_eraseMax) s_eraseMax = t1 - t0;
  } else if (kind == 'W') {
    s_writeN++;
    s_writeUs += t1 - t0;
  }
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
esp_err_t __real_esp_flash_read(esp_flash_t *, void *, uint32_t, uint32_t);
esp_err_t __wrap_esp_flash_read(esp_flash_t *c, void *b, uint32_t a,
                                uint32_t l) {
  const uint32_t t0 = now32();
  const esp_err_t e = __real_esp_flash_read(c, b, a, l);
  flashNote('R', t0, l);
  return e;
}
void *__real_memcpy(void *, const void *, size_t);
void *IRAM_ATTR __wrap_memcpy(void *d, const void *s, size_t n) {
  if (s_fillBb < 0 || n != s_bbBytes || d != s_bb[s_fillBb])
    return __real_memcpy(d, s, n);
  uint32_t worst = 0, old = 0;
  for (int i = 0; i < (int)(n / 1600); i++) {
    const uint32_t t = now32();
    const uint32_t buf = ((const uint32_t *)GDMA.channel[s_dmaCh].out.dscr)[1];
    // Nodo precargado k: el k-1 se esta enviando y los anteriores ya salieron.
    if (buf > (uint32_t)d + 4095 && buf < (uint32_t)d + n &&
        (int)((buf - (uint32_t)d - 4095) / 1600) > i)
      old++;
    __real_memcpy((uint8_t *)d + i * 1600, (const uint8_t *)s + i * 1600, 1600);
    const uint32_t dt = now32() - t;
    if (dt > worst) worst = dt;
  }
  s_oldLines = old;
  s_lineMax = worst;
  return d;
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
  s_trace = (Trace *)heap_caps_calloc(kTrace, sizeof(Trace), MALLOC_CAP_SPIRAM);
  s_thumb =
      (Thumb *)heap_caps_calloc(kThumbs, sizeof(Thumb), MALLOC_CAP_SPIRAM);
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
void IRAM_ATTR lcd_probe_on_frame_finish(void) {
  s_readFb = s_curFb;
  const int k = s_rShown;
  if (k >= 0) {
    s_trace[k].v[7] = now32() - s_trace[k].t;
    s_rShown = -1;
  }
}

volatile bool g_lcdProbeFull = false;
volatile bool g_lcdProbeThumbs = false;

void lcd_probe_t_begin(void) {
  memset(s_r, 0, sizeof(s_r));
  s_rT0 = s_rIn = now32();
}
void lcd_probe_t_waited(void) {
  const uint32_t t = now32();
  s_r[0] = t - s_rT0;
  s_rIn = t;
}
void lcd_probe_t_synced(uint32_t px) {
  s_r[1] = now32() - s_rIn;
  s_r[2] = px;
}
void lcd_probe_t_flush_in(void) { s_rIn = now32(); }
// v: espera, copia, px copiados, copia al framebuffer, px, 1a tira, fin, visto
void lcd_probe_t_flush_out(uint32_t px, bool last, const uint16_t *fb) {
  const uint32_t t = now32();
  s_r[3] += t - s_rIn;
  s_r[4] += px;
  if (!s_r[5]) s_r[5] = t - s_rT0;
  if (!last) return;
  s_r[6] = t - s_rT0;
  s_rShown = -1;
  const int k = s_traceN % kTrace;
  traceAdd('R', s_rT0, s_r, 7);
  if (s_trace && s_trace[k].kind == 'R' && s_trace[k].t == s_rT0) s_rShown = k;
  if (g_lcdProbeThumbs && s_thumb && s_thumbN < (uint32_t)kThumbs) {
    Thumb &h = s_thumb[s_thumbN];
    h.t = t;
    uint16_t *o = h.px;
    for (int y = 4; y < 480; y += 8)
      for (int x = 4; x < 800; x += 8) *o++ = fb[y * 800 + x];
    s_thumbN = s_thumbN + 1;
  }
}
// Registro de alarmas: pedidas, recibidas, reintentos, fallos y la espera mas
// larga. Aparte de la traza, que con trafico HTTP solo guarda unos segundos.
static volatile uint32_t s_logN[4] = {0}, s_logAskMs = 0, s_logMaxMs = 0;
void lcd_probe_t_event(char kind, int a, int b) {
  static const char kLog[] = "QAKZ";
  const char *k = kind ? strchr(kLog, kind) : nullptr;
  if (k) {
    s_logN[k - kLog] = s_logN[k - kLog] + 1;
    if (kind == 'Q') s_logAskMs = millis();
    if (kind == 'A' && millis() - s_logAskMs > s_logMaxMs)
      s_logMaxMs = millis() - s_logAskMs;
  }
  const uint32_t v[2] = {(uint32_t)a, (uint32_t)b};
  traceAdd(kind, now32(), v, 2);
}
static volatile uint32_t s_rxMax = 0, s_rxOvf = 0, s_rxFifoOvf = 0;
size_t lcd_probe_trace_text(char *out, size_t cap) {
  size_t n = 0;
  const uint32_t end = s_traceN;
  static uint32_t from = 0, fl = 0;
  if (end - from > (uint32_t)kTrace) from = end - kTrace;
  n += snprintf(out + n, cap - n, "NOW %lu %lu\n", (unsigned long)now32(),
                (unsigned long)millis());
  for (; from < end && n + 120 < cap; from++) {
    const Trace &e = s_trace[from % kTrace];
    n += snprintf(out + n, cap - n, "%c %lu", e.kind, (unsigned long)e.t);
    for (int i = 0; i < 8; i++)
      n += snprintf(out + n, cap - n, " %lu", (unsigned long)e.v[i]);
    out[n++] = '\n';
  }
  if (s_flashN - fl > (uint32_t)kFlashRing) fl = s_flashN - kFlashRing;
  for (; fl < s_flashN && n + 120 < cap; fl++) {
    const FlashOp f = s_flash[fl % kFlashRing];
    n += snprintf(out + n, cap - n, "F %lu %lu %lu %c %s\n",
                  (unsigned long)f.t0, (unsigned long)(f.t1 - f.t0),
                  (unsigned long)f.len, f.kind, f.task);
  }
  static uint32_t st = 0;
  if (s_staleN - st > (uint32_t)kStaleRing) st = s_staleN - kStaleRing;
  for (; st < s_staleN && n + 60 < cap; st++)
    n += snprintf(out + n, cap - n, "H %lu %lu\n",
                  (unsigned long)s_stale[st % kStaleRing].t0,
                  (unsigned long)(s_stale[st % kStaleRing].t1 -
                                  s_stale[st % kStaleRing].t0));
  n += snprintf(out + n, cap - n, "M %lu %lu %lu %lu", (unsigned long)s_fillCnt,
                (unsigned long)(s_fillCnt ? s_fillSum / s_fillCnt : 0),
                (unsigned long)s_fillMax, (unsigned long)s_shifted);
  for (int i = 0; i < 12; i++) {
    n += snprintf(out + n, cap - n, " %lu", (unsigned long)s_slack[i]);
    s_slack[i] = 0;
  }
  n += snprintf(out + n, cap - n, "\nO %lu %lu", (unsigned long)s_oldFills,
                (unsigned long)s_oldTotal);
  s_oldFills = s_oldTotal = 0;
  for (int i = 0; i < 12; i++) {
    n += snprintf(out + n, cap - n, " %lu", (unsigned long)s_entryHist[i]);
    s_entryHist[i] = 0;
  }
  out[n++] = '\n';
  n += snprintf(out + n, cap - n, "U %lu %lu %lu %lu %lu\n",
                (unsigned long)s_rxMax, (unsigned long)s_rxOvf,
                (unsigned long)s_rxFifoOvf,
                (unsigned long)UART0.conf1.rxfifo_full_thrhd,
                (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  // Borrados (n, us, max us), escrituras (n, us), huecos del DMA y fotogramas
  // desplazados.
  static uint32_t staleSeen = 0;
  n += snprintf(out + n, cap - n, "E %lu %lu %lu %lu %lu %lu %lu\n",
                (unsigned long)s_eraseN, (unsigned long)s_eraseUs,
                (unsigned long)s_eraseMax, (unsigned long)s_writeN,
                (unsigned long)s_writeUs, (unsigned long)(s_staleN - staleSeen),
                (unsigned long)s_shifted);
  staleSeen = s_staleN;
  s_eraseN = s_eraseUs = s_eraseMax = s_writeN = s_writeUs = 0;
  n += snprintf(out + n, cap - n, "C %lu %lu %lu %lu %lu\n",
                (unsigned long)s_logN[0], (unsigned long)s_logN[1],
                (unsigned long)s_logN[2], (unsigned long)s_logN[3],
                (unsigned long)s_logMaxMs);
  for (auto &v : s_logN) v = 0;
  s_logMaxMs = 0;
  s_rxMax = s_rxOvf = s_rxFifoOvf = 0;
  s_fillCnt = s_fillSum = s_fillMax = 0;
  s_shifted = 0;
  return n;
}
const uint8_t *lcd_probe_thumbs(size_t *len) {
  *len = s_thumb ? s_thumbN * sizeof(Thumb) : 0;
  return (const uint8_t *)s_thumb;
}
void lcd_probe_thumbs_reset(void) { s_thumbN = 0; }
void lcd_probe_swap(int fb) { s_curFb = fb; }
void lcd_probe_write(int fb) {
  if (fb == s_readFb) s_writesLive = s_writesLive + 1;
}

// Recorrido por las pantallas sin trafico HTTP de por medio.
static int s_autoLeft = 0;
static uint32_t s_autoNext = 0;
static bool s_autoAlarms = false;
volatile bool g_lcdProbeHoldAlarms = false;
void lcd_probe_rx_pending(int bytes) {
  if (bytes > (int)s_rxMax) s_rxMax = bytes;
}
void lcd_probe_rx_overflow(bool fifo) {
  if (fifo)
    s_rxFifoOvf = s_rxFifoOvf + 1;
  else
    s_rxOvf = s_rxOvf + 1;
  lcd_probe_t_event('V', s_rxOvf, s_rxFifoOvf);
}
void lcd_probe_alarms_start(int rounds) {
  s_autoAlarms = true;
  s_autoLeft = rounds * 2;
  s_autoNext = millis() + 1500;
}
void lcd_probe_auto_start(int rounds) {
  s_autoAlarms = false;
  s_autoLeft = rounds * 7;
  s_autoNext = millis() + 1500;
}
int lcd_probe_auto_left(void) { return s_autoLeft; }
bool lcd_probe_auto_tick(int *x, int *y, uint32_t *ms) { // con LVGL_Lock
  static const struct {
    int16_t x, y;
    uint16_t ms, wait;
  } kSteps[7] = {{756, 27, 80, 1200},   {497, 240, 80, 1500},
                 {30, 30, 80, 1500},    {680, 27, 80, 1500},
                 {699, 57, 80, 1200},   {400, 27, 80, 1300},
                 {400, 240, 2000, 4200}};
  if (!s_autoLeft || (int32_t)(millis() - s_autoNext) < 0) return false;
  // Solo alarmas: pasos 3 (abrir) y 4 (cerrar), con 5 s para los dos intentos.
  const int step =
      s_autoAlarms ? 3 + (s_autoLeft & 1) : (7 - s_autoLeft % 7) % 7;
  const auto &k = kSteps[step];
  *x = k.x;
  *y = k.y;
  *ms = k.ms;
  s_autoNext = millis() + (s_autoAlarms && step == 3 ? 5000 : k.wait);
  s_autoLeft = s_autoLeft - 1;
  return true;
}

// Desplaza arriba y abajo la primera lista larga de la pantalla o del dialogo.
static uint32_t s_scrollUntil = 0;
void lcd_probe_scroll_start(uint32_t ms) { s_scrollUntil = millis() + ms; }
static lv_obj_t *findScroll(lv_obj_t *o) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return nullptr;
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_SCROLLABLE) &&
      lv_obj_get_scroll_bottom(o) + lv_obj_get_scroll_top(o) > 60)
    return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++)
    if (lv_obj_t *f = findScroll(lv_obj_get_child(o, i))) return f;
  return nullptr;
}
static void scrollTick(void) {
  static int dir = 1;
  if (!s_scrollUntil) return;
  if (millis() > s_scrollUntil) {
    s_scrollUntil = 0;
    lcd_probe_t_event('E', 0, 0);
    return;
  }
  lv_obj_t *o = findScroll(lv_layer_top());
  if (!o) o = findScroll(lv_scr_act());
  if (!o) return;
  static bool started = false;
  if (!started) {
    started = true;
    lcd_probe_t_event('D', lv_obj_get_width(o), lv_obj_get_height(o));
  }
  if (dir > 0 && lv_obj_get_scroll_bottom(o) <= 0) dir = -1;
  if (dir < 0 && lv_obj_get_scroll_top(o) <= 0) dir = 1;
  lv_obj_scroll_to_y(o, lv_obj_get_scroll_y(o) + 6 * dir, LV_ANIM_OFF);
}

void lcd_probe_pattern_start(uint32_t ms) { s_patUntil = millis() + ms; }
void lcd_probe_pattern_tick(void) {
  const uint32_t now = millis();
  scrollTick();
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
void lcd_probe_on_restart(void) {
  s_restart = true;
  lcd_probe_t_event('X', 0, 0);
}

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
  if (!g_lcdProbeFull) return;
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
  if (!g_lcdProbeFull) return;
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

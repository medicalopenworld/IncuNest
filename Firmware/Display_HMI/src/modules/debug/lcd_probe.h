#pragma once
// Sonda de banco del panel RGB (solo con -D LCD_PROBE=1, env:lcd_probe).
//
// Mide las dos causas de una imagen rota (known_issues.md #36), que LCD_DIAG no ve:
//  - TEAR:  un repintado cambia filas mientras el barrido las esta leyendo. Se
//           anota cada lectura del framebuffer (una por bounce buffer) y cada
//           copia de LVGL, y se cuentan los fotogramas que mezclan contenido
//           viejo y nuevo. Solo cuentan las filas cuyos pixeles CAMBIAN.
//  - STALE: la ISR que rellena los bounce buffers llega tarde y el DMA repite
//           lo que ya habia enviado. Se cruza con las operaciones de flash.
#include <stddef.h>
#include <stdint.h>

#if LCD_PROBE
void lcd_probe_init(int bounceLines);
void lcd_probe_on_vsync(void);
void lcd_probe_on_frame_finish(void);
void lcd_probe_on_restart(void);
void lcd_probe_refresh_begin(void);
// Filas [y1,y2] del area copiada que cambian de verdad (y1 > y2 si ninguna).
void lcd_probe_strip(int fb, int y1, int y2, uint32_t changedPx,
                     uint32_t areaPx);
void lcd_probe_refresh_end(void);
// Escritura en el framebuffer fb: cuenta las que caen en el que se esta leyendo.
void lcd_probe_write(int fb);
void lcd_probe_swap(int fb);
// Patron: pantalla entera alternando blanco y negro. La ISR mira lo que se envia
// de verdad (el bounce buffer relleno) y cuenta los fotogramas de dos colores.
void lcd_probe_pattern_start(uint32_t ms);
void lcd_probe_pattern_tick(void); // con LVGL_Lock
void lcd_probe_log(void);
void lcd_probe_auto_start(int rounds);
// Abre y cierra el centro de alarmas n veces (lectura del registro).
void lcd_probe_alarms_start(int rounds);
extern volatile bool g_lcdProbeHoldAlarms; // POST /debug/ui?hold=1
// Enlace con la placa: bytes esperando en el anillo de RX y desbordes.
void lcd_probe_rx_pending(int bytes);
void lcd_probe_rx_overflow(bool fifo); // FIFO del puerto (si no, el anillo)
void lcd_probe_scroll_start(uint32_t ms);
int lcd_probe_auto_left(void);
bool lcd_probe_auto_tick(int *x, int *y, uint32_t *ms);

// Traza ligera (modo por defecto): tiempos de cada repintado, toques, rearmes
// del panel, flash y margen del relleno, en RAM y por HTTP (GET /debug/lcd).
// La comparacion pixel a pixel de TEAR frena el pintado: va aparte (full=1).
extern volatile bool g_lcdProbeFull;
extern volatile bool g_lcdProbeThumbs;
void lcd_probe_t_begin(void);
void lcd_probe_t_waited(void);
void lcd_probe_t_synced(uint32_t px);
void lcd_probe_t_flush_in(void);
void lcd_probe_t_flush_out(uint32_t px, bool last, const uint16_t *fb);
void lcd_probe_t_event(char kind, int a, int b); // T toque, X rearme, G glitch
size_t lcd_probe_trace_text(char *out, size_t cap); // y vacia la traza
const uint8_t *lcd_probe_thumbs(size_t *len);
void lcd_probe_thumbs_reset(void);
#endif

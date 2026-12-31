#pragma once
// Sonda de banco del panel RGB (solo con -D LCD_PROBE=1, env:lcd_probe).
//
// Mide las dos causas de una imagen rota (known_issues.md #35), que LCD_DIAG no ve:
//  - TEAR:  un repintado cambia filas mientras el barrido las esta leyendo. Se
//           anota cada lectura del framebuffer (una por bounce buffer) y cada
//           copia de LVGL, y se cuentan los fotogramas que mezclan contenido
//           viejo y nuevo. Solo cuentan las filas cuyos pixeles CAMBIAN.
//  - STALE: la ISR que rellena los bounce buffers llega tarde y el DMA repite
//           lo que ya habia enviado. Se cruza con las operaciones de flash.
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
#endif

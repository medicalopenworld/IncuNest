#pragma once
// Zonas sucias entre los dos framebuffers del panel RGB (logica pura, sin LVGL
// ni esp_lcd: se prueba en el host).
//
// Con doble framebuffer LVGL solo pinta en el de atras lo que cambia en ese
// repintado; lo que cambio en el ANTERIOR solo esta en el otro. Antes de pintar
// hay que copiar esas zonas, salvo las que el repintado nuevo cubre enteras.
#include <stdint.h>

struct LcdRect {
  int16_t x1, y1, x2, y2; // inclusivas
};

constexpr int LCD_DIRTY_MAX = 32;

struct LcdDirtyList {
  LcdRect r[LCD_DIRTY_MAX];
  int n;
};

bool lcd_rect_contains(const LcdRect &outer, const LcdRect &inner);
void lcd_dirty_clear(LcdDirtyList *l);
// Anade una zona. Las tiras contiguas de un mismo repintado se funden, y si la
// lista se llena todo se resume en la envolvente: copiar de mas es correcto,
// copiar de menos deja pixeles viejos.
void lcd_dirty_add(LcdDirtyList *l, const LcdRect &a);

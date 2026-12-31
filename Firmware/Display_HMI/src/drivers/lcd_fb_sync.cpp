#include "drivers/lcd_fb_sync.h"

bool lcd_rect_contains(const LcdRect &o, const LcdRect &i) {
  return o.x1 <= i.x1 && o.y1 <= i.y1 && o.x2 >= i.x2 && o.y2 >= i.y2;
}

void lcd_dirty_clear(LcdDirtyList *l) { l->n = 0; }

static void grow(LcdRect *a, const LcdRect &b) {
  if (b.x1 < a->x1) a->x1 = b.x1;
  if (b.y1 < a->y1) a->y1 = b.y1;
  if (b.x2 > a->x2) a->x2 = b.x2;
  if (b.y2 > a->y2) a->y2 = b.y2;
}

void lcd_dirty_add(LcdDirtyList *l, const LcdRect &a) {
  for (int i = 0; i < l->n; i++) {
    LcdRect &r = l->r[i];
    if (lcd_rect_contains(r, a)) return;
    const bool sameCols = r.x1 == a.x1 && r.x2 == a.x2;
    if (sameCols && a.y1 <= r.y2 + 1 && a.y2 + 1 >= r.y1) {
      grow(&r, a);
      return;
    }
  }
  if (l->n < LCD_DIRTY_MAX) {
    l->r[l->n++] = a;
    return;
  }
  for (int i = 1; i < l->n; i++) grow(&l->r[0], l->r[i]);
  grow(&l->r[0], a);
  l->n = 1;
}

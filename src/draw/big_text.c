/* draw/big_text.c: letra de cualquier tamano (bloqueo, paneles, busqueda) */
#include "draw/draw.h"

static struct { struct fcft_font *f; int px; bool light; } big_fonts[NBIG];
static int big_fonts_next;
void text_px_reset(void) { /* al cerrar lo que las uso: tambien la de la busqueda */
  for (int i = 0; i < NBIG; i++) if (big_fonts[i].f) { fcft_destroy(big_fonts[i].f); big_fonts[i].f = NULL; }
  big_fonts_next = 0;
  for (int k = F_MID; k < F_NKIND; k++) for (int i = 0; i < 4; i++) if (font_cache[k][i]) { fcft_destroy(font_cache[k][i]); font_cache[k][i] = NULL; }
}
static struct fcft_font *font_px(int px, bool light) {
  for (int i = 0; i < NBIG; i++) if (big_fonts[i].f && big_fonts[i].px == px && big_fonts[i].light == light) return big_fonts[i].f;
  int i = big_fonts_next++ % NBIG; /* lleno: se suelta la mas vieja */
  if (big_fonts[i].f) fcft_destroy(big_fonts[i].f);
  big_fonts[i].f = font_open(px, light ? "light" : NULL);
  big_fonts[i].px = px; big_fonts[i].light = light;
  return big_fonts[i].f;
}
int text_px_width(Ctx *c, int px, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font_px(px * c->s, false);
  return f ? (width_px(f, s, NULL) + c->s - 1) / c->s : 0;
}
int text_px(Ctx *c, int px, bool light, int x, int y, int h, uint32_t argb, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font_px(px * c->s, light);
  if (!f || !s || !*s) return 0;
  int S = c->s, base = y * S + (h * S - (f->ascent + f->descent)) / 2 + f->ascent;
  pixman_color_t col = color(argb);
  pixman_image_t *src = pixman_image_create_solid_fill(&col);
  int end = font_glyphs(c->img, f, x * S, base, s, NULL, src);
  pixman_image_unref(src);
  return (end - x * S + S - 1) / S;
}

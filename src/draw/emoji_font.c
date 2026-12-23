/* draw/emoji_font.c: dibujar emojis a color */
#include "draw/draw.h"

/* un emoji (aunque sean varias letras unidas: banderas, familias, tonos de piel) centrado en su casilla */
static struct { struct fcft_font *f; int px; } emoji_f;
void emoji_font_reset(void) { if (emoji_f.f) fcft_destroy(emoji_f.f); emoji_f.f = NULL; }
void emoji_draw(Ctx *c, int px, int x, int y, int w, int h, uint32_t argb, const char *s) {
  uint32_t cp[16];
  size_t n = 0;
  const struct fcft_glyph *one, *const *g = NULL;
  size_t ng = 0;
  fonts_need(s);
  px *= c->s;
  if (emoji_f.f && emoji_f.px != px) emoji_font_reset();
  if (!emoji_f.f) { emoji_f.f = font_open(px, false); emoji_f.px = px; }
  if (!emoji_f.f) return;
  for (const char *p = s; *p && n < 16;) cp[n++] = utf8_next(&p);
  if (n > 1 && fcft_capabilities() & FCFT_CAPABILITY_GRAPHEME_SHAPING) {
    const struct fcft_grapheme *gr = fcft_rasterize_grapheme_utf32(emoji_f.f, n, cp, FCFT_SUBPIXEL_NONE);
    if (gr) { g = (const struct fcft_glyph *const *)gr->glyphs; ng = gr->count; }
  }
  if (!ng && n && (one = fcft_rasterize_char_utf32(emoji_f.f, cp[0], FCFT_SUBPIXEL_NONE))) { g = &one; ng = 1; }
  if (!ng) return;
  int tw = 0, pen = 0;
  for (size_t i = 0; i < ng; i++) tw += i + 1 < ng ? g[i]->advance.x : g[i]->x + g[i]->width;
  tw -= g[0]->x;
  pixman_color_t col = color(argb);
  pixman_image_t *src = pixman_image_create_solid_fill(&col);
  int X = x * c->s + (w * c->s - tw) / 2 - g[0]->x, Y = y * c->s;
  for (size_t i = 0; i < ng; i++) {
    int gy = Y + (h * c->s - g[i]->height) / 2;
    pixman_image_composite32(PIXMAN_OP_OVER, g[i]->is_color_glyph ? g[i]->pix : src, g[i]->is_color_glyph ? NULL : g[i]->pix, c->img, 0, 0, 0, 0,
                             X + pen + g[i]->x, gy, g[i]->width, g[i]->height);
    pen += g[i]->advance.x;
  }
  pixman_image_unref(src);
}

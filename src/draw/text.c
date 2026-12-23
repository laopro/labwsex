/* draw/text.c: escribir y medir texto (text_draw, text_width, text_wrap) */
#include "draw/draw.h"

uint32_t utf8_next(const char **p) {
  const unsigned char *s = (const unsigned char *)*p;
  uint32_t c = *s++;
  int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
  if (n) c &= 0x3f >> n;
  for (; n && (*s & 0xc0) == 0x80; n--) c = c << 6 | (*s++ & 0x3f);
  *p = (const char *)s;
  return c;
}
void draw_init(void) {
  fonts_need("");
  fcft_init(FCFT_LOG_COLORIZE_NEVER, false, FCFT_LOG_CLASS_ERROR);
}
struct fcft_font *font_open(int px, bool light) {
  char name[1024];
  snprintf(name, sizeof name, "%s:pixelsize=%d%s", font_name ? font_name : "Noto Sans", px, light ? ":weight=light" : "");
  const char *names[] = {name};
  return fcft_from_name(1, names, NULL);
}
static struct fcft_font *font(FontKind k, int s) {
  s = CLAMP(s, 1, 4);
  if (!font_cache[s - 1]) font_cache[s - 1] = font_open((S.font_px ? S.font_px : 13) * s, false);
  return font_cache[s - 1];
}
int width_px(struct fcft_font *f, const char *s, const char *end) {
  int w = 0;
  uint32_t prev = 0;
  while (*s && (!end || s < end)) {
    uint32_t cp = utf8_next(&s);
    if (cp == '\n' || cp == '\t') cp = ' ';
    const struct fcft_glyph *g = fcft_rasterize_char_utf32(f, cp, FCFT_SUBPIXEL_NONE);
    if (!g) continue;
    long kx = 0;
    if (prev && fcft_kerning(f, prev, cp, &kx, NULL)) w += kx;
    w += g->advance.x;
    prev = cp;
  }
  return w;
}
int text_width(Ctx *c, FontKind k, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  return f ? (width_px(f, s, NULL) + c->s - 1) / c->s + (k == F_BOLD) : 0;
}
int font_line(Ctx *c, FontKind k) {
  struct fcft_font *f = font(k, c->s);
  return f ? (f->height + c->s - 1) / c->s : 16;
}
void font_glyphs(pixman_image_t *img, struct fcft_font *f, int x, int base, const char *s, const char *end, pixman_image_t *src) {
  uint32_t prev = 0;
  while (*s && (!end || s < end)) {
    uint32_t cp = utf8_next(&s);
    if (cp == '\n' || cp == '\t') cp = ' ';
    const struct fcft_glyph *g = fcft_rasterize_char_utf32(f, cp, FCFT_SUBPIXEL_NONE);
    if (!g) continue;
    long kx = 0;
    if (prev && fcft_kerning(f, prev, cp, &kx, NULL)) x += kx;
    if (g->is_color_glyph)
      pixman_image_composite32(PIXMAN_OP_OVER, g->pix, NULL, img, 0, 0, 0, 0, x + g->x, base - g->y, g->width, g->height);
    else
      pixman_image_composite32(PIXMAN_OP_OVER, src, g->pix, img, 0, 0, 0, 0, x + g->x, base - g->y, g->width, g->height);
    x += g->advance.x;
    prev = cp;
  }
}
/* texto centrado verticalmente en [y, y+h); se corta con "…" si pasa de maxw */
int text_draw(Ctx *c, FontKind k, int x, int y, int h, int maxw, uint32_t argb, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  if (!f || !s || !*s) return 0;
  int S = c->s, max = maxw * S, w = width_px(f, s, NULL);
  int base = y * S + (h * S - (f->ascent + f->descent)) / 2 + f->ascent;
  pixman_color_t col = color(argb);
  pixman_image_t *src = pixman_image_create_solid_fill(&col);
  const char *end = NULL;
  bool dots = false;
  if (maxw > 0 && w > max) {
    int ell = width_px(f, "…", NULL);
    const char *last = s;
    uint32_t prev = 0;
    for (int run = 0; *last;) { /* una sola pasada: antes se volvia a medir desde el principio por cada letra */
      const char *q = last;
      uint32_t cp = utf8_next(&q);
      if (cp == '\n' || cp == '\t') cp = ' ';
      const struct fcft_glyph *g = fcft_rasterize_char_utf32(f, cp, FCFT_SUBPIXEL_NONE);
      long kx = 0;
      if (g) { if (prev && fcft_kerning(f, prev, cp, &kx, NULL)) run += kx; run += g->advance.x; prev = cp; }
      if (run + ell > max) break;
      last = q;
    }
    end = last;
    dots = true;
    w = width_px(f, s, end) + ell;
  }
  for (int b = 0; b <= (k == F_BOLD ? S : 0); b += S) { /* negrita: el mismo texto corrido 1 px */
    font_glyphs(c->img, f, x * S + b, base, s, end, src);
    if (dots) font_glyphs(c->img, f, x * S + b + width_px(f, s, end), base, "…", NULL, src);
  }
  pixman_image_unref(src);
  return (w + S - 1) / S;
}
/* reparte el texto en lineas de ancho maxw; la ultima se queda con el resto */
int text_wrap(Ctx *c, FontKind k, const char *s, int maxw, char **lines, int max) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  int n = 0, M = maxw * c->s;
  while (f && *s && n < max) {
    if (n == max - 1) { lines[n++] = strndup(s, strcspn(s, "")); break; }
    size_t para = strcspn(s, "\n");
    const char *brk = NULL, *p = s;
    while (p < s + para) {
      const char *q = p;
      while (q < s + para && *q != ' ') q++;
      if (width_px(f, s, q) > M) break;
      brk = q;
      p = q < s + para ? q + 1 : q;
    }
    if (!brk) { /* palabra que no cabe: cortarla por caracteres */
      const char *q = s;
      while (q < s + para) {
        const char *r = q;
        utf8_next(&r);
        if (width_px(f, s, r) > M && q > s) break;
        q = r;
      }
      brk = q;
    }
    if (p >= s + para) brk = s + para;
    lines[n++] = strndup(s, brk - s);
    s = brk;
    while (*s == ' ') s++;
    if (*s == '\n') s++;
  }
  return n;
}

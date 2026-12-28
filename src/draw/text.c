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
struct fcft_font *font_open(int px, const char *weight) {
  char name[1024];
  snprintf(name, sizeof name, "%s:pixelsize=%d%s%s", font_name ? font_name : FONT, px, weight ? ":weight=" : "", weight ? weight : "");
  const char *names[] = {name};
  return fcft_from_name(1, names, NULL);
}
static struct fcft_font *font(FontKind k, int s) {
  s = CLAMP(s, 1, 4);
  struct fcft_font **f = &font_cache[k == F_BOLD][s - 1];
  if (!*f) *f = font_open(TEXT_PX * s, k == F_BOLD ? "semibold" : NULL);
  return *f;
}
/* dibuja s desde x y devuelve donde termina; sin img solo mide */
int font_glyphs(pixman_image_t *img, struct fcft_font *f, int x, int base, const char *s, const char *end, pixman_image_t *src) {
  uint32_t prev = 0;
  while (*s && (!end || s < end)) {
    uint32_t cp = utf8_next(&s);
    if (cp == '\n' || cp == '\t') cp = ' ';
    const struct fcft_glyph *g = fcft_rasterize_char_utf32(f, cp, FCFT_SUBPIXEL_NONE);
    if (!g) continue;
    long kx = 0;
    if (prev && fcft_kerning(f, prev, cp, &kx, NULL)) x += kx;
    if (img)
      pixman_image_composite32(PIXMAN_OP_OVER, g->is_color_glyph ? g->pix : src, g->is_color_glyph ? NULL : g->pix, img, 0, 0, 0, 0, x + g->x,
          base - g->y, g->width, g->height);
    x += g->advance.x;
    prev = cp;
  }
  return x;
}
int width_px(struct fcft_font *f, const char *s, const char *end) { return font_glyphs(NULL, f, 0, 0, s, end, NULL); }
/* hasta donde cabe s en max pixeles, en una sola pasada: medir otra vez desde el principio por cada letra trababa las listas */
static const char *fit(struct fcft_font *f, const char *s, int max) {
  uint32_t prev = 0;
  for (int run = 0; *s;) {
    const char *q = s;
    uint32_t cp = utf8_next(&q);
    if (cp == '\n' || cp == '\t') cp = ' ';
    const struct fcft_glyph *g = fcft_rasterize_char_utf32(f, cp, FCFT_SUBPIXEL_NONE);
    long kx = 0;
    if (g) { if (prev && fcft_kerning(f, prev, cp, &kx, NULL)) run += kx; run += g->advance.x; prev = cp; }
    if (run > max) break;
    s = q;
  }
  return s;
}
size_t text_fit(Ctx *c, FontKind k, const char *s, int maxw) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  return f ? fit(f, s, maxw * c->s) - s : strlen(s);
}
int text_width(Ctx *c, FontKind k, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  return f ? (width_px(f, s, NULL) + c->s - 1) / c->s : 0;
}
int font_line(Ctx *c, FontKind k) {
  struct fcft_font *f = font(k, c->s);
  return f ? (f->height + c->s - 1) / c->s : 16;
}
/* texto centrado verticalmente en [y, y+h); se corta con "…" si pasa de maxw */
int text_draw(Ctx *c, FontKind k, int x, int y, int h, int maxw, uint32_t argb, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  if (!f || !s || !*s) return 0;
  int S = c->s, max = maxw * S;
  int base = y * S + (h * S - (f->ascent + f->descent)) / 2 + f->ascent;
  const char *end = NULL;
  bool dots = maxw > 0 && *fit(f, s, max); /* no cabe: se sabe sin medir lo que sobra */
  int ell = dots ? width_px(f, "…", NULL) : 0;
  if (dots) end = fit(f, s, max - ell);
  int w = width_px(f, s, end), all = w + ell;
  bool seen = c->clip.y2 <= 0 || (base - f->height < c->clip.y2 && base + f->height > c->clip.y1 && x * S < c->clip.x2); /* fuera de lo que cambio: solo se mide */
  if (seen) {
    pixman_color_t col = color(argb);
    pixman_image_t *src = pixman_image_create_solid_fill(&col);
    font_glyphs(c->img, f, x * S, base, s, end, src);
    if (dots) font_glyphs(c->img, f, x * S + w, base, "…", NULL, src);
    pixman_image_unref(src);
  }
  return (all + S - 1) / S;
}
/* reparte el texto en lineas de ancho maxw; la ultima se queda con el resto */
int text_wrap(Ctx *c, FontKind k, const char *s, int maxw, char **lines, int max) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  int n = 0, M = maxw * c->s;
  while (f && *s && n < max) {
    if (n == max - 1) { lines[n++] = strdup(s); break; }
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

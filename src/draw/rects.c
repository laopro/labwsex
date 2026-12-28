/* draw/rects.c: rectangulos, marcos, esquinas redondas e iconos ya cargados */
#include "draw/draw.h"

pixman_color_t color(uint32_t argb) {
  uint32_t a = argb >> 24, r = argb >> 16 & 255, g = argb >> 8 & 255, b = argb & 255;
  return (pixman_color_t){r * a / 255 * 257, g * a / 255 * 257, b * a / 255 * 257, a * 257};
}
static void rect_px(pixman_image_t *img, int x, int y, int w, int h, uint32_t argb) {
  /* pixman no recorta al borde de la imagen: dibujar fuera escribe en memoria ajena (se caia el recorte de pantalla) */
  int W = pixman_image_get_width(img), H = pixman_image_get_height(img);
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  w = MIN(w, W - x); h = MIN(h, H - y);
  if (w <= 0 || h <= 0) return;
  pixman_color_t c = color(argb);
  pixman_box32_t b = {x, y, x + w, y + h};
  pixman_image_fill_boxes((argb >> 24) == 255 ? PIXMAN_OP_SRC : PIXMAN_OP_OVER, img, &c, 1, &b);
}
void clip_set(Ctx *c, pixman_box32_t b) {
  pixman_region32_t r;
  pixman_region32_init_rect(&r, b.x1, b.y1, MAX(0, b.x2 - b.x1), MAX(0, b.y2 - b.y1));
  pixman_image_set_clip_region32(c->img, &r);
  pixman_region32_fini(&r);
  c->clip = b;
}
pixman_box32_t clip_to(Ctx *c, int x, int y, int w, int h) {
  pixman_box32_t was = c->clip;
  int s = c->s;
  clip_set(c, (pixman_box32_t){MAX(was.x1, x * s), MAX(was.y1, y * s), MIN(was.x2, (x + w) * s), MIN(was.y2, (y + h) * s)});
  return was;
}
bool row_seen(Ctx *c, int y, int h) { /* 4: una letra alta puede asomarse al renglon de junto */
  return c->clip.y2 <= 0 || ((y - 4) * c->s < c->clip.y2 && (y + h + 4) * c->s > c->clip.y1);
}
void fill(Ctx *c, int x, int y, int w, int h, uint32_t argb) { rect_px(c->img, x * c->s, y * c->s, w * c->s, h * c->s, argb); }
void frame(Ctx *c, int x, int y, int w, int h, uint32_t argb) { /* marco de 1 px */
  fill(c, x, y, w, 1, argb); fill(c, x, y + h - 1, w, 1, argb);
  fill(c, x, y, 1, h, argb); fill(c, x + w - 1, y, 1, h, argb);
}
/* una X de n renglones y trazo de w, con la orilla a medias para que no se vea dentada */
void cross(Ctx *c, int x, int y, int n, int w, uint32_t argb) {
  uint32_t soft = (argb & 0xffffff) | 0x70000000;
  for (int k = 0; k < n; k++) {
    int a = x + k, b = x + n - 1 - k;
    if (k) { fill(c, a - 1, y + k, 1, 1, soft); fill(c, b + w, y + k, 1, 1, soft); }
    if (k < n - 1) { fill(c, a + w, y + k, 1, 1, soft); fill(c, b - 1, y + k, 1, 1, soft); }
  }
  for (int k = 0; k < n; k++) { fill(c, x + k, y + k, w, 1, argb); fill(c, x + n - 1 - k, y + k, w, 1, argb); }
}
void fill_round(Ctx *c, int x, int y, int w, int h, int r, uint32_t argb) {
  int s = c->s, X = x * s, Y = y * s, W = w * s, H = h * s, R = r * s;
  for (int i = 0; i < R; i++) {
    double dy = R - i - 0.5;
    int in = (int)lround(R - sqrt((double)R * R - dy * dy));
    rect_px(c->img, X + in, Y + i, W - 2 * in, 1, argb);
    rect_px(c->img, X + in, Y + H - 1 - i, W - 2 * in, 1, argb);
  }
  rect_px(c->img, X, Y + R, W, H - 2 * R, argb);
}
void icon_draw(Ctx *c, pixman_image_t *img, int x, int y, int size) {
  if (!img) return;
  int S = c->s;
  pixman_image_composite32(PIXMAN_OP_OVER, img, NULL, c->img, 0, 0, 0, 0, x * S, y * S, size * S, size * S);
}

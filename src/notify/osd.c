/* notify/osd.c: indicador en pantalla de volumen y brillo */
#include "notify/notify.h"

enum { G_SPK, G_MUTE, G_SUN };
static int g_kind, g_waves;
static bool seg_near(float px, float py, float ax, float ay, float bx, float by, float w) {
  float dx = bx - ax, dy = by - ay, t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  float ex = ax + t * dx - px, ey = ay + t * dy - py;
  return ex * ex + ey * ey <= w * w;
}
static bool ring(float x, float y, float cx, float cy, float r, float w) {
  float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy));
  return d >= r - w / 2 && d <= r + w / 2;
}
/* forma del icono en una caja de 20x20 */
static bool glyph_in(float x, float y) {
  if (g_kind == G_SUN) {
    if (ring(x, y, 10, 10, 3.6f, 1.5f)) return true;
    for (int i = 0; i < 8; i++) {
      float a = i * 0.785398f, c = cosf(a), s = sinf(a);
      if (seg_near(x, y, 10 + 6.2f * c, 10 + 6.2f * s, 10 + 8.6f * c, 10 + 8.6f * s, 0.75f)) return true;
    }
    return false;
  }
  /* bocina: caja y cono */
  if (x >= 1.5f && x <= 5 && y >= 7.5f && y <= 12.5f) return true;
  if (x >= 5 && x <= 10) {
    float h = 2.5f + (x - 5) / 5 * 5.5f; /* media altura del cono */
    if (y >= 10 - h && y <= 10 + h) return true;
  }
  if (g_kind == G_MUTE)
    return seg_near(x, y, 12.5f, 7, 18.5f, 13, 0.8f) || seg_near(x, y, 12.5f, 13, 18.5f, 7, 0.8f);
  if (x > 10.5f && fabsf(y - 10) < (x - 10) * 1.1f)
    for (int i = 0; i < g_waves; i++) if (ring(x, y, 9.5f, 10, 3.5f + i * 2.8f, 1.4f)) return true;
  return false;
}
static void glyph_draw(Ctx *c, int ox, int oy, uint32_t argb) {
  int S = c->s, W = pixman_image_get_width(c->img), H = pixman_image_get_height(c->img);
  uint32_t *px = pixman_image_get_data(c->img);
  int stride = pixman_image_get_stride(c->img) / 4;
  for (int y = 0; y < 20 * S; y++)
    for (int x = 0; x < 20 * S; x++) {
      int X = ox * S + x, Y = oy * S + y, hit = 0;
      if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
      for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++) hit += glyph_in((x + (sx + .5f) / 4) / S, (y + (sy + .5f) / 4) / S);
      if (!hit) continue;
      uint32_t a = (argb >> 24) * hit / 16, *d = &px[Y * stride + X];
      uint32_t r = ((argb >> 16) & 255) * a / 255, g = ((argb >> 8) & 255) * a / 255, b = (argb & 255) * a / 255, k = 255 - a;
      *d = ((a + (*d >> 24) * k / 255) << 24) | ((r + ((*d >> 16) & 255) * k / 255) << 16) | ((g + ((*d >> 8) & 255) * k / 255) << 8) |
           (b + (*d & 255) * k / 255);
    }
}
void osd_paint(Surf *f, Ctx *c) {
  for (Note *n = notes; n; n = n->next) {
    if (!n->osd) continue;
    fill(c, 0, 0, f->w, f->h, C_BG);
    int cx = f->w / 2;
    if (n->value < 0) { /* microfono: solo el icono */
      pixman_image_t *ic = note_icon(n, 20 * c->s);
      if (ic) icon_draw(c, ic, cx - 10, (f->h - 20) / 2, 20);
      break;
    }
    bool off = n->summary && strstr(n->summary, "Muted");
    /* barra gruesa que se llena desde abajo, con el tope blanco (como la imagen de Windows 10) */
    int v = CLAMP(n->value, 0, 100), bw = 10, top = 22, len = 82, y = top + len - len * v / 100;
    fill(c, cx - bw / 2, top, bw, len, C_BORDER);
    fill(c, cx - bw / 2, y, bw, top + len - y, off ? 0xff8a8a8a : C_ACCENT);
    int ty = CLAMP(y - 5, top - 5, top + len - 5);
    fill(c, cx - bw / 2, ty, bw, 10, 0xffffffff);
    if (off) { g_kind = G_MUTE; glyph_draw(c, cx - 10, 116, 0xffffffff); } /* silenciado: bocina tachada en lugar del numero */
    else {
      char num[8];
      snprintf(num, sizeof num, "%d", v);
      int tw = text_width(c, F_NORMAL, num);
      text_draw(c, F_NORMAL, cx - tw / 2, 114, 24, tw + 2, 0xffffffff, num);
    }
    break;
  }
}

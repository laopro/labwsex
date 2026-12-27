/* screen/snip_find.c: encontrar una ventana en la imagen de la pantalla: donde esta, que parte se ve, sin su sombra */
/* labwc no dice donde estan las ventanas: se compara la captura de cada una con la de la pantalla */
#include "screen/screen.h"

/* ¿no hay ventana en esta fila (o columna) de su captura? Toda negra; si es fila, ademas la pantalla ahi no es negra:
 * el fondo de una pagina o un video tambien puede ser negro */
static bool empty_line(const Grab *s, const uint32_t *img, int stride, int at, int from, int to, bool row, int bx, int by) {
  int seen = 0, black = 0;
  for (int i = from; i < to; i++) {
    int x = row ? i : at, y = row ? at : i, sx = bx + x, sy = by + y;
    if (img[(size_t)y * stride + x] & 0xffffff) return false;
    if (!row || sx < 0 || sy < 0 || sx >= s->w || sy >= s->h) continue;
    seen++;
    black += !(s->px[(size_t)sy * s->w + sx] & 0xffffff);
  }
  return black * 2 <= seen;
}
/* pixeles de una fila de la pantalla, repartidos en el ancho de la ventana, que son de uno de esos dos colores (de 48) */
static int row_count(const Grab *s, int bx, int y, int iw, uint32_t a, uint32_t b) {
  int n = 0;
  for (int i = 0; y >= 0 && y < s->h && i < 48; i++) {
    int x = bx + iw * (2 * i + 1) / 96;
    uint32_t p = x >= 0 && x < s->w ? s->px[(size_t)y * s->w + x] & 0xffffff : 1;
    n += p == a || p == b;
  }
  return n;
}
/* ¿labwc le puso titulo y marco? La fila pegada es del color de la barra menos en el icono, el titulo y los botones, y donde acaba la
 * barra esta la linea del marco: sin ella es el fondo o la barra de otra ventana. themerc: colores de activa, inactiva */
static bool has_titlebar(const Grab *s, int bx, int by, int iw, int sc) {
  int top = by - S.title_h * sc - 1; /* < 0: maximizada, sin marco */
  return row_count(s, bx, by - 1, iw, 0x000000, 0x2b2b2b) > 16 && (top < 0 || row_count(s, bx, top, iw, 0x454545, 0x333333) > 16);
}
/* donde esta la ventana en la pantalla: se buscan "bordes" de la ventana (pixeles distintos al de al lado:
 * letras, iconos, marcos) que coincidan exacto; los fondos lisos no sirven para ubicarla */
bool snip_find(const Grab *s, const Grab *win, int sc, Found *r) {
  const uint32_t *img = win->px;
  int iw = win->w, ih = win->h;
  if (iw <= 16 || ih <= 16) return false;
  enum { MAXF = 256 };
  int fx[MAXF], fy[MAXF], nf = 0;
  size_t ne = 0; /* bordes: pixel distinto al de la izquierda y al de arriba (letras, iconos) */
#define EDGE(x, y) ((x) > 0 && (y) > 0 && \
    img[(size_t)(y) * iw + (x)] != img[(size_t)(y) * iw + (x) - 1] && img[(size_t)(y) * iw + (x)] != img[(size_t)((y) - 1) * iw + (x)])
  for (int y = 1; y < ih; y++)
    for (int x = 1; x < iw; x++) ne += EDGE(x, y);
  size_t step = MAX(1, ne / MAXF), k2 = 0;
  for (int y = 1; y < ih && nf < MAXF; y++)
    for (int x = 1; x < iw && nf < MAXF; x++)
      if (EDGE(x, y) && k2++ % step == 0) { fx[nf] = x; fy[nf] = y; nf++; }
#undef EDGE
  if (nf < 8) return false;
  int best = 0, bx = 0, by = 0;
  float bq = 0; /* que parte de sus bordes se ve: la de enfrente se ve completa */
  /* puntos de partida repartidos, por si parte esta tapada; todos en una sola pasada. maybe: que colores pueden ser de alguno */
  enum { STARTS = 16 };
  const uint32_t *from[STARTS];
  int tries[STARTS] = {0};
  bool maybe[256] = {false};
#define HASH(p) (((p) ^ (p) >> 8 ^ (p) >> 16) & 0xff)
  for (int t = 0; t < STARTS; t++) {
    int a = t * nf / STARTS;
    from[t] = img + (size_t)fy[a] * iw + fx[a];
    maybe[HASH(*from[t])] = true;
  }
  for (size_t k = s->w; k < (size_t)s->w * s->h && best < nf; k++) {
    uint32_t c = s->px[k];
    if (c == s->px[k - 1] || !maybe[HASH(c)]) continue; /* lo liso no es un borde: casi toda la pantalla se salta aqui */
    for (int t = 0; t < STARTS; t++) {
      const uint32_t *p = from[t];
      if (c != *p || s->px[k - 1] != p[-1] || s->px[k - s->w] != p[-iw] || ++tries[t] > 20000) continue;
      int a = t * nf / STARTS, ox = (int)(k % s->w) - fx[a], oy = (int)(k / s->w) - fy[a], in = 0, hit = 0;
      for (int i = 0; i < nf && hit + nf - i > MAX(best, 7); i++) { /* si ya no puede ganar, no seguir */
        int sx = ox + fx[i], sy = oy + fy[i];
        if (sx < 0 || sy < 0 || sx >= s->w || sy >= s->h) continue;
        in++;
        hit += s->px[(size_t)sy * s->w + sx] == img[(size_t)fy[i] * iw + fx[i]];
      }
      /* una ventana casi tapada coincide en pocos bordes, pero que 8 bordes exactos caigan juntos por azar casi no pasa */
      if (hit >= 8 && hit * 10 >= in * 2 && hit > best) { best = hit; bx = ox; by = oy; bq = (float)hit / in; }
    }
  }
#undef HASH
  if (!best) return false;
  /* con la barra de titulo y el marco de labwc, como en Windows. Las apps que dibujan la suya (GTK) ya la traen, pero su captura
   * trae tambien la sombra: un margen que sale negro y no es ventana */
  int x0 = 0, y0 = 0, x1 = iw, y1 = ih;
  int ty = has_titlebar(s, bx, by, iw, sc) ? (S.title_h + 1) * sc : 0; /* 1: el marco */
  if (!ty) {
    while (x0 < x1 && empty_line(s, img, iw, x0, 0, ih, false, bx, by)) x0++;
    while (x1 > x0 && empty_line(s, img, iw, x1 - 1, 0, ih, false, bx, by)) x1--;
    if (x0 || x1 < iw) { /* sin margen a los lados no hay sombra */
      while (y0 < y1 && empty_line(s, img, iw, y0, x0, x1, true, bx, by)) y0++;
      while (y1 > y0 && empty_line(s, img, iw, y1 - 1, x0, x1, true, bx, by)) y1--;
    }
    if (x1 - x0 < 16 || y1 - y0 < 16) { x0 = y0 = 0; x1 = iw; y1 = ih; }
  }
  const uint32_t *in = img + (size_t)y0 * iw + x0; /* desde aqui es ventana */
  int w = x1 - x0, h = y1 - y0;
  bx += x0; by += y0;
  *r = (Found){bx, by, w, h, (w + CELL - 1) / CELL, (h + CELL - 1) / CELL, ty ? sc : 0, ty, bq, NULL};
  r->vis = calloc((size_t)r->vw * r->vh, 1);
  for (int j = 0; r->vis && j < r->vh; j++)
    for (int i = 0; i < r->vw; i++) { /* se ve la celda si casi todos sus pixeles coinciden (muestreo 4x4) */
      int ok = 0, n = 0;
      for (int v = 0; v < 4; v++)
        for (int u = 0; u < 4; u++) {
          int x = MIN(w - 1, i * CELL + u * CELL / 4 + 2), y = MIN(h - 1, j * CELL + v * CELL / 4 + 2), sx = bx + x, sy = by + y;
          if (sx < 0 || sy < 0 || sx >= s->w || sy >= s->h) continue;
          n++;
          ok += s->px[(size_t)sy * s->w + sx] == in[(size_t)y * iw + x];
        }
      r->vis[j * r->vw + i] = n && ok * 4 >= n * 3;
    }
  return r->vis != NULL;
}

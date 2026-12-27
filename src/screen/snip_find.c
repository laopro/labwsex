/* screen/snip_find.c: encontrar una ventana en la imagen de la pantalla: donde esta, que parte se ve, sin su sombra */
/* labwc no dice donde estan las ventanas: se compara la captura de cada una con la de la pantalla */
#include "screen/screen.h"

/* ¿ese margen negro de la captura es sombra? En la pantalla se ve lo de atras; si tambien es negro, es de la ventana (terminal negra) */
static bool see_through(const Grab *s, const Grab *win, int bx, int by, int side, int top, int bottom) {
  int seen = 0, black = 0;
  for (int y = 0; y < win->h; y += 3)
    for (int x = 0; x < win->w; x += 3) {
      int sx = bx + x, sy = by + y;
      if (y >= top && y < win->h - bottom && x >= side && x < win->w - side) continue;
      if (sx < 0 || sy < 0 || sx >= s->w || sy >= s->h) continue;
      seen++;
      black += !(s->px[(size_t)sy * s->w + sx] & 0xffffff);
    }
  return !seen || black * 10 < seen * 9;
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
/* ---------- por su marco: labwc lo dibuja del tamano exacto de la ventana, y no se mueve aunque el contenido cambie o se repita ---------- */
static bool edge_color(uint32_t p) { return p == 0xff454545 || p == 0xff333333; } /* themerc: marco de la activa o de una inactiva */
static bool edge(const Grab *s, int x, int y) { return x >= 0 && y >= 0 && x < s->w && y < s->h && edge_color(s->px[(size_t)y * s->w + x]); }
static bool side_seen(const Grab *s, int x, int y, int dx, int dy) { /* ¿se ve al menos un cuarto de ese lado? */
  int n = 0;
  for (int i = 0; i < 48; i++) n += edge(s, x + dx * (2 * i + 1) / 96, y + dy * (2 * i + 1) / 96);
  return n >= 12;
}
static float same(const Grab *s, const Grab *win, int bx, int by) { /* parte del contenido que es igual en la pantalla */
  int n = 0, ok = 0;
  for (int j = 0; j < 40; j++)
    for (int i = 0; i < 40; i++) {
      int x = win->w * (2 * i + 1) / 80, y = win->h * (2 * j + 1) / 80, sx = bx + x, sy = by + y;
      if (sx < 0 || sy < 0 || sx >= s->w || sy >= s->h) continue;
      n++;
      ok += s->px[(size_t)sy * s->w + sx] == win->px[(size_t)y * win->w + x];
    }
  return n ? (float)ok / n : 0;
}
static float find_frame(const Grab *s, const Grab *win, int sc, int *bx, int *by) { /* que parte de la ventana se ve; 0: no esta */
  int bar = (S.title_h + 1) * sc, w = win->w + 2 * sc, h = win->h + bar + sc;
  float best = 0.2;
  if (win->w == s->w && has_titlebar(s, 0, S.title_h * sc, win->w, sc)) { /* maximizada: arriba y sin marco */
    float q = same(s, win, 0, S.title_h * sc);
    if (q > best) { best = q; *bx = 0; *by = S.title_h * sc; }
  }
  const uint32_t *p = s->px;
  for (int y = 0; y < s->h; y++)
    for (int x = 0; x < s->w; x++) {
      if (!edge_color(*p++)) continue;
      bool l = edge(s, x - 1, y), u = edge(s, x, y - 1);
      if (l == edge(s, x + 1, y) || u == edge(s, x, y + 1)) continue; /* solo las esquinas; con una a la vista basta */
      int fx = l ? x - w + 1 : x, fy = u ? y - h + 1 : y;
      if (side_seen(s, fx, fy, w, 0) + side_seen(s, fx, fy + h - 1, w, 0) + side_seen(s, fx, fy, 0, h) + side_seen(s, fx + w - 1, fy, 0, h) < 3) continue;
      float q = same(s, win, fx + sc, fy + bar);
      if (q > best) { best = q; *bx = fx + sc; *by = fy + bar; }
    }
  return best > 0.2f ? best : 0;
}

/* las ventanas con marco completo a la vista, solo con la imagen de la pantalla. Hace falta para los cuadros de dialogo: labwc los mete en la
 * captura de su ventana principal y la suya sale vacia. Devuelve cuantas puso en r */
static int line_end(const Grab *s, int x, int y, int dx, int dy) { /* hasta donde sigue esa linea; el puntero congelado puede tapar un poco */
  int last = 0;
  for (int i = 1; i - last <= 32 && x + dx * i < s->w && y + dy * i < s->h; i++) if (edge(s, x + dx * i, y + dy * i)) last = i;
  return last;
}
int snip_frames(const Grab *s, int sc, Found *r, int max) {
  int n = 0, bar = (S.title_h + 1) * sc;
  for (int y = 0; y < s->h && n < max; y++)
    for (int x = 0; x < s->w && n < max; x++) {
      if (!edge(s, x, y) || edge(s, x - 1, y) || edge(s, x, y - 1) || !edge(s, x + 1, y) || !edge(s, x, y + 1)) continue;
      int w = line_end(s, x, y, 1, 0) + 1, h = line_end(s, x, y, 0, 1) + 1, iw = w - 2 * sc, ih = h - bar - sc;
      if (iw < 32 || ih < 8 || abs(line_end(s, x + w - 1, y, 0, 1) + 1 - h) > 1 || abs(line_end(s, x, y + h - 1, 1, 0) + 1 - w) > 1) continue;
      if (!has_titlebar(s, x + sc, y + bar, iw, sc)) continue;
      Found f = {x + sc, y + bar, iw, ih, (iw + CELL - 1) / CELL, (ih + CELL - 1) / CELL, sc, bar, 1, NULL};
      if (!(f.vis = malloc((size_t)f.vw * f.vh))) return n;
      memset(f.vis, 1, (size_t)f.vw * f.vh);
      r[n++] = f;
    }
  return n;
}

/* ---------- por su contenido: la que no tiene marco de labwc, o lo tiene casi todo tapado ----------
 * Se buscan "bordes" (pixeles distintos al de al lado: letras, iconos) que coincidan exacto; los fondos lisos no sirven para ubicarla */
static float find_content(const Grab *s, const Grab *win, int *bx, int *by) {
  const uint32_t *img = win->px;
  int iw = win->w, ih = win->h;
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
  if (nf < 8) return 0;
  int best = 0;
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
      if (hit >= 8 && hit * 10 >= in * 2 && hit > best) { best = hit; *bx = ox; *by = oy; bq = (float)hit / in; }
    }
  }
#undef HASH
  return bq;
}

bool snip_find(const Grab *s, const Grab *win, int sc, Found *r) {
  int iw = win->w, ih = win->h, bx = 0, by = 0;
  if (iw <= 16 || ih <= 16) return false;
  float q = find_frame(s, win, sc, &bx, &by);
  if (!q && !(q = find_content(s, win, &bx, &by))) return false;
  /* con la barra de titulo y el marco de labwc, como en Windows. Las apps que dibujan la suya (GTK) ya la traen, pero su captura
   * trae tambien la sombra: un margen que sale negro y no es ventana */
  int ty = has_titlebar(s, bx, by, iw, sc) ? S.title_h * sc : 0, tx = 0, side, top, bottom;
  if (ty && by > ty) { tx = sc; ty += sc; } /* el marco; maximizada no lleva */
  if (ty || !grab_shadow(win, &side, &top, &bottom) || !see_through(s, win, bx, by, side, top, bottom)) side = top = bottom = 0;
  const uint32_t *in = win->px + (size_t)top * iw + side; /* desde aqui es ventana */
  int w = iw - 2 * side, h = ih - top - bottom;
  bx += side; by += top;
  *r = (Found){bx, by, w, h, (w + CELL - 1) / CELL, (h + CELL - 1) / CELL, tx, ty, q, NULL};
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

/* bar/preview.c: globo con miniaturas en vivo de las ventanas (barra) */
/* Miniaturas de un grupo de la barra al pasar el raton (como Windows 10): cada ventana con su nombre y una X.
 * La imagen se pide una vez al abrir (core/capture.c), se achica y se suelta la grande.
 * Al cerrar, las miniaturas chicas se guardan unos segundos por si vuelve el raton; despues se libera todo. */
#include "bar/bar.h"

enum { TW = 200, TH = 112, HEAD = 30, PAD = 8, XB = 26, MINW = 120 };
typedef struct { void *key; char *title, *app_id, *icon; pixman_image_t *th; int slot; } It;
static struct {
  Surf s;
  bool open;
  It *it;
  int n, cw, hover, xhot, press, pressx;
  Surf *bar;
  int ax, aw;
  void (*pick)(void *), (*close)(void *), (*inout)(bool);
  Toplevels all;
} P = {.hover = -1, .press = -1};
/* miniaturas recien vistas (unos segundos): volver a pasar el raton no vuelve a capturar */
enum { NCACHE = 16, CACHE_MS = 10000 };
static struct { void *key; char *title; pixman_image_t *th; } cache[NCACHE];
static int ncache;
static sd_event_source *cache_t;

bool preview_is_open(void) { return P.open; }

static void it_free(It *t) {
  free(t->title); free(t->app_id); free(t->icon);
  if (t->th) pixman_image_unref(t->th);
}
static void cache_clear(void) {
  for (int i = 0; i < ncache; i++) { free(cache[i].title); pixman_image_unref(cache[i].th); }
  ncache = 0;
}
static int cache_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  cache_t = NULL;
  cache_clear();
  malloc_trim(0);
  return 0;
}
static void cache_put(It *t) {
  if (!t->th) return;
  int k = 0;
  while (k < ncache && cache[k].key != t->key) k++;
  if (k == ncache) {
    if (ncache == NCACHE) {
      free(cache[0].title);
      pixman_image_unref(cache[0].th);
      memmove(cache, cache + 1, (NCACHE - 1) * sizeof *cache);
      ncache--;
      k = ncache;
    }
    ncache++;
  } else { free(cache[k].title); pixman_image_unref(cache[k].th); }
  cache[k].key = t->key; cache[k].title = t->title ? strdup(t->title) : NULL; cache[k].th = pixman_image_ref(t->th);
}
static pixman_image_t *cache_get(It *t) {
  for (int k = 0; k < ncache; k++)
    if (cache[k].key == t->key && !strcmp(cache[k].title ? cache[k].title : "", t->title ? t->title : "")) return pixman_image_ref(cache[k].th);
  return NULL;
}
void preview_close(void) {
  if (!P.open) return;
  for (int i = 0; i < P.n; i++) cache_put(&P.it[i]);
  if (cache_t) sd_event_source_disable_unref(cache_t);
  cache_t = ncache ? timer_after(CACHE_MS, cache_fire, NULL) : NULL;
  P.open = false;
  surf_destroy(&P.s);
  toplevels_free(&P.all);
  for (int i = 0; i < P.n; i++) it_free(&P.it[i]);
  free(P.it); P.it = NULL; P.n = 0;
  P.hover = P.press = -1;
  malloc_trim(0);
}

void preview_reset(void) {
  preview_close();
  cache_t = sd_event_source_disable_unref(cache_t);
  cache_clear();
}

/* ---------- dibujo ---------- */
static void size_of(int n, int *w, int *h) {
  int maxw = P.bar && P.bar->w > 0 ? P.bar->w - 16 : 1900;
  P.cw = MAX(MINW, MIN(TW + 2 * PAD, (maxw - PAD) / MAX(n, 1)));
  *w = n * P.cw + PAD;
  *h = !S.task_thumbnails ? HEAD + 4 : HEAD + (P.cw - 2 * PAD) * TH / TW + PAD + 4;
}
static void cell(int i, int *x, int *tw, int *th) {
  *x = PAD / 2 + i * P.cw;
  *tw = P.cw - 2 * PAD;
  *th = (P.cw - 2 * PAD) * TH / TW;
}
static void xbox(int i, int *x, int *y) { int cx, tw, th; cell(i, &cx, &tw, &th); *x = cx + P.cw - XB - 2; *y = 4; }
static void paint(Surf *f, Ctx *c) {
  int sc = c->s;
  fill(c, 0, 0, f->w, f->h, C_BORDER);
  fill(c, 1, 1, f->w - 2, f->h - 2, C_BG);
  for (int i = 0; i < P.n; i++) {
    It *t = &P.it[i];
    int cx, tw, th;
    cell(i, &cx, &tw, &th);
    bool hot = i == P.hover;
    if (hot) fill(c, cx, 4, P.cw, f->h - 8, C_HOVER);
    pixman_image_t *ic = t->icon ? icon_get(t->icon, 16 * sc, NULL) : NULL;
    int tx = cx + PAD;
    if (ic) { icon_draw(c, ic, tx, 4 + (HEAD - 4 - 16) / 2, 16); tx += 22; }
    text_draw(c, F_NORMAL, tx, 4, HEAD - 4, cx + P.cw - tx - (hot ? XB + 6 : PAD), C_FG, t->title && *t->title ? t->title : "Window");
    if (hot) { /* la X: roja al pasar por ella */
      int bx, by;
      xbox(i, &bx, &by);
      if (P.xhot) fill(c, bx, by, XB, XB - 4, C_RED);
      int s = 9 * sc, x0 = (bx + XB / 2) * sc - s / 2, y0 = (by + (XB - 4) / 2) * sc - s / 2, wpx = MAX(1, sc);
      pixman_color_t col = {0xffff, 0xffff, 0xffff, 0xffff};
      pixman_image_t *src = pixman_image_create_solid_fill(&col);
      for (int k = 0; k < s; k++) {
        pixman_image_composite32(PIXMAN_OP_OVER, src, NULL, c->img, 0, 0, 0, 0, x0 + k, y0 + k, wpx, wpx);
        pixman_image_composite32(PIXMAN_OP_OVER, src, NULL, c->img, 0, 0, 0, 0, x0 + s - 1 - k, y0 + k, wpx, wpx);
      }
      pixman_image_unref(src);
    }
    if (!S.task_thumbnails) continue;
    int ax = cx + PAD, ay = HEAD, aw = P.cw - 2 * PAD;
    if (t->th) { /* centrada en su cuadro, sin deformar */
      int iw = pixman_image_get_width(t->th), ih = pixman_image_get_height(t->th);
      pixman_image_composite32(PIXMAN_OP_OVER, t->th, NULL, c->img, 0, 0, 0, 0,
                               ax * sc + (aw * sc - iw) / 2, ay * sc + (th * sc - ih) / 2, iw, ih);
    } else {
      pixman_image_t *big = t->icon ? icon_get(t->icon, 48 * sc, NULL) : NULL;
      if (big) icon_draw(c, big, ax + (aw - 48) / 2, ay + (th - 48) / 2, 48);
    }
  }
}
static int at(int x, int y, bool *onx) {
  *onx = false;
  for (int i = 0; i < P.n; i++) {
    int cx, tw, th;
    cell(i, &cx, &tw, &th);
    if (x < cx || x >= cx + P.cw || y < 4 || y >= P.s.h - 4) continue;
    int bx, by;
    xbox(i, &bx, &by);
    *onx = x >= bx && x < bx + XB && y >= by && y < by + XB - 4;
    return i;
  }
  return -1;
}
static void motion(Surf *f, int x, int y) {
  if (P.inout) P.inout(true);
  bool onx;
  int h = at(x, y, &onx);
  if (h != P.hover || onx != P.xhot) { P.hover = h; P.xhot = onx; surf_dirty(f); }
}
static void leave(Surf *f) {
  if (P.inout) P.inout(false);
  P.hover = P.press = -1; P.xhot = false;
  surf_dirty(f);
}
static void press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  bool onx;
  P.press = at(x, y, &onx);
  P.pressx = onx || button == BTN_MIDDLE; /* el boton central tambien cierra, como Windows */
}
static void drop_item(int i) {
  it_free(&P.it[i]);
  memmove(&P.it[i], &P.it[i + 1], (P.n - i - 1) * sizeof *P.it);
  P.n--;
  if (!P.n) { preview_close(); return; }
  int w, h;
  size_of(P.n, &w, &h);
  surf_popup_resize(&P.s, P.ax, 0, P.aw, BAR_H, w, h, !S.bar_top);
  P.hover = -1; P.xhot = false;
  surf_dirty(&P.s);
}
static void release(Surf *f, int x, int y, uint32_t button) {
  bool onx;
  int i = at(x, y, &onx);
  bool cl = onx || button == BTN_MIDDLE;
  if (i < 0 || i != P.press || cl != P.pressx) { P.press = -1; return; }
  P.press = -1;
  void *key = P.it[i].key;
  if (cl) { if (P.close) P.close(key); drop_item(i); }
  else { void (*pick)(void *) = P.pick; preview_close(); if (pick) pick(key); }
}
static void done(Surf *f) { preview_close(); }

/* ---------- capturas ---------- */
/* achicar promediando cada bloque (sin dientes como el bilineal al reducir mucho) */
static pixman_image_t *shrink(const Grab *g, int left, int top, int w, int h, int dw, int dh) {
  pixman_image_t *img = pixman_image_create_bits(PIXMAN_x8r8g8b8, dw, dh, NULL, dw * 4);
  if (!img) return NULL;
  uint32_t *d = pixman_image_get_data(img);
  int stride = pixman_image_get_stride(img) / 4;
  for (int j = 0; j < dh; j++) {
    int y0 = (int)((int64_t)j * h / dh), y1 = MAX(y0 + 1, (int)((int64_t)(j + 1) * h / dh));
    for (int i = 0; i < dw; i++) {
      int x0 = (int)((int64_t)i * w / dw), x1 = MAX(x0 + 1, (int)((int64_t)(i + 1) * w / dw));
      uint32_t red = 0, green = 0, blue = 0, n = 0;
      int sy = MAX(1, (y1 - y0) / 4), sx = MAX(1, (x1 - x0) / 4); /* hasta 4x4 muestras por bloque: basta para 200 px */
      for (int y = y0; y < y1; y += sy)
        for (int x = x0; x < x1; x += sx) {
          uint32_t p = g->px[(size_t)(top + y) * g->w + left + x];
          red += p >> 16 & 0xff; green += p >> 8 & 0xff; blue += p & 0xff; n++;
        }
      if (g->bgr) { uint32_t t = red; red = blue; blue = t; }
      d[(size_t)j * stride + i] = 0xff000000u | (red / n) << 16 | (green / n) << 8 | (blue / n);
    }
  }
  return img;
}
static void got(int slot, const Grab *g) { /* achica la captura al cuadro */
  It *t = NULL;
  for (int i = 0; g && i < P.n; i++) if (P.it[i].slot == slot) t = &P.it[i]; /* la X pudo quitar otras antes */
  if (!t) return;
  int sc0 = P.s.scale > 0 ? P.s.scale : 1, cx, tw, th;
  cell(0, &cx, &tw, &th);
  int aw = (P.cw - 2 * PAD) * sc0, ah = th * sc0;
  int side = 0, top = 0, bottom = 0;
  if (!grab_shadow(g, &side, &top, &bottom)) side = top = bottom = 0;
  int w = g->w - 2 * side, h = g->h - top - bottom;
  double sc = MIN(1.0, MIN((double)aw / w, (double)ah / h));
  int dw = MAX(1, (int)(w * sc + .5)), dh = MAX(1, (int)(h * sc + .5));
  if (t->th) pixman_image_unref(t->th);
  t->th = shrink(g, side, top, w, h, dw, dh);
  surf_dirty(&P.s);
}
static bool eq(const char *a, const char *b) { return !strcmp(a ? a : "", b ? b : ""); }
static void listed(void) { /* ya llegaron todas: capturar las del grupo */
  Toplevel **all = P.all.v;
  int n = P.all.n;
  for (int k = 0; k < P.n; k++) /* las que ya tienen imagen apartan su ventana (no la toma otra del mismo nombre) */
    for (int j = 0; P.it[k].th && j < n; j++)
      if (!all[j]->used && eq(all[j]->app_id, P.it[k].app_id) && eq(all[j]->title, P.it[k].title)) { all[j]->used = true; break; }
  for (int k = 0; k < P.n; k++) {
    if (P.it[k].th) continue; /* ya vista hace poco: la guardada (las minimizadas tambien se capturan, como Windows) */
    Toplevel *e = NULL;
    for (int pass = 0; pass < 2 && !e; pass++) /* mismo nombre y app; si no, la siguiente de la app */
      for (int j = 0; j < n && !e; j++)
        if (!all[j]->used && eq(all[j]->app_id, P.it[k].app_id) && (pass || eq(all[j]->title, P.it[k].title))) e = all[j];
    if (!e) continue;
    e->used = true;
    P.it[k].slot = e->slot = k;
  }
}

void preview_open(Surf *bar, int ax, int aw, const PvItem *items, int n, void (*pick)(void *), void (*close)(void *), void (*inout)(bool)) {
  preview_close();
  if (n <= 0 || !bar || !bar->ls) return;
  P.it = calloc(n, sizeof *P.it);
  if (!P.it) return;
  for (int i = 0; i < n; i++)
    P.it[i] = (It){items[i].key, items[i].title ? strdup(items[i].title) : NULL, items[i].app_id ? strdup(items[i].app_id) : NULL,
                   items[i].icon ? strdup(items[i].icon) : NULL, NULL, -1};
  P.n = n; P.bar = bar; P.ax = ax; P.aw = aw; P.pick = pick; P.close = close; P.inout = inout;
  P.hover = P.press = -1; P.xhot = false; P.open = true;
  int w, h;
  size_of(n, &w, &h);
  surf_init(&P.s);
  P.s.opaque = true;
  P.s.paint = paint; P.s.motion = motion; P.s.leave = leave; P.s.press = press; P.s.release = release; P.s.closed = done;
  G.popup_nograb = true;
  surf_popup(&P.s, bar, ax, 0, aw, BAR_H, w, h, !S.bar_top);
  if (!S.task_thumbnails) return;
  int need = 0, sc0 = bar->scale > 0 ? bar->scale : 1, cx, tw, th;
  cell(0, &cx, &tw, &th);
  for (int i = 0; i < n; i++) {
    pixman_image_t *c = cache_get(&P.it[i]);
    /* otro tamano */
    if (c && (pixman_image_get_width(c) > (P.cw - 2 * PAD) * sc0 || pixman_image_get_height(c) > th * sc0)) { pixman_image_unref(c); c = NULL; }
    if (c) P.it[i].th = c; else need++;
  }
  if (need) toplevels_get(&P.all, listed, got);
}

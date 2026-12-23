/* bar/preview.c: globo con miniaturas en vivo de las ventanas (barra) */
/* Miniaturas de un grupo de la barra al pasar el raton (como Windows 10): cada ventana con su nombre y una X.
 * La imagen se pide al compositor una vez al abrir (sin procesos ni archivos), se achica y se suelta la grande.
 * Al cerrar, las miniaturas chicas se guardan unos segundos por si vuelve el raton; despues se libera todo. */
#include "shell.h"
#include "ext-toplevel-list.h"
#include "ext-capture-source.h"
#include "ext-copy-capture.h"

enum { TW = 200, TH = 112, HEAD = 30, PAD = 8, XB = 26, MINW = 120 };
typedef struct { void *key; char *title, *app_id, *icon; bool min; pixman_image_t *th; int slot; } It;
typedef struct { struct ext_foreign_toplevel_handle_v1 *h; char *title, *app_id, id[128]; bool used; } EH;
static struct {
  Surf s;
  bool open;
  It *it;
  int n, cw, hover, xhot, press, pressx, gen, pend;
  Surf *bar;
  int ax, aw;
  void (*pick)(void *), (*close)(void *), (*inout)(bool);
  struct ext_foreign_toplevel_list_v1 *list;
  EH *eh;
  int neh;
  struct ext_foreign_toplevel_image_capture_source_manager_v1 *tcap;
  struct ext_image_copy_capture_manager_v1 *ccap;
} P = {.hover = -1, .press = -1};
/* una captura en curso: fuente -> sesion (dice tamano y formato) -> cuadro en un buffer compartido */
typedef struct Cap {
  int slot, gen, w, h;
  uint32_t fmt;
  bool fmt_ok, framed, wait;
  struct ext_image_capture_source_v1 *src;
  struct ext_image_copy_capture_session_v1 *ses;
  struct ext_image_copy_capture_frame_v1 *fr;
  struct wl_buffer *buf;
  void *data;
  size_t size;
} Cap;
static Cap *caps[64];
static int ncaps;
/* miniaturas recien vistas (unos segundos): volver a pasar el raton no vuelve a capturar */
enum { NCACHE = 16, CACHE_MS = 10000 };
static struct { void *key; char *title; pixman_image_t *th; } cache[NCACHE];
static int ncache;
static sd_event_source *cache_t;

bool preview_is_open(void) { return P.open; }

static void cap_free(Cap *c);
static void caps_free(void) { while (ncaps) cap_free(caps[0]); }
static void list_free(void) {
  caps_free();
  if (P.tcap) { ext_foreign_toplevel_image_capture_source_manager_v1_destroy(P.tcap); P.tcap = NULL; }
  if (P.ccap) { ext_image_copy_capture_manager_v1_destroy(P.ccap); P.ccap = NULL; }
  for (int i = 0; i < P.neh; i++) {
    if (P.eh[i].h) ext_foreign_toplevel_handle_v1_destroy(P.eh[i].h);
    free(P.eh[i].title); free(P.eh[i].app_id);
  }
  free(P.eh); P.eh = NULL; P.neh = 0;
  if (P.list) { ext_foreign_toplevel_list_v1_destroy(P.list); P.list = NULL; }
}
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
    if (ncache == NCACHE) { free(cache[0].title); pixman_image_unref(cache[0].th); memmove(cache, cache + 1, (NCACHE - 1) * sizeof *cache); ncache--; k = ncache; }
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
  P.gen++;
  surf_destroy(&P.s);
  list_free();
  for (int i = 0; i < P.n; i++) it_free(&P.it[i]);
  free(P.it); P.it = NULL; P.n = 0; P.pend = 0;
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
  P.pressx = onx || button == 0x112; /* BTN_MIDDLE tambien cierra, como Windows */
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
  bool cl = onx || button == 0x112;
  if (i < 0 || i != P.press || cl != P.pressx) { P.press = -1; return; }
  P.press = -1;
  void *key = P.it[i].key;
  if (cl) { if (P.close) P.close(key); drop_item(i); }
  else { void (*pick)(void *) = P.pick; preview_close(); if (pick) pick(key); }
}
static void done(Surf *f) { preview_close(); }

/* ---------- capturas ---------- */
/* achicar promediando cada bloque (sin dientes como el bilineal al reducir mucho) */
static pixman_image_t *shrink(const uint32_t *px, int w, int h, int stride_px, int dw, int dh, bool bgr) {
  pixman_image_t *img = pixman_image_create_bits(PIXMAN_x8r8g8b8, dw, dh, NULL, dw * 4);
  if (!img) return NULL;
  uint32_t *d = pixman_image_get_data(img);
  int stride = pixman_image_get_stride(img) / 4;
  for (int j = 0; j < dh; j++) {
    int y0 = (int)((int64_t)j * h / dh), y1 = MAX(y0 + 1, (int)((int64_t)(j + 1) * h / dh));
    for (int i = 0; i < dw; i++) {
      int x0 = (int)((int64_t)i * w / dw), x1 = MAX(x0 + 1, (int)((int64_t)(i + 1) * w / dw));
      uint32_t r = 0, g = 0, b = 0, n = 0;
      int sy = MAX(1, (y1 - y0) / 4), sx = MAX(1, (x1 - x0) / 4); /* hasta 4x4 muestras por bloque: basta para 200 px */
      for (int y = y0; y < y1; y += sy)
        for (int x = x0; x < x1; x += sx) {
          uint32_t p = px[(size_t)y * stride_px + x];
          r += p >> 16 & 0xff; g += p >> 8 & 0xff; b += p & 0xff; n++;
        }
      if (bgr) { uint32_t t = r; r = b; b = t; }
      d[(size_t)j * stride + i] = 0xff000000u | (r / n) << 16 | (g / n) << 8 | (b / n);
    }
  }
  return img;
}
static void thumb_from(It *t, const uint32_t *px, int w, int h, int stride, bool bgr) { /* achica la captura al cuadro */
  int sc0 = P.s.scale > 0 ? P.s.scale : 1, cx, tw, th;
  cell(0, &cx, &tw, &th);
  int aw = (P.cw - 2 * PAD) * sc0, ah = th * sc0;
  double sc = MIN(1.0, MIN((double)aw / w, (double)ah / h));
  int dw = MAX(1, (int)(w * sc + .5)), dh = MAX(1, (int)(h * sc + .5));
  if (t->th) pixman_image_unref(t->th);
  t->th = shrink(px, w, h, stride, dw, dh, bgr);
  surf_dirty(&P.s);
}
static void cap_shoot(Cap *c);
static void cap_free(Cap *c) {
  for (int i = 0; i < ncaps; i++) if (caps[i] == c) { caps[i] = caps[--ncaps]; break; }
  if (c->fr) ext_image_copy_capture_frame_v1_destroy(c->fr);
  if (c->ses) ext_image_copy_capture_session_v1_destroy(c->ses);
  if (c->src) ext_image_capture_source_v1_destroy(c->src);
  if (c->buf) wl_buffer_destroy(c->buf);
  if (c->data) munmap(c->data, c->size);
  free(c);
  bool busy = false;
  for (int i = 0; i < ncaps; i++) busy |= caps[i]->data != NULL;
  if (P.open && !busy) for (int i = 0; i < ncaps; i++) if (caps[i]->wait) { caps[i]->wait = false; cap_shoot(caps[i]); break; } /* la siguiente en fila */
  if (!ncaps && (P.eh || P.list)) { /* ya no hace falta la lista de ventanas ni los gestores */
    for (int i = 0; i < P.neh; i++) { if (P.eh[i].h) ext_foreign_toplevel_handle_v1_destroy(P.eh[i].h); free(P.eh[i].title); free(P.eh[i].app_id); }
    free(P.eh); P.eh = NULL; P.neh = 0;
    if (P.list) { ext_foreign_toplevel_list_v1_destroy(P.list); P.list = NULL; }
    if (P.tcap) { ext_foreign_toplevel_image_capture_source_manager_v1_destroy(P.tcap); P.tcap = NULL; }
    if (P.ccap) { ext_image_copy_capture_manager_v1_destroy(P.ccap); P.ccap = NULL; }
    malloc_trim(0);
  }
}
static void fr_transform(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t t) {}
static void fr_damage(void *d, struct ext_image_copy_capture_frame_v1 *f, int32_t x, int32_t y, int32_t w, int32_t h) {}
static void fr_time(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t a, uint32_t b, uint32_t c) {}
static void fr_ready(void *d, struct ext_image_copy_capture_frame_v1 *f) {
  Cap *c = d;
  if (c->gen == P.gen && P.open)
    for (int i = 0; i < P.n; i++) if (P.it[i].slot == c->slot) { thumb_from(&P.it[i], c->data, c->w, c->h, c->w, c->fmt == WL_SHM_FORMAT_XBGR8888 || c->fmt == WL_SHM_FORMAT_ABGR8888); break; } /* la X pudo quitar otras antes */
  cap_free(c);
}
static void fr_failed(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t why) { cap_free(d); }
static const struct ext_image_copy_capture_frame_v1_listener FR_EV = {fr_transform, fr_damage, fr_time, fr_ready, fr_failed};
static void se_size(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t w, uint32_t h) { Cap *c = d; c->w = w; c->h = h; }
static void se_shm(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f) {
  Cap *c = d;
  /* con GPU labwc suele dar solo XBGR (rojo y azul al reves): se acepta y se acomoda al achicar */
  if (!c->fmt_ok && (f == WL_SHM_FORMAT_XRGB8888 || f == WL_SHM_FORMAT_ARGB8888 || f == WL_SHM_FORMAT_XBGR8888 || f == WL_SHM_FORMAT_ABGR8888)) { c->fmt = f; c->fmt_ok = true; }
}
static void se_dmadev(void *d, struct ext_image_copy_capture_session_v1 *s, struct wl_array *a) {}
static void se_dmafmt(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f, struct wl_array *m) {}
static void se_done(void *d, struct ext_image_copy_capture_session_v1 *s) { /* ya se sabe como: pedir un cuadro */
  Cap *c = d;
  if (c->framed) return;
  c->framed = true;
  if (!c->fmt_ok || c->w < 8 || c->h < 8 || c->w > 16384 || c->h > 16384 || (int64_t)c->w * c->h > 16777216) { cap_free(c); return; }
  for (int i = 0; i < ncaps; i++) if (caps[i]->data) { c->wait = true; return; } /* una a la vez: solo un buffer grande vivo */
  cap_shoot(c);
}
static void cap_shoot(Cap *c) {
  c->size = (size_t)c->w * c->h * 4;
  int fd = memfd_create("labwc-preview", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, c->size) < 0) { if (fd >= 0) close(fd); cap_free(c); return; }
  c->data = mmap(NULL, c->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (c->data == MAP_FAILED) { c->data = NULL; close(fd); cap_free(c); return; }
  struct wl_shm_pool *pool = wl_shm_create_pool(G.shm, fd, c->size);
  c->buf = wl_shm_pool_create_buffer(pool, 0, c->w, c->h, c->w * 4, c->fmt);
  wl_shm_pool_destroy(pool);
  close(fd);
  c->fr = ext_image_copy_capture_session_v1_create_frame(c->ses);
  ext_image_copy_capture_frame_v1_add_listener(c->fr, &FR_EV, c);
  ext_image_copy_capture_frame_v1_attach_buffer(c->fr, c->buf);
  ext_image_copy_capture_frame_v1_damage_buffer(c->fr, 0, 0, c->w, c->h);
  ext_image_copy_capture_frame_v1_capture(c->fr);
}
static void se_stopped(void *d, struct ext_image_copy_capture_session_v1 *s) { cap_free(d); }
static const struct ext_image_copy_capture_session_v1_listener SE_EV = {se_size, se_shm, se_dmadev, se_dmafmt, se_done, se_stopped};
static void tl_closed(void *d, struct ext_foreign_toplevel_handle_v1 *h) {}
static void tl_done(void *d, struct ext_foreign_toplevel_handle_v1 *h) {}
static void tl_title(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *v) {
  EH *e = &P.eh[(intptr_t)d];
  free(e->title); e->title = strdup(v);
}
static void tl_app(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *v) {
  EH *e = &P.eh[(intptr_t)d];
  free(e->app_id); e->app_id = strdup(v);
}
static void tl_id(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *id) {
  snprintf(P.eh[(intptr_t)d].id, sizeof P.eh[0].id, "%s", id);
}
static const struct ext_foreign_toplevel_handle_v1_listener TL_EV = {tl_closed, tl_done, tl_title, tl_app, tl_id};
static void l_toplevel(void *d, struct ext_foreign_toplevel_list_v1 *l, struct ext_foreign_toplevel_handle_v1 *h) {
  EH *n = realloc(P.eh, (P.neh + 1) * sizeof *P.eh);
  if (!n) { ext_foreign_toplevel_handle_v1_destroy(h); return; }
  P.eh = n;
  P.eh[P.neh] = (EH){h};
  ext_foreign_toplevel_handle_v1_add_listener(h, &TL_EV, (void *)(intptr_t)P.neh);
  P.neh++;
}
static void l_finished(void *d, struct ext_foreign_toplevel_list_v1 *l) {}
static const struct ext_foreign_toplevel_list_v1_listener LIST_EV = {l_toplevel, l_finished};
static bool eq(const char *a, const char *b) { return !strcmp(a ? a : "", b ? b : ""); }
static void listed(void *d, struct wl_callback *cb, uint32_t t) { /* ya llegaron todas: capturar las del grupo */
  wl_callback_destroy(cb);
  if ((int)(intptr_t)d != P.gen || !P.open) return;
  for (int k = 0; k < P.n; k++) /* las que ya tienen imagen apartan su ventana (no la toma otra del mismo nombre) */
    for (int j = 0; P.it[k].th && j < P.neh; j++)
      if (!P.eh[j].used && eq(P.eh[j].app_id, P.it[k].app_id) && eq(P.eh[j].title, P.it[k].title)) { P.eh[j].used = true; break; }
  for (int k = 0; k < P.n; k++) {
    if (P.it[k].th) continue; /* ya vista hace poco: la guardada (las minimizadas tambien se capturan, como Windows) */
    EH *e = NULL;
    for (int pass = 0; pass < 2 && !e; pass++) /* mismo nombre y app; si no, la siguiente de la app */
      for (int j = 0; j < P.neh && !e; j++)
        if (!P.eh[j].used && P.eh[j].id[0] && eq(P.eh[j].app_id, P.it[k].app_id) && (pass || eq(P.eh[j].title, P.it[k].title))) e = &P.eh[j];
    if (!e) continue;
    e->used = true;
    P.it[k].slot = k;
    if (ncaps == 64) break;
    Cap *c = calloc(1, sizeof *c);
    if (!c) break;
    c->slot = k; c->gen = P.gen;
    caps[ncaps++] = c;
    c->src = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(P.tcap, e->h);
    c->ses = ext_image_copy_capture_manager_v1_create_session(P.ccap, c->src, 0);
    ext_image_copy_capture_session_v1_add_listener(c->ses, &SE_EV, c);
  }
  if (!ncaps) list_free();
}
static const struct wl_callback_listener SYNC_EV = {listed};

void preview_open(Surf *bar, int ax, int aw, const PvItem *items, int n, void (*pick)(void *), void (*close)(void *), void (*inout)(bool)) {
  preview_close();
  if (n <= 0 || !bar || !bar->ls) return;
  P.it = calloc(n, sizeof *P.it);
  if (!P.it) return;
  for (int i = 0; i < n; i++)
    P.it[i] = (It){items[i].key, items[i].title ? strdup(items[i].title) : NULL, items[i].app_id ? strdup(items[i].app_id) : NULL,
                   items[i].icon ? strdup(items[i].icon) : NULL, items[i].min, NULL, -1};
  P.n = n; P.bar = bar; P.ax = ax; P.aw = aw; P.pick = pick; P.close = close; P.inout = inout;
  P.hover = P.press = -1; P.xhot = false; P.open = true; P.gen++;
  int w, h;
  size_of(n, &w, &h);
  surf_init(&P.s);
  P.s.paint = paint; P.s.motion = motion; P.s.leave = leave; P.s.press = press; P.s.release = release; P.s.closed = done;
  G.popup_nograb = true;
  surf_popup(&P.s, bar, ax, 0, aw, BAR_H, w, h, !S.bar_top);
  if (!S.task_thumbnails) return;
  int need = 0, sc0 = bar->scale > 0 ? bar->scale : 1, cx, tw, th;
  cell(0, &cx, &tw, &th);
  for (int i = 0; i < n; i++) {
    pixman_image_t *c = cache_get(&P.it[i]);
    if (c && (pixman_image_get_width(c) > (P.cw - 2 * PAD) * sc0 || pixman_image_get_height(c) > th * sc0)) { pixman_image_unref(c); c = NULL; } /* otro tamano */
    if (c) P.it[i].th = c; else need++;
  }
  if (need && G.extl_name && G.tcap_name && G.ccap_name) {
    P.tcap = wl_registry_bind(G.reg, G.tcap_name, &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1);
    P.ccap = wl_registry_bind(G.reg, G.ccap_name, &ext_image_copy_capture_manager_v1_interface, 1);
    P.list = wl_registry_bind(G.reg, G.extl_name, &ext_foreign_toplevel_list_v1_interface, 1);
    ext_foreign_toplevel_list_v1_add_listener(P.list, &LIST_EV, NULL);
    wl_callback_add_listener(wl_display_sync(G.dpy), &SYNC_EV, (void *)(intptr_t)P.gen);
  }
}

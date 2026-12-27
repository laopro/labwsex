/* core/capture.c: imagen de una ventana o pantalla, pedida al compositor sin procesos ni archivos: miniaturas de la barra y recortador */
#include "shell.h"
#include "ext-capture-source.h"
#include "ext-copy-capture.h"
#include "wlr-screencopy.h"

/* ---------- ventanas ----------
 * 1) la lista de ventanas (ext-foreign-toplevel-list) · 2) ready() pone slot a las que quiere · 3) got() recibe cada una.
 * De una en una: solo un buffer grande vivo. Al acabar se suelta todo */
struct Shoot { /* fuente -> sesion (dice tamano y formato) -> cuadro en un buffer compartido */
  struct ext_image_capture_source_v1 *src;
  struct ext_image_copy_capture_session_v1 *ses;
  struct ext_image_copy_capture_frame_v1 *fr;
  struct wl_buffer *buf;
  void *data;
  int slot, w, h;
  uint32_t fmt;
  bool fmt_ok;
};

static void shoot_free(Toplevels *w) {
  struct Shoot *c = w->now;
  if (!c) return;
  if (c->fr) ext_image_copy_capture_frame_v1_destroy(c->fr);
  if (c->ses) ext_image_copy_capture_session_v1_destroy(c->ses);
  if (c->src) ext_image_capture_source_v1_destroy(c->src);
  if (c->buf) wl_buffer_destroy(c->buf);
  if (c->data) munmap(c->data, (size_t)c->w * c->h * 4);
  free(c);
  w->now = NULL;
}
void toplevels_free(Toplevels *w) {
  shoot_free(w);
  for (int i = 0; i < w->n; i++) {
    ext_foreign_toplevel_handle_v1_destroy(w->v[i]->h);
    free(w->v[i]->title); free(w->v[i]->app_id); free(w->v[i]);
  }
  free(w->v);
  if (w->sync) wl_callback_destroy(w->sync);
  if (w->list) ext_foreign_toplevel_list_v1_destroy(w->list);
  if (w->sources) ext_foreign_toplevel_image_capture_source_manager_v1_destroy(w->sources);
  if (w->copier) ext_image_copy_capture_manager_v1_destroy(w->copier);
  *w = (Toplevels){0};
}

/* ---------- capturar ---------- */
static void next(Toplevels *w);
static void fr_transform(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t t) {}
static void fr_damage(void *d, struct ext_image_copy_capture_frame_v1 *f, int32_t x, int32_t y, int32_t w, int32_t h) {}
static void fr_time(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t a, uint32_t b, uint32_t c) {}
static void fr_ready(void *d, struct ext_image_copy_capture_frame_v1 *f) {
  Toplevels *w = d;
  struct Shoot *c = w->now;
  w->got(c->slot, &(Grab){c->data, c->w, c->h, c->fmt == WL_SHM_FORMAT_XBGR8888 || c->fmt == WL_SHM_FORMAT_ABGR8888});
  next(w);
}
static void fr_failed(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t why) { next(d); }
static const struct ext_image_copy_capture_frame_v1_listener FR_EV = {fr_transform, fr_damage, fr_time, fr_ready, fr_failed};

static void se_size(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t width, uint32_t height) {
  struct Shoot *c = ((Toplevels *)d)->now;
  if (!c->fr) { c->w = width; c->h = height; } /* si cambia con el buffer ya hecho, ese cuadro falla y se pasa a la siguiente */
}
static void se_shm(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f) {
  struct Shoot *c = ((Toplevels *)d)->now;
  /* con GPU labwc suele dar solo XBGR (rojo y azul al reves): se avisa en Grab.bgr */
  if (!c->fmt_ok && (f == WL_SHM_FORMAT_XRGB8888 || f == WL_SHM_FORMAT_ARGB8888 || f == WL_SHM_FORMAT_XBGR8888 || f == WL_SHM_FORMAT_ABGR8888)) {
    c->fmt = f;
    c->fmt_ok = true;
  }
}
static void se_dmadev(void *d, struct ext_image_copy_capture_session_v1 *s, struct wl_array *a) {}
static void se_dmafmt(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f, struct wl_array *m) {}
static void se_done(void *d, struct ext_image_copy_capture_session_v1 *s) { /* ya se sabe como: pedir un cuadro */
  Toplevels *w = d;
  struct Shoot *c = w->now;
  if (c->fr) return;
  if (!c->fmt_ok || c->w < 8 || c->h < 8 || c->w > 16384 || c->h > 16384 || (int64_t)c->w * c->h > 16777216 ||
      !(c->buf = shm_buffer(c->w, c->h, c->w * 4, c->fmt, &c->data))) { next(w); return; }
  c->fr = ext_image_copy_capture_session_v1_create_frame(c->ses);
  ext_image_copy_capture_frame_v1_add_listener(c->fr, &FR_EV, w);
  ext_image_copy_capture_frame_v1_attach_buffer(c->fr, c->buf);
  ext_image_copy_capture_frame_v1_damage_buffer(c->fr, 0, 0, c->w, c->h);
  ext_image_copy_capture_frame_v1_capture(c->fr);
}
static void se_stopped(void *d, struct ext_image_copy_capture_session_v1 *s) { next(d); }
static const struct ext_image_copy_capture_session_v1_listener SE_EV = {se_size, se_shm, se_dmadev, se_dmafmt, se_done, se_stopped};

static void next(Toplevels *w) {
  shoot_free(w);
  int i = 0;
  while (i < w->n && w->v[i]->slot < 0) i++;
  if (i == w->n) {
    void (*got)(int, const Grab *) = w->got;
    toplevels_free(w);
    malloc_trim(0);
    got(-1, NULL);
    return;
  }
  struct Shoot *c = w->now = calloc(1, sizeof *c);
  c->slot = w->v[i]->slot;
  w->v[i]->slot = -1;
  c->src = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(w->sources, w->v[i]->h);
  c->ses = ext_image_copy_capture_manager_v1_create_session(w->copier, c->src, 0);
  ext_image_copy_capture_session_v1_add_listener(c->ses, &SE_EV, w);
}

/* ---------- la lista ---------- */
static void closed(void *d, struct ext_foreign_toplevel_handle_v1 *h) {}
static void done(void *d, struct ext_foreign_toplevel_handle_v1 *h) {}
static void title(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *v) { Toplevel *t = d; free(t->title); t->title = strdup(v); }
static void app_id(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *v) { Toplevel *t = d; free(t->app_id); t->app_id = strdup(v); }
static void ident(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *v) {}
static const struct ext_foreign_toplevel_handle_v1_listener TOP_EV = {closed, done, title, app_id, ident};
static void added(void *d, struct ext_foreign_toplevel_list_v1 *l, struct ext_foreign_toplevel_handle_v1 *h) {
  Toplevels *w = d;
  Toplevel *t = calloc(1, sizeof *t);
  t->h = h;
  t->slot = -1;
  w->v = realloc(w->v, (w->n + 1) * sizeof *w->v);
  w->v[w->n++] = t;
  ext_foreign_toplevel_handle_v1_add_listener(h, &TOP_EV, t);
}
static void finished(void *d, struct ext_foreign_toplevel_list_v1 *l) {}
static const struct ext_foreign_toplevel_list_v1_listener LIST_EV = {added, finished};
static void listed(void *d, struct wl_callback *cb, uint32_t t) {
  Toplevels *w = d;
  wl_callback_destroy(cb);
  w->sync = NULL;
  ext_foreign_toplevel_list_v1_stop(w->list); /* las que se abran despues no interesan */
  w->ready();
  next(w);
}
static const struct wl_callback_listener SYNC_EV = {listed};
bool toplevels_get(Toplevels *w, void (*ready)(void), void (*got)(int slot, const Grab *g)) {
  if (!G.extl_name || !G.tcap_name || !G.ccap_name) return false;
  w->ready = ready;
  w->got = got;
  w->sources = wl_registry_bind(G.reg, G.tcap_name, &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1);
  w->copier = wl_registry_bind(G.reg, G.ccap_name, &ext_image_copy_capture_manager_v1_interface, 1);
  w->list = wl_registry_bind(G.reg, G.extl_name, &ext_foreign_toplevel_list_v1_interface, 1);
  ext_foreign_toplevel_list_v1_add_listener(w->list, &LIST_EV, w);
  w->sync = wl_display_sync(G.dpy);
  wl_callback_add_listener(w->sync, &SYNC_EV, w);
  return true;
}

/* ---------- la imagen ---------- */
static int black_lines(const Grab *g, bool rows, bool from_end) { /* filas o columnas negras seguidas desde un borde */
  int n = 0, lines = rows ? g->h : g->w, len = rows ? g->w : g->h;
  for (; n < lines; n++) {
    int k = from_end ? lines - 1 - n : n;
    for (int i = 0; i < len; i++) if (g->px[rows ? (size_t)k * g->w + i : (size_t)i * g->w + k] & 0xffffff) return n;
  }
  return n;
}
/* labwc no da la transparencia y la sombra sale negra. La de GTK mide lo mismo a los lados, y lo que le falta arriba lo tiene de mas
 * abajo: asi no se confunde con una pagina negra pegada al borde de abajo */
bool grab_shadow(const Grab *g, int *side, int *top, int *bottom) {
  *side = black_lines(g, false, false);
  if (!*side || *side * 2 > g->w - 16 || black_lines(g, false, true) != *side) return false;
  *top = black_lines(g, true, false);
  *bottom = MIN(black_lines(g, true, true), 2 * *side - *top);
  return *top > 0 && *bottom > 0 && *top + *bottom <= g->h - 16;
}

/* ---------- pantallas ----------
 * Con wlr-screencopy: lo tienen todas las versiones de labwc, tambien las que aun no capturan ventanas (Debian 13) */
struct ScreenShoot {
  struct zwlr_screencopy_frame_v1 *fr;
  struct wl_buffer *buf;
  void *data;
  int w, h, transform;
  uint32_t fmt;
  void (*got)(void *u, uint32_t *px, int w, int h);
  void *u;
};
uint32_t *grab_copy(const Grab *g, int transform, int *w, int *h) {
  bool side = transform & 1, flip = transform & 4;
  int W = side ? g->h : g->w, H = side ? g->w : g->h, turn = transform & 3;
  uint32_t *px = malloc((size_t)W * H * 4), *d = px;
  /* de donde sale el pixel 0,0 y cuanto se avanza en la original por cada columna y fila */
  ptrdiff_t row = g->w, last = row * (g->h - 1), end = g->w - 1;
  ptrdiff_t at = (ptrdiff_t[]){0, last, last + end, end}[turn], dx = (ptrdiff_t[]){1, -row, -1, row}[turn], dy = (ptrdiff_t[]){row, 1, -row, -1}[turn];
  if (flip) { at += dx * (W - 1); dx = -dx; }
  for (int y = 0; px && y < H; y++, at += dy) {
    const uint32_t *s = g->px + at;
    for (int x = 0; x < W; x++) {
      uint32_t p = s[x * dx];
      *d++ = 0xff000000u | (g->bgr ? (p & 0xff) << 16 | (p & 0xff00) | (p >> 16 & 0xff) : p);
    }
  }
  *w = W; *h = H;
  return px;
}
void screen_free(struct ScreenShoot *c) {
  if (!c) return;
  if (c->fr) zwlr_screencopy_frame_v1_destroy(c->fr);
  if (c->buf) wl_buffer_destroy(c->buf);
  if (c->data) munmap(c->data, (size_t)c->w * c->h * 4);
  free(c);
}
static void sc_failed(void *d, struct zwlr_screencopy_frame_v1 *f) { struct ScreenShoot *c = d; c->got(c->u, NULL, 0, 0); }
static void sc_buffer(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t fmt, uint32_t w, uint32_t h, uint32_t stride) {
  struct ScreenShoot *c = d;
  bool ok = fmt == WL_SHM_FORMAT_XRGB8888 || fmt == WL_SHM_FORMAT_ARGB8888 || fmt == WL_SHM_FORMAT_XBGR8888 || fmt == WL_SHM_FORMAT_ABGR8888;
  if (!ok || c->buf || !w || !h || w > 16384 || h > 16384 || stride != w * 4) { sc_failed(c, f); return; }
  c->fmt = fmt; c->w = w; c->h = h;
  if ((c->buf = shm_buffer(w, h, stride, fmt, &c->data))) zwlr_screencopy_frame_v1_copy(f, c->buf);
  else sc_failed(c, f);
}
static void sc_flags(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t flags) {}
static void sc_ready(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t hi, uint32_t lo, uint32_t ns) {
  struct ScreenShoot *c = d;
  int w, h;
  uint32_t *px = grab_copy(&(Grab){c->data, c->w, c->h, c->fmt == WL_SHM_FORMAT_XBGR8888 || c->fmt == WL_SHM_FORMAT_ABGR8888}, c->transform, &w, &h);
  c->got(c->u, px, w, h);
}
static const struct zwlr_screencopy_frame_v1_listener SC_EV = {.buffer = sc_buffer, .flags = sc_flags, .ready = sc_ready, .failed = sc_failed};
struct ScreenShoot *screen_shoot(const Output *o, void (*got)(void *u, uint32_t *px, int w, int h), void *u) {
  if (!G.scopy_name) return NULL;
  struct ScreenShoot *c = calloc(1, sizeof *c);
  c->transform = o->transform; c->got = got; c->u = u;
  struct zwlr_screencopy_manager_v1 *m = wl_registry_bind(G.reg, G.scopy_name, &zwlr_screencopy_manager_v1_interface, 1);
  c->fr = zwlr_screencopy_manager_v1_capture_output(m, 1, o->wl);
  zwlr_screencopy_frame_v1_add_listener(c->fr, &SC_EV, c);
  zwlr_screencopy_manager_v1_destroy(m); /* el cuadro sigue vivo */
  return c;
}

/* core/surface.c: superficies: buffers, repintar solo lo que cambio, capas, popups y tamanos */
#include "core/core.h"
#include "ext-session-lock.h"

static struct xdg_positioner *bar_positioner(int ax, int ay, int aw, int ah, int w, int h, bool up);

/* ---------- buffers ---------- */
static void buf_release(void *d, struct wl_buffer *b) { ((Buf *)d)->busy = false; }
static const struct wl_buffer_listener BUF_EV = {buf_release};
void buf_free(Buf *b) {
  if (b->img) pixman_image_unref(b->img);
  if (b->b) wl_buffer_destroy(b->b);
  if (b->data) munmap(b->data, b->size);
  memset(b, 0, sizeof *b);
}
struct wl_buffer *shm_buffer(int w, int h, int stride, uint32_t fmt, void **data) {
  size_t size = (size_t)stride * h;
  int fd = memfd_create("labwc-shell", MFD_CLOEXEC);
  struct wl_buffer *b = NULL;
  void *m = NULL;
  if (fd >= 0 && !ftruncate(fd, size) && (!data || (m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) != MAP_FAILED)) {
    struct wl_shm_pool *pool = wl_shm_create_pool(G.shm, fd, size);
    b = wl_shm_pool_create_buffer(pool, 0, w, h, stride, fmt);
    wl_shm_pool_destroy(pool);
    if (data) *data = m;
  }
  if (fd >= 0) close(fd);
  return b;
}
static bool buf_alloc(Buf *b, int w, int h, bool half) {
  buf_free(b);
  int stride = half ? (w * 2 + 3) & ~3 : w * 4;
  if (!(b->b = shm_buffer(w, h, stride, half ? WL_SHM_FORMAT_RGB565 : WL_SHM_FORMAT_ARGB8888, &b->data))) return false;
  wl_buffer_add_listener(b->b, &BUF_EV, b);
  b->size = (size_t)stride * h; b->w = w; b->h = h; b->stride = stride;
  b->img = pixman_image_create_bits_no_clear(half ? PIXMAN_r5g6b5 : PIXMAN_a8r8g8b8, w, h, b->data, stride);
  if (half) pixman_image_set_dither(b->img, PIXMAN_DITHER_ORDERED_BLUE_NOISE_64);
  return true;
}
static uint32_t tile_hash(const uint8_t *px, int stride, int bpp, int W, int H, int tx, int ty) {
  uint32_t h = 2166136261u;
  int x0 = tx * 64 * bpp, x1 = MIN(W, tx * 64 + 64) * bpp;
  for (int y = ty * 64; y < MIN(H, ty * 64 + 64); y++) {
    const uint8_t *r = px + (size_t)y * stride;
    for (int x = x0; x + 4 <= x1; x += 4) h = (h ^ *(const uint32_t *)(r + x)) * 16777619u;
    if (x1 & 3) h = (h ^ *(const uint16_t *)(r + x1 - 2)) * 16777619u;
  }
  return h;
}
void surf_render(Surf *f) {
  if (!f->configured || !f->paint || !f->w || !f->h) return;
  int W = f->w * f->scale, H = f->h * f->scale;
  Buf *b = !f->buf[0].busy ? &f->buf[0] : !f->buf[1].busy ? &f->buf[1] : NULL;
  if (!b) return; /* ambos en uso: se dibuja al liberarse uno */
  int bi = b - f->buf, oi = !bi;
  bool fresh = false;
  bool half = f->rgb565 && G.rgb565;
  if (b->w != W || b->h != H || (b->stride == W * 4) == half) {
    if (!buf_alloc(b, W, H, half)) return;
    fresh = true;
    /* el otro buffer tiene el tamano viejo: liberarlo si no lo usa el compositor */
    Buf *o = &f->buf[oi];
    if (!o->busy) buf_free(o);
  }
  int ntx = (W + 63) / 64, nty = (H + 63) / 64;
  bool newtiles = !f->tiles || f->ntx != ntx || f->nty != nty;
  if (newtiles) {
    free(f->tiles);
    f->tiles = calloc((size_t)ntx * nty, sizeof *f->tiles);
    f->ntx = ntx; f->nty = nty;
  }
  /* Solo lo que cambio (surf_dirty_rect): se recorta el dibujo a ese rectangulo. Si no se sabe, todo. */
  int *d = f->dmg[bi];
  bool part = !fresh && !f->force && !f->dfull[bi] && d[2] > d[0] && d[3] > d[1] && !newtiles;
  int S = f->scale, cx = 0, cy = 0, cw = W, ch = H;
  if (part) {
    cx = MAX(0, d[0] * S); cy = MAX(0, d[1] * S);
    cw = MIN(W, d[2] * S) - cx; ch = MIN(H, d[3] * S) - cy;
    if (cw <= 0 || ch <= 0) { f->dirty = false; memset(d, 0, sizeof f->dmg[bi]); return; }
    pixman_region32_t r;
    pixman_region32_init_rect(&r, cx, cy, cw, ch);
    pixman_image_set_clip_region32(b->img, &r);
    pixman_region32_fini(&r);
  }
  pixman_color_t clear = {0};
  pixman_image_t *src = pixman_image_create_solid_fill(&clear);
  pixman_image_composite32(PIXMAN_OP_SRC, src, NULL, b->img, 0, 0, 0, 0, cx, cy, cw, ch);
  pixman_image_unref(src);
  Ctx c = {b->img, f->scale};
  f->paint(f, &c);
  if (part) pixman_image_set_clip_region32(b->img, NULL);
  f->dirty = false;
  memset(d, 0, sizeof f->dmg[bi]);
  f->dfull[bi] = false;
  /* Ahorro de bateria: comparar con el dibujo anterior por cuadros de 64 px (solo los de la zona dibujada).
   * Si nada cambio no se manda nada (labwc ni se entera); si cambio un pedazo, solo ese se sube a la GPU. */
  int tx0 = cx / 64, ty0 = cy / 64, tx1 = (cx + cw - 1) / 64, ty1 = (cy + ch - 1) / 64;
  int x0 = ntx, y0 = nty, x1 = -1, y1 = -1;
  bool full = f->force || newtiles;
  const uint8_t *px = b->data;
  for (int ty = ty0; ty <= ty1 && f->tiles; ty++)
    for (int tx = tx0; tx <= tx1; tx++) {
      uint32_t h = tile_hash(px, b->stride, half ? 2 : 4, W, H, tx, ty), *t = &f->tiles[ty * ntx + tx];
      if (*t != h) { *t = h; x0 = MIN(x0, tx); x1 = MAX(x1, tx); y0 = MIN(y0, ty); y1 = MAX(y1, ty); }
    }
  f->force = false;
  if (!full && x1 < 0) return; /* identico a lo que ya se ve */
  wl_surface_set_buffer_scale(f->s, f->scale);
  wl_surface_attach(f->s, b->b, 0, 0);
  if (full || !f->tiles) wl_surface_damage_buffer(f->s, 0, 0, W, H);
  else wl_surface_damage_buffer(f->s, x0 * 64, y0 * 64, (x1 - x0 + 1) * 64, (y1 - y0 + 1) * 64);
  wl_surface_commit(f->s);
  b->busy = true;
}
void surf_dirty(Surf *f) { f->dirty = true; f->dfull[0] = f->dfull[1] = true; }
void surf_dirty_rect(Surf *f, int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  f->dirty = true;
  for (int i = 0; i < 2; i++) {
    if (f->dfull[i]) continue;
    int *d = f->dmg[i];
    if (d[2] <= d[0] || d[3] <= d[1]) { d[0] = x; d[1] = y; d[2] = x + w; d[3] = y + h; }
    else { d[0] = MIN(d[0], x); d[1] = MIN(d[1], y); d[2] = MAX(d[2], x + w); d[3] = MAX(d[3], y + h); }
  }
}

/* ---------- superficies ---------- */
static void ls_configure(void *d, struct zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h) {
  Surf *f = d;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  bool changed = !f->configured || (int)w != f->w || (int)h != f->h;
  if (w) f->w = w;
  if (h) f->h = h;
  f->configured = true;
  if (f->on_configure) { if (changed) f->on_configure(f); else wl_surface_commit(f->s); }
  else { if (changed && f->on_resize) f->on_resize(f); surf_dirty(f); f->force = true; }
}
static void ls_closed(void *d, struct zwlr_layer_surface_v1 *ls) {
  Surf *f = d;
  if (f->closed) f->closed(f);
}
static const struct zwlr_layer_surface_v1_listener LS_EV = {ls_configure, ls_closed};

void surf_init(Surf *f) { /* f: en ceros o ya usada */
  if (f->s) surf_destroy(f); /* seguia viva: borrarla sin sacarla de la lista la dejaria dando vueltas sobre si misma */
  memset(f, 0, sizeof *f);
  wl_list_init(&f->link);
}

/* superficies sin pantalla fija (menu Inicio, avisos): usar la escala de la pantalla donde caen */
static void s_enter(void *d, struct wl_surface *s, struct wl_output *wo) {
  Surf *f = d;
  Output *o;
  wl_list_for_each(o, &G.outputs, link) if (o->wl == wo) {
    f->out = o;
    if (f->scale != o->scale) { f->scale = o->scale; surf_dirty(f); f->force = true; }
  }
}
static void s_leave(void *d, struct wl_surface *s, struct wl_output *wo) {}
static const struct wl_surface_listener SURF_EV = {s_enter, s_leave};

static int out_scale(Output *o) {
  if (o) return o->scale;
  Output *x;
  int s = 1;
  wl_list_for_each(x, &G.outputs, link) { s = x->scale; break; }
  return s;
}
void surf_plain(Surf *f, int w, int h) {
  f->scale = out_scale(f->out);
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_add_listener(f->s, &SURF_EV, f);
  f->w = w; f->h = h; f->configured = true; surf_dirty(f); f->force = true;
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}
void surf_layer(Surf *f, Output *o, uint32_t layer, uint32_t anchor, int w, int h, int zone, const char *ns) {
  f->out = o;
  f->scale = out_scale(o);
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_add_listener(f->s, &SURF_EV, f);
  f->ls = zwlr_layer_shell_v1_get_layer_surface(G.layer, f->s, o ? o->wl : NULL, layer, ns);
  zwlr_layer_surface_v1_set_anchor(f->ls, anchor);
  zwlr_layer_surface_v1_set_size(f->ls, w, h);
  zwlr_layer_surface_v1_set_exclusive_zone(f->ls, zone);
  zwlr_layer_surface_v1_add_listener(f->ls, &LS_EV, f);
  f->w = w; f->h = h;
  wl_surface_commit(f->s);
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}
/* No es un popup: esos se quedan con el raton y el teclado de todo el escritorio (ni rueda ni Alt+Tab en lo demas).
 * Esta solo tiene el teclado, y cuando se va a otra ventana se cierra sola. x: desde la izquierda de la barra */
void surf_flyout(Surf *f, Surf *bar, int x, int w, int h) {
  f->flyout = true;
  surf_layer(f, bar->out, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, (S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) |
             ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, 0, "labwc-flyout");
  zwlr_layer_surface_v1_set_margin(f->ls, 0, 0, 0, CLAMP(x, 0, MAX(0, bar->w - w)));
  zwlr_layer_surface_v1_set_keyboard_interactivity(f->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
  wl_surface_commit(f->s);
  kb_acquire();
}
static int focus_lost_fire(sd_event_source *src, uint64_t t, void *u) {
  sd_event_source_unref(src);
  Surf *f;
  wl_list_for_each(f, &G.surfs, link) if (f == u) { if (f->closed) f->closed(f); break; } /* si no esta, ya se cerro */
  return 0;
}
void surf_focus_lost(struct wl_surface *s) {
  Surf *f = s ? wl_surface_get_user_data(s) : NULL;
  if (f && f->flyout) timer_after(0, focus_lost_fire, f); /* despues: cerrar suelta el teclado que esta avisando */
}
static void lks_configure(void *d, struct ext_session_lock_surface_v1 *l, uint32_t serial, uint32_t w, uint32_t h) {
  Surf *f = d;
  ext_session_lock_surface_v1_ack_configure(l, serial);
  if (w) f->w = w;
  if (h) f->h = h;
  f->configured = true; surf_dirty(f); f->force = true;
}
static const struct ext_session_lock_surface_v1_listener LKS_EV = {lks_configure};
void surf_lock(Surf *f, Output *o, struct ext_session_lock_v1 *lk) {
  f->out = o;
  f->scale = out_scale(o);
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_add_listener(f->s, &SURF_EV, f);
  f->lks = ext_session_lock_v1_get_lock_surface(lk, f->s, o->wl);
  ext_session_lock_surface_v1_add_listener(f->lks, &LKS_EV, f);
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}
void surf_resize(Surf *f, int w, int h) {
  if (f->ls && (w != f->w || h != f->h)) {
    zwlr_layer_surface_v1_set_size(f->ls, w, h);
    f->configured = false;
    wl_surface_commit(f->s);
  }
}

static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial) {
  Surf *f = d;
  xdg_surface_ack_configure(xs, serial);
  f->configured = true;
  surf_dirty(f);
  f->force = true;
}
static const struct xdg_surface_listener XS_EV = {xs_configure};
static void xp_configure(void *d, struct xdg_popup *p, int32_t x, int32_t y, int32_t w, int32_t h) {
  Surf *f = d;
  if (w > 0) f->w = w;
  if (h > 0) f->h = h;
}
static void xp_done(void *d, struct xdg_popup *p) {
  Surf *f = d;
  if (f->closed) f->closed(f);
}
static void xp_repositioned(void *d, struct xdg_popup *p, uint32_t t) {}
/* mismo lugar, otro alto (una lista que se despliega); sin soporte se queda como esta y se desplaza */
bool surf_popup_resize(Surf *f, int ax, int ay, int aw, int ah, int w, int h, bool up) {
  if (!f->xp || xdg_popup_get_version(f->xp) < 3) return false;
  if (w == f->w && h == f->h) return true;
  struct xdg_positioner *p = bar_positioner(ax, ay, aw, ah, w, h, up);
  xdg_popup_reposition(f->xp, p, 0);
  xdg_positioner_destroy(p);
  return true;
}
static const struct xdg_popup_listener XP_EV = {xp_configure, xp_done, xp_repositioned};

static struct xdg_positioner *bar_positioner(int ax, int ay, int aw, int ah, int w, int h, bool up) {
  struct xdg_positioner *p = xdg_wm_base_create_positioner(G.wm);
  xdg_positioner_set_size(p, w, h);
  xdg_positioner_set_anchor_rect(p, ax, ay, MAX(aw, 1), MAX(ah, 1));
  xdg_positioner_set_anchor(p, up ? XDG_POSITIONER_ANCHOR_TOP_LEFT : XDG_POSITIONER_ANCHOR_BOTTOM_LEFT);
  xdg_positioner_set_gravity(p, up ? XDG_POSITIONER_GRAVITY_TOP_RIGHT : XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
  xdg_positioner_set_constraint_adjustment(p, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y |
                                                  XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
  return p;
}
void surf_popup(Surf *f, Surf *parent, int ax, int ay, int aw, int ah, int w, int h, bool up) {
  f->out = parent->out;
  f->scale = parent->scale;
  f->w = w; f->h = h;
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_set_user_data(f->s, f);
  f->xs = xdg_wm_base_get_xdg_surface(G.wm, f->s);
  xdg_surface_add_listener(f->xs, &XS_EV, f);
  struct xdg_positioner *p = bar_positioner(ax, ay, aw, ah, w, h, up);
  f->xp = xdg_surface_get_popup(f->xs, NULL, p);
  xdg_positioner_destroy(p);
  xdg_popup_add_listener(f->xp, &XP_EV, f);
  zwlr_layer_surface_v1_get_popup(parent->ls, f->xp);
  if (!G.popup_nograb) xdg_popup_grab(f->xp, G.seat, G.serial);
  G.popup_nograb = false;
  wl_surface_commit(f->s);
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}

/* submenu: popup hijo de otro popup, a la derecha del renglon (a la izquierda si no cabe) */
void surf_subpopup(Surf *f, Surf *parent, int ax, int ay, int aw, int ah, int w, int h) {
  f->out = parent->out;
  f->scale = parent->scale;
  f->w = w; f->h = h;
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_set_user_data(f->s, f);
  f->xs = xdg_wm_base_get_xdg_surface(G.wm, f->s);
  xdg_surface_add_listener(f->xs, &XS_EV, f);
  struct xdg_positioner *p = xdg_wm_base_create_positioner(G.wm);
  xdg_positioner_set_size(p, w, h);
  xdg_positioner_set_anchor_rect(p, ax, ay, MAX(aw, 1), MAX(ah, 1));
  xdg_positioner_set_anchor(p, XDG_POSITIONER_ANCHOR_TOP_RIGHT);
  xdg_positioner_set_gravity(p, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
  xdg_positioner_set_constraint_adjustment(p, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
  f->xp = xdg_surface_get_popup(f->xs, parent->xs, p);
  xdg_positioner_destroy(p);
  xdg_popup_add_listener(f->xp, &XP_EV, f);
  wl_surface_commit(f->s);
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}

void surf_destroy(Surf *f) {
  if (G.focus == f) G.focus = NULL;
  wl_list_remove(&f->link);
  wl_list_init(&f->link);
  if (f->xp) xdg_popup_destroy(f->xp);
  if (f->xs) xdg_surface_destroy(f->xs);
  if (f->lks) ext_session_lock_surface_v1_destroy(f->lks);
  if (f->ls) zwlr_layer_surface_v1_destroy(f->ls);
  if (f->s) wl_surface_destroy(f->s);
  buf_free(&f->buf[0]);
  buf_free(&f->buf[1]);
  free(f->tiles);
  f->tiles = NULL;
  f->xp = NULL; f->xs = NULL; f->ls = NULL; f->lks = NULL; f->s = NULL;
  f->configured = false;
}

void bar_dirty_all(void) {
  Output *o;
  wl_list_for_each(o, &G.outputs, link) surf_dirty(&o->bar);
}

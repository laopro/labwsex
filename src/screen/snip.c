/* screen/snip.c: recortador de pantalla (Win+Shift+S): zona, ventana y pantalla */
/* Recortador de pantalla (Win+Shift+S) como el de Windows 10: congela la imagen de cada pantalla (core/capture.c) y
 * arriba una barrita con recorte rectangular, de ventana y de pantalla completa.
 * Todo se libera al cerrar. shot.sh copia, guarda y avisa. */
#include "screen/screen.h"
#include <png.h>

#define MAX_SHOTS 8
#define BTN 46          /* botones de la barrita */
#define SEP 9           /* hueco antes de la x */
#define TB_W (4 * BTN + SEP)
#define TB_H 46
#define TB_Y 0          /* pegada arriba, como Windows 10 */
enum { M_RECT, M_WIN, M_FULL, M_CLOSE };
static int mode = M_RECT; /* el ultimo que se uso, como Windows */

typedef struct Shot Shot;
typedef struct { Shot *s; Found f; } WRect; /* ventana encontrada en una pantalla */
struct Shot {
  Surf surf; /* primero: los eventos llegan con el Surf */
  Output *o;
  struct ScreenShoot *job; /* mientras llega su imagen */
  uint32_t *px; /* imagen congelada, en pixeles reales */
  int w, h;
  pixman_image_t *img;
};

static struct {
  bool open, grabbing, drag, close_menus; /* close_menus: cerrar menus cuando la imagen congelada ya se ve */
  Shot s[MAX_SHOTS];
  int n, gen;
  Shot *at; /* donde se arrastra */
  int x0, y0, x1, y1;
  int hbtn;          /* boton de la barrita bajo el raton, -1 ninguno */
  WRect *wr; int nwr, hwin, miss; /* miss: las que labwc no dejo capturar; ventanas y la que esta bajo el raton */
  Toplevels all; sd_event_source *late;
} P = {.hbtn = -1, .hwin = -1};

bool snip_open(void) { return P.open; }

void snip_close(void) {
  if (!P.open && !P.grabbing) return;
  bool was = P.open;
  P.gen++;
  for (int i = 0; i < P.n; i++) {
    Shot *s = &P.s[i];
    if (was) surf_destroy(&s->surf);
    if (s->img) pixman_image_unref(s->img);
    free(s->px);
    screen_free(s->job);
  }
  memset(P.s, 0, sizeof P.s);
  toplevels_free(&P.all);
  P.late = sd_event_source_disable_unref(P.late);
  for (int i = 0; i < P.nwr; i++) free(P.wr[i].f.vis);
  free(P.wr); P.wr = NULL; P.nwr = 0; P.hwin = -1;
  P.hbtn = -1;
  P.n = 0;
  P.open = P.grabbing = P.drag = false;
  P.at = NULL;
  if (was) kb_release();
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}

static bool png_write(const char *path, const Shot *s, int x, int y, int w, int h) {
  uint8_t *rgb = malloc((size_t)w * h * 3), *d = rgb;
  for (int j = 0; rgb && j < h; j++) {
    const uint32_t *p = s->px + (size_t)(y + j) * s->w + x;
    for (int i = 0; i < w; i++) { *d++ = p[i] >> 16; *d++ = p[i] >> 8; *d++ = p[i]; }
  }
  png_image png = {.version = PNG_IMAGE_VERSION, .width = w, .height = h, .format = PNG_FORMAT_RGB};
  bool ok = rgb && png_image_write_to_file(&png, path, 0, rgb, 0, NULL);
  free(rgb);
  return ok;
}
static void save(const Shot *s, int x, int y, int w, int h) {
  char *png = path_join(G.rt, "labwc-snip.png"), *sh = path_join(G.cfg, "shot.sh");
  bool ok = w > 0 && h > 0 && png_write(png, s, x, y, w, h);
  snip_close();
  if (ok) { const char *v[] = {sh, "done", png, NULL}; spawn(v, -1); }
  else notify_local("Screenshot", "dialog-error", "Screenshot failed", "Could not write the image");
  free(png); free(sh);
}

/* ---------- dibujo ---------- */
static void dirty_all(void) { for (int i = 0; i < P.n; i++) surf_dirty(&P.s[i].surf); }
static void sel_rect(int *x, int *y, int *w, int *h) {
  *x = MIN(P.x0, P.x1); *y = MIN(P.y0, P.y1);
  *w = abs(P.x1 - P.x0); *h = abs(P.y1 - P.y0);
}
static void label(Ctx *c, int x, int y, int w, int h, uint32_t bg, const char *t) {
  fill_round(c, x, y, w, h, 6, bg);
  int tw = text_width(c, F_NORMAL, t);
  text_draw(c, F_NORMAL, x + (w - tw) / 2, y, h, w, C_FG, t);
}
static int close_menus(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  if ((int)(intptr_t)u != P.gen || !P.open) return 0;
  pane_close();
  launcher_close();
  menu_close();
  return 0;
}
/* ---------- iconos de la barrita (dibujados aqui, trazo blanco como los de Windows) ---------- */
static void line(Ctx *c, int x0, int y0, int x1, int y1, int t, uint32_t col) {
  int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
  for (;;) {
    fill(c, x0, y0, t, t, col);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * e;
    if (e2 >= dy) { e += dy; x0 += sx; }
    if (e2 <= dx) { e += dx; y0 += sy; }
  }
}
static void glyph(Ctx *c, int k, int x, int y) { /* 20x20 */
  uint32_t w = C_FG;
  switch (k) {
  case M_RECT: /* rectangulo con esquina de seleccion */
    for (int i = 0; i < 18; i += 3) { fill(c, x + 1 + i, y + 4, 2, 1, w); fill(c, x + 1 + i, y + 15, 2, 1, w); }
    for (int i = 0; i < 12; i += 3) { fill(c, x + 1, y + 4 + i, 1, 2, w); fill(c, x + 18, y + 4 + i, 1, 2, w); }
    break;
  case M_WIN: frame(c, x + 1, y + 3, 18, 14, w); fill(c, x + 1, y + 3, 18, 3, w); break; /* ventana con barra de titulo */
  case M_FULL: frame(c, x + 1, y + 2, 18, 13, w); fill(c, x + 9, y + 15, 2, 3, w); fill(c, x + 5, y + 18, 10, 1, w); break; /* monitor */
  case M_CLOSE: line(c, x + 4, y + 4, x + 15, y + 15, 1, w); line(c, x + 15, y + 4, x + 4, y + 15, 1, w); break;
  }
}
static int btn_x(int i) { return i * BTN + (i == M_CLOSE ? SEP : 0); }
static int tb_hit(Surf *f, int x, int y) {
  int tx = (f->w - TB_W) / 2;
  if (y < TB_Y || y >= TB_Y + TB_H || x < tx || x >= tx + TB_W) return -1;
  for (int i = 0; i <= M_CLOSE; i++) if (x >= tx + btn_x(i) && x < tx + btn_x(i) + BTN) return i;
  return -2; /* dentro de la barrita pero en el hueco */
}
static void toolbar(Ctx *c, Surf *f) {
  int tx = (f->w - TB_W) / 2;
  fill(c, tx, TB_Y, TB_W, TB_H, C_BG);
  frame(c, tx, TB_Y, TB_W, TB_H, C_BORDER);
  for (int i = 0; i <= M_CLOSE; i++) {
    int bx = tx + btn_x(i);
    if (i == mode && i < M_FULL) fill(c, bx + 1, TB_Y + 1, BTN - 2, TB_H - 2, C_HOVER);
    if (i == P.hbtn) fill(c, bx + 1, TB_Y + 1, BTN - 2, TB_H - 2, i == M_CLOSE ? C_RED : C_HOVER);
    glyph(c, i, bx + (BTN - 20) / 2, TB_Y + (TB_H - 20) / 2);
  }
  fill(c, tx + btn_x(M_CLOSE) - SEP / 2 - 1, TB_Y + 10, 1, TB_H - 20, C_BORDER);
}
static void dim_outside(Ctx *c, Surf *f, int x, int y, int w, int h, uint32_t dim) {
  fill(c, 0, 0, f->w, y, dim);
  fill(c, 0, y + h, f->w, f->h - y - h, dim);
  fill(c, 0, y, x, h, dim);
  fill(c, x + w, y, f->w - x - w, h, dim);
}
static void paint(Surf *f, Ctx *c) {
  if (P.close_menus && f->data == &P.s[0]) { P.close_menus = false; timer_after(60, close_menus, (void *)(intptr_t)P.gen); } /* un cuadro despues */
  Shot *s = f->data;
  int W = f->w * f->scale, H = f->h * f->scale;
  if (s->img) pixman_image_composite32(PIXMAN_OP_SRC, s->img, NULL, c->img, 0, 0, 0, 0, 0, 0, W, H);
  const uint32_t dim = 0x73000000;
  if (P.drag && P.at == s && mode == M_RECT) {
    int x, y, w, h;
    sel_rect(&x, &y, &w, &h);
    dim_outside(c, f, x, y, w, h, dim);
    fill(c, x - 1, y - 1, w + 2, 1, C_ACCENT_HI); fill(c, x - 1, y + h, w + 2, 1, C_ACCENT_HI);
    fill(c, x - 1, y, 1, h, C_ACCENT_HI); fill(c, x + w, y, 1, h, C_ACCENT_HI);
    char t[32];
    snprintf(t, sizeof t, "%d × %d", w * s->w / f->w, h * s->h / f->h);
    int ly = y + h + 8 + 26 <= f->h ? y + h + 8 : MAX(0, y - 34);
    label(c, CLAMP(x + w - 110, 0, f->w - 110), ly, 110, 26, C_BG, t);
    return;
  }
  if (mode == M_WIN && P.hwin >= 0 && P.wr[P.hwin].s == s) { /* la ventana bajo el raton, clara */
    Found *r = &P.wr[P.hwin].f;
    int x = (r->x - r->tx) * f->w / s->w, y = (r->y - r->ty) * f->h / s->h, w = (r->w + 2 * r->tx) * f->w / s->w, h = (r->h + r->ty + r->tx) * f->h / s->h;
    int x0 = MAX(0, x), y0 = MAX(0, y), x1 = MIN(f->w, x + w), y1 = MIN(f->h, y + h);
    dim_outside(c, f, x0, y0, x1 - x0, y1 - y0, dim);
    frame(c, x0, y0, x1 - x0, y1 - y0, C_ACCENT_HI);
  } else fill(c, 0, 0, f->w, f->h, dim);
  if (!P.drag) toolbar(c, f);
}
static void image_fit(Shot *s) { /* la imagen en pixeles reales -> el buffer de la superficie */
  int W = s->surf.w * s->surf.scale, H = s->surf.h * s->surf.scale;
  if (!s->img || !W || !H) return;
  pixman_transform_t t;
  pixman_transform_init_scale(&t, pixman_double_to_fixed((double)s->w / W), pixman_double_to_fixed((double)s->h / H));
  pixman_image_set_transform(s->img, &t);
  pixman_image_set_filter(s->img, W == s->w ? PIXMAN_FILTER_NEAREST : PIXMAN_FILTER_BILINEAR, NULL, 0);
}

/* ---------- ventana: cada una se captura aparte (core/capture.c) y se busca en la imagen congelada (snip_find.c) ----------
 * Todo antes de mostrar el recortador: al quitarles el teclado muchas se redibujan, y una terminal o un video cambian solos */
static void show(void);
static void win_listed(void) { for (int i = 0; i < P.all.n; i++) P.all.v[i]->slot = i; P.miss = P.all.n; } /* todas */
static void win_add(WRect r) {
  P.wr = realloc(P.wr, (P.nwr + 1) * sizeof *P.wr);
  P.wr[P.nwr++] = r;
}
static void win_got(int slot, const Grab *g) {
  if (!g) { show(); return; } /* ya no hay mas */
  P.miss--;
  int w, h;
  uint32_t *px = grab_copy(g, WL_OUTPUT_TRANSFORM_NORMAL, &w, &h); /* como la imagen congelada, para comparar pixel con pixel */
  for (int i = 0; px && i < P.n; i++) {
    Shot *s = &P.s[i];
    WRect r = {.s = s};
    if (!s->px || !snip_find(&(Grab){s->px, s->w, s->h}, &(Grab){px, w, h}, MAX(1, s->o->scale), &r.f)) continue;
    win_add(r);
  }
  free(px);
}
static void win_framed(void) { /* cuadros de dialogo y demas que labwc no dejo capturar */
  for (int i = 0; P.miss > 0 && i < P.n; i++) {
    Shot *s = &P.s[i];
    Found f[32];
    int n = s->px ? snip_frames(&(Grab){s->px, s->w, s->h}, MAX(1, s->o->scale), f, 32) : 0;
    for (int k = 0; k < n; k++) {
      bool known = false;
      for (int j = 0; j < P.nwr; j++) known |= P.wr[j].s == s && abs(P.wr[j].f.x - f[k].x) < 3 && abs(P.wr[j].f.y - f[k].y) < 3;
      if (known) free(f[k].vis);
      else win_add((WRect){.s = s, .f = f[k]});
    }
  }
  P.miss = 0;
}
static int seen_in(const Found *f, int x0, int y0, int x1, int y1, int *all) { /* celdas de f que se ven en esa zona, y cuantas hay */
  int n = 0;
  *all = 0;
  for (int j = 0; j < f->vh; j++)
    for (int i = 0; i < f->vw; i++) {
      int x = f->x + i * CELL + CELL / 2, y = f->y + j * CELL + CELL / 2;
      if (x < x0 || x >= x1 || y < y0 || y >= y1) continue;
      ++*all;
      n += f->vis[j * f->vw + i];
    }
  return n;
}
static bool bar_covers(const Found *a, const Found *b) { /* la barra de titulo de a tapa a b */
  int all, n = seen_in(b, a->x, a->y - a->ty, a->x + a->w, a->y, &all);
  return n * 2 < all;
}
/* ¿a esta delante de b? Lo dice la barra de titulo (dos terminales tienen el mismo fondo); si no, de cual se ve mas donde se enciman */
static bool in_front(const Found *a, const Found *b) {
  bool ca = bar_covers(a, b), cb = bar_covers(b, a);
  if (ca != cb) return ca;
  int x0 = MAX(a->x, b->x), y0 = MAX(a->y, b->y), x1 = MIN(a->x + a->w, b->x + b->w), y1 = MIN(a->y + a->h, b->y + b->h), all;
  int na = seen_in(a, x0, y0, x1, y1, &all), nb = seen_in(b, x0, y0, x1, y1, &all);
  return na != nb ? na > nb : a->q > b->q;
}
static int win_at(Surf *f, int x, int y) { /* la ventana que se ve en ese punto */
  Shot *s = f->data;
  int px = x * s->w / f->w, py = y * s->h / f->h;
  int pick = -1;
  for (int k = 0; k < 2 * P.nwr && (k < P.nwr || pick < 0); k++) { /* 2a vuelta: aunque no se vea ahi (la tapa el puntero congelado) */
    int i = k % P.nwr;
    Found *r = &P.wr[i].f;
    if (P.wr[i].s != s || px < r->x - r->tx || py < r->y - r->ty || px >= r->x + r->w + r->tx || py >= r->y + r->h + r->tx) continue;
    int cx = CLAMP(px - r->x, 0, r->w - 1) / CELL, cy = CLAMP(py - r->y, 0, r->h - 1) / CELL;
    /* en el marco o la barra lo decide la celda de contenido mas cercana; si dos se ven ahi (fondos iguales), la mas completa */
    if ((k >= P.nwr || r->vis[cy * r->vw + cx]) && (pick < 0 || in_front(r, &P.wr[pick].f))) pick = i;
  }
  return pick;
}

/* ---------- raton y teclado ---------- */
static void set_mode(int m) {
  mode = m;
  P.hwin = -1;
  dirty_all();
}
static void save_rect(void) {
  Shot *s = P.at;
  Surf *f = &s->surf;
  int rx, ry, w, h;
  sel_rect(&rx, &ry, &w, &h);
  int ix = rx * s->w / f->w, iy = ry * s->h / f->h;
  save(s, ix, iy, MIN(s->w - ix, (w * s->w + f->w - 1) / f->w), MIN(s->h - iy, (h * s->h + f->h - 1) / f->h));
}
static void press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  Shot *s = f->data;
  if (button != 0x110) { snip_close(); return; }
  if (P.drag) { /* segundo clic: la otra esquina */
    if (P.x0 != P.x1 && P.y0 != P.y1) save_rect();
    return;
  }
  int b = tb_hit(f, x, y);
  if (b == M_CLOSE) { snip_close(); return; }
  if (b == M_FULL) { save(s, 0, 0, s->w, s->h); return; }
  if (b >= 0) { set_mode(b); return; }
  if (b == -2) return;
  if (mode == M_WIN) {
    int i = win_at(f, x, y);
    if (i < 0) return;
    Found *r = &P.wr[i].f;
    int x0 = MAX(0, r->x - r->tx), y0 = MAX(0, r->y - r->ty);
    save(s, x0, y0, MIN(s->w, r->x + r->w + r->tx) - x0, MIN(s->h, r->y + r->h + r->tx) - y0);
    return;
  }
  P.drag = true; P.at = s;
  P.x0 = P.x1 = x; P.y0 = P.y1 = y;
  dirty_all();
}
static void motion(Surf *f, int x, int y) {
  if (!P.drag) {
    int b = tb_hit(f, x, y), w = mode == M_WIN && b == -1 ? win_at(f, x, y) : -1;
    if (b < 0) b = -1;
    if (b != P.hbtn || w != P.hwin) { bool all = b != P.hbtn; P.hbtn = b; P.hwin = w; if (all) dirty_all(); else surf_dirty(f); }
    return;
  }
  if (P.at != f->data) return;
  /* arrastrando: solo se redibuja donde estaba y donde queda el recuadro (con su letrero), no toda la pantalla */
  int ax, ay, aw, ah, bx, by, bw, bh;
  sel_rect(&ax, &ay, &aw, &ah);
  P.x1 = CLAMP(x, 0, f->w); P.y1 = CLAMP(y, 0, f->h);
  sel_rect(&bx, &by, &bw, &bh);
  int x0 = MIN(ax, bx), y0 = MIN(ay, by), x1 = MAX(ax + aw, bx + bw), y1 = MAX(ay + ah, by + bh);
  surf_dirty_rect(f, x0 - 114, y0 - 38, x1 - x0 + 228, y1 - y0 + 76);
}
static void release(Surf *f, int x, int y, uint32_t button) {
  if (!P.drag || P.at != f->data || button != 0x110) return;
  motion(f, x, y);
  int w = abs(P.x1 - P.x0), h = abs(P.y1 - P.y0);
  if (w && h && MAX(w, h) >= 8) save_rect(); /* un clic sin arrastrar solo pone la primera esquina: comodo en un touchpad que hay que hundir */
}
static void leave(Surf *f) { if (P.hbtn >= 0 || P.hwin >= 0) { P.hbtn = P.hwin = -1; dirty_all(); } }
void snip_key(uint32_t sym) {
  if (sym == XKB_KEY_Escape) snip_close();
  else if (sym == XKB_KEY_Return && P.at) save(P.at, 0, 0, P.at->w, P.at->h);
  else if (sym == XKB_KEY_Return && P.n) save(&P.s[0], 0, 0, P.s[0].w, P.s[0].h);
}

/* ---------- abrir ---------- */
static void configured(Surf *f) { image_fit(f->data); surf_dirty(f); }
static void closed(Surf *f) { snip_close(); }
static void show(void) {
  /* la foto ya se tomo con los menus/paneles abiertos (como Win+Shift+S); se cierran cuando la imagen
   * congelada ya tapa la pantalla, asi no se ve que se cierran y vuelven a aparecer */
  P.close_menus = true;
  P.late = sd_event_source_disable_unref(P.late);
  toplevels_free(&P.all);
  int ok = 0;
  for (int i = 0; i < P.n; i++) ok += P.s[i].img != NULL;
  if (!ok) { snip_close(); notify_local("Screenshot", "dialog-error", "Screenshot failed", "Could not capture the screen"); return; }
  win_framed();
  P.grabbing = false;
  P.open = true;
  for (int i = 0; i < P.n; i++) {
    Shot *s = &P.s[i];
    surf_init(&s->surf);
    s->surf.data = s;
    s->surf.cursor = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR;
    s->surf.paint = paint;
    s->surf.press = press;
    s->surf.motion = motion;
    s->surf.release = release;
    s->surf.leave = leave;
    s->surf.closed = closed;
    s->surf.on_resize = configured;
    surf_layer(&s->surf, s->o, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 15 /* los cuatro bordes */, 0, 0, -1, "labwc-snip");
    zwlr_layer_surface_v1_set_keyboard_interactivity(s->surf.ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    wl_surface_commit(s->surf.s);
  }
  kb_acquire();
}
static int too_late(sd_event_source *s, uint64_t t, void *u) { show(); return 0; } /* una ventana no contesta: con las que haya */
static void grabbed(void *u, uint32_t *px, int w, int h) {
  Shot *s = u;
  screen_free(s->job);
  s->job = NULL;
  if (px) { s->px = px; s->w = w; s->h = h; s->img = pixman_image_create_bits(PIXMAN_x8r8g8b8, w, h, px, w * 4); }
  for (int i = 0; i < P.n; i++) if (P.s[i].job) return;
  P.late = timer_after(500, too_late, NULL);
  if (!toplevels_get(&P.all, win_listed, win_got)) show();
}
void snip_start(void) {
  if (P.open || P.grabbing) { snip_close(); return; }
  bool any = false;
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    if (P.n == MAX_SHOTS) break;
    Shot *s = &P.s[P.n++];
    s->o = o;
    any |= (s->job = screen_shoot(o, grabbed, s)) != NULL;
  }
  if (!P.n) return;
  P.grabbing = true;
  if (!any) show();
}

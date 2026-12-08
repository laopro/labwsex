/* Recortador de pantalla (Win+Shift+S) como el de Windows 10: congela la imagen de cada pantalla (grim) y
 * arriba una barrita con recorte rectangular y de pantalla completa.
 * Todo se libera al cerrar. shot.sh copia, guarda y avisa. */
#include "shell.h"
#include <unistd.h>
#include <zlib.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define MAX_SHOTS 8
#define BTN 46          /* botones de la barrita */
#define SEP 9           /* hueco antes de la x */
#define TB_W (3 * BTN + SEP)
#define TB_H 46
#define TB_Y 0          /* pegada arriba, como Windows 10 */
enum { M_RECT, M_FULL, M_CLOSE };
static int mode = M_RECT; /* el ultimo que se uso, como Windows */

typedef struct Shot Shot;
struct Shot {
  Surf surf; /* primero: los eventos llegan con el Surf */
  Output *o;
  char conn[32], path[256];
  uint32_t *px; /* imagen congelada, en pixeles reales */
  int w, h;
  pixman_image_t *img;
};

static struct {
  bool open, grabbing, drag, close_menus; /* close_menus: cerrar menus cuando la imagen congelada ya se ve */
  Shot s[MAX_SHOTS];
  int n, pending, gen;
  Shot *at; /* donde se arrastra */
  int x0, y0, x1, y1;
  int hbtn;          /* boton de la barrita bajo el raton, -1 ninguno */
  struct ext_foreign_toplevel_list_v1 *list;
} P = {.hbtn = -1};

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
    unlink(s->path);
  }
  memset(P.s, 0, sizeof P.s);
  P.hbtn = -1;
  P.n = P.pending = 0;
  P.open = P.grabbing = P.drag = false;
  P.at = NULL;
  if (was) kb_release();
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}

/* ---------- PNG minimo (zlib) ---------- */
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n) {
  uint8_t b[4];
  put32(b, n); fwrite(b, 1, 4, f);
  fwrite(type, 1, 4, f);
  if (n) fwrite(d, 1, n, f);
  uint32_t c = crc32(crc32(0, NULL, 0), (const Bytef *)type, 4);
  if (n) c = crc32(c, d, n);
  put32(b, c); fwrite(b, 1, 4, f);
}
static bool png_write(const char *path, const Shot *s, int x, int y, int w, int h) {
  size_t line = (size_t)w * 3 + 1, raw_n = line * h;
  uint8_t *raw = malloc(raw_n);
  uLongf zn = compressBound(raw_n);
  uint8_t *z = malloc(zn);
  bool ok = raw && z;
  for (int j = 0; ok && j < h; j++) {
    uint8_t *d = raw + j * line, prev[3] = {0};
    *d++ = 1; /* filtro "sub": comprime bien las capturas */
    const uint32_t *p = s->px + (size_t)(y + j) * s->w + x;
    for (int i = 0; i < w; i++) {
      uint8_t c[3] = {p[i] >> 16, p[i] >> 8, p[i]};
      for (int k = 0; k < 3; k++) { *d++ = c[k] - prev[k]; prev[k] = c[k]; }
    }
  }
  ok = ok && compress2(z, &zn, raw, raw_n, 4) == Z_OK;
  FILE *f = ok ? fopen(path, "we") : NULL;
  if (f) {
    uint8_t ih[13] = {0};
    put32(ih, w); put32(ih + 4, h);
    ih[8] = 8; ih[9] = 2; /* 8 bits, RGB */
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk(f, "IHDR", ih, 13);
    chunk(f, "IDAT", z, zn);
    chunk(f, "IEND", NULL, 0);
    ok = !ferror(f);
    ok = !fclose(f) && ok;
  } else ok = false;
  free(raw); free(z);
  return ok;
}
static void save(const Shot *s, int x, int y, int w, int h) {
  char *png = path_join(G.rt, "labwc-snip.png"), *sh = path_join(G.cfg, "shot.sh");
  bool ok = w > 0 && h > 0 && png_write(png, s, x, y, w, h);
  snip_close();
  if (ok) { const char *v[] = {sh, "done", png, NULL}; spawn(v, -1); }
  else notify_local("dialog-error", "Screenshot failed", "Could not write the image");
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
  text_draw(c, F_NORMAL, x + (w - tw) / 2, y, h, w, C_WHITE, t);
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
static void dot(Ctx *c, int x, int y, int t, uint32_t col) { fill(c, x, y, t, t, col); }
static void line(Ctx *c, int x0, int y0, int x1, int y1, int t, uint32_t col) {
  int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
  for (;;) {
    dot(c, x0, y0, t, col);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * e;
    if (e2 >= dy) { e += dy; x0 += sx; }
    if (e2 <= dx) { e += dx; y0 += sy; }
  }
}
static void box(Ctx *c, int x, int y, int w, int h, uint32_t col) {
  fill(c, x, y, w, 1, col); fill(c, x, y + h - 1, w, 1, col); fill(c, x, y, 1, h, col); fill(c, x + w - 1, y, 1, h, col);
}
static void glyph(Ctx *c, int k, int x, int y) { /* 20x20 */
  uint32_t w = C_WHITE;
  switch (k) {
  case M_RECT: /* rectangulo con esquina de seleccion */
    for (int i = 0; i < 18; i += 3) { fill(c, x + 1 + i, y + 4, 2, 1, w); fill(c, x + 1 + i, y + 15, 2, 1, w); }
    for (int i = 0; i < 12; i += 3) { fill(c, x + 1, y + 4 + i, 1, 2, w); fill(c, x + 18, y + 4 + i, 1, 2, w); }
    break;
  case M_FULL: box(c, x + 1, y + 2, 18, 13, w); fill(c, x + 9, y + 15, 2, 3, w); fill(c, x + 5, y + 18, 10, 1, w); break; /* monitor */
  case M_CLOSE: line(c, x + 4, y + 4, x + 15, y + 15, 1, w); line(c, x + 15, y + 4, x + 4, y + 15, 1, w); break;
  }
}
static int btn_x(int i) { return i * BTN + (i == M_CLOSE ? SEP : 0); }
static int tb_hit(Surf *f, int x, int y) {
  int tx = (f->w - TB_W) / 2;
  if (y < TB_Y || y >= TB_Y + TB_H || x < tx || x >= tx + TB_W) return y >= TB_Y && y < TB_Y + TB_H && x >= tx && x < tx + TB_W ? -2 : -1;
  for (int i = 0; i <= M_CLOSE; i++) if (x >= tx + btn_x(i) && x < tx + btn_x(i) + BTN) return i;
  return -2; /* dentro de la barrita pero en el hueco */
}
static void toolbar(Ctx *c, Surf *f) {
  int tx = (f->w - TB_W) / 2;
  fill(c, tx, TB_Y, TB_W, TB_H, 0xff2b2b2b);
  box(c, tx, TB_Y, TB_W, TB_H, 0xff3f3f3f);
  for (int i = 0; i <= M_CLOSE; i++) {
    int bx = tx + btn_x(i);
    if (i == mode && i < M_FULL) fill(c, bx + 1, TB_Y + 1, BTN - 2, TB_H - 2, 0xff454545);
    if (i == P.hbtn) fill(c, bx + 1, TB_Y + 1, BTN - 2, TB_H - 2, i == M_CLOSE ? 0xffc42b1c : 0xff505050);
    glyph(c, i, bx + (BTN - 20) / 2, TB_Y + (TB_H - 20) / 2);
  }
  fill(c, tx + btn_x(M_CLOSE) - SEP / 2 - 1, TB_Y + 10, 1, TB_H - 20, 0xff5a5a5a);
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
    label(c, CLAMP(x + w - 110, 0, f->w - 110), ly, 110, 26, C_MENU, t);
    return;
  }
  fill(c, 0, 0, f->w, f->h, dim);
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

/* ---------- raton y teclado ---------- */
static void set_mode(int m) {
  mode = m;
  dirty_all();
}
static void press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  Shot *s = f->data;
  if (button != 0x110) { snip_close(); return; }
  int b = tb_hit(f, x, y);
  if (b == M_CLOSE) { snip_close(); return; }
  if (b == M_FULL) { save(s, 0, 0, s->w, s->h); return; }
  if (b >= 0) { set_mode(b); return; }
  if (b == -2) return;
  P.drag = true; P.at = s;
  P.x0 = P.x1 = x; P.y0 = P.y1 = y;
  dirty_all();
}
static void motion(Surf *f, int x, int y) {
  if (!P.drag) {
    int b = tb_hit(f, x, y);
    if (b < 0) b = -1;
    if (b != P.hbtn) { P.hbtn = b; dirty_all(); }
    return;
  }
  if (P.at != f->data) return;
  P.x1 = CLAMP(x, 0, f->w); P.y1 = CLAMP(y, 0, f->h);
  surf_dirty(f);
}
static void release(Surf *f, int x, int y, uint32_t button) {
  if (!P.drag || P.at != f->data || button != 0x110) return;
  motion(f, x, y);
  Shot *s = P.at;
  int rx, ry, w, h;
  sel_rect(&rx, &ry, &w, &h);
  if (w < 3 || h < 3) { P.drag = false; dirty_all(); return; } /* un clic sin arrastrar no captura */
  int ix = rx * s->w / f->w, iy = ry * s->h / f->h;
  int iw = MIN(s->w - ix, (w * s->w + f->w - 1) / f->w), ih = MIN(s->h - iy, (h * s->h + f->h - 1) / f->h);
  save(s, ix, iy, iw, ih);
}
static void leave(Surf *f) { if (P.hbtn >= 0) { P.hbtn = -1; dirty_all(); } }
void snip_key(uint32_t sym) {
  if (sym == XKB_KEY_Escape) snip_close();
  else if (sym == XKB_KEY_Return && P.at) save(P.at, 0, 0, P.at->w, P.at->h);
  else if (sym == XKB_KEY_Return && P.n) save(&P.s[0], 0, 0, P.s[0].w, P.s[0].h);
}

/* ---------- abrir ---------- */
static uint32_t *ppm_read(const char *path, int *pw, int *ph) {
  FILE *f = fopen(path, "re");
  if (!f) return NULL;
  int w = 0, h = 0, max = 0;
  bool ok = fscanf(f, "P6 %d %d %d", &w, &h, &max) == 3 && fgetc(f) != EOF && w > 0 && h > 0 && w <= 16384 && h <= 16384 && max == 255;
  uint8_t *line = ok ? malloc((size_t)w * 3) : NULL;
  uint32_t *px = ok ? malloc((size_t)w * h * 4) : NULL;
  ok = ok && line && px;
  for (int j = 0; ok && j < h; j++) {
    ok = fread(line, 3, w, f) == (size_t)w;
    for (int i = 0; ok && i < w; i++) px[(size_t)j * w + i] = 0xff000000u | line[3 * i] << 16 | line[3 * i + 1] << 8 | line[3 * i + 2];
  }
  free(line);
  fclose(f);
  if (!ok) { free(px); return NULL; }
  *pw = w; *ph = h;
  return px;
}
static bool ppm_load(Shot *s) {
  s->px = ppm_read(s->path, &s->w, &s->h);
  if (!s->px) return false;
  s->img = pixman_image_create_bits(PIXMAN_x8r8g8b8, s->w, s->h, s->px, s->w * 4);
  return s->img != NULL;
}
static void configured(Surf *f) { image_fit(f->data); surf_dirty(f); }
static void closed(Surf *f) { snip_close(); }
static void show(void) {
  /* la foto ya se tomo con los menus/paneles abiertos (como Win+Shift+S); se cierran cuando la imagen
   * congelada ya tapa la pantalla, asi no se ve que se cierran y vuelven a aparecer */
  P.close_menus = true;
  int ok = 0;
  for (int i = 0; i < P.n; i++) ok += ppm_load(&P.s[i]);
  for (int i = 0; i < P.n; i++) unlink(P.s[i].path);
  if (!ok) { snip_close(); notify_local("dialog-error", "Screenshot failed", "Could not capture the screen (grim)"); return; }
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
static void grabbed(int status, void *data) {
  if ((int)(intptr_t)data != P.gen || !P.grabbing) return;
  if (!--P.pending) show();
}
static int grab(sd_event_source *src, uint64_t t, void *u) {
  sd_event_source_unref(src);
  if ((int)(intptr_t)u != P.gen || !P.grabbing) return 0;
  for (int i = 0; i < P.n; i++) {
    const char *v[] = {"grim", "-c", "-t", "ppm", "-o", P.s[i].conn, P.s[i].path, NULL}; /* -c: con el puntero */
    pid_t pid = spawn(v, -1);
    if (pid > 0) { P.pending++; wait_child(pid, grabbed, u); }
  }
  if (!P.pending) show();
  return 0;
}
void snip_start(bool wait) {
  if (P.open || P.grabbing) { snip_close(); return; }
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    if (P.n == MAX_SHOTS || !o->conn[0]) continue;
    Shot *s = &P.s[P.n++];
    s->o = o;
    snprintf(s->conn, sizeof s->conn, "%s", o->conn);
    snprintf(s->path, sizeof s->path, "%s/labwc-snip-%s.ppm", G.rt, o->conn);
  }
  if (!P.n) return;
  P.grabbing = true;
  /* si habia un menu abierto, dar un momento a que desaparezca antes de congelar */
  timer_after(wait ? 150 : 1, grab, (void *)(intptr_t)P.gen);
}

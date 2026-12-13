/* Miniaturas de un grupo de la barra al pasar el raton (como Windows 10): cada ventana con su nombre y una X.
 * La imagen se toma una vez al abrir (grim -T, como el recortador) y se achica; al cerrar se libera todo. */
#include "shell.h"
#include <unistd.h>
#include "ext-toplevel-list.h"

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
} P = {.hover = -1, .press = -1};

bool preview_is_open(void) { return P.open; }

static void list_free(void) {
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
void preview_close(void) {
  if (!P.open) return;
  P.open = false;
  P.gen++;
  surf_destroy(&P.s);
  list_free();
  for (int i = 0; i < P.n; i++) it_free(&P.it[i]);
  free(P.it); P.it = NULL; P.n = 0; P.pend = 0;
  P.hover = P.press = -1;
  malloc_trim(0);
}

/* ---------- dibujo ---------- */
static void size_of(int n, int *w, int *h) {
  int maxw = P.bar && P.bar->w > 0 ? P.bar->w - 16 : 1900;
  P.cw = MAX(MINW, MIN(TW + 2 * PAD, (maxw - PAD) / MAX(n, 1)));
  *w = n * P.cw + PAD;
  *h = HEAD + (P.cw - 2 * PAD) * TH / TW + PAD + 4;
}
static void cell(int i, int *x, int *tw, int *th) {
  *x = PAD / 2 + i * P.cw;
  *tw = P.cw - 2 * PAD;
  *th = (P.cw - 2 * PAD) * TH / TW;
}
static void xbox(int i, int *x, int *y) { int cx, tw, th; cell(i, &cx, &tw, &th); *x = cx + P.cw - XB - 2; *y = 4; }
static void paint(Surf *f, Ctx *c) {
  int sc = c->s;
  fill(c, 0, 0, f->w, f->h, 0xff5a5a5a);
  fill(c, 1, 1, f->w - 2, f->h - 2, 0xff2b2b2b);
  for (int i = 0; i < P.n; i++) {
    It *t = &P.it[i];
    int cx, tw, th;
    cell(i, &cx, &tw, &th);
    bool hot = i == P.hover;
    if (hot) fill(c, cx, 4, P.cw, f->h - 8, 0xff3d3d3d);
    pixman_image_t *ic = t->icon ? icon_get(t->icon, 16 * sc, NULL) : NULL;
    int tx = cx + PAD;
    if (ic) { icon_draw(c, ic, tx, 4 + (HEAD - 4 - 16) / 2, 16); tx += 22; }
    text_draw(c, F_NORMAL, tx, 4, HEAD - 4, cx + P.cw - tx - (hot ? XB + 6 : PAD), C_FG, t->title && *t->title ? t->title : "Window");
    if (hot) { /* la X: roja al pasar por ella */
      int bx, by;
      xbox(i, &bx, &by);
      if (P.xhot) fill(c, bx, by, XB, XB - 4, 0xffe81123);
      int s = 9 * sc, x0 = (bx + XB / 2) * sc - s / 2, y0 = (by + (XB - 4) / 2) * sc - s / 2, wpx = MAX(1, sc);
      pixman_color_t col = {0xffff, 0xffff, 0xffff, 0xffff};
      pixman_image_t *src = pixman_image_create_solid_fill(&col);
      for (int k = 0; k < s; k++) {
        pixman_image_composite32(PIXMAN_OP_OVER, src, NULL, c->img, 0, 0, 0, 0, x0 + k, y0 + k, wpx, wpx);
        pixman_image_composite32(PIXMAN_OP_OVER, src, NULL, c->img, 0, 0, 0, 0, x0 + s - 1 - k, y0 + k, wpx, wpx);
      }
      pixman_image_unref(src);
    }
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
static pixman_image_t *shrink(const uint32_t *px, int w, int h, int dw, int dh) {
  pixman_image_t *img = pixman_image_create_bits(PIXMAN_x8r8g8b8, dw, dh, NULL, dw * 4);
  if (!img) return NULL;
  uint32_t *d = pixman_image_get_data(img);
  int stride = pixman_image_get_stride(img) / 4;
  for (int j = 0; j < dh; j++) {
    int y0 = (int)((int64_t)j * h / dh), y1 = MAX(y0 + 1, (int)((int64_t)(j + 1) * h / dh));
    for (int i = 0; i < dw; i++) {
      int x0 = (int)((int64_t)i * w / dw), x1 = MAX(x0 + 1, (int)((int64_t)(i + 1) * w / dw));
      uint32_t r = 0, g = 0, b = 0, n = 0;
      for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
          uint32_t p = px[(size_t)y * w + x];
          r += p >> 16 & 0xff; g += p >> 8 & 0xff; b += p & 0xff; n++;
        }
      d[(size_t)j * stride + i] = 0xff000000u | (r / n) << 16 | (g / n) << 8 | (b / n);
    }
  }
  return img;
}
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
static void grabbed(int status, void *data) {
  int k = (int)((intptr_t)data >> 8);
  char path[300];
  snprintf(path, sizeof path, "%s/labwc-pv-%d.ppm", G.rt, k);
  bool cur = ((intptr_t)data & 0xff) == (P.gen & 0xff) && P.open;
  int w = 0, h = 0;
  uint32_t *px = cur && status == 0 ? ppm_read(path, &w, &h) : NULL;
  unlink(path);
  It *t = NULL;
  for (int i = 0; cur && i < P.n; i++) if (P.it[i].slot == k) t = &P.it[i]; /* la X pudo quitar otras antes */
  if (px && t && w > 8 && h > 8) {
    int sc0 = P.s.scale > 0 ? P.s.scale : 1, cx, tw, th;
    cell(0, &cx, &tw, &th);
    int aw = (P.cw - 2 * PAD) * sc0, ah = th * sc0;
    double sc = MIN(1.0, MIN((double)aw / w, (double)ah / h));
    int dw = MAX(1, (int)(w * sc + .5)), dh = MAX(1, (int)(h * sc + .5));
    t->th = shrink(px, w, h, dw, dh);
    surf_dirty(&P.s);
  }
  free(px);
  if (cur && --P.pend <= 0) { list_free(); malloc_trim(0); }
}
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
  for (int k = 0; k < P.n; k++) {
    if (P.it[k].min) continue; /* minimizada: no se ve, va su icono */
    EH *e = NULL;
    for (int pass = 0; pass < 2 && !e; pass++) /* mismo nombre y app; si no, la siguiente de la app */
      for (int j = 0; j < P.neh && !e; j++)
        if (!P.eh[j].used && P.eh[j].id[0] && eq(P.eh[j].app_id, P.it[k].app_id) && (pass || eq(P.eh[j].title, P.it[k].title))) e = &P.eh[j];
    if (!e) continue;
    e->used = true;
    P.it[k].slot = k;
    char path[300];
    snprintf(path, sizeof path, "%s/labwc-pv-%d.ppm", G.rt, k);
    const char *v[] = {"grim", "-t", "ppm", "-T", e->id, path, NULL};
    pid_t pid = spawn(v, -1);
    if (pid > 0) { P.pend++; wait_child(pid, grabbed, (void *)(intptr_t)(k << 8 | (P.gen & 0xff))); }
  }
  if (!P.pend) list_free();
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
  if (G.extl_name) {
    P.list = wl_registry_bind(G.reg, G.extl_name, &ext_foreign_toplevel_list_v1_interface, 1);
    ext_foreign_toplevel_list_v1_add_listener(P.list, &LIST_EV, NULL);
    wl_callback_add_listener(wl_display_sync(G.dpy), &SYNC_EV, (void *)(intptr_t)P.gen);
  }
}

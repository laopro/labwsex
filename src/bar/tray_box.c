/* bar/tray_box.c: la cajita ^ de iconos ocultos, y arrastrar iconos entre ella y la barra como en Windows 10 */
#include "bar/bar.h"

#define CELL 40
static struct { Surf surf, *bar; int cx, hover, down, x0, y0; uint32_t btn; bool open; } F = {.hover = -1, .down = -1}; /* cx: el centro de la flechita */
/* lo que se arrastra: el icono de una app o uno de sistema (vk). pos: delante de cual cae */
static struct { TrayItem *it; int vk, pos; Surf *bar; bool on; enum { NOWHERE, TO_BAR, TO_BOX } to; } D;

/* los iconos de sistema que no estan en la barra van al final */
static int vkind(int i) { int j = i - tray_count(false); return j >= 0 ? bar_hidden_kind(j) : 0; }
static int hidden(void) { return tray_count(false) + bar_hidden_n(); }
bool tray_box_open(void) { return F.open; }
bool tray_box_owns(const Surf *f) { return F.open && f == &F.surf; }
bool tray_box_arrow(void) { return F.open || hidden(); }
static int box_cols(int n) { int c = 1; while (c * c < n) c++; return MIN(c, 5); }
static void box_size(int *w, int *h) {
  int n = MAX(hidden(), 1), cols = box_cols(n);
  *w = cols * CELL; *h = (n + cols - 1) / cols * CELL;
}
static int box_left(int w) { return CLAMP(F.cx - w / 2, 0, MAX(0, F.bar->w - w)); }

/* ---------- la cajita ---------- */
static void drag_stop(void) {
  if (!D.on) return;
  drag_icon(NULL, NULL);
  memset(&D, 0, sizeof D);
  bar_dirty_all();
}
void tray_box_close(void) {
  if (!F.open) return;
  F.open = false;
  F.down = -1;
  tooltip_hide();
  surf_destroy(&F.surf);
  kb_release();
  bar_dirty_all();
}
static int box_at(int x, int y) {
  int n = hidden(), cols = box_cols(n);
  if (x < 0 || y < 0) return -1;
  int i = y / CELL * cols + x / CELL;
  return x / CELL < cols && i < n ? i : -1;
}
static void box_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, C_MENU);
  int n = hidden(), cols = box_cols(MAX(n, 1)), px = 16 * c->s;
  for (int i = 0; i < n; i++) {
    TrayItem *it = tray_at(i, false);
    int x = i % cols * CELL, y = i / cols * CELL;
    if (i == F.hover && !D.on) fill(c, x, y, CELL, CELL, C_MENU_HOT);
    pixman_image_t *img = it ? tray_img(it, px) : vkind(i) ? bar_stat_img(vkind(i), px) : NULL;
    if (img) icon_draw(c, img, x + (CELL - 16) / 2, y + (CELL - 16) / 2, 16);
  }
  if (D.on && D.to == TO_BOX) { /* la rayita: ahi va a caer */
    bool end = D.pos && D.pos % cols == 0 && D.pos == n; /* al final de un renglon lleno */
    int k = end ? D.pos - 1 : D.pos;
    fill(c, k % cols * CELL + (end ? CELL - 1 : 0), k / cols * CELL, 1, CELL, C_FG);
  }
}
static void box_cell_dirty(int i) {
  int cols = box_cols(hidden());
  if (i >= 0) surf_dirty_rect(&F.surf, i % cols * CELL, i / cols * CELL, CELL, CELL);
}
static void box_hover(int i) {
  if (i == F.hover) return;
  box_cell_dirty(F.hover); box_cell_dirty(i);
  F.hover = i;
  int cols = box_cols(hidden()), vk = i >= 0 ? vkind(i) : 0;
  if (i < 0) tooltip_hide();
  else tooltip_hover(F.bar, vk ? vk : K_BOXED, vk ? 0 : i, box_left(F.surf.w) + i % cols * CELL + CELL / 2, F.surf.h);
}
static void box_motion(Surf *f, int x, int y) {
  if (F.down >= 0 && F.btn == BTN_LEFT && !D.on && (abs(x - F.x0) > 4 || abs(y - F.y0) > 4)) tray_drag_begin(f, F.bar, tray_at(F.down, false), vkind(F.down));
  if (D.on) tray_drag_over(x + box_left(f->w), S.bar_top ? y + BAR_H : y - f->h);
  else box_hover(F.down >= 0 ? F.down : box_at(x, y));
}
static void box_leave(Surf *f) { if (!D.on) box_hover(-1); }
static void box_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  tooltip_hide();
  if (menu_is_open()) { menu_close(); return; }
  F.down = box_at(x, y); F.x0 = x; F.y0 = y; F.btn = button;
}
static void box_release(Surf *f, int x, int y, uint32_t button) {
  int i = F.down;
  F.down = -1;
  if (tray_drag_end() || i < 0 || box_at(x, y) != i) return;
  TrayItem *it = tray_at(i, false);
  int vk = vkind(i), cx = i % box_cols(hidden()) * CELL;
  /* como Windows: sigue abierta, tambien con el menu del icono encima; se cierra al pasar el foco a otra cosa */
  if (it) tray_click(it, f, cx, CELL, button);
  else if (vk) bar_stat_open(vk, button == BTN_RIGHT ? f : F.bar, cx, CELL, button);
}
/* la cerro el compositor (clic en otra ventana): hay que destruirla igual, o al abrirla otra vez quedaria dos veces en la
 * lista de superficies y la barra se trabaria. El menu de uno de sus iconos se lleva el teclado y no cuenta */
static void box_closed(Surf *f) { if (!menu_is_open()) { drag_stop(); tray_box_close(); } }
static void box_open(Surf *bar, int cx) {
  if (F.open || !bar->ls) return;
  popups_close();
  surf_init(&F.surf);
  F.surf.opaque = true;
  F.surf.paint = box_paint; F.surf.motion = box_motion; F.surf.leave = box_leave;
  F.surf.press = box_press; F.surf.release = box_release; F.surf.closed = box_closed;
  F.bar = bar; F.cx = cx; F.hover = F.down = -1; F.open = true;
  int w, h;
  box_size(&w, &h);
  surf_flyout(&F.surf, bar, box_left(w), w, h);
  bar_dirty_all();
}
void tray_box(Surf *bar, int x, int w) {
  if (F.open) tray_box_close();
  else if (hidden()) box_open(bar, x + w / 2);
}
void tray_box_place(const BarData *b, int cx) { /* la flechita se mueve y la cajita crece: siempre centrada sobre ella */
  if (!F.open || F.bar->data != b) return;
  int w, h;
  box_size(&w, &h);
  surf_dirty(&F.surf);
  if (cx == F.cx && w == F.surf.w && h == F.surf.h) return;
  F.cx = cx;
  zwlr_layer_surface_v1_set_margin(F.surf.ls, 0, 0, 0, box_left(w));
  if (w != F.surf.w || h != F.surf.h) surf_resize(&F.surf, w, h);
  else wl_surface_commit(F.surf.s);
}

/* ---------- arrastrar ---------- */
void tray_drag_begin(Surf *f, Surf *bar, TrayItem *it, int vk) {
  if (!it && !vk) return;
  tooltip_hide();
  D.it = it; D.vk = vk; D.bar = bar; D.on = true; D.to = NOWHERE;
  drag_icon(f, it ? tray_img(it, 16 * f->scale) : bar_stat_img(vk, 16 * f->scale));
  if (F.open) surf_dirty(&F.surf);
}
static Hit *bar_hit(int kind, int x) { /* x < 0: el primero de ese tipo */
  BarData *b = D.bar->data;
  for (int i = 0; i < b->n; i++) if ((!kind || b->hit[i].kind == kind) && (x < 0 || (x >= b->hit[i].x && x < b->hit[i].x + b->hit[i].w))) return &b->hit[i];
  return NULL;
}
static void drag_to(int to, int pos) {
  if (to == (int)D.to && pos == D.pos) return;
  D.to = to; D.pos = pos;
  bar_dirty_all();
  if (F.open) surf_dirty(&F.surf);
}
void tray_drag_over(int x, int y) { /* desde la esquina de la barra */
  if (!D.on || !surf_alive(D.bar)) return;
  bool in_bar = y >= 0 && y < BAR_H, was_hidden = D.it ? !tray_on_bar(D.it) : !bar_stat_shown(D.vk);
  if (in_bar && !bar_hit(K_TRAYBOX, x)) {
    BarData *b = D.bar->data;
    int pos = 0;
    for (int i = 0; i < b->n; i++) pos += b->hit[i].kind == K_TRAY && x >= b->hit[i].x + b->hit[i].w / 2;
    drag_to(TO_BAR, D.it ? pos : x);
    return;
  }
  if (D.it && S.tray_all) { drag_to(NOWHERE, 0); return; } /* "mostrar siempre todos" */
  if (!F.open) { /* salir de la barra o pasar por la flechita abre la cajita, tambien vacia */
    Hit *h = bar_hit(K_TRAYBOX, -1);
    if (!h) h = bar_hit(K_TRAY, -1);
    box_open(D.bar, h ? h->x + h->w / 2 : x);
    if (!F.open) return;
  }
  int n = tray_count(false), pos = n, bx = x - box_left(F.surf.w), by = S.bar_top ? y - BAR_H : y + F.surf.h;
  bool in_box = bx >= 0 && by >= 0 && bx < F.surf.w && by < F.surf.h;
  if (in_box && D.it) pos = MIN(n, by / CELL * box_cols(hidden()) + (bx + CELL / 2) / CELL);
  if (was_hidden && !in_box) drag_to(NOWHERE, 0); /* ya estaba ahi: soltarlo en el escritorio no lo mueve */
  else drag_to(TO_BOX, D.it ? pos : hidden());
}
int tray_drag_mark(const BarData *b) { return D.on && D.it && D.to == TO_BAR && D.bar->data == b ? D.pos : -1; }
bool tray_drag_end(void) { /* true: habia algo */
  if (!D.on) return false;
  TrayItem *it = D.it;
  int vk = D.vk, to = D.to, pos = D.pos;
  Hit *h = vk && to == TO_BAR && surf_alive(D.bar) ? bar_hit(0, pos) : NULL;
  int over = h && is_stat(h->kind) ? h->kind : 0;
  drag_stop();
  if (to != NOWHERE && it) tray_move(it, to == TO_BAR, pos);
  else if (to != NOWHERE && vk && bar_stat_shown(vk) != (to == TO_BAR)) {
    if (over) { status_order_move(vk, over); status_order_save(); }
    bar_stat_set(vk, to == TO_BAR);
  }
  F.hover = -1;
  if (F.open && !hidden()) tray_box_close();
  return true;
}
void tray_box_gone(const TrayItem *it) { /* se cerro la app de ese icono */
  if (D.on && D.it == it) drag_stop();
  F.down = F.hover = -1;
  if (F.open && !hidden() && !D.on) tray_box_close();
}

/* bar/menu.c: menus emergentes de toda la shell (menu_show, menu_show_at), con submenus y teclado */
#include "bar/bar.h"

/* Cada nivel abierto es una lista. Un renglon con "submenu" abre a un lado los que le siguen con mas sangria */
typedef struct {
  Surf surf;
  int *row, n;        /* renglones de este nivel -> indice en M.all */
  int hover, pressed;
  int owner;          /* renglon del que salio el siguiente nivel (-1 ninguno) */
} MList;
enum { LEVELS = 4, MAXW = 480 };
static struct {
  MList lv[LEVELS];
  int depth;          /* niveles abiertos; 0: cerrado */
  MItem *all;
  int nall;
  int item_h, sep_h;  /* 22 y 7 en el escritorio; 32 y 9 en los de la barra, como Windows */
  MenuFn fn;
  void *data;
  void (*free_data)(void *);
  sd_event_source *wait;
  bool in_box, keep; /* in_box: de un icono de la cajita ^, que se va con el menu; keep: con Esc se queda */
} M;

#define TOP (M.item_h > 22 ? 9 : 4)
bool menu_is_open(void) { return M.depth; }
static MItem *item(MList *l, int i) { return &M.all[l->row[i]]; }
static bool pickable(MList *l, int i) { return i >= 0 && i < l->n && item(l, i)->enabled && !item(l, i)->sep && !item(l, i)->header; }
static int row_h(MItem *it) { return it->sep ? M.sep_h : M.item_h; }
static int item_y(MList *l, int i) {
  int y = TOP;
  for (int k = 0; k < i; k++) y += row_h(item(l, k));
  return y;
}
static int row_at(MList *l, int y) {
  int t = TOP;
  for (int i = 0; i < l->n; t += row_h(item(l, i++))) if (y >= t && y < t + row_h(item(l, i))) return i;
  return -1;
}
static void wait_stop(void) { M.wait = sd_event_source_disable_unref(M.wait); }
static void close_to(int depth) { /* deja abiertos los primeros niveles */
  wait_stop();
  while (M.depth > depth) {
    MList *l = &M.lv[--M.depth];
    surf_destroy(&l->surf);
    free(l->row);
  }
  if (depth && M.lv[depth - 1].owner >= 0) { M.lv[depth - 1].owner = -1; surf_dirty(&M.lv[depth - 1].surf); }
}
void menu_close(void) {
  if (!M.depth) return;
  close_to(0);
  for (int i = 0; i < M.nall; i++) free(M.all[i].label);
  free(M.all);
  if (M.free_data) M.free_data(M.data);
  M.all = NULL; M.data = NULL; M.free_data = NULL;
  bar_set_layer();
  if (M.in_box && !M.keep) tray_box_close();
  M.in_box = false;
  kb_release();
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}
void menu_forget(void *data) { if (M.depth && M.data == data) menu_close(); } /* ya no existe aquello de lo que era el menu */

/* ---------- dibujo ---------- */
static void paint(Surf *f, Ctx *c) {
  MList *l = f->data;
  fill(c, 0, 0, f->w, f->h, C_MENU);
  frame(c, 0, 0, f->w, f->h, C_MENU_EDGE);
  for (int i = 0, y = TOP; i < l->n; y += row_h(item(l, i++))) {
    MItem *it = item(l, i);
    if (!row_seen(c, y, row_h(it))) continue;
    if (it->sep) { fill(c, 11, y + M.sep_h / 2, f->w - 22, 1, C_MENU_SEP); continue; }
    bool hot = pickable(l, i) && (i == l->hover || i == l->owner);
    if (hot) fill(c, 2, y, f->w - 4, M.item_h, C_MENU_HOT);
    uint32_t col = it->header ? C_DIM : !it->enabled ? C_OFF : C_FG;
    if (it->toggle && it->checked) draw_icon(c, "object-select-symbolic", 10, y + (M.item_h - 16) / 2, 16);
    if (it->icon) draw_icon(c, it->icon, 10, y + (M.item_h - 16) / 2, 16);
    text_draw(c, it->header ? F_BOLD : F_NORMAL, 34, y, M.item_h, f->w - 50 - (it->submenu ? 16 : 0), col, it->label);
    if (it->submenu) draw_icon(c, "pan-end-symbolic", f->w - 23, y + (M.item_h - 16) / 2, 16);
  }
}

/* ---------- niveles ---------- */
static void on_motion(Surf *f, int x, int y);
static void row_dirty(MList *l, int i) { if (i >= 0) surf_dirty_rect(&l->surf, 0, item_y(l, i), l->surf.w, M.item_h); }
static void on_leave(Surf *f) { MList *l = f->data; row_dirty(l, l->hover); l->hover = -1; wait_stop(); }
static void on_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) { MList *l = f->data; l->pressed = row_at(l, y); }
static void on_release(Surf *f, int x, int y, uint32_t button);
static void on_closed(Surf *f) { int d = (MList *)f->data - M.lv; if (d) close_to(d); else menu_close(); }
/* los renglones de M.all desde "from" con esa sangria, hasta que baje */
static MList *level_add(int from, int indent, int scale, int *w, int *h) {
  MList *l = &M.lv[M.depth];
  *l = (MList){.row = calloc(M.nall, sizeof *l->row), .hover = -1, .pressed = -1, .owner = -1};
  for (int i = from; l->row && i < M.nall && M.all[i].indent >= indent; i++) if (M.all[i].indent == indent) l->row[l->n++] = i;
  if (!l->n) { free(l->row); return NULL; }
  Ctx t = {NULL, scale};
  *w = 160; *h = item_y(l, l->n) + TOP;
  for (int i = 0; i < l->n; i++) {
    MItem *it = item(l, i);
    if (!it->sep) *w = MAX(*w, text_width(&t, it->header ? F_BOLD : F_NORMAL, it->label) + 64 + (it->submenu ? 16 : 0));
  }
  *w = MIN(*w, MAXW);
  surf_init(&l->surf);
  l->surf.opaque = true;
  l->surf.data = l;
  l->surf.paint = paint; l->surf.motion = on_motion; l->surf.leave = on_leave;
  l->surf.press = on_press; l->surf.release = on_release; l->surf.closed = on_closed;
  M.depth++;
  return l;
}
static void follow(MList *p) { /* abre el submenu del renglon bajo el raton, o cierra el que ya no es */
  int i = p->hover, w, h;
  if (i == p->owner) return;
  close_to(p - M.lv + 1);
  if (!pickable(p, i) || !item(p, i)->submenu || M.depth == LEVELS) return;
  MList *l = level_add(p->row[i] + 1, item(p, i)->indent + 1, p->surf.scale, &w, &h);
  if (!l) return;
  p->owner = i;
  surf_subpopup(&l->surf, &p->surf, 0, item_y(p, i) - TOP, p->surf.w - 3, M.item_h, w, h);
  surf_dirty(&p->surf);
}
static int follow_later(sd_event_source *s, uint64_t t, void *l) { wait_stop(); follow(l); return 0; }
static void run(MList *l, int i) {
  if (item(l, i)->submenu) {
    l->hover = i;
    follow(l);
    if (l->owner != i) return;
    MList *sub = l + 1;
    for (sub->hover = 0; sub->hover < sub->n - 1 && !pickable(sub, sub->hover);) sub->hover++;
    surf_dirty(&sub->surf);
    return;
  }
  int id = item(l, i)->id;
  MenuFn fn = M.fn;
  void *data = M.data, (*fd)(void *) = M.free_data;
  M.free_data = NULL;
  menu_close();
  fn(id, data);
  if (fd) fd(data);
}

/* ---------- raton y teclado ---------- */
/* como Windows: el submenu abierto aguanta un momento, para llegar a el en diagonal */
static void on_motion(Surf *f, int x, int y) {
  MList *l = f->data;
  int i = row_at(l, y);
  if (i == l->hover) return;
  row_dirty(l, l->hover);
  row_dirty(l, i);
  l->hover = i;
  wait_stop();
  if (l->owner < 0) follow(l);
  else if (i != l->owner) M.wait = timer_after(250, follow_later, l);
}
static void on_release(Surf *f, int x, int y, uint32_t button) { /* se elige al soltar el boton sobre la opcion */
  MList *l = f->data;
  int i = row_at(l, y);
  if (i == l->pressed && (button == BTN_LEFT || button == BTN_RIGHT) && pickable(l, i)) run(l, i);
}
void menu_key(uint32_t sym) {
  if (!M.depth) return;
  int d = M.depth - 1; /* el nivel con algo marcado */
  while (d && M.lv[d].hover < 0) d--;
  MList *l = &M.lv[d];
  bool enter = sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter || sym == XKB_KEY_space;
  if (d && (sym == XKB_KEY_Escape || sym == XKB_KEY_Left)) { close_to(d); return; }
  if (sym == XKB_KEY_Escape) { M.keep = true; menu_close(); M.keep = false; return; }
  if (pickable(l, l->hover) && (enter || (sym == XKB_KEY_Right && item(l, l->hover)->submenu))) { run(l, l->hover); return; }
  int step = sym == XKB_KEY_Down || sym == XKB_KEY_Tab ? 1 : sym == XKB_KEY_Up || sym == XKB_KEY_ISO_Left_Tab ? -1 : 0;
  if (!step) return;
  int i = l->hover < 0 && step < 0 ? 0 : l->hover;
  for (int k = 0; k < l->n; k++) if (pickable(l, i = (i + step + l->n) % l->n)) break;
  if (!pickable(l, i)) return;
  close_to(d + 1);
  l->hover = i;
  surf_dirty(&l->surf);
}

/* ---------- abrir ---------- */
static void open_at(Surf *parent, int ax, int ay, int aw, int ah, bool up, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *)) {
  if (launcher_owns(parent) || tray_box_owns(parent)) menu_close(); else popups_close(); /* nada debajo, salvo el menu propio de Win+V o de la cajita ^ */
  preview_close();
  M.all = items; M.nall = n; M.fn = fn; M.data = data; M.free_data = free_data;
  int rows = 0;
  for (int i = 0; i < n; i++) rows += !items[i].indent;
  M.item_h = ah > 1 && rows <= 20 ? 32 : 22; /* los muy largos (apps de la bandeja) no cabrian */
  M.sep_h = M.item_h > 22 ? 9 : 7;
  int w, h;
  MList *l = parent->ls && n ? level_add(0, 0, parent->scale, &w, &h) : NULL;
  if (!l) {
    for (int i = 0; i < n; i++) free(items[i].label);
    free(items);
    if (free_data) free_data(data);
    return;
  }
  M.in_box = tray_box_owns(parent);
  bar_set_layer();
  surf_popup(&l->surf, parent, ax, ay, aw, ah, w, h, up);
  kb_acquire(); /* Esc y flechas */
}
void menu_show(Surf *bar, int ax, int aw, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *)) {
  open_at(bar, ax, 0, aw, BAR_H, !S.bar_top, items, n, fn, data, free_data);
}
/* menu en el punto del clic (iconos del escritorio) */
void menu_show_at(Surf *parent, int x, int y, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *)) {
  open_at(parent, x, y, 1, 1, false, items, n, fn, data, free_data);
}

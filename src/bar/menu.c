/* bar/menu.c: menus emergentes de toda la shell (menu_show, menu_show_at), con submenus y teclado */
#include "bar/bar.h"

static void list_motion(Surf *f, int x, int y);
static void list_press(Surf *f, int x, int y, uint32_t button, uint32_t serial);
static void list_release(Surf *f, int x, int y, uint32_t button);
static void list_leave(Surf *f);

struct MenuState menu_st;
#define ITEM_H 26
#define SEP_H 9
static bool flag_up(void) {
  char *p = path_join(G.rt, "labwc-bar-up");
  bool e = !access(p, F_OK);
  free(p);
  return e;
}
void set_layer(void) {
  bool up = menu_st.open || pane_open() || launcher_open() || flag_up();
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    if (!o->bar.ls || o->bar_up == up) continue;
    o->bar_up = up;
    zwlr_layer_surface_v1_set_layer(o->bar.ls, up ? ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY : ZWLR_LAYER_SHELL_V1_LAYER_TOP);
    wl_surface_commit(o->bar.s);
  }
}
static bool panel_was_open;
void bar_flag_changed(void) {
  set_layer();
  bool open = flag_up();
  if (panel_was_open && !open) { bar_refresh_volume(); bar_refresh_net(); } /* se cerro un panel: puede haber cambiado algo */
  panel_was_open = open;
}
void bar_set_layer(void) { set_layer(); }
/* los renglones de M.all desde "from" hasta que la sangria baje de "lvl" (saltando lo que cuelga de submenus) */
static void list_build(MList *l, int from, int lvl) {
  free(l->items); free(l->map);
  l->items = calloc(menu_st.nall + 1, sizeof *l->items);
  l->map = calloc(menu_st.nall + 1, sizeof *l->map);
  l->n = 0; l->hover = l->pressed = -1;
  for (int i = from; i < menu_st.nall && menu_st.all[i].indent >= lvl; i++) {
    if (menu_st.all[i].indent > lvl) continue; /* hijo de un submenu de este nivel */
    l->items[l->n] = menu_st.all[i];
    l->items[l->n].indent = 0;
    l->map[l->n++] = i;
  }
}
static void list_free(MList *l) {
  if (l->surf.s) surf_destroy(&l->surf);
  free(l->items); free(l->map);
  l->items = NULL; l->map = NULL; l->n = 0;
}
static void sub_close(void) {
  if (!menu_st.sub_open) return;
  menu_st.sub_open = false;
  list_free(&menu_st.sub);
  menu_st.owner = -1;
  if (menu_st.top.surf.s) surf_dirty(&menu_st.top.surf);
}
void menu_close(void) {
  if (!menu_st.open) return;
  sub_close();
  menu_st.open = false;
  list_free(&menu_st.top);
  for (int i = 0; i < menu_st.nall; i++) free(menu_st.all[i].label);
  free(menu_st.all);
  if (menu_st.free_data) menu_st.free_data(menu_st.data);
  menu_st.all = NULL; menu_st.nall = 0; menu_st.data = NULL; menu_st.free_data = NULL;
  set_layer();
  kb_release();
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}
bool menu_is_open(void) { return menu_st.open; }
static int item_y(MList *l, int i) {
  int y = 4;
  for (int k = 0; k < i; k++) y += l->items[k].sep ? SEP_H : ITEM_H;
  return y;
}
static void list_paint(Surf *f, Ctx *c) {
  MList *l = f == &menu_st.sub.surf ? &menu_st.sub : &menu_st.top;
  fill(c, 0, 0, f->w, f->h, C_BORDER);
  fill(c, 1, 1, f->w - 2, f->h - 2, C_BG);
  for (int i = 0; i < l->n; i++) {
    MItem *it = &l->items[i];
    int y = item_y(l, i);
    if (it->sep) { fill(c, 30, y + 4, f->w - 38, 1, C_BORDER); continue; }
    bool hot = (i == l->hover || (l == &menu_st.top && i == menu_st.owner)) && it->enabled && !it->header;
    if (hot) fill(c, 3, y, f->w - 6, ITEM_H, C_HOVER); /* Windows 10: gris al pasar, no color */
    uint32_t col = hot ? C_WHITE : it->header ? C_DIM : !it->enabled ? 0xff7a7a7a : C_FG;
    if (it->toggle && it->checked) text_draw(c, F_NORMAL, 10, y, ITEM_H, 0, col, "✓");
    if (it->icon) { pixman_image_t *ic = icon_get(it->icon, 16 * c->s, NULL); if (ic) icon_draw(c, ic, 10, y + (ITEM_H - 16) / 2, 16); }
    text_draw(c, it->header ? F_BOLD : F_NORMAL, 32 + it->indent * 12, y, ITEM_H, f->w - 48 - it->indent * 12 - (it->submenu ? 16 : 0), col, it->label);
    if (it->submenu) text_draw(c, F_NORMAL, f->w - 22, y, ITEM_H, 0, col, "›");
  }
}
static int list_at(MList *l, int y) {
  for (int i = 0; i < l->n; i++) {
    int t = item_y(l, i);
    if (y >= t && y < t + (l->items[i].sep ? SEP_H : ITEM_H)) return i;
  }
  return -1;
}
static bool pickable(MList *l, int i) { return i >= 0 && i < l->n && l->items[i].enabled && !l->items[i].sep && !l->items[i].header; }
static void list_size(MList *l, int scale, int *w, int *h) {
  Ctx t = {NULL, scale};
  *w = 160; *h = 8;
  for (int i = 0; i < l->n; i++) {
    if (!l->items[i].sep) *w = MAX(*w, text_width(&t, l->items[i].header ? F_BOLD : F_NORMAL, l->items[i].label) + 64 + (l->items[i].submenu ? 16 : 0));
    *h += l->items[i].sep ? SEP_H : ITEM_H;
  }
  *w = MIN(*w, 480);
}
static void menu_done(Surf *f) { if (f == &menu_st.sub.surf) sub_close(); else menu_close(); }
static void list_surf(MList *l) {
  surf_init(&l->surf);
  l->surf.paint = list_paint;
  l->surf.motion = list_motion;
  l->surf.leave = list_leave;
  l->surf.press = list_press;
  l->surf.release = list_release;
  l->surf.closed = menu_done;
}
static void sub_open(int i) { /* el submenu del renglon i de arriba */
  if (menu_st.sub_open && menu_st.owner == i) return;
  sub_close();
  if (!pickable(&menu_st.top, i) || !menu_st.top.items[i].submenu) return;
  int a = menu_st.top.map[i];
  list_build(&menu_st.sub, a + 1, menu_st.all[a].indent + 1);
  if (!menu_st.sub.n) return;
  menu_st.sub_open = true;
  menu_st.owner = i;
  int w, h;
  list_size(&menu_st.sub, menu_st.top.surf.scale, &w, &h);
  list_surf(&menu_st.sub);
  surf_subpopup(&menu_st.sub.surf, &menu_st.top.surf, 0, item_y(&menu_st.top, i) - 4, menu_st.top.surf.w - 3, ITEM_H, w, h);
  surf_dirty(&menu_st.top.surf);
}
static void list_run(MList *l, int i) {
  if (l == &menu_st.top && l->items[i].submenu) { sub_open(i); if (menu_st.sub_open) { menu_st.sub.hover = 0; surf_dirty(&menu_st.sub.surf); } return; }
  int id = l->items[i].id;
  MenuFn fn = menu_st.fn;
  void *data = menu_st.data;
  void (*fd)(void *) = menu_st.free_data;
  menu_st.free_data = NULL;
  menu_close();
  fn(id, data);
  if (fd) fd(data);
}
static void list_motion(Surf *f, int x, int y) {
  MList *l = f == &menu_st.sub.surf ? &menu_st.sub : &menu_st.top;
  int h = list_at(l, y);
  if (h != l->hover) { l->hover = h; surf_dirty(f); }
  if (l == &menu_st.top && h >= 0 && !l->items[h].sep) { /* como Windows: pasar por "New ›" lo abre; pasar por otro lo cierra */
    if (l->items[h].submenu) sub_open(h);
    else sub_close();
  }
}
static void list_leave(Surf *f) {
  MList *l = f == &menu_st.sub.surf ? &menu_st.sub : &menu_st.top;
  l->hover = -1;
  surf_dirty(f);
}
static void list_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  MList *l = f == &menu_st.sub.surf ? &menu_st.sub : &menu_st.top;
  l->pressed = list_at(l, y);
}
/* como en Windows: la opcion se elige al soltar el boton sobre ella */
static void list_release(Surf *f, int x, int y, uint32_t button) {
  MList *l = f == &menu_st.sub.surf ? &menu_st.sub : &menu_st.top;
  int i = list_at(l, y);
  if (i < 0 || i != l->pressed || (button != 0x110 && button != 0x111)) return;
  if (pickable(l, i)) list_run(l, i);
}
void menu_key(uint32_t sym) {
  if (!menu_st.open) return;
  MList *l = menu_st.sub_open && menu_st.sub.hover >= 0 ? &menu_st.sub : &menu_st.top;
  if (sym == XKB_KEY_Escape || (sym == XKB_KEY_Left && l == &menu_st.sub)) {
    if (l == &menu_st.sub) sub_close(); else menu_close();
    return;
  }
  if ((sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter || sym == XKB_KEY_space || (sym == XKB_KEY_Right && l == &menu_st.top)) && pickable(l, l->hover)) {
    if (sym == XKB_KEY_Right && !l->items[l->hover].submenu) return;
    list_run(l, l->hover);
    return;
  }
  int d = sym == XKB_KEY_Down || sym == XKB_KEY_Tab ? 1 : sym == XKB_KEY_Up || sym == XKB_KEY_ISO_Left_Tab ? -1 : 0;
  if (!d) return;
  int i = l->hover;
  for (int k = 0; k < l->n; k++) {
    i = i < 0 ? (d > 0 ? 0 : l->n - 1) : (i + d + l->n) % l->n;
    if (pickable(l, i)) break;
  }
  if (pickable(l, i) && i != l->hover) { l->hover = i; surf_dirty(&l->surf); if (l == &menu_st.top) sub_close(); }
}

static void menu_open(Surf *bar, int ax, int ay, int aw, int ah, bool up, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *)) {
  menu_close();
  preview_close();
  if (!n || !bar->ls) {
    for (int i = 0; i < n; i++) free(items[i].label);
    free(items);
    if (free_data) free_data(data);
    return;
  }
  if (!launcher_owns(bar)) popups_close(); /* nada de Inicio ni paneles encima del menu (salvo el menu propio de Win+V) */
  menu_st.all = items; menu_st.nall = n; menu_st.fn = fn; menu_st.data = data; menu_st.free_data = free_data; menu_st.open = true; menu_st.owner = -1;
  bool subs = false;
  for (int i = 0; i < n; i++) subs |= items[i].submenu;
  if (subs) list_build(&menu_st.top, 0, 0);
  else { /* sin submenus: todos los renglones; la sangria es solo de dibujo */
    menu_st.top.items = calloc((size_t)MAX(n, 1), sizeof *menu_st.top.items);
    menu_st.top.map = calloc((size_t)MAX(n, 1), sizeof *menu_st.top.map);
    for (int i = 0; i < n; i++) { menu_st.top.items[i] = items[i]; menu_st.top.map[i] = i; }
    menu_st.top.n = n; menu_st.top.hover = menu_st.top.pressed = -1;
  }
  int w, h;
  list_size(&menu_st.top, bar->scale, &w, &h);
  for (int i = 0; i < menu_st.top.n; i++) if (menu_st.top.items[i].indent) w = MIN(480, w + 12 * menu_st.top.items[i].indent);
  list_surf(&menu_st.top);
  set_layer();
  bool hov = G.popup_nograb;
  surf_popup(&menu_st.top.surf, bar, ax, ay, aw, ah, w, h, up);
  if (!hov) kb_acquire(); /* Esc y flechas (la lista que sale al pasar el raton no le quita el teclado a la ventana) */
}
void menu_show(Surf *bar, int ax, int aw, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *)) {
  menu_open(bar, ax, 0, aw, BAR_H, !S.bar_top, items, n, fn, data, free_data);
}
/* menu en el punto del clic (iconos del escritorio) */
void menu_show_at(Surf *parent, int x, int y, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *)) {
  menu_open(parent, x, y, 1, 1, false, items, n, fn, data, free_data);
}

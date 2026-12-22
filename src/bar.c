#include <xkbcommon/xkbcommon-keysyms.h>
/* Barra: Inicio, ventanas abiertas, bandeja, red, sonido, idioma, bateria, reloj y botones */
#include "shell.h"
#include <dirent.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#define BTN_LEFT 0x110
#define BTN_RIGHT 0x111
#define BTN_MIDDLE 0x112

enum { K_NONE, K_START, K_TASK, K_PIN, K_METER, K_TRAY, K_DRIVES, K_NET, K_BT, K_VOL, K_LAYOUT, K_BAT, K_CLOCK, K_POWER, K_NOTIF, K_DESK, K_TRAYBOX, K_SYS, K_TEMP, K_FREQ, K_NKIND }; /* K_SYS: RAM, CPU y red juntas */
typedef struct { int x, w, kind, idx; } Hit;
typedef struct { Hit hit[96]; int n, hk, hi; } BarData;

/* ---------- estado de los modulos ---------- */
static char clock_s[64], net_s[32], vol_s[32], bat_s[32], layout_s[8];
/* iconos del tema para Wi-Fi, volumen y bateria: el de panel del tema (Papirus) y si no, el simbolico estandar */
static char net_ic[2][48], vol_ic[2][48], bat_ic[2][48], bat_pct_s[8];
static bool bat_low, have_bat;
static char *layouts[4];
static int nlayouts;
static bool st_ready; /* ya se restauro lo de la sesion anterior: desde aqui se guardan los cambios */
static bool st_get(const char *k, char *out, size_t n);
static void st_put(const char *k, const char *v);
static char *led_paths[8];
static int nleds;

/* ---------- ventanas ---------- */
typedef struct Win {
  struct wl_list link;
  struct zwlr_foreign_toplevel_handle_v1 *h;
  char *title, *app_id, *icon, *name; /* name: el de la app (.desktop), para el boton agrupado */
  char *desk; /* su archivo .desktop ("firefox.desktop"), para los anclados */
  bool max, min, active, full;
  int hidden; /* mostrar escritorio: 1 estaba visible, 2 ademas activa */
  bool ontop;  /* puesta "siempre encima" desde la barra (labwc no lo informa) */
  bool chg;    /* cambio algo mas que el titulo desde el ultimo "done" */
  uint64_t act_ms, act_prev; /* cuando se activo: Alt+Tab desde el escritorio vuelve a la ultima usada */
} Win;
static struct wl_list wins;
static bool on_battery; /* lo pone bar_refresh_battery */
/* Mostrar escritorio (Win+D) recuerda que oculto (Win.hidden). Alt+Tab desde el escritorio: al elegir una ventana vuelven
 * tambien las demas detras, como Windows. marks_dead: alguien activo una ventana a mano (las marcas ya no valen) */
static bool desk_restore; static uint64_t desk_restore_ms, marks_dead_ms, none_ms, from_desk_ms; static Win *from_desk;
static void restore_hidden(Win *front);
static Win *last_min, *last_lost; /* la ultima ventana que se minimizo estando activa: Win+Flecha arriba la trae de vuelta */
static uint64_t min_ms;
static uint64_t mono_ms(void);
/* "panel up" mira este archivo: si existe hay una ventana por restaurar; si no, Win+Arriba hace lo de siempre */
static void restore_mark(Win *w) {
  last_min = w;
  char *p = path_join(G.rt, "labwc-restore");
  if (w) { FILE *f = fopen(p, "we"); if (f) fclose(f); } else unlink(p);
  free(p);
}
/* arrastrar un boton para reordenar; el clic izquierdo actua al soltar */
static struct { Win *w; int x0, hx, hw, cx; bool moved; } drag;
static struct { int kind, x0, hx, hw, last; bool moved; } sdrag = {K_NONE}; /* last: con el que se acaba de cambiar (evita que tiemble) */
static struct { int idx, hx, x0, y0; uint32_t button; bool moved; } tdrag = {-1}; /* icono de la bandeja apretado (se usa al soltar) */
static struct { Win *w; sd_event_source *t; bool in; Surf *bar; int x, wd; } gh; /* miniaturas de un grupo al pasar el raton */
static void gh_in(bool in);
/* arrastrar un anclado (o una ventana de una app anclada) cambia el orden de los anclados */
static struct { int p, x0, hx, cx; bool moved; } pdrag = {-1};
static int nwins;
/* Tras activar una ventana arrastrando un archivo, el teclado no cambia hasta soltarlo (wlroots lo bloquea durante
 * el arrastre): se vuelve a pedir el foco cada poco hasta que ocurra algo mas (otra ventana activa, se cierra...). */
static struct { Win *w; sd_event_source *t; int left; bool seen; } rf;
static struct { Win *w; sd_event_source *t; } spring;
static Win *spring_last; /* la ultima que se abrio: volver a otra (incluida la de origen) si funciona */
static uint64_t spring_last_ms;
static void spring_stop(void);

/* ---------- apps ancladas a la barra (como Windows 10): ~/.config/labwc/taskbar-pins, un .desktop por linea ---------- */
typedef struct { char *id, *icon, *name; } TPin;
static TPin *tpins;
static int ntpins;
static char *pin_path(void) { return path_join(G.cfg, "taskbar-pins"); }
static char *tpin_key(const char *id) { /* "firefox.desktop" -> "firefox" para desktop_lookup */
  size_t n = strlen(id);
  return n > 8 && !strcmp(id + n - 8, ".desktop") ? strndup(id, n - 8) : strdup(id);
}
static void tpin_add(const char *id) {
  char *k = tpin_key(id), *icon = desktop_lookup(k, "Icon"), *name = desktop_lookup(k, "Name");
  free(k);
  if (!name) { free(icon); return; } /* desinstalada */
  tpins = realloc(tpins, (ntpins + 1) * sizeof *tpins);
  tpins[ntpins++] = (TPin){strdup(id), icon ? icon : strdup("application-x-executable"), name};
}
static void tpins_load(void) {
  char *p = pin_path(), *s = read_file(p, NULL);
  free(p);
  for (char *l = s, *e; l && *l; l = e) {
    e = l + strcspn(l, "\n");
    if (*e) *e++ = 0;
    if (*l) tpin_add(l);
  }
  free(s);
}
static void tpins_save(void) {
  char *p = pin_path(), *tmp = path_join(G.cfg, ".taskbar-pins.tmp");
  FILE *f = fopen(tmp, "we");
  if (f) {
    for (int i = 0; i < ntpins; i++) fprintf(f, "%s\n", tpins[i].id);
    fclose(f);
    rename(tmp, p);
  }
  free(p); free(tmp);
}
static int tpin_of(const char *id) {
  for (int i = 0; id && i < ntpins; i++) if (!strcmp(tpins[i].id, id)) return i;
  return -1;
}
bool taskbar_pinned(const char *id) { return tpin_of(id) >= 0; }
void taskbar_pin(const char *id, bool on) {
  int i = tpin_of(id);
  if (on && i < 0) tpin_add(id);
  else if (!on && i >= 0) {
    free(tpins[i].id); free(tpins[i].icon); free(tpins[i].name);
    memmove(&tpins[i], &tpins[i + 1], (ntpins - i - 1) * sizeof *tpins);
    ntpins--;
  } else return;
  tpins_save();
  bar_dirty_all();
}
/* orden en la barra: cada anclada en su lugar (sus ventanas ahi, o el boton solo si esta cerrada) y luego las demas */
typedef struct { Win *w; int pin, idx; } Slot; /* idx: su numero en la lista de ventanas */
static int slots(Slot *out, int max) {
  int n = 0, i;
  Win *w;
  for (int p = 0; p < ntpins && n < max; p++) {
    bool any = false;
    i = 0;
    wl_list_for_each(w, &wins, link) {
      if (n < max && w->desk && !strcmp(w->desk, tpins[p].id)) { out[n++] = (Slot){w, p, i}; any = true; }
      i++;
    }
    if (!any && n < max) out[n++] = (Slot){NULL, p, -1};
  }
  i = 0;
  wl_list_for_each(w, &wins, link) { if (n < max && (!ntpins || tpin_of(w->desk) < 0)) out[n++] = (Slot){w, -1, i}; i++; }
  return n;
}
/* el anclado p pasa al lugar del anclado que esta bajo el raton; devuelve su nuevo numero */
static int tpin_move(int p, int to) {
  if (p < 0 || to < 0 || p == to || p >= ntpins || to >= ntpins) return p;
  TPin t = tpins[p];
  if (p < to) memmove(&tpins[p], &tpins[p + 1], (to - p) * sizeof *tpins);
  else memmove(&tpins[to + 1], &tpins[to], (p - to) * sizeof *tpins);
  tpins[to] = t;
  bar_dirty_all();
  return to;
}
static void launch_desktop(const char *app_id);
static void tpin_launch(int p) {
  char *k = tpin_key(tpins[p].id);
  launch_desktop(k);
  free(k);
}
static void rf_stop(void) {
  if (rf.t) { sd_event_source_disable_unref(rf.t); rf.t = NULL; }
  rf.w = NULL;
}
static void rf_state(Win *w) {
  if (!rf.w) return;
  if (w == rf.w) { if (w->active) rf.seen = true; else if (rf.seen) rf_stop(); }
  else if (w->active) rf_stop();
}

/* ---------- menu emergente ---------- */
/* Una lista de renglones; los que tienen "submenu" abren a un lado los que les siguen con mas sangria. */
typedef struct {
  Surf surf;
  MItem *items; /* copias de los renglones visibles (las etiquetas son de M.all) */
  int *map;     /* renglon visible -> indice en M.all */
  int n, hover, pressed;
} MList;
static struct {
  MList top, sub;
  MItem *all;
  int nall, owner; /* owner: renglon de arriba cuyo submenu esta abierto (-1 ninguno) */
  MenuFn fn;
  void *data;
  void (*free_data)(void *);
  bool open, sub_open;
} M;
#define ITEM_H 26
#define SEP_H 9
static bool flag_up(void) {
  char *p = path_join(G.rt, "labwc-bar-up");
  bool e = !access(p, F_OK);
  free(p);
  return e;
}
static void set_layer(void) {
  bool up = M.open || pane_open() || launcher_open() || flag_up();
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
  l->items = calloc(M.nall + 1, sizeof *l->items);
  l->map = calloc(M.nall + 1, sizeof *l->map);
  l->n = 0; l->hover = l->pressed = -1;
  for (int i = from; i < M.nall && M.all[i].indent >= lvl; i++) {
    if (M.all[i].indent > lvl) continue; /* hijo de un submenu de este nivel */
    l->items[l->n] = M.all[i];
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
  if (!M.sub_open) return;
  M.sub_open = false;
  list_free(&M.sub);
  M.owner = -1;
  if (M.top.surf.s) surf_dirty(&M.top.surf);
}
void menu_close(void) {
  if (!M.open) return;
  sub_close();
  M.open = false;
  list_free(&M.top);
  for (int i = 0; i < M.nall; i++) free(M.all[i].label);
  free(M.all);
  if (M.free_data) M.free_data(M.data);
  M.all = NULL; M.nall = 0; M.data = NULL; M.free_data = NULL;
  set_layer();
  kb_release();
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}
bool menu_is_open(void) { return M.open; }
static int item_y(MList *l, int i) {
  int y = 4;
  for (int k = 0; k < i; k++) y += l->items[k].sep ? SEP_H : ITEM_H;
  return y;
}
static void list_paint(Surf *f, Ctx *c) {
  MList *l = f == &M.sub.surf ? &M.sub : &M.top;
  fill(c, 0, 0, f->w, f->h, 0xff7a7a7a);  /* borde fino gris claro, como Windows 10 */
  fill(c, 1, 1, f->w - 2, f->h - 2, C_MENU);
  for (int i = 0; i < l->n; i++) {
    MItem *it = &l->items[i];
    int y = item_y(l, i);
    if (it->sep) { fill(c, 30, y + 4, f->w - 38, 1, 0xff5a5a5a); continue; }
    bool hot = (i == l->hover || (l == &M.top && i == M.owner)) && it->enabled && !it->header;
    if (hot) fill(c, 3, y, f->w - 6, ITEM_H, C_MENU_HOT); /* Windows 10: gris al pasar, no color */
    uint32_t col = hot ? C_WHITE : (!it->enabled || it->header) ? C_DIM : C_FG;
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
static void list_motion(Surf *f, int x, int y);
static void list_leave(Surf *f);
static void list_press(Surf *f, int x, int y, uint32_t button, uint32_t serial);
static void list_release(Surf *f, int x, int y, uint32_t button);
static void menu_done(Surf *f) { if (f == &M.sub.surf) sub_close(); else menu_close(); }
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
  if (M.sub_open && M.owner == i) return;
  sub_close();
  if (!pickable(&M.top, i) || !M.top.items[i].submenu) return;
  int a = M.top.map[i];
  list_build(&M.sub, a + 1, M.all[a].indent + 1);
  if (!M.sub.n) return;
  M.sub_open = true;
  M.owner = i;
  int w, h;
  list_size(&M.sub, M.top.surf.scale, &w, &h);
  list_surf(&M.sub);
  surf_subpopup(&M.sub.surf, &M.top.surf, 0, item_y(&M.top, i) - 4, M.top.surf.w - 3, ITEM_H, w, h);
  surf_dirty(&M.top.surf);
}
static void list_run(MList *l, int i) {
  if (l == &M.top && l->items[i].submenu) { sub_open(i); if (M.sub_open) { M.sub.hover = 0; surf_dirty(&M.sub.surf); } return; }
  int id = l->items[i].id;
  MenuFn fn = M.fn;
  void *data = M.data;
  void (*fd)(void *) = M.free_data;
  M.free_data = NULL;
  menu_close();
  fn(id, data);
  if (fd) fd(data);
}
static void list_motion(Surf *f, int x, int y) {
  MList *l = f == &M.sub.surf ? &M.sub : &M.top;
  int h = list_at(l, y);
  if (h != l->hover) { l->hover = h; surf_dirty(f); }
  if (l == &M.top && h >= 0 && !l->items[h].sep) { /* como Windows: pasar por "New ›" lo abre; pasar por otro lo cierra */
    if (l->items[h].submenu) sub_open(h);
    else sub_close();
  }
}
static void list_leave(Surf *f) {
  MList *l = f == &M.sub.surf ? &M.sub : &M.top;
  l->hover = -1;
  surf_dirty(f);
}
static void list_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  MList *l = f == &M.sub.surf ? &M.sub : &M.top;
  l->pressed = list_at(l, y);
}
/* como en Windows: la opcion se elige al soltar el boton sobre ella */
static void list_release(Surf *f, int x, int y, uint32_t button) {
  MList *l = f == &M.sub.surf ? &M.sub : &M.top;
  int i = list_at(l, y);
  if (i < 0 || i != l->pressed || (button != 0x110 && button != 0x111)) return;
  if (pickable(l, i)) list_run(l, i);
}
void menu_key(uint32_t sym) {
  if (!M.open) return;
  MList *l = M.sub_open && M.sub.hover >= 0 ? &M.sub : &M.top;
  if (sym == XKB_KEY_Escape || (sym == XKB_KEY_Left && l == &M.sub)) {
    if (l == &M.sub) sub_close(); else menu_close();
    return;
  }
  if ((sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter || sym == XKB_KEY_space || (sym == XKB_KEY_Right && l == &M.top)) && pickable(l, l->hover)) {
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
  if (pickable(l, i) && i != l->hover) { l->hover = i; surf_dirty(&l->surf); if (l == &M.top) sub_close(); }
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
  if (!launcher_owns(bar)) panel("close"); /* nada de Inicio ni paneles encima del menu (salvo el menu propio de Win+V) */
  M.all = items; M.nall = n; M.fn = fn; M.data = data; M.free_data = free_data; M.open = true; M.owner = -1;
  bool subs = false;
  for (int i = 0; i < n; i++) subs |= items[i].submenu;
  if (subs) list_build(&M.top, 0, 0);
  else { /* sin submenus: todos los renglones; la sangria es solo de dibujo */
    M.top.items = calloc((size_t)MAX(n, 1), sizeof *M.top.items);
    M.top.map = calloc((size_t)MAX(n, 1), sizeof *M.top.map);
    for (int i = 0; i < n; i++) { M.top.items[i] = items[i]; M.top.map[i] = i; }
    M.top.n = n; M.top.hover = M.top.pressed = -1;
  }
  int w, h;
  list_size(&M.top, bar->scale, &w, &h);
  for (int i = 0; i < M.top.n; i++) if (M.top.items[i].indent) w = MIN(480, w + 12 * M.top.items[i].indent);
  list_surf(&M.top);
  set_layer();
  bool hov = G.popup_nograb;
  surf_popup(&M.top.surf, bar, ax, ay, aw, ah, w, h, up);
  if (!hov) kb_acquire(); /* Esc y flechas (la lista que sale al pasar el raton no le quita el teclado a la ventana) */
}
void menu_show(Surf *bar, int ax, int aw, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *)) {
  menu_open(bar, ax, 0, aw, BAR_H, !S.bar_top, items, n, fn, data, free_data);
}
/* menu en el punto del clic (iconos del escritorio) */
void menu_show_at(Surf *parent, int x, int y, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *)) {
  menu_open(parent, x, y, 1, 1, false, items, n, fn, data, free_data);
}

/* ---------- acciones sobre ventanas ---------- */
static void activate(Win *w) {
  if (w->min) zwlr_foreign_toplevel_handle_v1_unset_minimized(w->h);
  zwlr_foreign_toplevel_handle_v1_activate(w->h, G.seat);
}
static void launch_desktop(const char *app_id) {
  char *exec = desktop_lookup(app_id, "Exec");
  if (!exec) return;
  char *o = exec, *d = exec; /* quitar %f %u ... */
  for (; *o; o++) {
    if (*o == '%' && o[1]) { if (o[1] == '%') *d++ = '%'; o++; continue; }
    *d++ = *o;
  }
  *d = 0;
  spawn_sh(exec);
  free(exec);
}
enum { A_NEW = 1, A_RESTORE, A_MIN, A_MAX, A_FULL, A_TOP, A_CLOSE, A_PIN };
/* labwc solo cambia "siempre encima" en la ventana activa y con su atajo (Win+Ctrl+T): activarla y pulsarlo */
static Win *top_pending;
static int top_tries;
static int top_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  Win *w, *hit = NULL;
  wl_list_for_each(w, &wins, link) if (w == top_pending) hit = w;
  if (!hit) { top_pending = NULL; return 0; }
  if (!hit->active) { /* esperar a que labwc la active (hasta ~1.5 s) */
    if (++top_tries < 15) timer_after(100, top_fire, NULL); else top_pending = NULL;
    return 0;
  }
  const char *v[] = {"wtype", "-M", "logo", "-M", "ctrl", "-k", "t", "-m", "ctrl", "-m", "logo", NULL};
  if (spawn(v, -1) > 0) hit->ontop = !hit->ontop;
  top_pending = NULL;
  return 0;
}
static void task_action(int id, void *data) {
  Win *w = data, *x;
  bool alive = false;
  wl_list_for_each(x, &wins, link) alive |= x == w;
  if (!alive) return;
  switch (id) {
  case A_NEW: launch_desktop(w->app_id); break;
  case A_RESTORE:
    if (w->full) zwlr_foreign_toplevel_handle_v1_unset_fullscreen(w->h);
    else if (!w->min && w->max) zwlr_foreign_toplevel_handle_v1_unset_maximized(w->h);
    activate(w);
    break;
  case A_MIN: zwlr_foreign_toplevel_handle_v1_set_minimized(w->h); break;
  case A_MAX: activate(w); zwlr_foreign_toplevel_handle_v1_set_maximized(w->h); break;
  case A_FULL:
    activate(w);
    if (w->full) zwlr_foreign_toplevel_handle_v1_unset_fullscreen(w->h);
    else zwlr_foreign_toplevel_handle_v1_set_fullscreen(w->h, NULL);
    break;
  case A_TOP:
    activate(w);
    if (!top_pending) { top_tries = 0; timer_after(150, top_fire, NULL); }
    top_pending = w;
    break;
  case A_CLOSE: zwlr_foreign_toplevel_handle_v1_close(w->h); break;
  case A_PIN: if (w->desk) taskbar_pin(w->desk, !taskbar_pinned(w->desk)); break;
  }
}
static void task_menu(Surf *bar, Win *w, int x, int width) {
  MItem *it = calloc(12, sizeof *it);
  int n = 0;
  char *name = desktop_lookup(w->app_id, "Name");
  it[n++] = (MItem){strdup(name ? name : w->title && *w->title ? w->title : "Window"), 0, false, false, false, false, true};
  free(name);
  char *path = desktop_lookup(w->app_id, "path");
  if (path) { it[n++] = (MItem){strdup("New window"), A_NEW, true}; free(path); }
  if (w->desk) it[n++] = (MItem){strdup(taskbar_pinned(w->desk) ? "Unpin from taskbar" : "Pin to taskbar"), A_PIN, true};
  it[n++] = (MItem){strdup(""), 0, false, true};
  /* solo lo que tiene sentido para el estado actual, sin opciones apagadas */
  if (w->min || w->max) it[n++] = (MItem){strdup("Restore"), A_RESTORE, true};
  if (!w->min) it[n++] = (MItem){strdup("Minimize"), A_MIN, true};
  if (!w->max || w->min) it[n++] = (MItem){strdup("Maximize"), A_MAX, true};
  it[n++] = (MItem){strdup(w->full ? "Exit full screen" : "Full screen"), A_FULL, true};
  it[n++] = (MItem){strdup("Always on top"), A_TOP, true, false, true, w->ontop};
  it[n++] = (MItem){strdup(""), 0, false, true};
  it[n++] = (MItem){strdup("Close window"), A_CLOSE, true};
  menu_show(bar, x, width, it, n, task_action, w, NULL);
}
static Win *win_at(int idx);
/* ---------- agrupar: las ventanas de una misma app comparten boton ---------- */
static const char *gkey(Win *w) { return w->desk ? w->desk : w->app_id; }
static bool same_app(Win *a, Win *b) { return a == b || (gkey(a) && gkey(b) && !strcmp(gkey(a), gkey(b))); }
static int group_count(Win *w) {
  int n = 0;
  Win *o;
  wl_list_for_each(o, &wins, link) n += same_app(o, w);
  return n;
}
static Win *group_active(Win *w) {
  Win *o;
  wl_list_for_each(o, &wins, link) if (o->active && same_app(o, w)) return o;
  return w;
}
/* las miniaturas salen al pasar el raton por un grupo y se van al salir de el y de ellas (como Windows 10) */
static bool win_alive(Win *w) { Win *o; wl_list_for_each(o, &wins, link) if (o == w) return true; return false; }
static void pv_pick(void *k) { if (win_alive(k)) activate(k); }
static void pv_close(void *k) { if (win_alive(k)) zwlr_foreign_toplevel_handle_v1_close(((Win *)k)->h); }
static void gh_open(void) {
  if (!win_alive(gh.w) || M.open) return;
  int n = S.task_group ? group_count(gh.w) : 1, k = 0; /* sin agrupar: cada boton es una ventana */
  PvItem *it = calloc(n, sizeof *it);
  if (!it) return;
  Win *o;
  wl_list_for_each(o, &wins, link) if (k < n && (o == gh.w || (S.task_group && same_app(o, gh.w)))) it[k++] = (PvItem){o, o->title, o->app_id, o->icon, o->min};
  gh.in = false;
  preview_open(gh.bar, gh.x, gh.wd, it, k, pv_pick, pv_close, gh_in);
  free(it);
}
static void gh_cancel(void) { if (gh.t) { sd_event_source_disable_unref(gh.t); gh.t = NULL; } }
static int gh_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  gh.t = NULL;
  if (u) gh_open();
  else if (preview_is_open() && !gh.in) preview_close();
  return 0;
}
static void gh_hover(Surf *bar, Win *lead, int x, int wd) { /* lead: el grupo bajo el raton (NULL: nada) */
  bool open = preview_is_open();
  if (lead && open && lead == gh.w) { gh_cancel(); return; }
  gh_cancel();
  if (lead) {
    if (M.open) return; /* hay un menu abierto */
    gh.w = lead; gh.bar = bar; gh.x = x; gh.wd = wd;
    gh.t = timer_after(open ? 0 : 400, gh_fire, (void *)1);
  } else if (open) gh.t = timer_after(300, gh_fire, NULL);
}
static void gh_in(bool in) {
  if (!preview_is_open()) return;
  gh.in = in;
  gh_cancel();
  if (!in) gh.t = timer_after(300, gh_fire, NULL);
}
/* clic derecho en una anclada cerrada: abrirla o quitarla */
static void pin_action(int id, void *data) {
  int p = (int)(intptr_t)data;
  if (p >= ntpins) return;
  if (id == 1) tpin_launch(p);
  else if (id == 2) taskbar_pin(tpins[p].id, false);
}
static void pin_menu(Surf *bar, int p, int x, int width) {
  MItem *it = calloc(2, sizeof *it);
  it[0] = (MItem){strdup(tpins[p].name), 1, true};
  it[1] = (MItem){strdup("Unpin from taskbar"), 2, true};
  menu_show(bar, x, width, it, 2, pin_action, (void *)(intptr_t)p, NULL);
}
static void show_desktop(void);
/* Settings: si ya esta abierto se trae al frente; si no, se abre en la pagina pedida */
void open_settings(const char *page) {
  Win *w;
  wl_list_for_each(w, &wins, link) if (w->app_id && !strcmp(w->app_id, "labwc-settings")) { activate(w); return; }
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  const char *v[] = {bin, page, NULL};
  spawn(v, -1);
  free(bin);
}
static int vol_later(sd_event_source *e, uint64_t t, void *u) { bar_refresh_volume(); return 0; }
static void run_in_term(const char *cmd) { const char *v[] = {"foot", "-e", "sh", "-c", cmd, NULL}; spawn(v, -1); }
enum { X_SETTINGS = 1, X_SYSTEM, X_POWER, X_DISPLAY, X_NET, X_TERM, X_ADMIN, X_TASKS, X_FILES, X_SEARCH, X_LOCK, X_SLEEP, X_HIB,
       X_LOGOUT, X_REBOOT, X_OFF, X_DESK, X_TASKBAR,
       X_BATPCT, X_NETRESET, X_MIXER, X_SOUND, X_MUTE, X_BTSET, X_KBD, X_CLK24, X_CLKDATE, X_DND, X_CLEAR, X_NETSET, X_DATE, X_HIDEM0 };
static void x_action(int id, void *u) {
  switch (id) {
  case X_SETTINGS: open_settings(NULL); break;
  case X_SYSTEM: open_settings("About"); break;
  case X_POWER: open_settings("Power"); break;
  case X_DISPLAY: open_settings("Display"); break;
  case X_TASKBAR: open_settings("Taskbar"); break;
  case X_NET: bar_key("pane net"); break;
  case X_TERM: { const char *v[] = {"foot", NULL}; spawn(v, -1); break; }
  case X_ADMIN: run_in_term("sudo -i || { echo; echo 'Enter para cerrar'; read x; }"); break;
  case X_TASKS: run_in_term("command -v btop >/dev/null && exec btop || exec top"); break;
  case X_FILES: { char *p = path_join(G.cfg, "files"); const char *v[] = {p, NULL}; spawn(v, -1); free(p); break; }
  case X_SEARCH: panel("start"); break;
  case X_LOCK: { char *p = path_join(G.cfg, "lock"); const char *v[] = {p, NULL}; spawn(v, -1); free(p); break; }
  case X_SLEEP: power_do("suspend"); break;
  case X_HIB: power_do("hibernate"); break;
  case X_LOGOUT: { const char *v[] = {"labwc", "--exit", NULL}; spawn(v, -1); break; }
  case X_REBOOT: { const char *v[] = {"systemctl", "reboot", NULL}; spawn(v, -1); break; }
  case X_OFF: { const char *v[] = {"systemctl", "poweroff", NULL}; spawn(v, -1); break; }
  case X_DESK: show_desktop(); break;
  /* menus del clic derecho de los iconos de la derecha */
  case X_BATPCT: settings_set("bar", "battery_percent", S.bat_pct ? "false" : "true"); break;
  case X_NETRESET: spawn_sh("nmcli networking off && sleep 2 && nmcli networking on"); break;
  case X_MIXER: spawn_sh("command -v pavucontrol >/dev/null && exec pavucontrol -t 1; exec pwvucontrol"); break; /* apps: pestana Reproduccion */
  case X_SOUND: open_settings("Sound"); break;
  case X_MUTE: { const char *v[] = {"pactl", "set-sink-mute", "@DEFAULT_SINK@", "toggle", NULL}; spawn(v, -1); timer_after(200, vol_later, NULL); break; }
  case X_BTSET: open_settings("Bluetooth"); break;
  case X_NETSET: open_settings("Network"); break;
  case X_DATE: open_settings("Date & time"); break;
  case X_KBD: open_settings("Keyboard & mouse"); break;
  case X_CLK24: settings_set("bar", "clock_24h", S.clock24 ? "false" : "true"); break;
  case X_CLKDATE: settings_set("bar", "show_date", S.show_date ? "false" : "true"); break;
  case X_DND: notif_dnd_toggle(); break;
  case X_CLEAR: notif_clear_all(); break;
  default:
    if (id >= X_HIDEM0 && id < X_HIDEM0 + 5) { static const char *const k[] = {"meter_ram", "meter_cpu", "meter_net", "meter_temp", "meter_freq"}; settings_set("bar", k[id - X_HIDEM0], "false"); }
  }
}
#define MI(l, id) (MItem){strdup(l), id, true}
#define MSEP (MItem){strdup(""), 0, false, true}
static void start_menu(Surf *bar, int x, int w) { /* como Win+X en Windows, con lo que hay aqui */
  MItem *it = calloc(32, sizeof *it);
  int n = 0;
  it[n++] = MI("Settings", X_SETTINGS);
  it[n++] = MI("System", X_SYSTEM);
  it[n++] = MI("Power options", X_POWER);
  it[n++] = MI("Display", X_DISPLAY);
  it[n++] = MI("Network connections", X_NET);
  it[n++] = MSEP;
  it[n++] = MI("Terminal", X_TERM);
  it[n++] = MI("Terminal (admin)", X_ADMIN);
  it[n++] = MI("Task Manager", X_TASKS);
  it[n++] = MI("File Explorer", X_FILES);
  it[n++] = MI("Search", X_SEARCH);
  it[n++] = MSEP;
  it[n++] = (MItem){strdup("Shut down or sign out"), 0, false, false, false, false, true};
  it[n++] = (MItem){strdup("Lock"), X_LOCK, true, .indent = 1};
  it[n++] = (MItem){strdup("Sleep"), X_SLEEP, true, .indent = 1};
  if (can_hibernate()) it[n++] = (MItem){strdup("Hibernate"), X_HIB, true, .indent = 1};
  it[n++] = (MItem){strdup("Sign out"), X_LOGOUT, true, .indent = 1};
  it[n++] = (MItem){strdup("Restart"), X_REBOOT, true, .indent = 1};
  it[n++] = (MItem){strdup("Shut down"), X_OFF, true, .indent = 1};
  it[n++] = MSEP;
  it[n++] = MI("Desktop", X_DESK);
  menu_show(bar, x, w, it, n, x_action, NULL, NULL);
}
static void empty_menu(Surf *bar, int x) { /* clic derecho en una parte vacia de la barra */
  MItem *it = calloc(4, sizeof *it);
  int n = 0;
  it[n++] = MI("Task Manager", X_TASKS);
  it[n++] = MSEP;
  it[n++] = MI("Taskbar settings", X_TASKBAR);
  menu_show(bar, x, 1, it, n, x_action, NULL, NULL);
}
static int bt_on; /* abajo: -1 sin Bluetooth */
/* iconos de sistema que se pueden mandar a la cajita ^ (como Windows 10) */
static char bt_ic[2][2][48] = {{"bluetooth-disabled", "bluetooth-disabled-symbolic"}, {"bluetooth-active", "bluetooth-active-symbolic"}};
static const int HIDEABLE[] = {K_NET, K_VOL, K_BT, K_BAT};
static bool stat_avail(int k) { return k == K_BT ? bt_on >= 0 : k == K_BAT ? have_bat : true; }
static bool stat_shown(int k) { return k == K_NET ? S.show_net : k == K_VOL ? S.show_vol : k == K_BT ? S.show_bt : k == K_BAT ? S.show_bat : true; }
int bar_hidden_n(void) { int n = 0; for (int i = 0; i < 4; i++) n += stat_avail(HIDEABLE[i]) && !stat_shown(HIDEABLE[i]); return n; }
int bar_hidden_kind(int j) {
  for (int i = 0; i < 4; i++) if (stat_avail(HIDEABLE[i]) && !stat_shown(HIDEABLE[i]) && j-- == 0) return HIDEABLE[i];
  return 0;
}
pixman_image_t *bar_stat_img(int k, int px) {
  char (*ic)[48] = k == K_NET ? net_ic : k == K_VOL ? vol_ic : k == K_BAT ? bat_ic : k == K_BT ? bt_ic[bt_on == 1] : NULL;
  pixman_image_t *img = NULL;
  for (int i = 0; ic && i < 2 && !img; i++) img = *ic[i] ? icon_get(ic[i], px, NULL) : NULL;
  if (!ic && (k == K_SYS || k == K_TEMP || k == K_FREQ)) { /* medidores: lo que sigue al raton al arrastrarlos */
    if (k == K_TEMP) img = icon_get("sensors-temperature-symbolic", px, NULL);
    if (!img) img = icon_get("utilities-system-monitor-symbolic", px, NULL);
  }
  return img;
}
void bar_stat_set(int k, bool show) {
  const char *key = k == K_NET ? "show_network" : k == K_VOL ? "show_volume" : k == K_BT ? "show_bluetooth" : k == K_BAT ? "show_battery" : NULL;
  if (key) settings_set("bar", key, show ? "true" : "false");
}
static void status_menu(Surf *bar, int kind, int idx, int x, int w);
void bar_stat_open(int k, Surf *bar, int ax, int aw, uint32_t button) {
  if (button == BTN_RIGHT) { status_menu(bar, k, 0, ax, aw); return; }
  int pk = k == K_NET ? PANE_NET : k == K_BT ? PANE_BT : k == K_VOL ? PANE_VOL : k == K_BAT ? PANE_BAT : -1;
  if (button == BTN_LEFT && pk >= 0) pane_toggle(pk, bar, ax, aw);
}
/* el icono que sigue al raton: se pone como imagen del puntero (lo mueve el compositor, sin costo) */
static struct { Surf s; pixman_image_t *img; } dic;
static void dic_paint(Surf *f, Ctx *c) {
  fill_round(c, 0, 0, 30, 30, 4, 0x55000000 | (S.accent & 0xffffff));
  if (dic.img) icon_draw(c, dic.img, 6, 6, 18);
}
void drag_icon(Surf *from, pixman_image_t *img) {
  if (dic.s.s) { pointer_surface(NULL, 0, 0); surf_destroy(&dic.s); }
  if (dic.img) { pixman_image_unref(dic.img); dic.img = NULL; }
  if (!from || !img) return;
  dic.img = pixman_image_ref(img);
  surf_init(&dic.s);
  dic.s.out = from->out;
  dic.s.paint = dic_paint;
  surf_plain(&dic.s, 30, 30);
  pointer_surface(dic.s.s, 15, 15);
}
static bool vol_muted(void) { return !strcmp(vol_s, "Muted"); }
#define MC(l, id, on) (MItem){strdup(l), id, true, false, true, on}
static void status_menu(Surf *bar, int kind, int idx, int x, int w) { /* clic derecho en Wi-Fi, volumen, bateria... como Windows 10 */
  MItem *it = calloc(12, sizeof *it);
  int n = 0;
  switch (kind) {
  case K_BAT: it[n++] = MI("Power options", X_POWER); it[n++] = MC("Show battery percentage", X_BATPCT, S.bat_pct); break;
  case K_NET: it[n++] = MI("Open network settings", X_NETSET); it[n++] = MI("Restart network", X_NETRESET); break;
  case K_VOL: it[n++] = MI("Open volume mixer", X_MIXER); it[n++] = MI("Sound settings", X_SOUND); it[n++] = MSEP; it[n++] = MC("Mute", X_MUTE, vol_muted()); break;
  case K_BT: it[n++] = MI("Bluetooth settings", X_BTSET); break;
  case K_LAYOUT: it[n++] = MI("Keyboard preferences", X_KBD); break;
  case K_CLOCK: it[n++] = MI("Adjust date/time", X_DATE); it[n++] = MSEP; it[n++] = MC("24-hour clock", X_CLK24, S.clock24); it[n++] = MC("Show date", X_CLKDATE, S.show_date); it[n++] = MSEP;
    it[n++] = MI("Task Manager", X_TASKS); it[n++] = MI("Taskbar settings", X_TASKBAR); break;
  case K_NOTIF: it[n++] = MC("Do not disturb", X_DND, notif_dnd()); it[n++] = MI("Clear all notifications", X_CLEAR); break;
  case K_METER: it[n++] = MI("Task Manager", X_TASKS); it[n++] = MI("Hide this meter", X_HIDEM0 + idx); break;
  }
  if (!n) { free(it); return; }
  menu_show(bar, x, w, it, n, x_action, NULL, NULL);
}
static void marks_clear(void) { Win *w; wl_list_for_each(w, &wins, link) w->hidden = 0; marks_dead_ms = 0; desk_restore = false; }
/* devolver las que oculto Win+D, la mas vieja primero (cada una sale al frente al restaurarse), y front al final arriba */
static void restore_hidden(Win *front) {
  for (;;) {
    Win *w, *p = NULL;
    wl_list_for_each(w, &wins, link) if (w->hidden && w != front && (!p || w->act_ms < p->act_ms)) p = w;
    if (!p) break;
    p->hidden = 0;
    if (p->min) zwlr_foreign_toplevel_handle_v1_unset_minimized(p->h);
  }
  marks_clear();
  if (front) activate(front);
}
static void show_desktop(void) {
  panel("close");
  Win *w, *front = NULL;
  bool any = false;
  if (marks_dead_ms) marks_clear(); /* se abrio otra ventana despues: esto ya es otro "mostrar escritorio" */
  wl_list_for_each(w, &wins, link) any |= !w->min;
  if (any) { /* minimizar todo y recordar que estaba a la vista; la activa al final para no revolver el orden */
    wl_list_for_each(w, &wins, link) w->hidden = w->min ? 0 : w->active ? 2 : 1;
    wl_list_for_each(w, &wins, link) if (w->hidden == 1) zwlr_foreign_toplevel_handle_v1_set_minimized(w->h);
    wl_list_for_each(w, &wins, link) if (w->hidden == 2) zwlr_foreign_toplevel_handle_v1_set_minimized(w->h);
  } else { /* segunda pulsacion: devolverlas */
    wl_list_for_each(w, &wins, link) if (w->hidden == 2) front = w;
    if (!front) { uint64_t t = 0; wl_list_for_each(w, &wins, link) if (w->hidden && w->act_ms >= t) { t = w->act_ms; front = w; } }
    restore_hidden(front);
  }
}

/* ---------- eventos de ventanas ---------- */
static void t_title(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, const char *t) {
  Win *w = d;
  if (w->title && !strcmp(w->title, t)) return;
  if (!w->title) w->chg = true;
  free(w->title);
  w->title = strdup(t);
}
static void t_app_id(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, const char *id) {
  Win *w = d;
  if (w->app_id && !strcmp(w->app_id, id)) return;
  free(w->app_id); free(w->icon); free(w->desk); free(w->name);
  w->chg = true;
  w->app_id = strdup(id);
  w->icon = desktop_lookup(id, "Icon");
  w->name = desktop_lookup(id, "Name");
  if (!w->icon) w->icon = strdup(id);
  char *path = desktop_lookup(id, "path"), *b = path ? strrchr(path, '/') : NULL;
  w->desk = b ? strdup(b + 1) : NULL;
  free(path);
}
static void t_output(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_output *o) {}
static void t_state(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_array *a) {
  Win *w = d;
  uint32_t *s;
  w->chg = true;
  bool was_active = w->active, was_min = w->min;
  w->max = w->min = w->active = w->full = false;
  wl_array_for_each(s, a) {
    if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MAXIMIZED) w->max = true;
    if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED) w->min = true;
    if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED) w->active = true;
    if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN) w->full = true;
  }
  if (was_active && !w->active) last_lost = w;
  /* la ultima usada: un enfoque de paso (labwc enfoca otra justo al minimizar o mostrar el escritorio) no cuenta */
  if (w->active && !was_active) {
    uint64_t now = mono_ms();
    w->act_prev = w->act_ms; w->act_ms = now;
    Win *o;
    bool other = false, marks = false;
    wl_list_for_each(o, &wins, link) { other |= o != w && o->active; marks |= o->hidden != 0; }
    if (!other && none_ms && now - none_ms > 300) { from_desk = w; from_desk_ms = now; } /* elegida estando en el escritorio */
    none_ms = 0;
    if (desk_restore && now - desk_restore_ms < 30000) { desk_restore = false; restore_hidden(w); }
    else if (marks && !marks_dead_ms) marks_dead_ms = now;
  }
  else if (was_active && !w->active && mono_ms() - w->act_ms < 300) w->act_ms = w->act_prev;
  if (was_active && !w->active) { /* se quedo sin ninguna activa: escritorio */
    Win *o;
    bool any = false;
    wl_list_for_each(o, &wins, link) any |= o->active;
    if (!any) none_ms = mono_ms();
  }
  if (w->min && !was_min && (was_active || last_lost == w)) { restore_mark(w); min_ms = mono_ms(); }
  else if (last_min && last_min != w && w->active && !was_active && mono_ms() - min_ms > 500) restore_mark(NULL); /* ya tocaste otra ventana (el enfoque automatico justo al minimizar no cuenta) */
  else if (last_min == w && !w->min) restore_mark(NULL);
  if (w->active && w->app_id) { /* Win+V lo usa para pegar con el atajo correcto */
    static char *last;
    if (!last || strcmp(last, w->app_id)) {
      free(last);
      last = strdup(w->app_id);
      char *p = path_join(G.rt, "labwc-active");
      FILE *f = fopen(p, "we");
      if (f) { fputs(last, f); fclose(f); }
      free(p);
    }
  }
  rf_state(w);
}
/* Solo cambio el titulo (terminales y navegadores lo cambian a cada rato): redibujar como mucho cada 2 s */
static sd_event_source *title_t;
static uint64_t title_ms;
static uint64_t mono_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static int title_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  title_t = NULL;
  title_ms = mono_ms();
  bar_dirty_all();
  return 0;
}
static void t_done(void *d, struct zwlr_foreign_toplevel_handle_v1 *h) {
  Win *w = d;
  if (!w->chg && !S.task_labels) return; /* solo iconos: el titulo no se ve, no repintar */
  uint64_t now = mono_ms();
  if (w->chg || now - title_ms >= 2000) { w->chg = false; title_ms = now; bar_dirty_all(); return; }
  if (!title_t) title_t = timer_after(2000 - (now - title_ms), title_fire, NULL);
}
/* Thunar abierto por D-Bus (Propiedades, "mostrar en carpeta") se queda de fondo con --daemon (~50 MB):
 * se cierra un rato despues de que no quede ninguna ventana suya. Sin auto-arranque: si no esta, no lo levanta */
static sd_event_source *thunar_t;
static bool is_thunar(Win *w) { return w->app_id && !strcasecmp(w->app_id, "thunar"); }
static int thunar_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  thunar_t = NULL;
  Win *w;
  wl_list_for_each(w, &wins, link) if (is_thunar(w)) return 0;
  sd_bus_message *m = NULL;
  if (G.user && sd_bus_message_new_method_call(G.user, &m, "org.xfce.FileManager", "/org/xfce/FileManager", "org.xfce.Thunar", "Terminate") >= 0) {
    sd_bus_message_set_auto_start(m, 0);
    sd_bus_call_async(G.user, NULL, m, NULL, NULL, 0);
    sd_bus_message_unref(m);
  }
  return 0;
}
static void t_closed(void *d, struct zwlr_foreign_toplevel_handle_v1 *h) {
  if (last_min == d) restore_mark(NULL);
  if (last_lost == d) last_lost = NULL;
  if (from_desk == d) from_desk = NULL;
  Win *w = d;
  if (M.open && M.data == w) menu_close();
  if (drag.w == w) drag.w = NULL;
  if (rf.w == w) rf_stop();
  if (top_pending == w) top_pending = NULL;
  if (spring.w == w) spring_stop();
  if (spring_last == w) spring_last = NULL;
  wl_list_remove(&w->link);
  nwins--;
  zwlr_foreign_toplevel_handle_v1_destroy(w->h);
  bool th = is_thunar(w);
  free(w->title); free(w->app_id); free(w->icon); free(w->desk); free(w->name); free(w);
  if (th) { if (thunar_t) sd_event_source_disable_unref(thunar_t); thunar_t = timer_after(15000, thunar_fire, NULL); }
  bar_dirty_all();
}
static void t_parent(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct zwlr_foreign_toplevel_handle_v1 *p) {}
static const struct zwlr_foreign_toplevel_handle_v1_listener WIN_EV = {t_title, t_app_id, t_output, t_output, t_state, t_done, t_closed, t_parent};
static void m_toplevel(void *d, struct zwlr_foreign_toplevel_manager_v1 *m, struct zwlr_foreign_toplevel_handle_v1 *h) {
  Win *w = calloc(1, sizeof *w);
  w->h = h;
  w->chg = true;
  wl_list_insert(wins.prev, &w->link);
  nwins++;
  zwlr_foreign_toplevel_handle_v1_add_listener(h, &WIN_EV, w);
}
static void m_finished(void *d, struct zwlr_foreign_toplevel_manager_v1 *m) {}
static const struct zwlr_foreign_toplevel_manager_v1_listener FTM_EV = {m_toplevel, m_finished};

/* ---------- lecturas del sistema ---------- */
static char *first_line(const char *path) {
  char *s = read_file(path, NULL);
  if (s) s[strcspn(s, "\n")] = 0;
  return s;
}
/* aviso de bateria baja (una vez por descarga) y, en nivel critico, suspender/hibernar/apagar al minuto */
static bool warned_low, warned_crit;
static sd_event_source *crit_timer;
static int bat_pct = 100;
static bool bat_chg = true;
static const char *crit_word(void) {
  const char *a = S.bat_action;
  return !strcmp(a, "hibernate") ? (can_hibernate() ? "hibernate" : "sleep") : !strcmp(a, "poweroff") ? "shut down" : !strcmp(a, "none") ? NULL : "sleep";
}
static int crit_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  crit_timer = NULL;
  bar_refresh_battery();
  if (!bat_chg && S.bat_crit && bat_pct <= S.bat_crit && crit_word()) power_do(S.bat_action);
  return 0;
}
/* ahorro de bateria (Windows 10): al bajar de S.saver % sin cargador, perfil de bajo consumo y brillo 30 % menos;
 * al conectar el cargador se devuelve lo que habia (si no lo cambiaste mientras) */
static bool saver_on;
static char saver_prof[24];
static long saver_bl = -1, saver_set = -1;
static char saver_dev[64];
static long bl_read(char *dev, size_t dn, long *max) {
  DIR *d = opendir("/sys/class/backlight");
  struct dirent *e;
  long cur = -1;
  while (d && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    char p[300];
    snprintf(p, sizeof p, "/sys/class/backlight/%s/brightness", e->d_name);
    char *c = first_line(p);
    snprintf(p, sizeof p, "/sys/class/backlight/%s/max_brightness", e->d_name);
    char *m = first_line(p);
    if (c && m) { cur = atol(c); *max = atol(m); snprintf(dev, dn, "%s", e->d_name); }
    free(c); free(m);
    if (cur >= 0) break;
  }
  if (d) closedir(d);
  return cur;
}
static void bl_set(const char *dev, long v) {
  sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
                           "SetBrightness", NULL, NULL, "ssu", "backlight", dev, (uint32_t)v);
}
#define PPD "org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles"
static void saver_set_on(bool on) {
  if (on == saver_on || !G.sys) return;
  saver_on = on;
  char *cur = NULL;
  sd_bus_get_property_string(G.sys, PPD, "ActiveProfile", NULL, &cur);
  long max = 0, bl;
  char dev[64] = "";
  if (on) {
    snprintf(saver_prof, sizeof saver_prof, "%s", cur ? cur : "");
    if (cur && strcmp(cur, "power-saver")) sd_bus_set_property(G.sys, PPD, "ActiveProfile", NULL, "s", "power-saver");
    saver_bl = saver_set = -1;
    if ((bl = bl_read(dev, sizeof dev, &max)) > 1 && max > 0) {
      saver_bl = bl; saver_set = MAX(1, bl * 7 / 10);
      snprintf(saver_dev, sizeof saver_dev, "%s", dev);
      bl_set(dev, saver_set);
    }
    notify_local("battery-low", "Battery saver is on", "Brightness was lowered and the computer is saving power until you plug it in.");
  } else {
    if (cur && saver_prof[0] && !strcmp(cur, "power-saver") && strcmp(saver_prof, "power-saver"))
      sd_bus_set_property(G.sys, PPD, "ActiveProfile", NULL, "s", saver_prof);
    if (saver_bl > 0 && (bl = bl_read(dev, sizeof dev, &max)) >= 0 && labs(bl - saver_set) <= MAX(1, max / 100) && !strcmp(dev, saver_dev))
      bl_set(dev, saver_bl); /* solo si no moviste el brillo */
    saver_bl = saver_set = -1;
  }
  free(cur);
}
static void battery_warn(int pct, bool chg) {
  bat_pct = pct; bat_chg = chg;
  if (G.on_bat != !chg) { G.on_bat = !chg; idle_reload(); } /* con bateria la pantalla se apaga y suspende antes */
  if (!chg && S.saver && pct <= S.saver) saver_set_on(true);
  else if (chg) saver_set_on(false);
  if (chg) {
    warned_low = warned_crit = false;
    if (crit_timer) { sd_event_source_disable_unref(crit_timer); crit_timer = NULL; }
    return;
  }
  char b[160];
  if (S.bat_crit && pct <= S.bat_crit && !warned_crit) {
    warned_crit = warned_low = true;
    const char *w = crit_word();
    if (w) snprintf(b, sizeof b, "%d%% left. The computer will %s in 1 minute unless you plug it in.", pct, w);
    else snprintf(b, sizeof b, "%d%% left. Plug in your charger now.", pct);
    notify_urgent("battery-caution", "Battery critically low", b);
    if (w && !crit_timer) crit_timer = timer_after(60000, crit_fire, NULL);
  } else if (S.bat_low && pct <= S.bat_low && !warned_low) {
    warned_low = true;
    snprintf(b, sizeof b, "%d%% left. Plug in your charger.", pct);
    notify_urgent("battery-low", "Battery low", b);
  }
}
void bar_refresh_battery(void) {
  DIR *d = opendir("/sys/class/power_supply");
  struct dirent *e;
  char p[300], s[32] = "";
  bool low = false, found = false;
  while (d && !found && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    snprintf(p, sizeof p, "/sys/class/power_supply/%s/type", e->d_name);
    char *t = first_line(p);
    if (t && !strcmp(t, "Battery")) {
      snprintf(p, sizeof p, "/sys/class/power_supply/%s/scope", e->d_name);
      char *scope = first_line(p); /* "Device" = raton o mando, no la bateria del equipo */
      if (!scope || strcmp(scope, "Device")) {
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/capacity", e->d_name);
        char *cap = first_line(p);
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/status", e->d_name);
        char *st = first_line(p);
        if (cap) {
          int c = atoi(cap);
          bool chg = st && (!strcmp(st, "Charging") || !strcmp(st, "Full"));
          snprintf(s, sizeof s, "%s %d%%", chg ? "Chg" : "Bat", c);
          int lv = CLAMP((c + 5) / 10 * 10, 0, 100);
          snprintf(bat_ic[0], sizeof bat_ic[0], "battery-%03d%s", lv, chg ? "-charging" : "");
          snprintf(bat_ic[1], sizeof bat_ic[1], "battery-level-%d%s-symbolic", lv, chg ? "-charging" : "");
          snprintf(bat_pct_s, sizeof bat_pct_s, "%d%%", c);
          low = !chg && c <= MAX(S.bat_low, 15);
          battery_warn(c, chg);
          on_battery = st && !strcmp(st, "Discharging");
          found = true;
        }
        free(cap); free(st);
      }
      free(scope);
    }
    free(t);
  }
  if (d) closedir(d);
  if (found != have_bat || low != bat_low || strcmp(s, bat_s)) {
    have_bat = found; bat_low = low;
    snprintf(bat_s, sizeof bat_s, "%s", s);
    bar_dirty_all();
  }
}
void bar_refresh_net(void) {
  char iface[32] = "", s[32];
  FILE *f = fopen("/proc/net/route", "re");
  char line[256];
  while (f && fgets(line, sizeof line, f)) {
    char ifn[32];
    unsigned dest, gw, flags;
    if (sscanf(line, "%31s %x %x %x", ifn, &dest, &gw, &flags) == 4 && dest == 0 && (flags & 1)) { snprintf(iface, sizeof iface, "%s", ifn); break; }
  }
  if (f) fclose(f);
  if (!*iface) { /* sin ruta IPv4: probar IPv6 */
    f = fopen("/proc/net/ipv6_route", "re");
    while (f && fgets(line, sizeof line, f)) {
      char dst[40], ifn[32];
      int plen;
      if (sscanf(line, "%39s %x %*s %*s %*s %*s %*s %*s %*s %31s", dst, &plen, ifn) == 3 && plen == 0 && strcmp(ifn, "lo") &&
          !strcmp(dst, "00000000000000000000000000000000")) { snprintf(iface, sizeof iface, "%s", ifn); break; }
    }
    if (f) fclose(f);
  }
  if (!*iface) snprintf(s, sizeof s, "Offline");
  else {
    char p[128];
    snprintf(p, sizeof p, "/sys/class/net/%s/wireless", iface);
    if (access(p, F_OK)) snprintf(s, sizeof s, "Wired");
    else {
      int pct = -1;
      f = fopen("/proc/net/wireless", "re");
      while (f && fgets(line, sizeof line, f)) {
        char *c = strchr(line, ':');
        if (!c) continue;
        *c = 0;
        char *n = line;
        while (*n == ' ') n++;
        if (strcmp(n, iface)) continue;
        float link, level;
        if (sscanf(c + 1, "%*x %f %f", &link, &level) == 2) pct = level < 0 ? CLAMP((int)((level + 90) * 100 / 45), 0, 100) : CLAMP((int)(link * 100 / 70), 0, 100);
      }
      if (f) fclose(f);
      if (pct >= 0) snprintf(s, sizeof s, "Wifi %d%%", pct); else snprintf(s, sizeof s, "Wifi");
    }
  }
  if (strcmp(s, net_s)) {
    snprintf(net_s, sizeof net_s, "%s", s);
    int pct = !strncmp(s, "Wifi ", 5) ? atoi(s + 5) : -1;
    const char *q = pct < 0 ? "good" : pct >= 75 ? "excellent" : pct >= 50 ? "good" : pct >= 25 ? "ok" : pct > 5 ? "weak" : "none";
    const char *base = !strcmp(s, "Offline") ? "network-offline" : !strcmp(s, "Wired") ? "network-wired" : NULL;
    if (base) { snprintf(net_ic[0], sizeof net_ic[0], "%s", base); snprintf(net_ic[1], sizeof net_ic[1], "%s-symbolic", base); }
    else { snprintf(net_ic[0], sizeof net_ic[0], "network-wireless-signal-%s", q); snprintf(net_ic[1], sizeof net_ic[1], "network-wireless-signal-%s-symbolic", q); }
    bar_dirty_all();
  }
}
void bar_set_volume(int pct, int muted) {
  char s[32];
  if (pct < 0) snprintf(s, sizeof s, "Vol");
  else if (muted) snprintf(s, sizeof s, "Muted");
  else snprintf(s, sizeof s, "Vol %d%%", pct);
  if (strcmp(s, vol_s)) {
    snprintf(vol_s, sizeof vol_s, "%s", s);
    const char *q = muted || pct == 0 ? "muted" : pct < 0 || pct >= 66 ? "high" : pct >= 33 ? "medium" : "low";
    snprintf(vol_ic[0], sizeof vol_ic[0], "audio-volume-%s-panel", q); /* Papirus: la version de panel */
    snprintf(vol_ic[1], sizeof vol_ic[1], "audio-volume-%s-symbolic", q);
    bar_dirty_all();
  }
}
static void vol_got(const char *out, int st, void *u) {
  /* wpctl: "Volume: 0.45 [MUTED]"; pactl: "...  45% ..." y "Mute: yes" */
  const char *v = strstr(out, "Volume: ");
  if (v && !u) { bar_set_volume((int)(atof(v + 8) * 100 + .5), strstr(out, "MUTED") != NULL); return; }
  if (!u) { /* sin wpctl: pulseaudio */
    const char *a[] = {"sh", "-c", "pactl get-sink-volume @DEFAULT_SINK@; pactl get-sink-mute @DEFAULT_SINK@", NULL};
    capture(a, vol_got, (void *)1);
    return;
  }
  const char *p = strchr(out, '%');
  if (!p) { bar_set_volume(-1, 0); return; }
  while (p > out && p[-1] >= '0' && p[-1] <= '9') p--;
  bar_set_volume(atoi(p), strstr(out, "Mute: yes") != NULL);
}
void bar_refresh_volume(void) {
  /* sin servidor de sonido en marcha no se arranca uno solo para leer el volumen */
  /* basta mirar su socket: recorrer /proc cada vez costaba cientos de lecturas */
  char *pw = path_join(G.rt, "pipewire-0"), *pa = path_join(G.rt, "pulse/native");
  bool server = !access(pw, F_OK) || !access(pa, F_OK);
  free(pw); free(pa);
  if (!server) { bar_set_volume(-1, 0); return; }
  const char *a[] = {"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@", NULL};
  capture(a, vol_got, NULL);
}
static void vol_changed(const char *out, int st, void *u) { bar_refresh_volume(); }
static void volume_step(int dir) {
  const char *a[] = {"wpctl", "set-volume", "-l", "1", "@DEFAULT_AUDIO_SINK@", dir > 0 ? "5%+" : "5%-", NULL};
  capture(a, vol_changed, NULL);
}
static int brightness_step(int dir) {
  int pct = -1;
  DIR *d = opendir("/sys/class/backlight");
  struct dirent *e;
  while (d && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    char p[300];
    snprintf(p, sizeof p, "/sys/class/backlight/%s/max_brightness", e->d_name);
    char *m = first_line(p);
    snprintf(p, sizeof p, "/sys/class/backlight/%s/brightness", e->d_name);
    char *c = first_line(p);
    if (m && c) {
      long max = atol(m), cur = atol(c), step = MAX(1, max * 5 / 100);
      long v = CLAMP(cur + dir * step, 1, max);
      sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
                               "SetBrightness", NULL, NULL, "ssu", "backlight", e->d_name, (uint32_t)v);
      pct = (int)((v * 100 + max / 2) / max);
    }
    free(m); free(c);
    break;
  }
  if (d) closedir(d);
  return pct;
}
/* teclas de volumen, microfono y brillo ("osd vol up"...): antes un script abria sh, wpctl (2-3 veces), awk y
 * notify-send en cada tecla; ahora solo wpctl para cambiar y leer, y el indicador lo dibuja la barra */
static void osd_got(const char *out, int st, void *mic) {
  const char *v = strstr(out, "Volume: ");
  if (!v) return;
  int pct = (int)(atof(v + 8) * 100 + .5);
  bool muted = strstr(out, "MUTED") != NULL;
  if (mic) { notify_osd(muted ? "microphone-sensitivity-muted" : "audio-input-microphone", muted ? "Microphone off" : "Microphone on", -1); return; }
  bar_set_volume(pct, muted);
  char t[32];
  snprintf(t, sizeof t, "Volume %d%%", pct);
  notify_osd(muted ? "audio-volume-muted" : "audio-volume-high", muted ? "Muted" : t, pct);
}
static void osd_set(const char *out, int st, void *mic) {
  const char *a[] = {"wpctl", "get-volume", mic ? "@DEFAULT_AUDIO_SOURCE@" : "@DEFAULT_AUDIO_SINK@", NULL};
  capture(a, osd_got, mic);
}
void bar_osd(const char *w) {
  if (!strcmp(w, "bright up") || !strcmp(w, "bright down")) {
    int p = brightness_step(!strcmp(w, "bright up") ? 1 : -1);
    if (p >= 0) { char t[32]; snprintf(t, sizeof t, "Brightness %d%%", p); notify_osd("display-brightness", t, p); }
    return;
  }
  if (!strcmp(w, "mic")) { const char *a[] = {"wpctl", "set-mute", "@DEFAULT_AUDIO_SOURCE@", "toggle", NULL}; capture(a, osd_set, (void *)1); return; }
  if (!strcmp(w, "vol mute")) { const char *a[] = {"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle", NULL}; capture(a, osd_set, NULL); return; }
  bool up = !strcmp(w, "vol up");
  if (!up && strcmp(w, "vol down")) return;
  if (up && !strcmp(vol_s, "Muted")) { const char *a[] = {"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "0", NULL}; spawn(a, -1); }
  const char *a[] = {"wpctl", "set-volume", "-l", "1", "@DEFAULT_AUDIO_SINK@", up ? "5%+" : "5%-", NULL};
  capture(a, osd_set, NULL);
}
static void refresh_layout(void) {
  bool second = false;
  for (int i = 0; i < nleds && !second; i++) {
    char *v = first_line(led_paths[i]);
    second = v && atoi(v);
    free(v);
  }
  const char *s = nlayouts > 1 ? layouts[second ? 1 : 0] : "";
  if (strcmp(s, layout_s)) {
    snprintf(layout_s, sizeof layout_s, "%s", s);
    bar_dirty_all();
    lock_dirty();
    if (st_ready && *s) st_put("keyboard", s);
  }
}
static void xkb_env(void);
static void layouts_load(void) {
  xkb_env();
  for (int i = 0; i < nlayouts; i++) free(layouts[i]);
  nlayouts = 0;
  const char *l = getenv("XKB_DEFAULT_LAYOUT");
  char *ls = strdup(l && *l ? l : "us"), *save, *t;
  for (t = strtok_r(ls, ",", &save); t && nlayouts < 4; t = strtok_r(NULL, ",", &save)) {
    char *u = strndup(t, 2);
    for (char *q = u; *q; q++) *q = *q >= 'a' && *q <= 'z' ? *q - 32 : *q;
    layouts[nlayouts++] = u;
  }
  free(ls);
}
static bool layout_told; /* Win+Espacio avisa por el fifo ("panel layout"): no hace falta mirar cada segundo */
bool bar_win_active(void) {
  Win *w;
  wl_list_for_each(w, &wins, link) if (w->active) return true;
  return false;
}
bool bar_needs_seconds(void) { return nlayouts > 1 && S.show_layout && !layout_told; }
static int layout_later(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  layouts_load();
  refresh_layout();
  return 0;
}
void bar_layout_changed(void) { timer_after(150, layout_later, NULL); }
void bar_tick(void) {
  time_t t = time(NULL);
  char s[64];
  const char *fmt = S.clock24 ? (S.show_date ? "%H:%M  %d/%m/%Y" : "%H:%M") : (S.show_date ? "%-I:%M %p  %d/%m/%Y" : "%-I:%M %p");
  strftime(s, sizeof s, fmt, localtime(&t));
  if (strcmp(s, clock_s)) { snprintf(clock_s, sizeof clock_s, "%s", s); bar_dirty_all(); pane_tick(); }
  refresh_layout();
  static time_t last;
  static time_t last_vol;
  if (t - last >= 60 || t < last) { last = t - t % 60; bar_refresh_battery(); bar_refresh_net(); }
  /* el volumen se lee al momento con las teclas y el panel; esto solo atrapa cambios hechos desde fuera */
  if (t - last_vol >= 300 || t < last_vol) { last_vol = t; bar_refresh_volume(); }
}

/* cambios de red (rtnetlink) y de bateria/cargador (uevent): se actualiza al momento */
static sd_event_source *debounce;
static int debounced(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(debounce);
  debounce = NULL;
  bar_refresh_net();
  bar_refresh_battery();
  return 0;
}
static int on_netlink(sd_event_source *s, int fd, uint32_t ev, void *u) {
  char b[8192] __attribute__((aligned(4)));
  bool hit = false;
  ssize_t k;
  while ((k = recv(fd, b, sizeof b, MSG_DONTWAIT)) > 0) {
    if (u) { hit |= memmem(b, k, "SUBSYSTEM=power_supply", 22) != NULL; continue; }
    /* el Wi-Fi avisa a cada rato (busquedas, senal) sin que la conexion cambie: eso se ignora */
    int len = k;
    for (struct nlmsghdr *h = (struct nlmsghdr *)b; NLMSG_OK(h, len); h = NLMSG_NEXT(h, len))
      hit |= h->nlmsg_type != RTM_NEWLINK || ((struct ifinfomsg *)NLMSG_DATA(h))->ifi_change != 0;
  }
  if (hit && !debounce) debounce = timer_after(700, debounced, NULL);
  return 0;
}
static void watch_netlink(int proto, uint32_t groups, void *tag) {
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, proto);
  struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_groups = groups};
  if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a)) { if (fd >= 0) close(fd); return; }
  sd_event_add_io(G.ev, NULL, fd, EPOLLIN, on_netlink, tag);
}

/* los teclados se leen de environment (lo que carga labwc): las variables de la barra se quedan viejas
 * si se cambiaron en Settings o desde el menu del idioma antes de que la barra se reiniciara */
static void xkb_env(void) {
  char *p = path_join(G.cfg, "environment"), *s = read_file(p, NULL);
  free(p);
  for (char *l = s, *e; l && *l; l = e) {
    e = l + strcspn(l, "\n");
    if (*e) *e++ = 0;
    char *eq = strchr(l, '=');
    if (eq && !strncmp(l, "XKB_DEFAULT_", 12)) { *eq = 0; setenv(l, eq + 1, 1); }
  }
  free(s);
}
/* Bluetooth encendido o apagado (BlueZ): se pregunta al iniciar y luego solo se escuchan sus cambios */
static int bt_on = -1; /* -1: sin adaptador / sin BlueZ */
int bar_bt(void) { return bt_on; }
static char bt_path[96];
static void bt_set(int on) {
  if (on == bt_on) return;
  bt_on = on;
  bar_dirty_all();
  if (st_ready && on >= 0) st_put("bluetooth", on ? "on" : "off");
}
static bool bt_restored;
static void bt_restore(void) {
  if (bt_restored || bt_on < 0 || !bt_path[0]) return;
  char v[16];
  if (!st_get("bluetooth", v, sizeof v)) {
    st_put("bluetooth", bt_on ? "on" : "off");
  } else {
    int want = !strcmp(v, "on");
    if (bt_on != want) {
      if (want) {
        const char *a[] = {"rfkill", "unblock", "bluetooth", NULL};
        char *o = run_out(a);
        free(o);
      }
      sd_bus_set_property(G.sys, "org.bluez", bt_path, "org.bluez.Adapter1", "Powered", NULL, "b", want);
    }
  }
  bt_restored = true;
}
static int bt_props(sd_bus_message *m) { /* a{sv} -> Powered, o -1 si no viene */
  int on = -1;
  if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return -1;
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *k;
    sd_bus_message_read(m, "s", &k);
    int b;
    if (!strcmp(k, "Powered") && sd_bus_message_read(m, "v", "b", &b) >= 0) on = !!b;
    else sd_bus_message_skip(m, "v");
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
  return on;
}
static int bt_changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *ifc;
  if (sd_bus_message_read(m, "s", &ifc) < 0 || strcmp(ifc, "org.bluez.Adapter1")) return 0;
  int on = bt_props(m);
  if (on >= 0) bt_set(on);
  return 0;
}
static int bt_got(sd_bus_message *m, void *u, sd_bus_error *e) {
  int on = -1;
  if (sd_bus_message_is_method_error(m, NULL) || sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}") < 0) { bt_set(-1); return 0; }
  while (on < 0 && sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
    const char *op = NULL;
    sd_bus_message_read(m, "o", &op);
    sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
    while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
      const char *ifc;
      sd_bus_message_read(m, "s", &ifc);
      if (!strcmp(ifc, "org.bluez.Adapter1")) { on = bt_props(m); if (op) snprintf(bt_path, sizeof bt_path, "%s", op); }
      else sd_bus_message_skip(m, "a{sv}");
      sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    sd_bus_message_exit_container(m);
  }
  bt_set(on < 0 ? -1 : on);
  bt_restore();
  return 0;
}
static void bt_query(void) { if (G.sys) sd_bus_call_method_async(G.sys, NULL, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", bt_got, NULL, ""); }
static int bt_owner(sd_bus_message *m, void *u, sd_bus_error *e) { bt_query(); return 0; } /* BlueZ arranco o se fue */
static void bt_watch(void) {
  if (!G.sys) return;
  sd_bus_match_signal(G.sys, NULL, "org.bluez", NULL, "org.freedesktop.DBus.Properties", "PropertiesChanged", bt_changed, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", bt_owner, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager'", bt_owner, NULL); /* adaptador conectado o quitado */
  bt_query();
}
/* elegir teclado desde la barra: el elegido pasa al primer lugar del environment y labwc --reconfigure
 * lo carga (labwc vuelve al primero al recargar); Win+Espacio sigue alternando */
static void swap_field(char *list, int i, char *out, size_t n) { /* "a,b,c": el campo i pasa a ser el primero */
  char *f[4] = {0}, *c = strdup(list), *q = c, *t;
  int k = 0;
  while (k < 4 && (t = strsep(&q, ","))) f[k++] = t;
  if (i < k) { char *t = f[0]; f[0] = f[i]; f[i] = t; }
  out[0] = 0;
  for (int j = 0; j < k; j++) { if (j) strncat(out, ",", n - strlen(out) - 1); strncat(out, f[j], n - strlen(out) - 1); }
  free(c);
}
void layout_pick(int i) {
  if (i <= 0 || i >= nlayouts || !strcmp(layout_s, layouts[i])) {
    if (i == 0 && strcmp(layout_s, layouts[0])) { const char *v[] = {"labwc", "--reconfigure", NULL}; spawn(v, -1); bar_layout_changed(); }
    return;
  }
  char *p = path_join(G.cfg, "environment"), *src = read_file(p, NULL);
  if (!src) { free(p); return; }
  size_t n = strlen(src) + 64;
  char *o = malloc(n), *d = o;
  for (char *l = src, *e; *l; l = e) {
    e = l + strcspn(l, "\n");
    char line[512];
    snprintf(line, sizeof line, "%.*s", (int)(e - l), l);
    if (*e) e++;
    char *eq = strchr(line, '=');
    if (eq && (!strncmp(line, "XKB_DEFAULT_LAYOUT=", 19) || !strncmp(line, "XKB_DEFAULT_VARIANT=", 20))) {
      char v[256];
      *eq = 0;
      swap_field(eq + 1, i, v, sizeof v);
      setenv(line, v, 1);
      d += snprintf(d, n - (d - o), "%s=%s\n", line, v);
    } else d += snprintf(d, n - (d - o), "%s\n", line);
  }
  char *tmp = path_join(G.cfg, ".environment.tmp");
  FILE *f = fopen(tmp, "we");
  if (f) { fputs(o, f); fclose(f); rename(tmp, p); }
  free(tmp); free(p); free(src); free(o);
  char *t = layouts[0]; layouts[0] = layouts[i]; layouts[i] = t;
  const char *v[] = {"labwc", "--reconfigure", NULL};
  spawn(v, -1);
  bar_layout_changed();
}
/* pantalla de bloqueo: el idioma actual y pasar al siguiente con un clic */
const char *bar_layout_name(void) { return nlayouts > 1 ? layout_s : ""; }
void bar_layout_next(void) {
  if (nlayouts < 2) return;
  int c = 0;
  for (int i = 0; i < nlayouts; i++) if (!strcmp(layouts[i], layout_s)) c = i;
  layout_pick((c + 1) % nlayouts);
  timer_after(800, layout_later, NULL); /* labwc tarda en recargar: volver a mirar */
}
const char *layout_code(int i) { return i >= 0 && i < nlayouts ? layouts[i] : NULL; }
static void layout_menu(Surf *bar, int x, int w) {
  layouts_load();
  refresh_layout();
  if (nlayouts > 1) pane_toggle(PANE_LANG, bar, x, w);
}
/* ---------- recordar Wi-Fi, Bluetooth e idioma del teclado entre sesiones (~/.config/labwc/state) ---------- */
#define NMS "org.freedesktop.NetworkManager"
static bool st_get(const char *k, char *out, size_t n) {
  char *p = path_join(G.cfg, "state"), *s = read_file(p, NULL);
  free(p);
  bool ok = false;
  size_t kl = strlen(k);
  for (char *l = s, *e; l && *l && !ok; l = e) {
    e = l + strcspn(l, "\n");
    if (!strncmp(l, k, kl) && l[kl] == '=') { snprintf(out, n, "%.*s", (int)(e - l - kl - 1), l + kl + 1); ok = true; }
    if (*e) e++;
  }
  free(s);
  return ok;
}
static void st_put(const char *k, const char *v) {
  char cur[32];
  if (st_get(k, cur, sizeof cur) && !strcmp(cur, v)) return;
  char *p = path_join(G.cfg, "state"), *s = read_file(p, NULL), *tmp = path_join(G.cfg, ".state.tmp");
  FILE *f = fopen(tmp, "we");
  if (f) {
    size_t kl = strlen(k);
    for (char *l = s, *e; l && *l; l = e) {
      e = l + strcspn(l, "\n");
      if (!(!strncmp(l, k, kl) && l[kl] == '=') && e > l) fprintf(f, "%.*s\n", (int)(e - l), l);
      if (*e) e++;
    }
    fprintf(f, "%s=%s\n", k, v);
    fclose(f);
    rename(tmp, p);
  }
  free(s); free(p); free(tmp);
}
static int wifi_changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *ifc;
  if (sd_bus_message_read(m, "s", &ifc) < 0 || strcmp(ifc, NMS) || sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return 0;
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *k;
    int b;
    if (sd_bus_message_read(m, "s", &k) >= 0 && !strcmp(k, "WirelessEnabled") && sd_bus_message_read(m, "v", "b", &b) >= 0) {
      if (st_ready) st_put("wifi", b ? "on" : "off");
    } else sd_bus_message_skip(m, "v");
    sd_bus_message_exit_container(m);
  }
  return 0;
}
static int st_restore(sd_event_source *src, uint64_t t, void *u) {
  sd_event_source_unref(src);
  char v[16];
  int won = -1;
  if (G.sys && sd_bus_get_property_trivial(G.sys, NMS, "/org/freedesktop/NetworkManager", NMS, "WirelessEnabled", NULL, 'b', &won) < 0) won = -1;
  if (won >= 0 && !st_get("wifi", v, sizeof v)) st_put("wifi", won ? "on" : "off"); /* la primera vez: como esta ahora */
  else if (won >= 0) {
    int want = !strcmp(v, "on");
    if (won != want)
      sd_bus_call_method_async(G.sys, NULL, NMS, "/org/freedesktop/NetworkManager", "org.freedesktop.DBus.Properties", "Set", NULL, NULL,
                               "ssv", NMS, "WirelessEnabled", "b", want);
  }
  bt_restore();
  refresh_layout();
  if (!st_get("keyboard", v, sizeof v)) { if (layout_s[0]) st_put("keyboard", layout_s); }
  else {
    layouts_load();
    for (int i = 1; i < nlayouts; i++) if (!strcmp(layouts[i], v) && strcmp(layout_s, v)) { layout_pick(i); break; }
  }
  st_ready = true;
  return 0;
}
void tasks_init(void) {
  wl_list_init(&wins);
  restore_mark(NULL);
  bt_watch();
  if (G.sys) sd_bus_match_signal(G.sys, NULL, NMS, "/org/freedesktop/NetworkManager", "org.freedesktop.DBus.Properties", "PropertiesChanged", wifi_changed, NULL);
  timer_after(2000, st_restore, NULL); /* BlueZ y NetworkManager ya respondieron */
  if (G.ftm) zwlr_foreign_toplevel_manager_v1_add_listener(G.ftm, &FTM_EV, NULL);
  layouts_load();
  const char *opt = getenv("XKB_DEFAULT_OPTIONS");
  char *p_rc = path_join(G.cfg, "rc.xml"), *rc = read_file(p_rc, NULL);
  layout_told = opt && strstr(opt, "grp:win_space_toggle") && rc && (strstr(rc, "panel layout") || strstr(rc, "labwc-msg layout"));
  free(rc);
  free(p_rc);
  DIR *d = opendir("/sys/class/leds");
  struct dirent *e;
  while (d && (e = readdir(d)) && nleds < 8)
    if (strstr(e->d_name, "::scrolllock")) {
      char p[300];
      snprintf(p, sizeof p, "/sys/class/leds/%s/brightness", e->d_name);
      led_paths[nleds++] = strdup(p);
    }
  if (d) closedir(d);
  watch_netlink(NETLINK_ROUTE, RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV4_ROUTE | RTMGRP_IPV6_ROUTE, NULL);
  watch_netlink(NETLINK_KOBJECT_UEVENT, 1, (void *)1);
  tpins_load();
  bar_meters_changed();
}


/* ---------- barritas de RAM, CPU y red: se leen cada 2 s de /proc solo si alguna esta encendida ---------- */
enum { NM = 5 };
static int meter_v[NM]; /* 0..100 */
static char meter_tip[NM][64], meter_val[NM][16]; /* meter_val: el numero que se ve (temperatura, GHz) */ /* el valor exacto, para el globo al pasar el raton */
static void tip_update(void);
static void tip_hide(void);
static sd_event_source *meter_t;

static unsigned long long cpu_busy, cpu_all, net_bytes;
static uint64_t net_ms;
static unsigned long long read_ull(const char *s, const char *key) {
  const char *p = strstr(s, key);
  return p ? strtoull(p + strlen(key), NULL, 10) : 0;
}
/* los archivos de /proc quedan abiertos mientras haya barritas: cada lectura es un solo pread */
static int meter_fd[3] = {-1, -1, -1};
static const char *const METER_FILE[3] = {"/proc/meminfo", "/proc/stat", "/proc/net/dev"};
static int meter_read(int i, char *buf, size_t cap) {
  if (meter_fd[i] < 0) meter_fd[i] = open(METER_FILE[i], O_RDONLY | O_CLOEXEC);
  ssize_t n = meter_fd[i] < 0 ? -1 : pread(meter_fd[i], buf, cap - 1, 0);
  if (n < 0) return 0;
  buf[n] = 0;
  return 1;
}
/* temperatura del procesador: el sensor del paquete (coretemp, k10temp...); si no hay, el de ACPI */
static int temp_fd = -1;
static void temp_open(void) {
  static const char *const want[] = {"coretemp", "k10temp", "zenpower", "cpu_thermal", "soc_thermal", "acpitz"};
  int best = 99;
  char p[96], nm[32];
  for (int h = 0; h < 32; h++) {
    snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/name", h);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) continue;
    ssize_t n = read(fd, nm, sizeof nm - 1);
    close(fd);
    if (n <= 0) continue;
    nm[n] = 0; nm[strcspn(nm, "\n")] = 0;
    for (int k = 0; k < best && k < 6; k++)
      if (!strcmp(nm, want[k])) {
        snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/temp1_input", h);
        int f = open(p, O_RDONLY | O_CLOEXEC);
        if (f >= 0) { if (temp_fd >= 0) close(temp_fd); temp_fd = f; best = k; }
        break;
      }
  }
}
/* GHz: el nucleo mas rapido ahora (como "Velocidad" en Windows), contra el maximo del procesador */
static int *freq_fd, freq_n;
static long freq_max;
static void freq_open(void) {
  long n = sysconf(_SC_NPROCESSORS_CONF);
  freq_fd = calloc(MAX(n, 1), sizeof *freq_fd);
  if (!freq_fd) return;
  char p[80], b[32];
  for (long i = 0; i < n; i++) {
    snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%ld/cpufreq/scaling_cur_freq", i);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) freq_fd[freq_n++] = fd;
  }
  int fd = open("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", O_RDONLY | O_CLOEXEC);
  ssize_t r = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
  if (fd >= 0) close(fd);
  freq_max = r > 0 ? (b[r] = 0, atol(b)) : 0;
}
static void hw_close(void) {
  if (!S.meter[3] && temp_fd >= 0) { close(temp_fd); temp_fd = -1; }
  if (!S.meter[4] && freq_fd) { for (int i = 0; i < freq_n; i++) close(freq_fd[i]); free(freq_fd); freq_fd = NULL; freq_n = 0; }
}
static long read_long(int fd) {
  char b[32];
  ssize_t n = pread(fd, b, sizeof b - 1, 0);
  return n > 0 ? (b[n] = 0, atol(b)) : -1;
}
static void meters_dirty(void) { /* solo el pedazo de la barra donde estan los medidores (su ancho no cambia) */
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    BarData *b = o->bar.data;
    bool any = false;
    for (int i = 0; b && i < b->n; i++) {
      Hit *t = &b->hit[i];
      if (t->kind == K_SYS || t->kind == K_TEMP || t->kind == K_FREQ) { surf_dirty_rect(&o->bar, t->x, 0, t->w, BAR_H); any = true; }
    }
    if (!any) surf_dirty(&o->bar);
  }
}
static void meter_sample(void) {
  char buf[8192];
  int v[NM] = {0, 0, 0, meter_v[3], meter_v[4]};
  bool vdirty = false;
  static unsigned turn;
  bool slow = turn++ % 2 == 0; /* temperatura y GHz cambian despacio: una de cada dos vueltas */
  if (S.meter[3] && (slow || !meter_val[3][0])) {
    if (temp_fd < 0) temp_open();
    long mc = temp_fd >= 0 ? read_long(temp_fd) : -1;
    if (mc > 0) {
      int c = (int)((mc + 500) / 1000);
      v[3] = CLAMP((c - 30) * 100 / 70, 0, 100); /* 30 °C vacia, 100 °C llena */
      int old = atoi(meter_val[3]);
      if (!meter_val[3][0] || abs(c - old) >= 2) { snprintf(meter_val[3], sizeof meter_val[3], "%d°C", c); vdirty = true; } /* 1 °C de vaiven no se repinta */
      snprintf(meter_tip[3], sizeof meter_tip[3], "Processor temperature: %d °C", c);
    }
  }
  if (S.meter[4] && (slow || !meter_val[4][0])) {
    if (!freq_fd) freq_open();
    long hi = 0;
    for (int i = 0; i < freq_n; i++) hi = MAX(hi, read_long(freq_fd[i]));
    if (hi > 0) {
      v[4] = freq_max > 0 ? CLAMP((int)(hi * 100 / freq_max), 0, 100) : 0;
      int d = (int)((hi + 50000) / 100000); /* decimas de GHz */
      int old = meter_val[4][0] ? (int)(atof(meter_val[4]) * 10 + .5) : -99;
      if (abs(d - old) >= 2) { snprintf(meter_val[4], sizeof meter_val[4], "%d.%d GHz", d / 10, d % 10); vdirty = true; }
      if (freq_max > 0) snprintf(meter_tip[4], sizeof meter_tip[4], "Processor speed: %.2f GHz (up to %.1f GHz)", hi / 1e6, freq_max / 1e6);
      else snprintf(meter_tip[4], sizeof meter_tip[4], "Processor speed: %.2f GHz", hi / 1e6);
    }
  }
  if (S.meter[0] && meter_read(0, buf, sizeof buf)) {
    unsigned long long tot = read_ull(buf, "MemTotal:"), av = read_ull(buf, "MemAvailable:");
    v[0] = tot ? (int)((tot - MIN(av, tot)) * 100 / tot) : 0;
    snprintf(meter_tip[0], sizeof meter_tip[0], "Memory: %.1f GB of %.1f GB (%d%%)", (tot - MIN(av, tot)) / 1048576.0, tot / 1048576.0, v[0]);
  }
  if (S.meter[1] && meter_read(1, buf, 512)) { /* solo hace falta el primer renglon */
    unsigned long long a[8] = {0};
    if (sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6], &a[7]) == 8) {
      unsigned long long all = 0, idle = a[3] + a[4];
      for (int i = 0; i < 8; i++) all += a[i];
      unsigned long long busy = all - idle;
      if (cpu_all && all > cpu_all) v[1] = (int)((busy - cpu_busy) * 100 / (all - cpu_all));
      snprintf(meter_tip[1], sizeof meter_tip[1], "Processor: %d%%", v[1]);
      cpu_busy = busy; cpu_all = all;
    }
  }
  if (S.meter[2] && meter_read(2, buf, sizeof buf)) {
    unsigned long long sum = 0, srx = 0;
    static unsigned long long last_rx;
    for (char *ln = buf, *nx; ln && *ln; ln = nx) {
      nx = strchr(ln, '\n');
      if (nx) *nx++ = 0;
      char *c = strchr(ln, ':'), *nm = ln;
      if (!c) continue;
      while (*nm == ' ') nm++;
      if (!strncmp(nm, "lo:", 3)) continue;
      unsigned long long rx = 0, tx = 0, x;
      if (sscanf(c + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu", &rx, &x, &x, &x, &x, &x, &x, &x, &tx) == 9) { sum += rx + tx; srx += rx; }
    }
    uint64_t now = mono_ms();
    if (net_ms && now > net_ms && sum >= net_bytes) { /* escala logaritmica: 1 KB/s apenas se ve, 12 MB/s llena */
      double kbs = (double)(sum - net_bytes) / (now - net_ms);
      v[2] = CLAMP((int)(log10(1 + kbs) / log10(1 + 12500.0) * 100), 0, 100);
      double down = srx >= last_rx ? (double)(srx - last_rx) / (now - net_ms) : 0, up = MAX(0, kbs - down); /* KB/s */
      char a[24], b2[24];
      snprintf(a, sizeof a, down >= 1000 ? "%.1f MB/s" : "%.0f KB/s", down >= 1000 ? down / 1000 : down);
      snprintf(b2, sizeof b2, up >= 1000 ? "%.1f MB/s" : "%.0f KB/s", up >= 1000 ? up / 1000 : up);
      snprintf(meter_tip[2], sizeof meter_tip[2], "Network: down %s, up %s", a, b2);
    }
    last_rx = srx;
    net_bytes = sum; net_ms = now;
  }
  bool dirty = vdirty;
  for (int i = 0; i < NM; i++) {
    if (i >= 3) { meter_v[i] = v[i]; continue; } /* sin barrita: solo se repinta si cambia el numero */
    if (abs(v[i] - meter_v[i]) >= 3 || (!v[i]) != (!meter_v[i])) { meter_v[i] = v[i]; dirty = true; } /* cambios de 1-2 % no se notan */
  }
  if (dirty) meters_dirty();
  tip_update();
}
static bool meters_on(void) { for (int i = 0; i < NM; i++) if (S.meter[i]) return true; return false; }
static int meter_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  meter_t = NULL;
  if (!meters_on() || screens_off()) return 0;
  /* nadie las ve con la pantalla apagada o algo a pantalla completa: no leer ni repintar. Con bateria, cada 5 s */
  bool hidden = false;
  Win *w;
  wl_list_for_each(w, &wins, link) if (w->full && w->active && !w->min) hidden = true;
  if (!hidden) meter_sample();
  meter_t = timer_after(hidden ? 10000 : on_battery ? 5000 : 2000, meter_fire, NULL);
  sd_event_source_set_time_accuracy(meter_t, 500000); /* puede llegar 0.5 s tarde: se junta con otros despertares */
  return 0;
}
bool bar_meters_running(void) { return meter_t != NULL; }
void bar_meters_changed(void) {
  bool on = meters_on() && !screens_off();
  if (on && !meter_t) { cpu_all = 0; net_ms = 0; meter_sample(); meter_t = timer_after(2000, meter_fire, NULL); }
  else if (!on && meter_t) { sd_event_source_disable_unref(meter_t); meter_t = NULL; tip_hide(); }
  for (int i = 0; i < 3; i++) if (!S.meter[i] && meter_fd[i] >= 0) { close(meter_fd[i]); meter_fd[i] = -1; }
  for (int i = 3; i < NM; i++) if (!S.meter[i]) meter_val[i][0] = 0;
  hw_close();
  bar_dirty_all();
}

/* ---------- dibujo de la barra ---------- */
static void hit_add(BarData *b, int x, int w, int kind, int idx) {
  if (b->n < 96) b->hit[b->n++] = (Hit){x, w, kind, idx};
}
static bool hot(BarData *b, int kind, int idx) { return b->hk == kind && b->hi == idx; }
/* como Windows 10: el boton queda marcado mientras su panel esta abierto */
static bool shown(int kind) {
  int p = pane_kind();
  return p && ((kind == K_NET && p == PANE_NET) || (kind == K_BT && p == PANE_BT) || (kind == K_VOL && p == PANE_VOL) ||
               (kind == K_BAT && p == PANE_BAT) || (kind == K_NOTIF && p == PANE_NOTIF) || (kind == K_LAYOUT && p == PANE_LANG) || (kind == K_CLOCK && p == PANE_CAL));
}
static int text_mod(Ctx *c, BarData *b, int right, int pad, const char *s, int kind, uint32_t bg) {
  int w = text_width(c, F_NORMAL, s) + 2 * pad, x = right - w;
  if (bg) fill(c, x, 0, w, BAR_H, bg);
  else if (shown(kind)) fill(c, x, 0, w, BAR_H, C_ACTIVE);
  else if (hot(b, kind, 0)) fill(c, x, 0, w, BAR_H, C_HOVER);
  text_draw(c, F_NORMAL, x + pad, 0, BAR_H, 0, C_FG, s);
  hit_add(b, x, w, kind, 0);
  return S.bar_compact ? x : x - 4; /* compacto: pegados, como los de Windows 10 */
}
/* reloj como Windows 10: hora arriba y fecha abajo (si la barra es alta y se muestra la fecha) */
static int clock_mod(Ctx *c, BarData *b, int right) {
  char *sep = strstr(clock_s, "  ");
  if (!sep || BAR_H < 36) return text_mod(c, b, right, 9, clock_s, K_CLOCK, 0);
  char t[32];
  snprintf(t, sizeof t, "%.*s", (int)(sep - clock_s), clock_s);
  const char *d = sep + 2;
  int tw = text_width(c, F_NORMAL, t), dw = text_width(c, F_NORMAL, d), w = MAX(tw, dw) + 18, x = right - w, h = BAR_H / 2;
  if (shown(K_CLOCK)) fill(c, x, 0, w, BAR_H, C_ACTIVE);
  else if (hot(b, K_CLOCK, 0)) fill(c, x, 0, w, BAR_H, C_HOVER);
  text_draw(c, F_NORMAL, x + (w - tw) / 2, 2, h, 0, C_FG, t);
  text_draw(c, F_NORMAL, x + (w - dw) / 2, h - 2, h, 0, C_FG, d);
  hit_add(b, x, w, K_CLOCK, 0);
  return x - 4;
}
/* globo del Centro de actividades: vacio sin avisos, con rayas si hay avisos vistos, lleno si hay nuevos */
static int notif_mod(Ctx *c, BarData *b, int right) {
  int w = 40, x = right - w, bx = x + 12, by = (BAR_H - 14) / 2, unread = notify_unread();
  if (shown(K_NOTIF)) fill(c, x, 0, w, BAR_H, C_ACTIVE);
  else if (hot(b, K_NOTIF, 0)) fill(c, x, 0, w, BAR_H, C_HOVER);
  uint32_t col = C_WHITE;
  if (unread) fill(c, bx, by, 16, 11, col);
  else {
    fill(c, bx, by, 16, 1, col); fill(c, bx, by + 10, 16, 1, col);
    fill(c, bx, by, 1, 11, col); fill(c, bx + 15, by, 1, 11, col);
    if (notify_count()) for (int i = 0; i < 3; i++) fill(c, bx + 4, by + 3 + i * 2, 8, 1, col);
  }
  fill(c, bx + 3, by + 11, 3, 1, col); fill(c, bx + 3, by + 12, 2, 1, col); fill(c, bx + 3, by + 13, 1, 1, col); /* colita */
  if (unread) { /* numero de avisos nuevos */
    char t[8];
    snprintf(t, sizeof t, "%d", MIN(unread, 9));
    text_draw(c, F_NORMAL, bx + 4, by - 3, 16, 10, C_BAR, t);
  }
  hit_add(b, x, w, K_NOTIF, 0);
  return x - 4;
}
/* globo con el valor exacto (como los de Windows): sale tras medio segundo sobre la barrita, sin tomar el raton */
static struct { Surf s; int i, x; Output *out; sd_event_source *t; char bat[64]; } tip = {.i = -1};
enum { TIP_BAT = 100 }; /* el globo de la bateria (los demas son los medidores) */
/* como Windows 10: "1 hr 23 min (45%) remaining"; el tiempo lo da UPower (el mismo que el panel), solo al salir el globo */
static void bat_tip(void) {
  int64_t sec = 0;
  int c = atoi(bat_pct_s);
  bool chg = !strncmp(bat_s, "Chg", 3);
  if (G.sys) sd_bus_get_property_trivial(G.sys, "org.freedesktop.UPower", "/org/freedesktop/UPower/devices/DisplayDevice", "org.freedesktop.UPower.Device",
                                         chg ? "TimeToFull" : "TimeToEmpty", NULL, 'x', &sec);
  int m = (int)(sec / 60);
  if (chg && c >= 100) snprintf(tip.bat, sizeof tip.bat, "Fully charged (%d%%)", c);
  else if (chg) snprintf(tip.bat, sizeof tip.bat, "%d%% available (plugged in)", c);
  else if (m >= 60) snprintf(tip.bat, sizeof tip.bat, "%d hr %02d min (%d%%) remaining", m / 60, m % 60, c);
  else if (m > 0) snprintf(tip.bat, sizeof tip.bat, "%d min (%d%%) remaining", m, c);
  else snprintf(tip.bat, sizeof tip.bat, "%d%% remaining", c);
}
static const char *tip_text(void) { return tip.i == TIP_BAT ? tip.bat : tip.i >= 0 ? meter_tip[tip.i] : ""; }
static void tip_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, C_BORDER);
  fill(c, 1, 1, f->w - 2, f->h - 2, C_BG);
  if (tip.i >= 0) text_draw(c, F_NORMAL, 8, 0, f->h, 0, C_FG, tip_text());
}
static void tip_hide(void) {
  if (tip.t) { sd_event_source_disable_unref(tip.t); tip.t = NULL; }
  if (tip.s.s) surf_destroy(&tip.s);
  tip.i = -1;
}
static void tip_update(void) {
  if (tip.i < 0 || !tip.s.s) return;
  Ctx t = {NULL, tip.s.scale ? tip.s.scale : 1};
  int w = text_width(&t, F_NORMAL, tip_text()) + 16;
  if (w != tip.s.w) surf_resize(&tip.s, w, tip.s.h);
  surf_dirty(&tip.s);
}
static int tip_fire(sd_event_source *src, uint64_t now, void *u) {
  sd_event_source_unref(src);
  tip.t = NULL;
  if (tip.i == TIP_BAT) bat_tip();
  if (tip.i < 0 || !tip_text()[0] || !tip.out) return 0;
  Ctx t = {NULL, 1};
  int w = text_width(&t, F_NORMAL, tip_text()) + 16, h = 28;
  surf_init(&tip.s);
  tip.s.paint = tip_paint;
  surf_layer(&tip.s, tip.out, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
             (S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, 0, "tooltip");
  int x = MAX(0, tip.x - w / 2);
  zwlr_layer_surface_v1_set_margin(tip.s.ls, 6, 0, 6, x); /* encima de la barra: el espacio de la barra ya se descuenta */
  struct wl_region *none = wl_compositor_create_region(G.comp);
  wl_surface_set_input_region(tip.s.s, none);
  wl_region_destroy(none);
  wl_surface_commit(tip.s.s);
  return 0;
}
static void tip_hover(Surf *bar, int i, int cx) {
  if (i == tip.i) return;
  tip_hide();
  if (i < 0) return;
  tip.i = i; tip.x = cx; tip.out = bar->out;
  tip.t = timer_after(500, tip_fire, NULL);
}

/* barrita vertical con su texto a la derecha (RAM, CPU, red: un solo bloque); temperatura y GHz: solo el numero.
 * Clic: administrador de tareas; se arrastran como los iconos de la derecha */
static bool sdrag_gap(int kind);
static int meter_w(Ctx *c, int i) {
  int p = S.bar_compact ? 5 : 6;
  if (i == 3) return 2 * p + text_width(c, F_NORMAL, "100°C"); /* ancho fijo: el numero cambia y la barra no baila */
  if (i == 4) return 2 * p + text_width(c, F_NORMAL, "0.0 GHz");
  const char *t = S.meter_text[i];
  return p + 6 + (*t ? p - 1 + text_width(c, F_NORMAL, t) : 0) + (S.bar_compact ? 5 : 12);
}
static int meters_mod(Ctx *c, BarData *b, int right, int kind) {
  int lo = kind == K_SYS ? 0 : kind == K_TEMP ? 3 : 4, hi = kind == K_SYS ? 2 : lo, tot = 0;
  for (int i = lo; i <= hi; i++) if (S.meter[i]) tot += meter_w(c, i);
  if (!tot) return right;
  int x = right, x0 = right - tot;
  if (b->hk == kind) fill(c, x0, 0, tot, BAR_H, C_HOVER);
  bool gap = sdrag_gap(kind);
  for (int i = hi; i >= lo; i--) {
    if (!S.meter[i]) continue;
    int w = meter_w(c, i);
    x -= w;
    hit_add(b, x, w, kind, i);
    if (gap) continue;
    if (i >= 3) { if (*meter_val[i]) text_draw(c, F_NORMAL, x + (S.bar_compact ? 5 : 6), 0, BAR_H, 0, i == 3 && meter_v[3] >= 86 ? C_RED : C_FG, meter_val[i]); continue; } /* rojo desde 90 °C */
    int bh = BAR_H - 10, by = 5, fh = bh * meter_v[i] / 100;
    int p = S.bar_compact ? 5 : 6;
    fill(c, x + p, by, 6, bh, 0xff3a3a3a);
    fill(c, x + p, by + bh - fh, 6, fh, meter_v[i] >= 90 ? C_RED : C_ACCENT_HI);
    if (*S.meter_text[i]) text_draw(c, F_NORMAL, x + p + 6 + p - 1, 0, BAR_H, 0, C_FG, S.meter_text[i]);
  }
  return S.bar_compact ? x0 : x0 - 2;
}
static int icon_mod(Ctx *c, BarData *b, int right, int pad, const char *icon, int kind, bool line) {
  int w = 16 + 2 * pad, x = right - w;
  if (hot(b, kind, 0)) fill(c, x, 0, w, BAR_H, C_HOVER);
  if (line) fill(c, x, 0, 1, BAR_H, C_BORDER);
  pixman_image_t *img = icon_get(icon, 16 * c->s, NULL);
  if (img) icon_draw(c, img, x + pad, (BAR_H - 16) / 2, 16);
  else text_draw(c, F_NORMAL, x + 4, 0, BAR_H, w - 8, C_FG, kind == K_NOTIF ? "!" : "▯");
  hit_add(b, x, w, kind, 0);
  return x - 4;
}
/* orden de Wi-Fi, Bluetooth, volumen, idioma y bateria (de izquierda a derecha): se arrastran para acomodarlos */
#define NSTAT 8
static int sorder[NSTAT] = {K_SYS, K_TEMP, K_FREQ, K_BAT, K_NET, K_BT, K_VOL, K_LAYOUT}; /* como Windows 10; los medidores a la izquierda */
static bool sorder_read;
static const char *const SNAME[] = {[K_NET] = "net", [K_BT] = "bt", [K_VOL] = "vol", [K_LAYOUT] = "layout", [K_BAT] = "bat", [K_SYS] = "meters", [K_TEMP] = "temp", [K_FREQ] = "ghz", [K_NKIND] = NULL};
static bool is_meter(int k) { return k == K_SYS || k == K_TEMP || k == K_FREQ; }
static bool is_stat(int k) { return k == K_NET || k == K_BT || k == K_VOL || k == K_LAYOUT || k == K_BAT || is_meter(k); }
static bool sdrag_gap(int kind) { return sdrag.kind == kind && sdrag.moved; }
static void sorder_load(void) {
  if (sorder_read) return;
  sorder_read = true;
  char *p = path_join(G.cfg, "status-order"), *t = read_file(p, NULL);
  free(p);
  int o[NSTAT], n = 0;
  for (char *l = t, *e; l && *l && n < NSTAT; l = e) {
    e = l + strcspn(l, "\n");
    if (*e) *e++ = 0;
    for (int k = 0; k < K_NKIND; k++)
      if (SNAME[k] && !strcmp(l, SNAME[k])) { bool dup = false; for (int j = 0; j < n; j++) dup |= o[j] == k; if (!dup) o[n++] = k; }
  }
  free(t);
  if (n < 5) return; /* un archivo raro: el orden de fabrica */
  int m = 0, full[NSTAT]; /* los que falten (archivo de antes de los medidores) van a la izquierda, en su orden de fabrica */
  for (int i = 0; i < NSTAT; i++) { bool in = false; for (int j = 0; j < n; j++) in |= o[j] == sorder[i]; if (!in) full[m++] = sorder[i]; }
  memcpy(full + m, o, n * sizeof *o);
  if (m + n == NSTAT) memcpy(sorder, full, sizeof full);
}
static void sorder_save(void) {
  char *p = path_join(G.cfg, "status-order");
  FILE *f = fopen(p, "we");
  if (f) { for (int i = 0; i < NSTAT; i++) fprintf(f, "%s\n", SNAME[sorder[i]]); fclose(f); }
  free(p);
}
static void sorder_move(int kind, int to) { /* kind pasa al lugar de "to" */
  int a = -1, z = -1;
  for (int i = 0; i < NSTAT; i++) { if (sorder[i] == kind) a = i; if (sorder[i] == to) z = i; }
  if (a < 0 || z < 0 || a == z) return;
  int t = sorder[a];
  if (a < z) memmove(&sorder[a], &sorder[a + 1], (z - a) * sizeof *sorder);
  else memmove(&sorder[z + 1], &sorder[z], (a - z) * sizeof *sorder);
  sorder[z] = t;
  bar_dirty_all();
}
/* icono del tema (y texto opcional) para Wi-Fi, Bluetooth, volumen y bateria; si el tema no tiene ninguno, el texto */
static int status_mod(Ctx *c, BarData *b, int right, char ic[2][48], const char *text, const char *fallback, int kind, uint32_t bg) {
  int is = BAR_H >= 36 ? 22 : 16;
  pixman_image_t *img = NULL;
  for (int i = 0; i < 2 && !img; i++) img = *ic[i] ? icon_get(ic[i], is * c->s, NULL) : NULL;
  if (!img) return text_mod(c, b, right, 9, fallback, kind, bg);
  { /* los de panel usan currentColor: se pintan del color del texto, como los simbolicos (respeta la transparencia) */
    uint32_t *d = pixman_image_get_data(img);
    int n = pixman_image_get_width(img) * pixman_image_get_height(img);
    for (int i = 0; d && i < n; i++) { uint32_t a = d[i] >> 24, v = 0xe6 * a / 255; d[i] = a << 24 | v << 16 | v << 8 | v; }
  }
  int ip = S.bar_compact ? 5 : 8, tw = text && *text ? text_width(c, F_NORMAL, text) + (S.bar_compact ? 4 : 6) : 0, w = is + tw + 2 * ip, x = right - w;
  if (bg) fill(c, x, 0, w, BAR_H, bg);
  else if (shown(kind)) fill(c, x, 0, w, BAR_H, C_ACTIVE);
  else if (hot(b, kind, 0)) fill(c, x, 0, w, BAR_H, C_HOVER);
  bool gap = sdrag.kind == kind && sdrag.moved; /* se esta arrastrando: queda el hueco, como Windows */
  if (!gap) icon_draw(c, img, x + ip, (BAR_H - is) / 2, is);
  if (tw && !gap) text_draw(c, F_NORMAL, x + ip + is + (S.bar_compact ? 4 : 6), 0, BAR_H, 0, C_FG, text);
  hit_add(b, x, w, kind, 0);
  return S.bar_compact ? x : x - 2;
}
/* botones de ventanas al arrastrar: el arrastrado sigue al raton y los demas se deslizan a su lugar.
 * Solo mientras se arrastra y un momento despues; el resto del tiempo no hay animacion ni temporizador */
static struct { const void *bar, *key; int ax; } anim[64];
static int nanim;
static uint64_t anim_until;
static bool anim_more;
static sd_event_source *anim_t;
static void anim_on(void) { anim_until = mono_ms() + 400; }
static int anim_tick(sd_event_source *e, uint64_t t, void *u) { sd_event_source_unref(e); anim_t = NULL; bar_dirty_all(); return 0; }
static int anim_x(const void *bar, const void *key, int target, int dragx) {
  int i = 0;
  while (i < nanim && !(anim[i].bar == bar && anim[i].key == key)) i++;
  if (i == nanim) { if (nanim == 64) return dragx >= 0 ? dragx : target; anim[nanim++] = (typeof(anim[0])){bar, key, target}; }
  if (dragx >= 0) { anim[i].ax = dragx; anim_more = true; return dragx; }
  if (mono_ms() > anim_until) anim[i].ax = target;
  int d = target - anim[i].ax;
  if (d) { anim[i].ax = abs(d) < 3 ? target : anim[i].ax + d * 2 / 5; anim_more = true; }
  return anim[i].ax;
}
static void anim_done(void) {
  if (anim_more && !anim_t) anim_t = timer_after(16, anim_tick, NULL);
  if (!anim_more && mono_ms() > anim_until) nanim = 0; /* ya no hace falta recordar nada */
  anim_more = false;
}
static void bar_paint(Surf *f, Ctx *c) {
  BarData *b = f->data;
  b->n = 0;
  fill(c, 0, 0, f->w, f->h, C_BAR);
  /* derecha, de fuera hacia dentro */
  int r = f->w;
  if (S.show_desk) { /* "mostrar escritorio" de Windows 10: una franja angosta al final, sin icono */
    r -= 6;
    fill(c, r, 0, 1, BAR_H, 0xff5a5a5a);
    if (hot(b, K_DESK, 0)) fill(c, r + 1, 0, 5, BAR_H, C_HOVER);
    hit_add(b, r, 6, K_DESK, 0);
  }
  r = notif_mod(c, b, r);
  if (S.show_power) r = text_mod(c, b, r, S.bar_compact ? 7 : 9, "Power", K_POWER, 0);
  r = clock_mod(c, b, r);
  sorder_load();
  for (int k = NSTAT - 1; k >= 0; k--) /* de derecha a izquierda, en el orden que dejo el usuario */
    switch (sorder[k]) {
    case K_BAT: if (have_bat && S.show_bat) r = status_mod(c, b, r, bat_ic, S.bat_pct ? bat_pct_s : NULL, bat_s, K_BAT, 0); break; /* poca carga: solo cambia el icono */
    case K_LAYOUT: if (*layout_s && S.show_layout) r = text_mod(c, b, r, S.bar_compact ? 7 : 9, layout_s, K_LAYOUT, 0); break;
    case K_VOL: if (S.show_vol) r = status_mod(c, b, r, vol_ic, NULL, vol_s, K_VOL, 0); break;
    case K_BT: if (S.show_bt) r = status_mod(c, b, r, bt_ic[bt_on == 1], NULL, "BT", K_BT, 0); break;
    case K_NET: if (S.show_net) r = status_mod(c, b, r, net_ic, NULL, net_s, K_NET, 0); break;
    case K_SYS: case K_TEMP: case K_FREQ: r = meters_mod(c, b, r, sorder[k]); break;
    }
  if (mount_count()) r = icon_mod(c, b, r, 10, "drive-removable-media-symbolic", K_DRIVES, false);
  int nt = tray_count();
  if (nt) {
    int w = tray_width(), x = r - w;
    tray_paint(c, x, BAR_H);
    for (int i = 0; i < nt; i++) hit_add(b, x + 9 + i * 26 - 4, 26, K_TRAY, i);
    r = x - 4;
  }
  if (tray_hidden()) { /* la flechita ^ de Windows 10: los demas iconos estan en la cajita */
    int w = 24, x = r - w;
    if (tray_box_open()) fill(c, x, 0, w, BAR_H, C_ACTIVE);
    else if (hot(b, K_TRAYBOX, 0)) fill(c, x, 0, w, BAR_H, C_HOVER);
    pixman_image_t *img = icon_get(S.bar_top ? "pan-down-symbolic" : "pan-up-symbolic", 16 * c->s, NULL);
    if (img) icon_draw(c, img, x + 4, (BAR_H - 16) / 2, 16);
    else text_draw(c, F_NORMAL, x + 7, 0, BAR_H, 0, C_FG, S.bar_top ? "v" : "^");
    hit_add(b, x, w, K_TRAYBOX, 0);
    r = x - 2;
  }
  /* izquierda: Inicio y ventanas */
  /* boton de Inicio: icono y/o texto a gusto (Settings > Taskbar); sin nada, "Start" */
  /* una imagen propia ocupa casi todo el alto de la barra; los iconos del tema, como Windows */
  int is = *S.start_icon == '/' && !*S.start_text ? MAX(16, BAR_H - 6) : CLAMP(BAR_H - 10, 16, 32); /* con texto: del tamano del texto */
  /* el boton se ajusta al logo: sin margenes vacios y con su proporcion (hasta 3:1) */
  pixman_image_t *si = logo_get(S.start_icon, is * c->s, 3 * is * c->s);
  int lw = si ? (pixman_image_get_width(si) + c->s - 1) / c->s : 0;
  int lh = si ? (pixman_image_get_height(si) + c->s - 1) / c->s : 0;
  const char *stx = *S.start_text || !si ? (*S.start_text ? S.start_text : "Start") : NULL;
  int tw = stx ? text_width(c, F_NORMAL, stx) : 0;
  int sw = stx ? 10 + lw + (si ? 6 : 0) + tw + 12 : MAX(BAR_H, lw + 6); /* solo el logo: boton cuadrado del alto de la barra */
  /* Windows 10: el boton de Inicio no tiene fondo; gris al pasar o con el menu abierto */
  if (hot(b, K_START, 0) || launcher_open()) fill(c, 0, 0, sw, BAR_H, launcher_open() ? C_ACTIVE : C_HOVER);
  if (si) icon_draw(c, si, stx ? 10 : (sw - lw) / 2, (BAR_H - lh) / 2, MAX(lw, lh));
  if (stx) text_draw(c, F_NORMAL, 10 + (si ? lw + 6 : 0), 0, BAR_H, 0, C_WHITE, stx);
  hit_add(b, 0, sw, K_START, 0);
  int x = sw + 2, avail = r - x;
  Slot sl[64];
  int ns = slots(sl, 64), nw = 0, np = 0;
  if (S.task_group) { /* agrupar: queda el primer boton de cada app */
    int m = 0;
    for (int k = 0; k < ns; k++) {
      bool dup = false;
      for (int j = 0; j < m && sl[k].w; j++) dup |= sl[j].w && same_app(sl[j].w, sl[k].w);
      if (!dup) sl[m++] = sl[k];
    }
    ns = m;
  }
  for (int k = 0; k < ns; k++) { if (sl[k].w) nw++; else np++; }
  if (!ns) return;
  const int PINW = 48, GAP = S.task_labels ? 2 : 0; /* solo iconos: botones pegados, como Windows */
  int w = !S.task_labels ? PINW : nw ? CLAMP((avail - np * (PINW + GAP)) / nw - GAP, 38, 190) : 0;
  /* lugar de cada boton; el que se arrastra se dibuja al final, encima */
  int xs[64], nd = 0, dk = -1, x1 = x;
  for (int k = 0; k < ns && k < 64; k++) {
    int bw = sl[k].w ? w : PINW;
    if (x1 + bw > r) break;
    xs[k] = x1; nd = k + 1;
    x1 += bw + GAP;
    if ((drag.w && drag.moved && sl[k].w && (sl[k].w == drag.w || (S.task_group && same_app(sl[k].w, drag.w)))) ||
        (pdrag.p >= 0 && pdrag.moved && !sl[k].w && sl[k].pin == pdrag.p) ||
        (pdrag.p >= 0 && pdrag.moved && sl[k].w && sl[k].pin == pdrag.p && dk < 0)) dk = k;
  }
  int lo = sw + 2, hi = MAX(lo, x1 - GAP);
  for (int q = 0; q <= nd; q++) {
    int k = q < nd ? q : dk;
    if (k < 0 || (q < nd && k == dk)) continue;
    Win *win = sl[k].w;
    int bw = win ? w : PINW, dx = -1;
    if (k == dk) dx = CLAMP((win && drag.w && drag.moved ? drag.hx + drag.cx - drag.x0 : pdrag.hx + pdrag.cx - pdrag.x0), lo, hi - bw);
    const void *key = win ? (const void *)win : (const void *)tpins[sl[k].pin].id;
    int hx = xs[k]; /* donde responde al clic: su lugar real */
    x = anim_x(b, key, hx, dx);
    if (!win) { /* anclada y cerrada: solo el icono, sin raya */
      if (hot(b, K_PIN, sl[k].pin)) fill(c, x, 0, PINW, BAR_H, C_HOVER);
      pixman_image_t *ic = icon_get(tpins[sl[k].pin].icon, 24 * c->s, NULL);
      if (!ic) ic = icon_get("application-x-executable", 24 * c->s, NULL);
      icon_draw(c, ic, x + (PINW - 24) / 2, (BAR_H - 24) / 2, 24);
      hit_add(b, hx, PINW, K_PIN, sl[k].pin);
      continue;
    }
    int i = sl[k].idx;
    /* Windows 10: sin fondo; la activa mas clara con raya completa, las demas con raya corta */
    int gn = S.task_group ? group_count(win) : 1;
    Win *cur = gn > 1 ? group_active(win) : win; /* la que se muestra: la activa del grupo, o la primera */
    bool h = hot(b, K_TASK, i) || win == drag.w, act = cur->active;
    if (act) fill(c, x, 0, w, BAR_H, h ? 0xff454545 : C_ACTIVE);
    else if (h) fill(c, x, 0, w, BAR_H, C_HOVER);
    if (act) fill(c, x, BAR_H - 2, w, 2, C_ACCENT_HI);
    else fill(c, gn > 1 ? x : x + 4, BAR_H - 2, gn > 1 ? w : w - 8, 2, C_ACCENT_HI); /* agrupada: raya completa, cortada por las capas */
    if (gn > 1) { /* varias ventanas: boton "apilado" como Windows 10, una capa por ventana de mas (hasta 2) */
      int nl = MIN(gn - 1, 2), fw = w - 5 * nl; /* fw: ancho de la capa de enfrente */
      if (!act && !h) fill(c, x, 0, fw, BAR_H - 2, 0xff262626); /* sin foco tambien se ve como tarjeta, tenue */
      for (int l = 0; l < nl; l++) {
        int lx = x + fw + l * 5;
        fill(c, lx, 0, 2, BAR_H, C_BAR);
        fill(c, lx + 2, 0, 3, BAR_H - 2, act || h ? (l ? 0xff383838 : 0xff404040) : (l ? 0xff1c1c1c : 0xff222222));
        fill(c, lx + 2, BAR_H - 2, 3, 2, C_ACCENT_HI);
      }
    }
    int is = S.task_labels ? 20 : 24;
    pixman_image_t *ic = icon_get(win->icon, is * c->s, NULL);
    if (!ic) ic = icon_get("application-x-executable", is * c->s, NULL);
    bool lab = S.task_labels && w >= 70;
    icon_draw(c, ic, lab ? x + 8 : x + (w - is) / 2, (BAR_H - is) / 2, is);
    if (lab) text_draw(c, F_NORMAL, x + 36, 0, BAR_H - 2, w - 44 - (gn > 1 ? 10 : 0), C_FG, gn > 1 && cur->name ? cur->name : cur->title ? cur->title : "");
    hit_add(b, hx, w, K_TASK, i);
  }
  anim_done();
}
static Hit *hit_at(BarData *b, int x) {
  for (int i = 0; i < b->n; i++) if (x >= b->hit[i].x && x < b->hit[i].x + b->hit[i].w) return &b->hit[i];
  return NULL;
}
static Win *win_at(int idx);

/* Arrastrar un archivo sobre el boton de una ventana la abre (como en Windows) para poder soltarlo ahi. */
static uint64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000ull + ts.tv_nsec / 1000000;
}
static void spring_stop(void) {
  if (spring.t) { sd_event_source_disable_unref(spring.t); spring.t = NULL; }
  spring.w = NULL;
}
static int rf_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  rf.t = NULL;
  Win *w;
  bool ok = false;
  wl_list_for_each(w, &wins, link) if (w == rf.w) ok = true;
  if (!ok || --rf.left <= 0) { rf.w = NULL; return 0; }
  activate(rf.w);
  rf.t = timer_after(350, rf_fire, NULL);
  return 0;
}
static int spring_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  spring.t = NULL;
  Win *w;
  wl_list_for_each(w, &wins, link) if (w == spring.w) {
    activate(w);
    spring_last = w; spring_last_ms = now_ms();
    rf_stop();
    rf.w = w; rf.left = 60; rf.seen = false;
    rf.t = timer_after(350, rf_fire, NULL);
    break;
  }
  spring.w = NULL;
  return 0;
}
void bar_dnd_motion(Surf *f, int x, int y) {
  Output *o;
  bool is_bar = false;
  wl_list_for_each(o, &G.outputs, link) if (&o->bar == f) is_bar = true;
  if (!is_bar) { spring_stop(); return; }
  BarData *b = f->data;
  Hit *h = b ? hit_at(b, x) : NULL;
  Win *w = h && h->kind == K_TASK ? win_at(h->idx) : NULL;
  if (spring_last && now_ms() - spring_last_ms > 8000) spring_last = NULL; /* otro arrastre */
  if (w == spring.w) return;
  spring_stop();
  if (w && w != spring_last) { spring.w = w; spring.t = timer_after(450, spring_fire, NULL); }
}
void bar_dnd_end(void) { spring_stop(); }

static int pin_under(Hit *t) { /* que anclado hay bajo el raton (su boton o una de sus ventanas) */
  if (!t) return -1;
  if (t->kind == K_PIN) return t->idx;
  Win *w = t->kind == K_TASK ? win_at(t->idx) : NULL;
  return w ? tpin_of(w->desk) : -1;
}
static void bar_motion(Surf *f, int x, int y) {
  BarData *b = f->data;
  if (sdrag.kind != K_NONE) {
    if (!sdrag.moved && abs(x - sdrag.x0) < 8 && y >= -4 && y <= BAR_H + 4) return;
    if (!sdrag.moved) { sdrag.moved = true; drag_icon(f, bar_stat_img(sdrag.kind, 18 * f->scale)); bar_dirty_all(); }
    if (y < 0 || y > BAR_H) return; /* fuera de la barra: al soltar va a la cajita */
    Hit *t = hit_at(b, x);
    int tk = t && is_stat(t->kind) ? t->kind : K_NONE;
    if (tk != K_NONE && tk != sdrag.kind && tk != sdrag.last) { sorder_move(sdrag.kind, tk); sdrag.last = tk; }
    else if (tk != sdrag.last) sdrag.last = K_NONE;
    return;
  }
  if (tdrag.idx >= 0 && tdrag.button == BTN_LEFT) {
    if (!tdrag.moved && abs(x - tdrag.x0) < 8 && abs(y - tdrag.y0) < 8) return;
    if (!tdrag.moved) { tdrag.moved = true; drag_icon(f, tray_img(tdrag.idx, true, 18 * f->scale)); tray_drag_slot(tdrag.idx); }
    return;
  }
  if (pdrag.p >= 0) {
    if (!pdrag.moved && abs(x - pdrag.x0) < 8) return;
    pdrag.moved = true; pdrag.cx = x; anim_on(); bar_dirty_all();
    pdrag.p = tpin_move(pdrag.p, pin_under(hit_at(b, x)));
    return;
  }
  if (drag.w) {
    if (!drag.moved && abs(x - drag.x0) < 8) return;
    drag.moved = true; gh_cancel(); preview_close();
    drag.cx = x; anim_on(); bar_dirty_all();
    Hit *t = hit_at(b, x);
    int mp = tpin_of(drag.w->desk);
    if (mp >= 0) { int to = pin_under(t); if (to >= 0 && to != mp) tpin_move(mp, to); return; } /* se mueve todo el grupo */
    Win *o = t && t->kind == K_TASK ? win_at(t->idx) : NULL;
    if (o && o != drag.w) { /* ocupar el lugar del boton que esta debajo */
      bool right = false;
      Win *w;
      wl_list_for_each(w, &wins, link) { if (w == drag.w) { right = true; break; } if (w == o) break; }
      wl_list_remove(&drag.w->link);
      if (right) wl_list_insert(&o->link, &drag.w->link); /* venia de la izquierda: va detras */
      else wl_list_insert(o->link.prev, &drag.w->link);
      bar_dirty_all();
    }
    return;
  }
  Hit *h = hit_at(b, x);
  int k = h ? h->kind : K_NONE, i = h ? h->idx : 0;
  gh_hover(f, k == K_TASK ? win_at(i) : NULL, h ? h->x : 0, h ? h->w : 0); /* miniaturas, como Windows 10 */
  if (k != b->hk || i != b->hi) { b->hk = k; b->hi = i; surf_dirty(f); tip_hover(f, is_meter(k) ? i : k == K_BAT ? TIP_BAT : -1, h ? h->x + h->w / 2 : 0); }
}
static void bar_leave(Surf *f) {
  BarData *b = f->data;
  gh_hover(f, NULL, 0, 0);
  if (b->hk) { b->hk = K_NONE; surf_dirty(f); }
  tip_hide();
}
static Win *win_at(int idx) {
  Win *w;
  int i = 0;
  wl_list_for_each(w, &wins, link) if (i++ == idx) return w;
  return NULL;
}
static void bar_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  BarData *b = f->data;
  Hit *h = hit_at(b, x);
  tip_hide();
  if (M.open) { menu_close(); return; } /* como Windows: un clic en la barra cierra el menu abierto */
  if (tray_box_open() && (!h || h->kind != K_TRAYBOX)) { tray_box(f, 0, 0); return; } /* y la cajita */
  if (!h) { if (button == BTN_RIGHT) empty_menu(f, x); return; }
  bool left = button == BTN_LEFT;
  switch (h->kind) {
  case K_START: if (left) panel("menu"); else if (button == BTN_RIGHT) start_menu(f, h->x, h->w); break;
  case K_TASK: {
    Win *w = win_at(h->idx);
    if (!w) break;
    if (left) { drag.w = w; drag.x0 = drag.cx = x; drag.hx = h->x; drag.hw = h->w; drag.moved = false; }
    else if (button == BTN_MIDDLE) zwlr_foreign_toplevel_handle_v1_close(w->h);
    else if (button == BTN_RIGHT) task_menu(f, S.task_group ? group_active(w) : w, h->x, h->w);
    break;
  }
  case K_PIN:
    if (h->idx >= ntpins) break;
    if (button == BTN_RIGHT) pin_menu(f, h->idx, h->x, h->w);
    else if (left) { pdrag.p = h->idx; pdrag.x0 = pdrag.cx = x; pdrag.hx = h->x; pdrag.moved = false; } /* abre al soltar si no se arrastro */
    else tpin_launch(h->idx);
    break;
  case K_TRAY: tdrag.idx = h->idx; tdrag.hx = h->x; tdrag.button = button; tdrag.x0 = x; tdrag.y0 = G.py; tdrag.moved = false; break; /* se usa al soltar: arrastrar arriba lo manda a la cajita */
  case K_TRAYBOX: if (left) tray_box(f, h->x, h->w); break;
  case K_DRIVES: mount_menu(f, h->x, h->w); break;
  case K_NET: case K_BT: case K_VOL: case K_LAYOUT: case K_BAT: case K_SYS: case K_TEMP: case K_FREQ: /* al soltar: abre su panel, o se acomodo arrastrando */
    if (left) { sdrag.kind = h->kind; sdrag.x0 = x; sdrag.hx = h->x; sdrag.hw = h->w; sdrag.moved = false; sdrag.last = K_NONE; }
    else if (button == BTN_RIGHT) status_menu(f, is_meter(h->kind) ? K_METER : h->kind, h->idx, h->x, h->w);
    break;
  case K_POWER: if (left) panel("power"); break;
  case K_NOTIF: if (left) pane_toggle(PANE_NOTIF, f, h->x, h->w); else if (button == BTN_RIGHT) status_menu(f, K_NOTIF, 0, h->x, h->w); break;
  case K_CLOCK: if (left) pane_toggle(PANE_CAL, f, h->x, h->w); else if (button == BTN_RIGHT) status_menu(f, K_CLOCK, 0, h->x, h->w); break;
  case K_DESK: if (left) show_desktop(); break;
  }
}
static void bar_release(Surf *f, int x, int y, uint32_t button) {
  if (button == BTN_LEFT && tray_box_drop()) return;
  if (sdrag.kind != K_NONE) {
    int k = sdrag.kind;
    sdrag.kind = K_NONE;
    if (button != BTN_LEFT) return;
    if (sdrag.moved) { drag_icon(NULL, NULL); bar_dirty_all(); }
    if (sdrag.moved && k != K_LAYOUT && !is_meter(k) && (S.bar_top ? y > BAR_H : y < 0)) { bar_stat_set(k, false); return; } /* soltado arriba: a la cajita ^ */
    if (sdrag.moved) { sorder_save(); return; }
    int pk = k == K_NET ? PANE_NET : k == K_BT ? PANE_BT : k == K_VOL ? PANE_VOL : k == K_BAT ? PANE_BAT : -1;
    if (pk >= 0) pane_toggle(pk, f, sdrag.hx, sdrag.hw);
    else if (k == K_LAYOUT) layout_menu(f, sdrag.hx, sdrag.hw);
    else if (is_meter(k)) spawn_sh("foot -e btop");
    return;
  } /* icono de la cajita soltado en la barra: se queda en la barra */
  if (tdrag.idx >= 0) {
    int i = tdrag.idx;
    bool moved = tdrag.moved;
    tdrag.idx = -1;
    if (moved) { drag_icon(NULL, NULL); tray_drag_slot(-1); }
    bool up = S.bar_top ? y > BAR_H : y < 0; /* soltado fuera de la barra, hacia la cajita */
    if (up && button == BTN_LEFT) tray_hide(i);
    else if (!up && !moved) { Hit *h = hit_at(f->data, x); if (h && h->kind == K_TRAY && h->idx == i) tray_press(f, tdrag.hx, i, tdrag.button); }
    return;
  }
  if (pdrag.p >= 0) {
    int p = pdrag.p;
    bool moved = pdrag.moved;
    if (moved) anim_on();
    pdrag.p = -1;
    if (button != BTN_LEFT) return;
    if (moved) tpins_save();
    else if (p < ntpins) tpin_launch(p);
    return;
  }
  Win *w = drag.w;
  bool moved = drag.moved;
  drag.w = NULL;
  if (moved) { anim_on(); bar_dirty_all(); }
  if (!w || button != BTN_LEFT) return;
  if (moved) { if (tpin_of(w->desk) >= 0) tpins_save(); bar_dirty_all(); return; }
  if (S.task_group && group_count(w) > 1) { /* como Windows: el clic muestra las miniaturas del grupo */
    gh_cancel();
    if (!preview_is_open() || gh.w != w) { gh.w = w; gh.bar = f; gh.x = drag.hx; gh.wd = drag.hw; gh_open(); }
    return;
  }
  gh_cancel(); preview_close(); /* la imagen ya no vale */
  if (w->active && !w->min) zwlr_foreign_toplevel_handle_v1_set_minimized(w->h);
  else activate(w);
}
static void bar_scroll(Surf *f, int x, int y, int dir) {
  Hit *h = hit_at(f->data, x);
  if (!h) return;
  if (h->kind == K_VOL) volume_step(-dir);
  else if (h->kind == K_BAT) brightness_step(-dir);
  else if (h->kind == K_TRAY) tray_scroll(h->idx, dir);
}
static void bar_closed(Surf *f) { surf_destroy(f); }

void bar_create(Output *o) {
  Surf *f = &o->bar;
  f->paint = bar_paint;
  f->motion = bar_motion;
  f->leave = bar_leave;
  f->press = bar_press;
  f->release = bar_release;
  f->scroll = bar_scroll;
  f->closed = bar_closed;
  f->data = calloc(1, sizeof(BarData));
  surf_layer(f, o, ZWLR_LAYER_SHELL_V1_LAYER_TOP,
             (S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT,
             0, BAR_H, BAR_H, "panel");
  o->bar_up = false;
  set_layer();
}
/* barra en todas las pantallas o solo en la principal (la de la laptop; si no hay, la primera) */
static Output *main_output(void) {
  Output *o, *first = NULL;
  wl_list_for_each(o, &G.outputs, link) {
    if (!strncmp(o->conn, "eDP", 3) || !strncmp(o->conn, "LVDS", 4) || !strncmp(o->conn, "DSI", 3)) return o;
    if (!first) first = o;
  }
  return first;
}
void bars_sync(void) {
  Output *m = S.bar_all ? NULL : main_output(), *o;
  wl_list_for_each(o, &G.outputs, link) {
    bool want = !m || o == m;
    if (want && !o->bar.s) bar_create(o);
    else if (!want && o->bar.s) {
      menu_close(); pane_close(); launcher_close(); snip_close();
      bar_destroy(o);
    }
  }
}
void bars_rebuild(void) {
  menu_close();
  drag.w = NULL;
  Output *o;
  wl_list_for_each(o, &G.outputs, link) if (o->bar.s) { bar_destroy(o); bar_create(o); }
}
void bar_destroy(Output *o) {
  if (gh.bar == &o->bar) { gh_cancel(); gh.bar = NULL; gh.w = NULL; }
  preview_close();
  if (tip.out == o) tip_hide();
  if (M.open && M.top.surf.out == o) menu_close();
  surf_destroy(&o->bar);
  free(o->bar.data);
  o->bar.data = NULL;
}

/* atajos de Windows por el fifo: "task N" (Win+1..9) y "pane net|bt|vol|bat|notif" (Win+A, Win+N...) */
void bar_key(const char *what) {
  Output *o, *out = NULL;
  wl_list_for_each(o, &G.outputs, link) if (o->bar.ls) { out = o; break; }
  if (!out) return;
  if (!strcmp(what, "up")) { /* Win+Flecha arriba con una ventana recien minimizada: restaurarla */
    Win *w, *m = last_min;
    restore_mark(NULL);
    wl_list_for_each(w, &wins, link) if (w == m && m->min) { activate(m); break; }
    return;
  }
  if (!strcmp(what, "showdesk")) { show_desktop(); return; } /* Win+D */
  if (!strcmp(what, "alttab")) { /* Alt+Tab avisa al empezar (labwc no lo repite mientras el selector esta abierto) */
    Win *w, *a = NULL;
    bool marks = false;
    wl_list_for_each(w, &wins, link) { if (w->active) a = w; marks |= w->hidden != 0; }
    if (!marks) return;
    uint64_t now = mono_ms();
    if (!a && !marks_dead_ms) { desk_restore = true; desk_restore_ms = now; } /* al elegir una, vuelven las demas */
    else if (a && a == from_desk && now - from_desk_ms < 500 && marks_dead_ms && now - marks_dead_ms < 500) { marks_dead_ms = 0; restore_hidden(a); } /* toque tan rapido que ya eligio */
    return;
  }
  if (!strncmp(what, "task ", 5)) { /* Win+1..9: el N-esimo boton, anclados incluidos */
    Slot sl[64];
    int n = slots(sl, 64), k = atoi(what + 5) - 1;
    if (k < 0 || k >= n) return;
    if (!sl[k].w) { tpin_launch(sl[k].pin); return; }
    Win *w = sl[k].w;
    if (w->active && !w->min) zwlr_foreign_toplevel_handle_v1_set_minimized(w->h);
    else activate(w);
    return;
  }
  if (!strcmp(what, "pane tray")) { /* la cajita de iconos ocultos (la flechita ^) */
    BarData *t = out->bar.data;
    for (int k = 0; t && k < t->n; k++) if (t->hit[k].kind == K_TRAYBOX) { tray_box(&out->bar, t->hit[k].x, t->hit[k].w); break; }
    return;
  }
  static const char *names[] = {"bat", "net", "bt", "vol", "notif", "cal", "proj", "lang"};
  static const int kinds[] = {K_BAT, K_NET, K_BT, K_VOL, K_NOTIF, K_CLOCK, -1, K_LAYOUT}, panes[] = {PANE_BAT, PANE_NET, PANE_BT, PANE_VOL, PANE_NOTIF, PANE_CAL, PANE_PROJ, PANE_LANG};
  BarData *b = out->bar.data;
  for (int i = 0; i < (int)(sizeof panes / sizeof *panes); i++) {
    if (strcmp(what + 5, names[i])) continue;
    int x = out->bar.w - 40, w = 40; /* si el boton esta oculto, se abre a la derecha */
    for (int k = 0; b && k < b->n; k++) if (b->hit[k].kind == kinds[i]) { x = b->hit[k].x; w = b->hit[k].w; }
    pane_toggle(panes[i], &out->bar, x, w);
  }
}

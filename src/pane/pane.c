/* pane/pane.c: base de los paneles: abrir, cerrar, filas (row_add) y tamano */
#include "pane/pane.h"

#define MAXROWS 64
struct PaneState P = {.hover = -1, .drag = -1};
#define MAXH 560

bool pane_open(void) { return P.open; }
int pane_kind(void) { return P.open ? P.kind : 0; }

/* ---------- filas ---------- */
static int row_h(int k) {
  switch (k) {
  case R_TITLE: return P.kind == PANE_CAL ? 60 : P.kind == PANE_PROJ ? 68 : P.kind == PANE_BAT ? 48 : 32;
  case R_TEXT: return 24;
  case R_LINK: return P.kind == PANE_CAL ? 30 : 24;
  case R_SLIDER: return 38;
  case R_ITEM: return P.kind == PANE_PROJ ? 76 : P.kind == PANE_LANG ? 64 : 44;
  case R_CHOICE: case R_HEAD: return 44;
  case R_TOGGLE: return 38;
  case R_BUTTON: case R_BTNS: return 40;
  case R_ENTRY: return 44;
  case R_STEPS: return 50;
  case R_CAL: return CAL_HEAD + CAL_WD + 6 * CAL_CELL + 4;
  default: return 13;
  }
}
/* acomoda las filas una bajo otra */
static void row_place(void) {
  int y = PAD;
  for (int i = 0; i < P.n; i++) {
    Row *r = &P.r[i];
    r->x = 0; r->w = PW; r->y = y; r->h = row_h(r->k);
    y += r->h;
  }
  P.body_h = y + PAD;
}
int content_h(void) { return P.body_h; }
int body_view(void) { return P.h; }
int row_y(int i) { return P.r[i].y - P.scroll; }
int row_at(int x, int y) {
  for (int i = 0; i < P.n; i++) {
    Row *r = &P.r[i];
    int t = row_y(i);
    if (y >= t && y < t + r->h && x >= r->x && x < r->x + r->w) return i;
  }
  return -1;
}
Row *row_add(int k, int id, const char *t, const char *s) {
  if (P.n >= MAXROWS) return &P.r[MAXROWS - 1];
  Row *r = &P.r[P.n++];
  memset(r, 0, sizeof *r);
  r->k = k;
  r->id = id;
  snprintf(r->text, sizeof r->text, "%s", t ? t : "");
  snprintf(r->sub, sizeof r->sub, "%s", s ? s : "");
  return r;
}
void pane_say(const char *s) {
  snprintf(P.status, sizeof P.status, "%s", s ? s : "");
  if (P.open) pane_rebuild();
}

/* ---------- utilidades ---------- */
char *line_of(const char *dir, const char *name) {
  char p[512];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  char *s = read_file(p, NULL);
  if (s) s[strcspn(s, "\n")] = 0;
  return s;
}
void pane_run(const char *const argv[]) { spawn(argv, -1); }
void after_cmd(const char *out, int st, void *u) {
  const char *ok = u;
  pane_say(st == 0 ? ok : "Something went wrong");
  if (P.open) pane_rebuild();
}
static void pane_done(Surf *f) { pane_close(); }

/* panel nuevo: su PANE_* en shell.h y una linea aqui. rows: agrega las filas con row_add; act: clic en una fila */
static const struct { void (*rows)(void); void (*act)(Row *r, int part); } PANES[] = {
    [PANE_BAT] = {battery_rows, battery_act},   [PANE_NET] = {wifi_rows, wifi_act},     [PANE_BT] = {bt_rows, bt_act},
    [PANE_VOL] = {sound_rows, sound_act},       [PANE_NOTIF] = {notif_rows, notif_act}, [PANE_CAL] = {cal_rows, cal_act},
    [PANE_PROJ] = {proj_rows, proj_act},        [PANE_LANG] = {language_rows, language_act}};
void pane_act(Row *r, int part) { PANES[P.kind].act(r, part); }
static void build_rows(void) {
  P.n = 0;
  PANES[P.kind].rows();
  row_place();
}
static int want_h(void) {
  int h = content_h();
  if (P.kind == PANE_NOTIF) h = MAX(h, 160); /* del tamano de lo que hay, no de toda la pantalla */
  if (P.kind == PANE_NET || (P.kind == PANE_BT && bt_shown_on)) h = MAX(h, 300); /* la lista llega despues; apagado no hay lista */
  if (P.kind == PANE_PROJ && P.bar && P.bar->out && P.bar->out->wall.h > BAR_H)
    return P.bar->out->wall.h - BAR_H;
  int limit = MAXH;
  if (P.bar && P.bar->out && P.bar->out->wall.h > BAR_H + 16)
    limit = MIN(limit, P.bar->out->wall.h - BAR_H - 8);
  return MIN(h, limit);
}
static void place_popup(bool create) {
  int ax = P.bar->w - PW;
  if (create) surf_popup(&P.surf, P.bar, ax, 0, PW, BAR_H, PW, P.h, !S.bar_top);
  else surf_popup_resize(&P.surf, ax, 0, PW, BAR_H, PW, P.h, !S.bar_top);
}
void pane_rebuild(void) {
  if (!P.open) return;
  int hover = P.hover;
  build_rows();
  int h = want_h();
  if (h != P.h && P.surf.xp) { P.h = h; place_popup(false); } /* la lista crecio o se encogio */
  P.hover = hover < P.n ? hover : -1;
  P.scroll = CLAMP(P.scroll, 0, MAX(0, content_h() - body_view()));
  surf_dirty(&P.surf);
}

void pane_close(void) {
  if (!P.open) return;
  P.clock_timer = sd_event_source_disable_unref(P.clock_timer);
  text_px_reset(); /* letra grande del reloj, la bateria y el volumen */
  P.open = false;
  P.drag = P.hover = -1;
  P.asking[0] = 0;
  explicit_bzero(P.pw, sizeof P.pw);
  kb_release();
  if (P.kb) {
    P.kb = false;
    if (P.bar && P.bar->ls) {
      zwlr_layer_surface_v1_set_keyboard_interactivity(P.bar->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
      wl_surface_commit(P.bar->s);
    }
  }
  surf_destroy(&P.surf);
  free(P.r); P.r = NULL; P.n = 0;
  audio_clear();
  free(sound_outs); sound_outs = NULL; sound_nouts = 0;
  free(wifi_nets); wifi_nets = NULL; wifi_nnets = 0;
  wifi_epoch++;
  free(wifi_known); wifi_known = NULL;
  bar_set_layer();
  bar_dirty_all(); /* el icono de avisos puede haber cambiado */
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}

void pane_toggle(int kind, Surf *bar, int ax, int aw) {
  if (P.open && P.kind == kind) { pane_close(); return; }
  pane_close();
  menu_close();
  popups_close(); /* cierra Inicio y los paneles viejos */
  if (!bar->ls) return;
  P.kind = kind;
  P.bt_checked = false;
  P.cal = P.selected_date = 0;
  P.bar = bar;
  P.ax = ax; P.aw = aw;
  P.scroll = 0;
  P.status[0] = 0;
  P.expand = P.expand_in = false;
  P.sel[0] = 0;
  if (!(P.r = calloc(MAXROWS, sizeof *P.r))) return;
  P.open = true; /* los constructores pueden llamar rebuild */
  if (kind == PANE_VOL) audio_refresh();
  if (kind == PANE_NET) wifi_query(true);
  if (kind == PANE_NOTIF) notify_seen();
  if (kind == PANE_PROJ) proj_query();
  build_rows();
  if (!P.n) { P.open = false; free(P.r); P.r = NULL; return; }
  P.h = want_h(); /* lo que no cabe se desplaza con la rueda */
  surf_init(&P.surf);
  P.surf.paint = pane_paint;
  P.surf.press = pane_press;
  P.surf.release = pane_release;
  P.surf.motion = pane_motion;
  P.surf.leave = pane_leave;
  P.surf.scroll = pane_scroll;
  P.surf.scroll_px = pane_scroll_px;
  P.surf.closed = pane_done;
  bar_set_layer();
  place_popup(true);
  bar_dirty_all(); /* el boton de este panel queda marcado mientras esta abierto */
  kb_acquire(); /* Esc cierra */

}

/* pane/pane.c: base de los paneles: abrir, cerrar, filas (row_add) y tamano */
#include "pane/pane.h"

#define MAXROWS 64
struct PaneState P = {.hover = -1, .drag = -1};
#define MAXH 560

bool pane_open(void) { return P.kind != 0; }
int pane_kind(void) { return P.kind; }

/* ---------- filas ---------- */
static int full_h(void) { return P.bar && P.bar->out ? MAX(0, P.bar->out->wall.h - BAR_H) : 0; } /* todo el alto de la pantalla */
static int row_h(Row *r) {
  bool notif = P.kind == PANE_NOTIF;
  switch (r->k) {
  case R_TITLE: return P.kind == PANE_CAL ? 60 : P.kind == PANE_PROJ ? 38 : P.kind == PANE_BAT ? 48 : 32;
  case R_TEXT: return notif ? MAX(60, full_h() - 142) : P.kind == PANE_PROJ ? 36 : 24;
  case R_LINK: return notif ? (r->id == 1 ? 48 : 44) : P.kind == PANE_CAL ? 30 : 24;
  case R_SLIDER: return P.kind == PANE_VOL ? 52 : 38;
  case R_ITEM: return P.kind == PANE_PROJ ? 60 : P.kind == PANE_LANG ? 64 : 44;
  case R_HEAD: return 48;
  case R_CHOICE: return 44;
  case R_TOGGLE: return 38;
  case R_BUTTON: case R_BTNS: return 40;
  case R_ENTRY: return 44;
  case R_STEPS: return 50;
  case R_CAL: return CAL_HEAD + CAL_WD + 6 * CAL_CELL + 4;
  case R_GROUP: return 44;
  case R_CARD: return note_card_h(r) + 4;
  case R_TILES: return 64;
  default: return 13;
  }
}
/* acomoda las filas una bajo otra. Los enlaces del final ("... settings") son el pie: siempre abajo y a la vista, como en Windows 10 */
static void row_place(void) {
  int y = PAD;
  P.foot = P.n;
  while (P.foot > 0 && (P.r[P.foot - 1].k == R_LINK || P.r[P.foot - 1].k == R_TILES)) P.foot--;
  for (int i = 0; i < P.n; i++) {
    Row *r = &P.r[i];
    if (i == P.foot) { P.body_h = y; y = 6; }
    r->y = y; r->h = row_h(r);
    y += r->h;
  }
  if (P.foot == P.n) { P.body_h = y + PAD; P.foot_h = 0; }
  else P.foot_h = y + (P.kind == PANE_NOTIF ? 4 : PAD);
}
int body_view(void) { return P.h - P.foot_h; }
int row_y(int i) { return P.r[i].y + (i < P.foot ? -P.scroll : body_view()); }
void pane_row_dirty(int i) { if (i >= 0 && i < P.n) surf_dirty_rect(&P.surf, 0, row_y(i), PW, P.r[i].h); }
int row_at(int y) {
  for (int i = 0; i < P.n; i++) {
    Row *r = &P.r[i];
    int t = row_y(i);
    if (i < P.foot && y >= body_view()) continue; /* tapada por el pie */
    if (y >= t && y < t + r->h) return i;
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
  pane_rebuild();
}

void pane_status(void) {
  size_t most = (PW - 2 * PAD) * 2 / TEXT_PX;
  for (const char *s = P.status; *s;) {
    size_t n = strlen(s), cut = n;
    if (n > most) for (cut = most; cut && s[cut] != ' '; cut--) {}
    if (!cut) cut = n;
    char line[sizeof P.status];
    snprintf(line, sizeof line, "%.*s", (int)cut, s);
    row_add(R_TEXT, 0, line, NULL);
    s += cut;
    s += strspn(s, " ");
  }
}
int btn_w(const char *label) { return MAX(96, (int)strlen(label) * TEXT_PX * 6 / 10 + 28); } /* el mismo al dibujar y al hacer clic */

/* ---------- utilidades ---------- */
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
  int h = P.body_h + P.foot_h;
  if (P.kind == PANE_NET || (P.kind == PANE_BT && bt_scanning())) h = MAX(h, 300); /* la lista llega despues */
  if ((P.kind == PANE_PROJ || P.kind == PANE_NOTIF) && full_h()) return full_h();
  int limit = MAXH;
  if (P.bar && P.bar->out && P.bar->out->wall.h > BAR_H + 16)
    limit = MIN(limit, P.bar->out->wall.h - BAR_H - 8);
  return MIN(h, limit);
}
void pane_rebuild(void) {
  if (!P.kind) return;
  int hover = P.hover, k = P.drag < 0 ? 0 : P.r[P.drag].k, id = P.drag < 0 ? 0 : P.r[P.drag].id;
  build_rows();
  if (P.drag >= P.n || (P.drag >= 0 && (P.r[P.drag].k != k || P.r[P.drag].id != id))) P.drag = -1; /* ahi ya hay otra fila */
  int h = want_h();
  if (h != P.h && P.surf.ls) { P.h = h; surf_resize(&P.surf, PW, h); } /* la lista crecio o se encogio */
  P.hover = hover < P.n ? hover : -1;
  P.scroll = CLAMP(P.scroll, 0, MAX(0, P.body_h - body_view()));
  surf_dirty(&P.surf);
}

void pane_close(void) {
  if (!P.kind) return;
  P.clock_timer = sd_event_source_disable_unref(P.clock_timer);
  if (P.kind == PANE_BT) bt_scan(false);
  text_px_reset(); /* letra grande del reloj, la bateria y el volumen */
  if (P.kind == PANE_NOTIF) icons_reset(); /* las imagenes de los avisos */
  P.kind = 0;
  P.drag = P.hover = -1;
  P.asking[0] = 0;
  explicit_bzero(P.pw, sizeof P.pw);
  kb_release();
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

void pane_toggle(int kind, Surf *bar) {
  if (P.kind == kind) { pane_close(); return; }
  pane_close();
  menu_close();
  popups_close(); /* cierra Inicio y los paneles viejos */
  if (!bar->ls) return;
  P.cal = P.selected_date = 0;
  P.bar = bar;
  P.scroll = 0;
  P.status[0] = 0;
  P.expand = P.expand_in = false;
  P.sel[0] = 0;
  P.note = 0;
  if (!(P.r = calloc(MAXROWS, sizeof *P.r))) return;
  P.kind = kind; /* los constructores pueden llamar rebuild */
  if (kind == PANE_VOL) audio_refresh();
  if (kind == PANE_NET) wifi_query(true);
  if (kind == PANE_NOTIF) notify_seen();
  if (kind == PANE_PROJ) proj_query();
  build_rows();
  if (!P.n) { P.kind = 0; free(P.r); P.r = NULL; return; }
  P.h = want_h(); /* lo que no cabe se desplaza con la rueda */
  surf_init(&P.surf);
  P.surf.opaque = true;
  P.surf.paint = pane_paint;
  P.surf.press = pane_press;
  P.surf.release = pane_release;
  P.surf.motion = pane_motion;
  P.surf.leave = pane_leave;
  P.surf.scroll = pane_scroll;
  P.surf.scroll_px = pane_scroll_px;
  P.surf.closed = pane_done;
  bar_set_layer();
  surf_flyout(&P.surf, bar, bar->w - PW, PW, P.h);
  bar_dirty_all(); /* el boton de este panel queda marcado mientras esta abierto */
}

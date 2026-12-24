/* bar/paint.c: dibujo de la barra entera (bar_paint) y animacion de los botones */
#include "bar/bar.h"

static void hit_add(BarData *b, int x, int w, int kind, int idx) {
  if (b->n < 96) b->hit[b->n++] = (Hit){x, w, kind, idx};
}
static bool hot(BarData *b, int kind, int idx) { return b->hk == kind && b->hi == idx; }
/* como Windows 10: gris al pasar, y marcado mientras su panel esta abierto */
static void button(Ctx *c, BarData *b, int kind, int x, int w) {
  int p = pane_kind();
  bool open = (p && p == bar_button_pane(kind)) || (kind == K_TRAYBOX && tray_box_open()) || (kind == K_START && launcher_start());
  if (open || hot(b, kind, 0)) fill(c, x, 0, w, BAR_H, open ? C_ACTIVE : C_BAR_HOT);
  hit_add(b, x, w, kind, 0);
}
static int gap(int n) { return S.bar_compact ? 0 : n; } /* compacto: pegados, como los de Windows 10 */
static int text_mod(Ctx *c, BarData *b, int right, int pad, const char *s, int kind) {
  int w = text_width(c, F_NORMAL, s) + 2 * pad, x = right - w;
  button(c, b, kind, x, w);
  text_draw(c, F_NORMAL, x + pad, 0, BAR_H, 0, C_FG, s);
  return x - gap(4);
}
/* reloj como Windows 10: hora arriba y fecha abajo (si la barra es alta y se muestra la fecha) */
static int clock_mod(Ctx *c, BarData *b, int right) {
  char *d = strstr(clock_text, "  "), t[32];
  if (!d || BAR_H < 36) return text_mod(c, b, right, 9, clock_text, K_CLOCK);
  snprintf(t, sizeof t, "%.*s", (int)(d - clock_text), clock_text);
  d += 2;
  int tw = text_width(c, F_NORMAL, t), dw = text_width(c, F_NORMAL, d), w = MAX(tw, dw) + 18, x = right - w, h = BAR_H / 2;
  button(c, b, K_CLOCK, x, w);
  text_draw(c, F_NORMAL, x + (w - tw) / 2, 2, h, 0, C_FG, t);
  text_draw(c, F_NORMAL, x + (w - dw) / 2, h - 2, h, 0, C_FG, d);
  return x - 4;
}
/* globo del Centro de actividades: vacio sin avisos, con rayas si hay avisos vistos, lleno si hay nuevos */
static int notif_mod(Ctx *c, BarData *b, int right) {
  int w = 40, x = right - w, bx = x + 12, by = (BAR_H - 14) / 2, unread = notify_unread();
  uint32_t col = C_WHITE;
  button(c, b, K_NOTIF, x, w);
  if (unread) { /* cuantos nuevos */
    char t[2] = {'0' + MIN(unread, 9), 0};
    fill(c, bx, by, 16, 11, col);
    text_draw(c, F_NORMAL, bx + 4, by - 3, 16, 10, C_BAR, t);
  } else {
    frame(c, bx, by, 16, 11, col);
    if (notify_count()) for (int i = 0; i < 3; i++) fill(c, bx + 4, by + 3 + i * 2, 8, 1, col);
  }
  for (int i = 0; i < 3; i++) fill(c, bx + 3, by + 11 + i, 3 - i, 1, col); /* colita */
  return x - 4;
}
static int meter_w(Ctx *c, int i) {
  int p = S.bar_compact ? 5 : 6;
  if (i == M_TEMP) return 2 * p + text_width(c, F_NORMAL, "100°C"); /* ancho fijo: el numero cambia y la barra no baila */
  if (i == M_FREQ) return 2 * p + text_width(c, F_NORMAL, "0.0 GHz");
  const char *t = S.meter_text[i];
  return p + 6 + (*t ? p - 1 + text_width(c, F_NORMAL, t) : 0) + (S.bar_compact ? 5 : 12);
}
static int meters_mod(Ctx *c, BarData *b, int right, int kind) {
  int lo = kind == K_SYS ? 0 : kind == K_TEMP ? M_TEMP : M_FREQ, hi = kind == K_SYS ? 2 : lo, x = right, p = S.bar_compact ? 5 : 6;
  for (int i = lo; i <= hi; i++) if (S.meter[i]) x -= meter_w(c, i);
  if (x == right) return right;
  int x0 = x;
  if (b->hk == kind) fill(c, x0, 0, right - x0, BAR_H, C_BAR_HOT);
  for (int i = lo; i <= hi; i++) {
    if (!S.meter[i]) continue;
    int w = meter_w(c, i), h = BAR_H - 10, on = h * meter_v[i] / 100;
    hit_add(b, x, w, kind, i);
    if (status_drag_gap(kind)) {}
    else if (i >= M_TEMP) text_draw(c, F_NORMAL, x + p, 0, BAR_H, 0, i == M_TEMP && meter_v[i] >= 86 ? C_RED : C_FG, meter_val[i]); /* 86: 90 °C */
    else {
      fill(c, x + p, 5, 6, h, C_BTN);
      fill(c, x + p, 5 + h - on, 6, on, meter_v[i] >= 90 ? C_RED : C_ACCENT_HI);
      text_draw(c, F_NORMAL, x + 2 * p + 5, 0, BAR_H, 0, C_FG, S.meter_text[i]);
    }
    x += w;
  }
  return x0 - gap(2);
}
/* Wi-Fi, Bluetooth, volumen y bateria: su icono y, si acaso, un texto. Al arrastrarlo queda el hueco, como en Windows */
static int status_mod(Ctx *c, BarData *b, int right, int kind, const char *text) {
  static const char *const NAME[K_NKIND] = {[K_NET] = "Net", [K_VOL] = "Vol", [K_BT] = "BT", [K_BAT] = "Bat"}; /* si el tema no tiene el icono */
  int size = BAR_H >= 36 ? 22 : 16, pad = S.bar_compact ? 5 : 8, sep = S.bar_compact ? 4 : 6;
  pixman_image_t *img = bar_stat_img(kind, size * c->s);
  if (!img) return text_mod(c, b, right, 9, text ? text : NAME[kind], kind);
  int w = size + 2 * pad + (text ? sep + text_width(c, F_NORMAL, text) : 0), x = right - w;
  button(c, b, kind, x, w);
  if (!status_drag_gap(kind)) {
    icon_draw(c, img, x + pad, (BAR_H - size) / 2, size);
    if (text) text_draw(c, F_NORMAL, x + pad + size + sep, 0, BAR_H, 0, C_FG, text);
  }
  return x - gap(2);
}
/* botones de ventanas al arrastrar: el arrastrado sigue al raton y los demas se deslizan a su lugar.
 * Solo mientras se arrastra y un momento despues; el resto del tiempo no hay animacion ni temporizador */
static struct { const void *bar, *key; int ax; } anim[64];
static int nanim;
static uint64_t anim_until;
static bool anim_more;
static sd_event_source *anim_t;
void anim_on(void) { anim_until = now_ms() + 400; }
static int anim_tick(sd_event_source *e, uint64_t t, void *u) { sd_event_source_unref(e); anim_t = NULL; bar_dirty_all(); return 0; }
static int anim_x(const void *bar, const void *key, int target, int dragx) {
  int i = 0;
  while (i < nanim && !(anim[i].bar == bar && anim[i].key == key)) i++;
  if (i == nanim) { if (nanim == 64) return dragx >= 0 ? dragx : target; anim[nanim++] = (typeof(anim[0])){bar, key, target}; }
  if (dragx >= 0) { anim[i].ax = dragx; anim_more = true; return dragx; }
  if (now_ms() > anim_until) anim[i].ax = target;
  int d = target - anim[i].ax;
  if (d) { anim[i].ax = abs(d) < 3 ? target : anim[i].ax + d * 2 / 5; anim_more = true; }
  return anim[i].ax;
}
static void anim_done(void) {
  if (anim_more && !anim_t) anim_t = timer_after(16, anim_tick, NULL);
  if (!anim_more && now_ms() > anim_until) nanim = 0; /* ya no hace falta recordar nada */
  anim_more = false;
}
/* bandeja del sistema y la flechita ^; devuelve donde termina */
static int tray_mod(Ctx *c, BarData *b, int r) {
  int nt = tray_count();
  if (nt) {
    int w = tray_width(), x = r - w;
    tray_paint(c, x, BAR_H);
    for (int i = 0; i < nt; i++) hit_add(b, x + 9 + i * 26 - 4, 26, K_TRAY, i);
    r = x - 4;
  }
  if (tray_hidden()) { /* la flechita ^ de Windows 10: los demas iconos estan en la cajita */
    int w = 24, x = r - w;
    button(c, b, K_TRAYBOX, x, w);
    draw_icon(c, S.bar_top ? "pan-down-symbolic" : "pan-up-symbolic", x + 4, (BAR_H - 16) / 2, 16);
    r = x - 2;
  }
  return r;
}
/* todo lo de la derecha, de fuera hacia dentro; devuelve donde termina */
static int right_side(Ctx *c, BarData *b, int r) {
  int pad = S.bar_compact ? 7 : 9;
  if (S.show_desk) { /* "mostrar escritorio" de Windows 10: una franja angosta al final, sin icono */
    r -= 6;
    fill(c, r, 0, 1, BAR_H, C_BORDER);
    if (hot(b, K_DESK, 0)) fill(c, r + 1, 0, 5, BAR_H, C_BAR_HOT);
    hit_add(b, r, 6, K_DESK, 0);
  }
  r = notif_mod(c, b, r);
  if (S.show_power) r = text_mod(c, b, r, pad, "Power", K_POWER);
  r = clock_mod(c, b, r);
  char pct[8];
  snprintf(pct, sizeof pct, "%d%%", bat.pct);
  status_order_load();
  for (int i = NSTAT - 1; i >= 0; i--) { /* de derecha a izquierda, en el orden que dejo el usuario */
    int k = status_order[i];
    if (is_meter(k)) r = meters_mod(c, b, r, k);
    else if (k == K_LAYOUT) { if (*layout_text && S.show_layout) r = text_mod(c, b, r, pad, layout_text, k); }
    else if (bar_stat_shown(k)) r = status_mod(c, b, r, k, k == K_BAT && S.bat_pct ? pct : NULL);
  }
  if (mount_count()) {
    r -= 36;
    button(c, b, K_DRIVES, r, 36);
    draw_icon(c, "drive-removable-media-symbolic", r + 10, (BAR_H - 16) / 2, 16);
    r -= 4;
  }
  return tray_mod(c, b, r);
}
/* boton de Inicio; devuelve su ancho */
static int start_mod(Ctx *c, BarData *b) {
  /* icono y/o texto a gusto (Settings > Taskbar); sin nada, "Start" */
  /* una imagen propia ocupa casi todo el alto de la barra; los iconos del tema, como Windows */
  int is = *S.start_icon == '/' && !*S.start_text ? MAX(16, BAR_H - 6) : CLAMP(BAR_H - 10, 16, 32); /* con texto: del tamano del texto */
  /* el boton se ajusta al logo: sin margenes vacios y con su proporcion (hasta 3:1) */
  pixman_image_t *si = logo_get(S.start_icon, is * c->s, 3 * is * c->s);
  int lw = si ? (pixman_image_get_width(si) + c->s - 1) / c->s : 0;
  int lh = si ? (pixman_image_get_height(si) + c->s - 1) / c->s : 0;
  const char *stx = *S.start_text || !si ? (*S.start_text ? S.start_text : "Start") : NULL;
  int tw = stx ? text_width(c, F_NORMAL, stx) : 0;
  int sw = stx ? 10 + lw + (si ? 6 : 0) + tw + 12 : MAX(BAR_H, lw + 6); /* solo el logo: boton cuadrado del alto de la barra */
  button(c, b, K_START, 0, sw);
  if (si) icon_draw(c, si, stx ? 10 : (sw - lw) / 2, (BAR_H - lh) / 2, MAX(lw, lh));
  if (stx) text_draw(c, F_NORMAL, 10 + (si ? lw + 6 : 0), 0, BAR_H, 0, C_WHITE, stx);
  return sw;
}
enum { PIN_W = 48 };
/* anclada y cerrada: solo el icono, sin raya */
static void pin_button(Ctx *c, BarData *b, int p, int x) {
  if (hot(b, K_PIN, p)) fill(c, x, 0, PIN_W, BAR_H, C_BAR_HOT);
  app_icon(c, pins[p].icon, x + (PIN_W - 24) / 2, (BAR_H - 24) / 2, 24);
}
static void task_button(Ctx *c, BarData *b, Win *win, int i, int x, int w) {
  /* Windows 10: sin fondo; la activa mas clara con raya completa, las demas con raya corta */
  int gn = S.task_group ? group_count(win) : 1;
  Win *cur = gn > 1 ? group_active(win) : win; /* la que se muestra: la activa del grupo, o la primera */
  bool h = hot(b, K_TASK, i) || win == task_drag.w, act = cur->active;
  if (act) fill(c, x, 0, w, BAR_H, h ? 0xff454545 : C_ACTIVE);
  else if (h) fill(c, x, 0, w, BAR_H, C_BAR_HOT);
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
  bool lab = S.task_labels && w >= 70;
  app_icon(c, win->icon, lab ? x + 8 : x + (w - is) / 2, (BAR_H - is) / 2, is);
  if (lab) text_draw(c, F_NORMAL, x + 36, 0, BAR_H - 2, w - 44 - (gn > 1 ? 10 : 0), C_FG, gn > 1 && cur->name ? cur->name : cur->title ? cur->title : "");
}
/* agrupar: queda el primer boton de cada app */
static int group_slots(Slot *sl, int n) {
  int m = 0;
  for (int k = 0; k < n; k++) {
    bool dup = false;
    for (int j = 0; j < m && sl[k].w; j++) dup |= sl[j].w && win_same_app(sl[j].w, sl[k].w);
    if (!dup) sl[m++] = sl[k];
  }
  return m;
}
/* es el boton que se esta arrastrando */
static bool slot_dragged(const Slot *s) {
  if (s->w && task_drag.w && task_drag.moved && (s->w == task_drag.w || (S.task_group && win_same_app(s->w, task_drag.w)))) return true;
  return pin_drag.p >= 0 && pin_drag.moved && s->pin == pin_drag.p;
}
/* ventanas y apps ancladas, entre x0 y r */
static void tasks_paint(Ctx *c, BarData *b, int x0, int r) {
  Slot sl[64];
  int ns = task_slots(sl, 64), nw = 0;
  if (S.task_group) ns = group_slots(sl, ns);
  if (!ns) return;
  for (int k = 0; k < ns; k++) nw += sl[k].w != NULL;
  const int GAP = S.task_labels ? 2 : 0; /* solo iconos: botones pegados, como Windows */
  int w = !S.task_labels ? PIN_W : nw ? CLAMP((r - x0 - (ns - nw) * (PIN_W + GAP)) / nw - GAP, 38, 190) : 0;
  /* lugar de cada boton; el que se arrastra se dibuja al final, encima */
  int xs[64], nd = 0, dk = -1, end = x0;
  for (int k = 0; k < ns; k++) {
    int bw = sl[k].w ? w : PIN_W;
    if (end + bw > r) break;
    xs[k] = end; nd = k + 1;
    end += bw + GAP;
    if (dk < 0 && slot_dragged(&sl[k])) dk = k;
  }
  int hi = MAX(x0, end - GAP);
  for (int q = 0; q <= nd; q++) {
    int k = q < nd ? q : dk;
    if (k < 0 || (q < nd && k == dk)) continue;
    Win *win = sl[k].w;
    int bw = win ? w : PIN_W, dx = -1;
    if (k == dk) dx = CLAMP(win && task_drag.w && task_drag.moved ? task_drag.hx + task_drag.cx - task_drag.x0 : pin_drag.hx + pin_drag.cx - pin_drag.x0,
                            x0, hi - bw);
    int x = anim_x(b, win ? (const void *)win : (const void *)pins[sl[k].pin].id, xs[k], dx);
    if (win) task_button(c, b, win, sl[k].idx, x, w);
    else pin_button(c, b, sl[k].pin, x);
    hit_add(b, xs[k], bw, win ? K_TASK : K_PIN, win ? sl[k].idx : sl[k].pin); /* responde al clic en su lugar real */
  }
  anim_done();
}
void bar_paint(Surf *f, Ctx *c) {
  BarData *b = f->data;
  b->n = 0;
  fill(c, 0, 0, f->w, f->h, C_BAR);
  int r = right_side(c, b, f->w), x = start_mod(c, b) + 2;
  tasks_paint(c, b, x, r);
}

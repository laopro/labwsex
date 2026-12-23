/* bar/paint.c: dibujo de la barra entera (bar_paint) y animacion de los botones */
#include "bar/bar.h"

static void hit_add(BarData *b, int x, int w, int kind, int idx) {
  if (b->n < 96) b->hit[b->n++] = (Hit){x, w, kind, idx};
}
static bool hover_bg(BarData *b, int kind, int idx) { return b->hk == kind && b->hi == idx; }
/* como Windows 10: el boton queda marcado mientras su panel esta abierto */
static bool shown(int kind) { int p = pane_kind(); return p && p == bar_button_pane(kind); }
static void button_bg(Ctx *c, BarData *b, int kind, int x, int w, uint32_t bg) {
  if (!bg) bg = shown(kind) ? C_ACTIVE : hover_bg(b, kind, 0) ? C_BAR_HOT : 0;
  if (bg) fill(c, x, 0, w, BAR_H, bg);
}
static int text_mod(Ctx *c, BarData *b, int right, int pad, const char *s, int kind, uint32_t bg) {
  int w = text_width(c, F_NORMAL, s) + 2 * pad, x = right - w;
  button_bg(c, b, kind, x, w, bg);
  text_draw(c, F_NORMAL, x + pad, 0, BAR_H, 0, C_FG, s);
  hit_add(b, x, w, kind, 0);
  return S.bar_compact ? x : x - 4; /* compacto: pegados, como los de Windows 10 */
}
/* reloj como Windows 10: hora arriba y fecha abajo (si la barra es alta y se muestra la fecha) */
static int clock_mod(Ctx *c, BarData *b, int right) {
  char *sep = strstr(clock_text, "  ");
  if (!sep || BAR_H < 36) return text_mod(c, b, right, 9, clock_text, K_CLOCK, 0);
  char t[32];
  snprintf(t, sizeof t, "%.*s", (int)(sep - clock_text), clock_text);
  const char *d = sep + 2;
  int tw = text_width(c, F_NORMAL, t), dw = text_width(c, F_NORMAL, d), w = MAX(tw, dw) + 18, x = right - w, h = BAR_H / 2;
  button_bg(c, b, K_CLOCK, x, w, 0);
  text_draw(c, F_NORMAL, x + (w - tw) / 2, 2, h, 0, C_FG, t);
  text_draw(c, F_NORMAL, x + (w - dw) / 2, h - 2, h, 0, C_FG, d);
  hit_add(b, x, w, K_CLOCK, 0);
  return x - 4;
}
/* globo del Centro de actividades: vacio sin avisos, con rayas si hay avisos vistos, lleno si hay nuevos */
static int notif_mod(Ctx *c, BarData *b, int right) {
  int w = 40, x = right - w, bx = x + 12, by = (BAR_H - 14) / 2, unread = notify_unread();
  if (shown(K_NOTIF)) fill(c, x, 0, w, BAR_H, C_ACTIVE);
  else if (hover_bg(b, K_NOTIF, 0)) fill(c, x, 0, w, BAR_H, C_BAR_HOT);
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
  if (b->hk == kind) fill(c, x0, 0, tot, BAR_H, C_BAR_HOT);
  bool gap = status_drag_gap(kind);
  for (int i = hi; i >= lo; i--) {
    if (!S.meter[i]) continue;
    int w = meter_w(c, i);
    x -= w;
    hit_add(b, x, w, kind, i);
    if (gap) continue;
    /* rojo desde 90 °C */
    if (i >= 3) {
      if (*meter_val[i]) text_draw(c, F_NORMAL, x + (S.bar_compact ? 5 : 6), 0, BAR_H, 0, i == 3 && meter_v[3] >= 86 ? C_RED : C_FG, meter_val[i]);
      continue;
    }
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
  if (hover_bg(b, kind, 0)) fill(c, x, 0, w, BAR_H, C_BAR_HOT);
  if (line) fill(c, x, 0, 1, BAR_H, 0xff454545);
  pixman_image_t *img = icon_get(icon, 16 * c->s, NULL);
  if (img) icon_draw(c, img, x + pad, (BAR_H - 16) / 2, 16);
  else text_draw(c, F_NORMAL, x + 4, 0, BAR_H, w - 8, C_FG, kind == K_NOTIF ? "!" : "▯");
  hit_add(b, x, w, kind, 0);
  return x - 4;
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
  button_bg(c, b, kind, x, w, bg);
  bool gap = status_drag.kind == kind && status_drag.moved; /* se esta arrastrando: queda el hueco, como Windows */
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
    if (tray_box_open()) fill(c, x, 0, w, BAR_H, C_ACTIVE);
    else if (hover_bg(b, K_TRAYBOX, 0)) fill(c, x, 0, w, BAR_H, C_BAR_HOT);
    pixman_image_t *img = icon_get(S.bar_top ? "pan-down-symbolic" : "pan-up-symbolic", 16 * c->s, NULL);
    if (img) icon_draw(c, img, x + 4, (BAR_H - 16) / 2, 16);
    else text_draw(c, F_NORMAL, x + 7, 0, BAR_H, 0, C_FG, S.bar_top ? "v" : "^");
    hit_add(b, x, w, K_TRAYBOX, 0);
    r = x - 2;
  }
  return r;
}
/* todo lo de la derecha, de fuera hacia dentro; devuelve donde termina */
static int right_side(Ctx *c, BarData *b, int r) {
  if (S.show_desk) { /* "mostrar escritorio" de Windows 10: una franja angosta al final, sin icono */
    r -= 6;
    fill(c, r, 0, 1, BAR_H, 0xff5a5a5a);
    if (hover_bg(b, K_DESK, 0)) fill(c, r + 1, 0, 5, BAR_H, C_BAR_HOT);
    hit_add(b, r, 6, K_DESK, 0);
  }
  r = notif_mod(c, b, r);
  if (S.show_power) r = text_mod(c, b, r, S.bar_compact ? 7 : 9, "Power", K_POWER, 0);
  r = clock_mod(c, b, r);
  status_order_load();
  for (int k = NSTAT - 1; k >= 0; k--) /* de derecha a izquierda, en el orden que dejo el usuario */
    switch (status_order[k]) {
    /* poca carga: solo cambia el icono */
    case K_BAT: if (have_bat && S.show_bat) r = status_mod(c, b, r, bat_icon, S.bat_pct ? bat_pct_text : NULL, bat_text, K_BAT, 0); break;
    case K_LAYOUT: if (*layout_text && S.show_layout) r = text_mod(c, b, r, S.bar_compact ? 7 : 9, layout_text, K_LAYOUT, 0); break;
    case K_VOL: if (S.show_vol) r = status_mod(c, b, r, vol_icon, NULL, vol_text, K_VOL, 0); break;
    case K_BT: if (S.show_bt) r = status_mod(c, b, r, bt_icon[bt_on == 1], NULL, "BT", K_BT, 0); break;
    case K_NET: if (S.show_net) r = status_mod(c, b, r, net_icon, NULL, net_text, K_NET, 0); break;
    case K_SYS: case K_TEMP: case K_FREQ: r = meters_mod(c, b, r, status_order[k]); break;
    }
  if (mount_count()) r = icon_mod(c, b, r, 10, "drive-removable-media-symbolic", K_DRIVES, false);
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
  /* Windows 10: el boton de Inicio no tiene fondo; gris al pasar o con el menu abierto */
  if (hover_bg(b, K_START, 0) || launcher_start()) fill(c, 0, 0, sw, BAR_H, launcher_start() ? C_ACTIVE : C_BAR_HOT);
  if (si) icon_draw(c, si, stx ? 10 : (sw - lw) / 2, (BAR_H - lh) / 2, MAX(lw, lh));
  if (stx) text_draw(c, F_NORMAL, 10 + (si ? lw + 6 : 0), 0, BAR_H, 0, C_WHITE, stx);
  hit_add(b, 0, sw, K_START, 0);
  return sw;
}
enum { PIN_W = 48 };
/* anclada y cerrada: solo el icono, sin raya */
static void pin_button(Ctx *c, BarData *b, int p, int x) {
  if (hover_bg(b, K_PIN, p)) fill(c, x, 0, PIN_W, BAR_H, C_BAR_HOT);
  pixman_image_t *ic = icon_get(pins[p].icon, 24 * c->s, NULL);
  if (!ic) ic = icon_get("application-x-executable", 24 * c->s, NULL);
  icon_draw(c, ic, x + (PIN_W - 24) / 2, (BAR_H - 24) / 2, 24);
}
static void task_button(Ctx *c, BarData *b, Win *win, int i, int x, int w) {
  /* Windows 10: sin fondo; la activa mas clara con raya completa, las demas con raya corta */
  int gn = S.task_group ? group_count(win) : 1;
  Win *cur = gn > 1 ? group_active(win) : win; /* la que se muestra: la activa del grupo, o la primera */
  bool h = hover_bg(b, K_TASK, i) || win == task_drag.w, act = cur->active;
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
  pixman_image_t *ic = icon_get(win->icon, is * c->s, NULL);
  if (!ic) ic = icon_get("application-x-executable", is * c->s, NULL);
  bool lab = S.task_labels && w >= 70;
  icon_draw(c, ic, lab ? x + 8 : x + (w - is) / 2, (BAR_H - is) / 2, is);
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

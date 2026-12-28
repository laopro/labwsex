/* bar/paint.c: dibujo de la barra entera (bar_paint) y animacion de los botones */
#include "bar/bar.h"

static int pin_w(void) { return S.bar_small ? 36 : 48; }
static int task_icon(void) { return S.bar_small ? 16 : 24; }
static void hit_add(BarData *b, int x, int w, int kind, int idx) {
  if (b->n < 96) b->hit[b->n++] = (Hit){x, w, kind, idx};
}
static bool hot(BarData *b, int kind, int idx) { return b->hk == kind && b->hi == idx; }
/* como Windows 10: gris al pasar, y apenas marcado mientras su panel esta abierto */
static void button(Ctx *c, BarData *b, int kind, int x, int w) {
  int p = pane_kind();
  bool open = (p && p == bar_button_pane(kind)) || (kind == K_TRAYBOX && tray_box_open()) || (kind == K_START && launcher_start());
  if (open || hot(b, kind, 0)) fill(c, x, 0, w, BAR_H, hot(b, kind, 0) ? C_BAR_HOT : C_BAR_OPEN);
  hit_add(b, x, w, kind, 0);
}
static int text_mod(Ctx *c, BarData *b, int right, int pad, const char *s, int kind) {
  int w = text_width(c, F_NORMAL, s) + 2 * pad, x = right - w;
  button(c, b, kind, x, w);
  text_draw(c, F_NORMAL, x + pad, 0, BAR_H, 0, C_FG, s);
  return x;
}
/* reloj como Windows 10: hora arriba y fecha abajo (si la barra es alta y se muestra la fecha) */
static int clock_mod(Ctx *c, BarData *b, int right) {
  char *d = strstr(clock_text, "  "), t[32];
  if (!d || BAR_H < 36) return text_mod(c, b, right, 9, clock_text, K_CLOCK);
  snprintf(t, sizeof t, "%.*s", (int)(d - clock_text), clock_text);
  d += 2;
  int tw = text_width(c, F_NORMAL, t), dw = text_width(c, F_NORMAL, d), w = MAX(tw, dw) + 8, x = right - w, h = BAR_H / 2;
  button(c, b, K_CLOCK, x, w);
  text_draw(c, F_NORMAL, x + (w - tw) / 2, 2, h, 0, C_FG, t);
  text_draw(c, F_NORMAL, x + (w - dw) / 2, h - 2, h, 0, C_FG, d);
  return x - 4;
}
/* globo del Centro de actividades: vacio sin avisos, con rayas si hay avisos vistos, lleno si hay nuevos */
static int notif_mod(Ctx *c, BarData *b, int right) {
  int w = 40, x = right - 8 - w, bx = x + 12, by = (BAR_H - 16) / 2, unread = notify_unread();
  uint32_t col = C_FG;
  button(c, b, K_NOTIF, x, w);
  if (unread) { /* cuantos nuevos */
    char t[2] = {'0' + MIN(unread, 9), 0};
    fill(c, bx, by, 16, 13, col);
    text_draw(c, F_NORMAL, bx + 5, by - 2, 16, 10, C_INK, t);
  } else {
    frame(c, bx, by, 16, 13, col);
    if (notify_has_history()) for (int i = 0; i < 3; i++) fill(c, bx + 3, by + 3 + i * 3, i < 2 ? 10 : 6, 1, col);
  }
  if (unread) for (int i = 0; i < 3; i++) fill(c, bx + 5 + i, by + 13 + i, 6 - 2 * i, 1, col); /* colita al centro */
  else { /* hueca: se abre el borde de abajo y sigue en punta */
    fill(c, bx + 5, by + 12, 6, 1, b->hk == K_NOTIF ? C_BAR_HOT : pane_kind() == PANE_NOTIF ? C_BAR_OPEN : C_BAR);
    static const uint8_t A[4][3] = {{0xf0, 0x30, 0}, {0xa1, 0xf0, 0x30}, {0, 0xa1, 0xf0}, {0, 0, 0xa1}}; /* la mitad izquierda; la otra, en espejo */
    for (int i = 0; i < 4; i++)
      for (int k = 0; k < 3; k++) {
        if (!A[i][k]) continue;
        uint32_t a = (uint32_t)A[i][k] << 24 | (col & 0xffffff);
        fill(c, bx + 5 + k, by + 12 + i, 1, 1, a);
        fill(c, bx + 10 - k, by + 12 + i, 1, 1, a);
      }
  }
  return x - 1;
}
static int meter_w(Ctx *c, int i) {
  int p = 5;
  if (i == M_TEMP) return 2 * p + text_width(c, F_NORMAL, "100°C"); /* ancho fijo: el numero cambia y la barra no baila */
  if (i == M_FREQ) return 2 * p + text_width(c, F_NORMAL, "0.0 GHz");
  const char *t = S.meter_text[i];
  return p + 6 + (*t ? p - 1 + text_width(c, F_NORMAL, t) : 0) + 5;
}
static int meters_mod(Ctx *c, BarData *b, int right, int kind) {
  int lo = kind == K_SYS ? 0 : kind == K_TEMP ? M_TEMP : M_FREQ, hi = kind == K_SYS ? 2 : lo, x = right, p = 5;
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
      fill(c, x + p, 5 + h - on, 6, on, meter_v[i] >= 90 ? C_RED : C_ACCENT_LINE);
      text_draw(c, F_NORMAL, x + 2 * p + 5, 0, BAR_H, 0, C_FG, S.meter_text[i]);
    }
    x += w;
  }
  return x0;
}
/* Wi-Fi, Bluetooth, volumen y bateria: su icono y, si acaso, un texto. Al arrastrarlo queda el hueco, como en Windows */
static int status_mod(Ctx *c, BarData *b, int right, int kind, const char *text) {
  static const char *const NAME[K_NKIND] = {[K_NET] = "Net", [K_VOL] = "Vol", [K_BT] = "BT", [K_BAT] = "Bat"}; /* si el tema no tiene el icono */
  int size = 16, pad = 4, sep = 4; /* 24 px por icono, como Windows 10 */
  pixman_image_t *img = bar_stat_img(kind, size * c->s);
  if (!img) return text_mod(c, b, right, 9, text ? text : NAME[kind], kind);
  int w = size + 2 * pad + (text ? sep + text_width(c, F_NORMAL, text) : 0), x = right - w;
  button(c, b, kind, x, w);
  if (!status_drag_gap(kind)) {
    icon_draw(c, img, x + pad, (BAR_H - size) / 2, size);
    if (text) text_draw(c, F_NORMAL, x + pad + size + sep, 0, BAR_H, 0, C_FG, text);
  }
  return x;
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
  if (dragx >= 0) { anim[i].ax = dragx; return dragx; }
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
    for (int i = 0; i < nt; i++) hit_add(b, x + 4 + i * 24, 24, K_TRAY, i);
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
  int pad = 7;
  if (S.show_desk) { /* "mostrar escritorio" de Windows 10: una franja angosta al final, sin icono */
    r -= 5;
    fill(c, r, 0, 1, BAR_H, 0xff707070);
    if (hot(b, K_DESK, 0)) fill(c, r + 1, 0, 4, BAR_H, C_BAR_HOT);
    hit_add(b, r, 5, K_DESK, 0);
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
  /* icono y/o texto a gusto (Settings > Taskbar); sin nada, el logo */
  bool plain = !*S.start_icon && !*S.start_text;
  int is = *S.start_icon == '/' && !*S.start_text ? MAX(16, BAR_H - 6) : plain ? 16 : CLAMP(BAR_H - 10, 16, 24);
  /* el boton se ajusta al logo: con su proporcion (hasta 3:1) */
  pixman_image_t *si = plain ? icon_get("start-symbolic", is * c->s, NULL) : logo_get(S.start_icon, is * c->s, 3 * is * c->s);
  int lw = si ? (pixman_image_get_width(si) + c->s - 1) / c->s : 0;
  int lh = si ? (pixman_image_get_height(si) + c->s - 1) / c->s : 0;
  const char *stx = *S.start_text ? S.start_text : si ? NULL : "Start";
  int tw = stx ? text_width(c, F_NORMAL, stx) : 0;
  int sw = stx ? 10 + lw + (si ? 6 : 0) + tw + 12 : MAX(pin_w(), lw + 6);
  button(c, b, K_START, 0, sw);
  if (si) icon_draw(c, si, stx ? 10 : (sw - lw) / 2, (BAR_H - lh) / 2, MAX(lw, lh));
  if (stx) text_draw(c, F_NORMAL, 10 + (si ? lw + 6 : 0), 0, BAR_H, 0, C_FG, stx);
  return sw;
}
/* anclada y cerrada: solo el icono, sin raya */
static void pin_button(Ctx *c, BarData *b, int p, int x) {
  int w = pin_w(), is = task_icon();
  if (hot(b, K_PIN, p)) fill(c, x, 0, w, BAR_H, C_BAR_HOT);
  app_icon(c, pins[p].icon, x + (w - is) / 2, (BAR_H - is) / 2, is);
}
static void task_button(Ctx *c, BarData *b, Win *win, int i, int x, int w) {
  /* Windows 10: sin fondo; la activa mas clara con raya completa, las demas con raya corta */
  int gn = S.task_group ? group_count(win) : 1;
  Win *cur = gn > 1 ? group_active(win) : win; /* la que se muestra: la activa del grupo, o la primera */
  bool h = hot(b, K_TASK, i) || win == task_drag.w, act = cur->active;
  uint32_t bg = act ? (h ? C_BTN_HOT : C_BTN) : gn > 1 ? (h ? C_BTN : C_BAR_HOT) : h ? C_BAR_HOT : C_BAR; /* un grupo se ve como tarjeta aun sin foco */
  int in = act || h || gn > 1 ? 0 : 4; /* tambien se estira al pasar el raton */
  if (bg != C_BAR) fill(c, x, 0, w, BAR_H, bg);
  fill(c, x + in, BAR_H - 2, w - 2 * in, 2, C_ACCENT_LINE);
  for (int l = MIN(gn - 1, 2); l > 0; l--) fill(c, x + w - 5 * l, 0, 2, BAR_H, C_BAR); /* boton "apilado": un corte por ventana de mas (hasta 2) */
  int is = task_icon();
  bool lab = S.task_labels && w >= 70;
  app_icon(c, win->icon, lab ? x + 8 : x + (w - is) / 2, (BAR_H - is) / 2, is);
  const char *t = gn > 1 && cur->name ? cur->name : cur->title ? cur->title : "";
  if (lab) text_draw(c, F_NORMAL, x + is + 12, 0, BAR_H, w - is - 20 - (gn > 1 ? 10 : 0), C_FG, t);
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
  if (!ns) return;
  for (int k = 0; k < ns; k++) nw += sl[k].w != NULL;
  const int GAP = 1;
  int w = !S.task_labels ? pin_w() : nw ? CLAMP((r - x0 - (ns - nw) * (pin_w() + GAP)) / nw - GAP, 38, 160) : 0;
  /* lugar de cada boton; el que se arrastra se dibuja al final, encima */
  int xs[64], nd = 0, dk = -1, end = x0;
  for (int k = 0; k < ns; k++) {
    int bw = sl[k].w ? w : pin_w();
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
    int bw = win ? w : pin_w(), dx = -1;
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

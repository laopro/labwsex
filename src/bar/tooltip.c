/* bar/tooltip.c: globos de la barra, como los de Windows: salen tras medio segundo sobre un icono, sin tomar el raton */
#include "bar/bar.h"

static struct { Surf s; int kind, idx, x, up; Output *out; sd_event_source *t; char text[256]; } T;
enum { LINE = 16, PADX = 6, PADY = 2, MAXW = 400 };

/* como Windows 10: "1 hr 23 min (45%) remaining"; el tiempo lo da UPower (el mismo que el panel), solo al salir el globo */
static void battery_text(char *o, size_t n) {
  int m = battery_minutes(bat.plugged);
  if (bat.plugged) snprintf(o, n, bat.pct >= 100 ? "Fully charged (%d%%)" : "%d%% available (plugged in)", bat.pct);
  else if (m >= 60) snprintf(o, n, "%d hr %02d min (%d%%) remaining", m / 60, m % 60, bat.pct);
  else if (m > 0) snprintf(o, n, "%d min (%d%%) remaining", m, bat.pct);
  else snprintf(o, n, "%d%% remaining", bat.pct);
}
static void layout_tip(char *o, size_t n) {
  const char *abbr, *name, *kb;
  for (int i = 0; layout_code(i); i++) {
    if (strcmp(layout_code(i), layout_text)) continue;
    layout_info(i, &abbr, &name, &kb);
    snprintf(o, n, "%s\n%s keyboard\n\nTo switch input methods, press\nWindows key + Space.", name, kb);
  }
}
static void text_of(int kind, int idx, char *o, size_t n) {
  const char *s = "";
  int k;
  switch (kind) {
  case K_START: s = "Start"; break;
  case K_PIN: s = idx < npins ? pins[idx].name : ""; break;
  case K_TRAY: case K_BOXED: s = tray_tip(idx, kind == K_TRAY); break;
  case K_TRAYBOX: s = "Show hidden icons"; break;
  case K_DRIVES: s = "Safely Remove Hardware and Eject Media"; break;
  case K_BT: s = bt.on == 1 ? "Bluetooth Devices" : "Bluetooth is off"; break;
  case K_DESK: s = "Show desktop"; break;
  case K_SYS: case K_TEMP: case K_FREQ: s = meter_tip[idx]; break;
  case K_NET: net_tip(o, n); return;
  case K_BAT: battery_text(o, n); return;
  case K_LAYOUT: layout_tip(o, n); return;
  case K_VOL: snprintf(o, n, vol.muted ? "Speakers: Muted" : vol.pct < 0 ? "No audio device" : "Speakers: %d%%", vol.pct); return;
  case K_NOTIF:
    k = notify_unread();
    snprintf(o, n, !k ? "No new notifications" : k == 1 ? "1 new notification" : "%d new notifications", k);
    return;
  case K_CLOCK: { time_t t = time(NULL); strftime(o, n, "%A, %B %-d, %Y", localtime(&t)); return; }
  }
  snprintf(o, n, "%s", s ? s : "");
}
static void size_of(int scale, int *w, int *h) {
  Ctx t = {NULL, scale};
  char copy[sizeof T.text], *p = copy, *l;
  strcpy(copy, T.text);
  *w = 0; *h = 2 * PADY;
  while ((l = strsep(&p, "\n"))) { *w = MAX(*w, text_width(&t, F_NORMAL, l)); *h += LINE; }
  *w = MIN(*w, MAXW) + 2 * PADX;
}
static void paint(Surf *f, Ctx *c) {
  char copy[sizeof T.text], *p = copy, *l;
  strcpy(copy, T.text);
  fill(c, 0, 0, f->w, f->h, C_FG); /* blancos tambien en oscuro, como Windows */
  frame(c, 0, 0, f->w, f->h, 0xff767676);
  for (int y = PADY; (l = strsep(&p, "\n")); y += LINE) text_draw(c, F_NORMAL, PADX, y, LINE, f->w - 2 * PADX, 0xff575757, l);
}
void tooltip_hide(void) {
  T.t = sd_event_source_disable_unref(T.t);
  if (T.s.s) surf_destroy(&T.s);
  T.kind = K_NONE;
}
void tooltip_update(void) { /* los medidores cambian con el globo a la vista */
  if (!T.s.s || !is_meter(T.kind)) return;
  int w, h;
  text_of(T.kind, T.idx, T.text, sizeof T.text);
  size_of(MAX(1, T.s.scale), &w, &h);
  if (w != T.s.w) surf_resize(&T.s, w, h);
  surf_dirty(&T.s);
}
static int show(sd_event_source *src, uint64_t now, void *u) {
  T.t = sd_event_source_disable_unref(src);
  T.text[0] = 0;
  if (!menu_is_open() && !pane_open() && !launcher_open()) text_of(T.kind, T.idx, T.text, sizeof T.text);
  if (!T.text[0]) return 0;
  int w, h, x;
  size_of(MAX(1, T.out->scale), &w, &h);
  x = CLAMP(T.x - w / 2, 0, MAX(0, T.out->bar.w - w));
  surf_init(&T.s);
  T.s.opaque = true;
  T.s.paint = paint;
  surf_layer(&T.s, T.out, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
             (S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, 0, "tooltip");
  zwlr_layer_surface_v1_set_margin(T.s.ls, T.up, 0, T.up, x); /* encima de la barra: el espacio de la barra ya se descuenta */
  surf_input(&T.s, false);
  wl_surface_commit(T.s.s);
  return 0;
}
void tooltip_hover(Surf *bar, int kind, int idx, int x, int up) { /* x: el centro de lo que esta bajo el raton; up: cuanto separarlo de la barra */
  if (kind == T.kind && idx == T.idx) return;
  tooltip_hide();
  if (kind == K_NONE || kind == K_TASK) return; /* las ventanas ya tienen miniaturas */
  T.kind = kind; T.idx = idx; T.x = x; T.up = up; T.out = bar->out;
  T.t = timer_after(500, show, NULL);
}
void tooltip_output_gone(Output *o) { if (T.out == o) tooltip_hide(); }

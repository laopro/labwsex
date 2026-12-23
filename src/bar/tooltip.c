/* bar/tooltip.c: globos de texto de los medidores y la bateria */
#include "bar/bar.h"

struct TooltipState tooltip = {.i = -1};
/* como Windows 10: "1 hr 23 min (45%) remaining"; el tiempo lo da UPower (el mismo que el panel), solo al salir el globo */
static void bat_tip(void) {
  int64_t sec = 0;
  int c = atoi(bat_pct_text);
  bool chg = !strncmp(bat_text, "Chg", 3);
  if (G.sys) sd_bus_get_property_trivial(G.sys, "org.freedesktop.UPower", "/org/freedesktop/UPower/devices/DisplayDevice", "org.freedesktop.UPower.Device",
                                         chg ? "TimeToFull" : "TimeToEmpty", NULL, 'x', &sec);
  int m = (int)(sec / 60);
  if (chg && c >= 100) snprintf(tooltip.bat, sizeof tooltip.bat, "Fully charged (%d%%)", c);
  else if (chg) snprintf(tooltip.bat, sizeof tooltip.bat, "%d%% available (plugged in)", c);
  else if (m >= 60) snprintf(tooltip.bat, sizeof tooltip.bat, "%d hr %02d min (%d%%) remaining", m / 60, m % 60, c);
  else if (m > 0) snprintf(tooltip.bat, sizeof tooltip.bat, "%d min (%d%%) remaining", m, c);
  else snprintf(tooltip.bat, sizeof tooltip.bat, "%d%% remaining", c);
}
static const char *tooltip_text(void) { return tooltip.i == TIP_BAT ? tooltip.bat : tooltip.i >= 0 ? meter_tip[tooltip.i] : ""; }
static void tooltip_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, C_BORDER);
  fill(c, 1, 1, f->w - 2, f->h - 2, C_BG);
  if (tooltip.i >= 0) text_draw(c, F_NORMAL, 8, 0, f->h, 0, C_FG, tooltip_text());
}
void tooltip_hide(void) {
  if (tooltip.t) { sd_event_source_disable_unref(tooltip.t); tooltip.t = NULL; }
  if (tooltip.s.s) surf_destroy(&tooltip.s);
  tooltip.i = -1;
}
void tooltip_update(void) {
  if (tooltip.i < 0 || !tooltip.s.s) return;
  Ctx t = {NULL, tooltip.s.scale ? tooltip.s.scale : 1};
  int w = text_width(&t, F_NORMAL, tooltip_text()) + 16;
  if (w != tooltip.s.w) surf_resize(&tooltip.s, w, tooltip.s.h);
  surf_dirty(&tooltip.s);
}
static int tooltip_fire(sd_event_source *src, uint64_t now, void *u) {
  sd_event_source_unref(src);
  tooltip.t = NULL;
  if (tooltip.i == TIP_BAT) bat_tip();
  if (tooltip.i < 0 || !tooltip_text()[0] || !tooltip.out) return 0;
  Ctx t = {NULL, 1};
  int w = text_width(&t, F_NORMAL, tooltip_text()) + 16, h = 28;
  surf_init(&tooltip.s);
  tooltip.s.paint = tooltip_paint;
  surf_layer(&tooltip.s, tooltip.out, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
             (S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, 0, "tooltip");
  int x = MAX(0, tooltip.x - w / 2);
  zwlr_layer_surface_v1_set_margin(tooltip.s.ls, 6, 0, 6, x); /* encima de la barra: el espacio de la barra ya se descuenta */
  struct wl_region *none = wl_compositor_create_region(G.comp);
  wl_surface_set_input_region(tooltip.s.s, none);
  wl_region_destroy(none);
  wl_surface_commit(tooltip.s.s);
  return 0;
}
void tooltip_hover(Surf *bar, int i, int cx) {
  if (i == tooltip.i) return;
  tooltip_hide();
  if (i < 0) return;
  tooltip.i = i; tooltip.x = cx; tooltip.out = bar->out;
  tooltip.t = timer_after(500, tooltip_fire, NULL);
}

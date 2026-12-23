/* bar/status.c: iconos de sistema que van a la cajita ^, sus menus de clic derecho y el icono que sigue al raton */
#include "bar/bar.h"

/* iconos de sistema que se pueden mandar a la cajita ^ (como Windows 10) */
char bt_icon[2][2][48] = {{"bluetooth-disabled", "bluetooth-disabled-symbolic"}, {"bluetooth-active", "bluetooth-active-symbolic"}};
static const struct { int kind; const char *key; bool *shown; char (*icon)[48]; } HIDEABLE[] = {
    {K_NET, "show_network", &S.show_net, net_icon}, {K_VOL, "show_volume", &S.show_vol, vol_icon},
    {K_BT, "show_bluetooth", &S.show_bt, bt_icon[0]}, {K_BAT, "show_battery", &S.show_bat, bat_icon}};
#define NHIDE (int)(sizeof HIDEABLE / sizeof *HIDEABLE)
static bool hidden(int i) {
  int k = HIDEABLE[i].kind;
  return !*HIDEABLE[i].shown && (k == K_BT ? bt_on >= 0 : k == K_BAT ? have_bat : true);
}
int bar_hidden_n(void) { int n = 0; for (int i = 0; i < NHIDE; i++) n += hidden(i); return n; }
int bar_hidden_kind(int j) {
  for (int i = 0; i < NHIDE; i++) if (hidden(i) && j-- == 0) return HIDEABLE[i].kind;
  return 0;
}
pixman_image_t *bar_stat_img(int k, int px) {
  pixman_image_t *img = NULL;
  for (int h = 0; h < NHIDE; h++) {
    if (HIDEABLE[h].kind != k) continue;
    char (*ic)[48] = k == K_BT ? bt_icon[bt_on == 1] : HIDEABLE[h].icon;
    for (int i = 0; i < 2 && !img; i++) img = *ic[i] ? icon_get(ic[i], px, NULL) : NULL;
    return img;
  }
  if (is_meter(k)) { /* lo que sigue al raton al arrastrar un medidor */
    if (k == K_TEMP) img = icon_get("sensors-temperature-symbolic", px, NULL);
    if (!img) img = icon_get("utilities-system-monitor-symbolic", px, NULL);
  }
  return img;
}
void bar_stat_set(int k, bool show) {
  for (int i = 0; i < NHIDE; i++) if (HIDEABLE[i].kind == k) settings_set("bar", HIDEABLE[i].key, show ? "true" : "false");
}
void bar_stat_open(int k, Surf *bar, int ax, int aw, uint32_t button) {
  if (button == BTN_RIGHT) status_menu(bar, k, 0, ax, aw);
  else if (button == BTN_LEFT) pane_toggle(bar_button_pane(k), bar);
}
/* el icono que sigue al raton: se pone como imagen del puntero (lo mueve el compositor, sin costo) */
static struct { Surf s; pixman_image_t *img; } drag_icon_surf;
static void drag_icon_paint(Surf *f, Ctx *c) {
  fill_round(c, 0, 0, 30, 30, 4, 0x55000000 | (S.accent & 0xffffff));
  if (drag_icon_surf.img) icon_draw(c, drag_icon_surf.img, 6, 6, 18);
}
void drag_icon(Surf *from, pixman_image_t *img) {
  if (drag_icon_surf.s.s) { pointer_surface(NULL, 0, 0); surf_destroy(&drag_icon_surf.s); }
  if (drag_icon_surf.img) { pixman_image_unref(drag_icon_surf.img); drag_icon_surf.img = NULL; }
  if (!from || !img) return;
  drag_icon_surf.img = pixman_image_ref(img);
  surf_init(&drag_icon_surf.s);
  drag_icon_surf.s.out = from->out;
  drag_icon_surf.s.paint = drag_icon_paint;
  surf_plain(&drag_icon_surf.s, 30, 30);
  pointer_surface(drag_icon_surf.s.s, 15, 15);
}
static bool vol_muted(void) { return !strcmp(vol_text, "Muted"); }
#define MC(l, id, on) (MItem){strdup(l), id, true, false, true, on}
void status_menu(Surf *bar, int kind, int idx, int x, int w) { /* clic derecho en Wi-Fi, volumen, bateria... como Windows 10 */
  MItem *it = calloc(12, sizeof *it);
  int n = 0;
  switch (kind) {
  case K_BAT: it[n++] = MI("Power options", X_POWER); it[n++] = MC("Show battery percentage", X_BATPCT, S.bat_pct); break;
  case K_NET: it[n++] = MI("Open network settings", X_NETSET); it[n++] = MI("Restart network", X_NETRESET); break;
  case K_VOL:
    it[n++] = MI("Open volume mixer", X_MIXER);
    it[n++] = MI("Sound settings", X_SOUND);
    it[n++] = MSEP;
    it[n++] = MC("Mute", X_MUTE, vol_muted());
    break;
  case K_BT: it[n++] = MI("Bluetooth settings", X_BTSET); break;
  case K_LAYOUT: it[n++] = MI("Keyboard preferences", X_KBD); break;
  case K_CLOCK:
    it[n++] = MI("Adjust date/time", X_DATE);
    it[n++] = MSEP;
    it[n++] = MC("24-hour clock", X_CLK24, S.clock24);
    it[n++] = MC("Show date", X_CLKDATE, S.show_date);
    it[n++] = MSEP;
    it[n++] = MI("Task Manager", X_TASKS); it[n++] = MI("Taskbar settings", X_TASKBAR); break;
  case K_NOTIF: it[n++] = MC("Do not disturb", X_DND, notif_dnd()); it[n++] = MI("Clear all notifications", X_CLEAR); break;
  case K_METER: it[n++] = MI("Task Manager", X_TASKS); it[n++] = MI("Hide this meter", X_HIDEM0 + idx); break;
  }
  if (!n) { free(it); return; }
  menu_show(bar, x, w, it, n, start_context_action, NULL, NULL);
}

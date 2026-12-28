/* bar/status.c: iconos de sistema (red, volumen, Bluetooth y bateria): su imagen, mandarlos a la cajita ^ y el icono que sigue al raton */
#include "bar/bar.h"

static const struct { int kind; const char *key; bool *shown; } HIDEABLE[] = {
    {K_NET, "show_network", &S.show_net}, {K_VOL, "show_volume", &S.show_vol}, {K_BT, "show_bluetooth", &S.show_bt}, {K_BAT, "show_battery", &S.show_bat}};
#define NHIDE (int)(sizeof HIDEABLE / sizeof *HIDEABLE)
static bool present(int k) { return k == K_BT ? bt.on >= 0 : k == K_BAT ? bat.have : true; } /* el equipo lo tiene */
bool bar_stat_shown(int k) {
  for (int i = 0; i < NHIDE; i++) if (HIDEABLE[i].kind == k) return *HIDEABLE[i].shown && present(k);
  return false;
}
int bar_hidden_kind(int j) { /* el j-esimo de los que van en la cajita; 0: no hay mas */
  for (int i = 0; i < NHIDE; i++) if (!*HIDEABLE[i].shown && present(HIDEABLE[i].kind) && j-- == 0) return HIDEABLE[i].kind;
  return 0;
}
int bar_hidden_n(void) { int n = 0; while (bar_hidden_kind(n)) n++; return n; }
pixman_image_t *bar_stat_img(int k, int px) {
  const char *n = k == K_NET ? net.icon : k == K_VOL ? vol.icon : k == K_BAT ? bat.icon
                  : k == K_BT ? (bt.on == 1 ? "bluetooth-active-symbolic" : "bluetooth-disabled-symbolic")
                  : k == K_TEMP ? "sensors-temperature-symbolic" : "utilities-system-monitor-symbolic"; /* los medidores, al arrastrarlos */
  return icon_get(n, px, NULL);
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
  static const pixman_color_t FADED = {.alpha = 0xb000}; /* deslavado, como en Windows */
  pixman_image_t *m = pixman_image_create_solid_fill(&FADED);
  pixman_image_composite32(PIXMAN_OP_OVER, drag_icon_surf.img, m, c->img, 0, 0, 0, 0, 0, 0, 16 * c->s, 16 * c->s);
  pixman_image_unref(m);
}
void drag_icon(Surf *from, pixman_image_t *img) {
  if (drag_icon_surf.s.s) { pointer_surface(NULL, 0, 0); surf_destroy(&drag_icon_surf.s); }
  if (drag_icon_surf.img) { pixman_image_unref(drag_icon_surf.img); drag_icon_surf.img = NULL; }
  if (!from || !img) return;
  drag_icon_surf.img = pixman_image_ref(img);
  surf_init(&drag_icon_surf.s);
  drag_icon_surf.s.out = from->out;
  drag_icon_surf.s.paint = drag_icon_paint;
  surf_plain(&drag_icon_surf.s, 16, 16);
  pointer_surface(drag_icon_surf.s.s, 8, 8);
}

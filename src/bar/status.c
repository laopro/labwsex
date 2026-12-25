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
pixman_image_t *bar_stat_img(int k, int px) { /* el de panel del tema y, si no lo tiene, el simbolico; siempre del color del texto */
  static const char *const BT[2][2] = {{"bluetooth-disabled", "bluetooth-disabled-symbolic"}, {"bluetooth-active", "bluetooth-active-symbolic"}};
  const char *a = k == K_NET ? net.icon[0] : k == K_VOL ? vol.icon[0] : k == K_BAT ? bat.icon[0] : k == K_BT ? BT[bt.on == 1][0]
                  : k == K_TEMP ? "sensors-temperature-symbolic" : NULL; /* los medidores: lo que sigue al raton al arrastrarlos */
  const char *b = k == K_NET ? net.icon[1] : k == K_VOL ? vol.icon[1] : k == K_BAT ? bat.icon[1] : k == K_BT ? BT[bt.on == 1][1]
                  : "utilities-system-monitor-symbolic";
  pixman_image_t *img = icon_mono(a, px);
  return img ? img : icon_mono(b, px);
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

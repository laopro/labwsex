/* launcher/launcher.c: ventana del lanzador (Inicio, Win+V y el cuadro de apagar): abrir, cerrar y teclado */
#include "launcher/launcher.h"

struct LauncherState L;

bool launcher_open(void) { return L.open; }
bool launcher_start(void) { return L.open && L.mode == L_APPS; }
bool launcher_owns(Surf *f) { return L.open && f == &L.surf; }
void launcher_key(uint32_t sym, const char *utf8) { if (L.open) L.key(sym, utf8); }
void launcher_fit(int *w, int *h) { /* que quepa en la pantalla mas chica, sin tapar la barra */
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    if (o->wall.w > 0) *w = MIN(*w, o->wall.w);
    if (o->wall.h > BAR_H) *h = MIN(*h, o->wall.h - BAR_H);
  }
}
void scrollbar(Ctx *c, int x, int y, int h, int pos, int total) { /* barrita delgada: por donde va la lista */
  if (total <= h) return;
  int th = MAX(16, h * h / total);
  fill_round(c, x, y + (h - th) * pos / (total - h), 3, th, 1, C_LINE);
}
static void closed(Surf *f) { launcher_close(); }
void launcher_close(void) {
  if (!L.open) return;
  L.open = false;
  kb_release();
  surf_destroy(&L.surf);
  if (L.mode == L_APPS) start_free();
  else if (L.mode == L_CLIP) clips_free();
  text_px_reset(); /* y la letra de la busqueda */
  icons_reset(); /* los iconos de las apps no se quedan en memoria (la barra recarga los suyos) */
  bar_dirty_all();
  bar_set_layer();
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}
/* cada modo carga lo suyo, dice su tamano y pone en L.surf y L.key sus funciones */
static void open_mode(int mode) {
  L.mode = mode;
  L.q[0] = 0;
  L.sel = L.top = L.off = 0;
  L.acc = 0;
  L.kbd = false;
  surf_init(&L.surf);
  L.surf.opaque = true;
  L.surf.closed = closed;
  L.surf.flyout = true;
  int w = 0, h = 0;
  if (mode == L_APPS) start_open(&w, &h);
  else if (mode == L_CLIP) clips_open(&w, &h);
  else shutdown_open(&w, &h);
  L.open = true;
  uint32_t edge = S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
  uint32_t anchor = mode == L_APPS ? edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT : mode == L_CLIP ? edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT : 0;
  surf_layer(&L.surf, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, anchor, w, h, 0, "labwc-launcher");
  zwlr_layer_surface_v1_set_keyboard_interactivity(L.surf.ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
  wl_surface_commit(L.surf.s);
  kb_acquire();
  bar_set_layer();
}
/* abre un modo (L_*); repetirlo lo cierra */
void launcher_toggle(int mode, bool win_key) {
  bool same = L.open && L.mode == mode, any = popups_close();
  if (same || (win_key && any)) return; /* la tecla Win solo cierra si habia algo abierto */
  if (!wl_list_empty(&G.outputs)) open_mode(mode);
}

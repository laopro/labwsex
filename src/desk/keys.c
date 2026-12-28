/* desk/keys.c: teclado del escritorio: flechas, Enter, Supr, F2, Ctrl+C/X/V/Z/Y y escribir para buscar */
#include "desk/desk.h"

bool is_item(Surf *f) {
  if (D.out && f == &D.out->wall) return true; /* clic en el escritorio vacio */
  return item_alive((Item *)f);
}
static int leave_fire(sd_event_source *src, uint64_t t, void *u) {
  sd_event_source_unref(src);
  D.leave_t = NULL;
  if (D.kfocus || menu_is_open() || rename_st.it || D.drag) return 0; /* sigue en el escritorio, o el menu/cuadro de nombre lo tiene */
  select_only(NULL); /* clic en otra ventana: como Windows, nada seleccionado */
  kb_release();
  return 0;
}
void desk_kfocus(struct wl_surface *s, bool in) {
  Surf *f = s ? wl_surface_get_user_data(s) : NULL;
  if (!s && !in) { D.kfocus = false; return; } /* el icono con el teclado se borro */
  if (!f || !is_item(f)) return;
  if (in) {
    D.kfocus = true;
    D.kitem = D.out && f == &D.out->wall ? NULL : (Item *)f;
    return;
  }
  D.kfocus = false;
  /* Al pasar del escritorio a un icono (o de icono a icono) labwc quita el teclado y lo vuelve a dar:
   * esperar un momento antes de deseleccionar, si no se pierde la seleccion de varios al arrastrarlos */
  if (!D.leave_t) D.leave_t = timer_after(80, leave_fire, NULL);
}
bool desk_wants_kb(void) { return D.kfocus || rename_st.it; }
static void move_sel(int dc, int dr) {
  Item *cur = NULL, *best = NULL;
  for (int i = 0; i < D.n && !cur; i++) if (D.it[i]->sel) cur = D.it[i];
  if (!cur) { if (D.n) select_only(D.it[0]); return; }
  int bd = 1 << 30;
  for (int i = 0; i < D.n; i++) {
    Item *x = D.it[i];
    int c = x->col - cur->col, r = x->row - cur->row;
    if (x == cur || x->col < 0 || (dc && (c * dc <= 0)) || (dr && (r * dr <= 0))) continue;
    int d = dc ? abs(c) * 8 + abs(r) * 20 : abs(r) * 8 + abs(c) * 20;
    if (d < bd) { bd = d; best = x; }
  }
  if (best) select_only(best);
}
/* escribir una letra salta al siguiente icono que empieza con ella, como en Windows */
static void type_select(const char *u) {
  size_t l = strlen(u);
  int cur = -1;
  for (int i = 0; i < D.n; i++) if (D.it[i]->sel) { cur = i; break; }
  for (int k = 1; k <= D.n; k++) {
    Item *t = D.it[(cur + k + D.n) % D.n];
    if (t->label && !strncasecmp(t->label, u, l)) { select_only(t); return; }
  }
}
bool desk_key(uint32_t sym, const char *u) {
  if (rename_st.it) { rename_key(sym, u); return true; }
  if (!D.kfocus) return false;
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) { for (int i = 0; i < D.n; i++) if (D.it[i]->sel) item_open(D.it[i]); }
  else if (sym == XKB_KEY_Delete) trash_selected();
  else if (kb_ctrl() && (sym == XKB_KEY_z || sym == XKB_KEY_Z)) undo_step(kb_shift());
  else if (kb_ctrl() && (sym == XKB_KEY_y || sym == XKB_KEY_Y)) undo_step(true);
  else if (sym == XKB_KEY_F2) { for (int i = 0; i < D.n; i++) if (D.it[i]->sel) { rename_start(D.it[i]); break; } }
  else if (sym == XKB_KEY_Escape) select_only(NULL);
  else if (kb_ctrl() && (sym == XKB_KEY_c || sym == XKB_KEY_C || sym == XKB_KEY_x || sym == XKB_KEY_X)) copy_selected(sym == XKB_KEY_x || sym == XKB_KEY_X);
  else if (kb_ctrl() && (sym == XKB_KEY_v || sym == XKB_KEY_V)) clip_paste_files(D.dir);
  else if (kb_ctrl() && (sym == XKB_KEY_a || sym == XKB_KEY_A)) for (int i = 0; i < D.n; i++) {
    Item *t = D.it[i];
    if (t->sel || !t->surf.s) continue; /* los que no caben no se ven: Supr no debe llevarselos */
    t->sel = true;
    surf_dirty(&t->surf);
  }
  else if (sym == XKB_KEY_Left) move_sel(-1, 0);
  else if (sym == XKB_KEY_Right) move_sel(1, 0);
  else if (sym == XKB_KEY_Up) move_sel(0, -1);
  else if (sym == XKB_KEY_Down) move_sel(0, 1);
  else if (u && (unsigned char)u[0] > 0x20 && u[0] != 0x7f && !kb_ctrl()) type_select(u);
  return true;
}

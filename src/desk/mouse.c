/* desk/mouse.c: raton del escritorio: clic, doble clic, arrastrar iconos y seleccionar con recuadro */
#include "desk/desk.h"

void select_only(Item *t) {
  for (int i = 0; i < D.n; i++) {
    Item *x = D.it[i];
    if (x->sel != (x == t)) { x->sel = x == t; if (x->surf.s) surf_dirty(&x->surf); }
  }
}
void items_drop(Item *t) {
  int c, r;
  cell_of(t, &c, &r);
  Item *on = item_at(c, r, t);
  if (on && on->mv) on = NULL;
  if (on && (!on->file || on->dir)) {
    if (!on->file) { for (int i = 0; i < D.n; i++) D.it[i]->sel = D.it[i]->mv; trash_selected(); }
    else {
      UndoOp *u = undo_new(U_MOVE);
      for (int i = 0; i < D.n; i++) {
        Item *x = D.it[i];
        if (!x->mv || !x->file) continue;
        char *src = item_path(x), *dd = item_path(on), *dst = path_join(dd, x->file);
        if (renameat2(AT_FDCWD, src, AT_FDCWD, dst, RENAME_NOREPLACE) < 0) notify_local("Files", "dialog-error", "Couldn't move", x->label);
        else undo_pair(u, src, dst);
        free(src); free(dd); free(dst);
      }
      undo_done(u);
    }
    for (int i = 0; i < D.n; i++) if (D.it[i]->mv) { D.it[i]->mv = false; item_show(D.it[i]); } /* vuelven hasta que la carpeta avise */
    return;
  }
  int sc[D.n], sr[D.n];
  for (int i = 0; i < D.n; i++) { sc[i] = D.it[i]->col; sr[i] = D.it[i]->row; if (D.it[i]->mv) D.it[i]->col = -1; }
  nearest_free(t, c, r); /* el que se arrastro manda; los demas guardan su distancia */
  for (int i = 0; i < D.n; i++) {
    Item *x = D.it[i];
    if (!x->mv || x == t) continue;
    int xc, xr;
    cell_of(x, &xc, &xr);
    nearest_free(x, xc, xr);
    if (x->col < 0) { x->col = sc[i]; x->row = sr[i]; } /* sin lugar: se queda donde estaba */
  }
  for (int i = 0; i < D.n; i++) if (D.it[i]->mv) { D.it[i]->mv = false; D.it[i]->tmp = false; item_show(D.it[i]); }
  db_save();
}
/* Como Windows: tocar el escritorio deja la ventana activa sin foco (titulo gris) */
static void desk_unfocus(Surf *f, int x, int y) {
  if (x < 0 || y < 0 || x >= f->w || y >= f->h || G.focus != f) return; /* el raton ya se fue a otra cosa */
  if (bar_win_active()) unfocus_windows();
}
int refocus_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  D.refocus_t = NULL;
  if (G.focus && is_item(G.focus)) unfocus_windows();
  return 0;
}
void item_press(Surf *f, int x, int y, uint32_t b, uint32_t serial) {
  Item *t = (Item *)f;
  if (pane_open() || launcher_open()) { popups_close(); return; } /* Wi-Fi, volumen, Inicio...: se cierran como en Windows */
  if (menu_is_open() && b != BTN_RIGHT) { menu_close(); return; }
  if (rename_st.it) { rename_commit(); return; }
  kb_acquire();
  if (b == BTN_RIGHT) {
    if (!t->sel) select_only(t);
    item_menu(t, x, y);
    return;
  }
  if (b != BTN_LEFT) return;
  if (kb_ctrl()) { t->sel = !t->sel; surf_dirty(f); return; }
  uint64_t now = now_ms();
  if (D.last == t && now - D.last_ms < 450) { D.last = NULL; select_only(t); item_open(t); return; }
  D.last = t; D.last_ms = now;
  if (!t->sel) select_only(t);
  D.drag = t; D.ox = x; D.oy = y; D.gx0 = t->x + x; D.gy0 = t->y + y; D.moving = false; D.serial = serial;
}
void item_motion(Surf *f, int x, int y) {
  Item *t = (Item *)f;
  if (!t->hover) {
    t->hover = true;
    surf_dirty(f);
  }
  if (D.drag != t) return;
  int gx = t->x + x, gy = t->y + y;
  if (!D.moving && abs(gx - D.gx0) + abs(gy - D.gy0) > 5) {
    D.moving = true;
    for (int i = 0; i < D.n; i++) { /* se arrastran todos los seleccionados juntos */
      Item *o = D.it[i];
      o->mv = o->surf.s && (o == t || (t->sel && o->sel));
      o->sx = o->x; o->sy = o->y;
    }
    if (drag_start(t)) return; /* desde aqui lo lleva el compositor: se puede soltar en cualquier app */
  }
  if (D.moving)
    for (int i = 0; i < D.n; i++) if (D.it[i]->mv) item_place(D.it[i], D.it[i]->sx + gx - D.gx0, D.it[i]->sy + gy - D.gy0);
}
void item_release(Surf *f, int x, int y, uint32_t b) {
  Item *t = (Item *)f;
  if (D.drag != t || b != BTN_LEFT) return;
  D.drag = NULL;
  if (D.moving) { D.moving = false; D.last = NULL; items_drop(t); }
  else if (!kb_ctrl()) select_only(t);
  desk_unfocus(f, x, y);
}
void item_leave(Surf *f) {
  Item *t = (Item *)f;
  if (t->hover) { t->hover = false; surf_dirty(f); }
}

/* ---------- escritorio vacio: encerrar con el raton para seleccionar, menu del clic derecho ---------- */
static struct { bool on, shown, ctrl; int x0, y0, x1, y1; Surf s; } band;
static void band_paint(Surf *f, Ctx *c) { /* Windows 10: rectangulo del color de acento, translucido */
  fill(c, 0, 0, f->w, f->h, 0x4d000000 | (S.accent & 0xffffff));
  uint32_t bd = 0xff000000 | (S.accent_hi & 0xffffff);
  fill(c, 0, 0, f->w, 1, bd); fill(c, 0, f->h - 1, f->w, 1, bd);
  fill(c, 0, 0, 1, f->h, bd); fill(c, f->w - 1, 0, 1, f->h, bd);
}
static void band_update(void) {
  int x = MIN(band.x0, band.x1), y = MIN(band.y0, band.y1), w = MAX(1, abs(band.x1 - band.x0)), h = MAX(1, abs(band.y1 - band.y0));
  if (!band.shown) {
    band.shown = true;
    surf_init(&band.s);
    band.s.paint = band_paint;
    surf_layer(&band.s, D.out, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, 0,
        "desktop-select");
    struct wl_region *none = wl_compositor_create_region(G.comp);
    wl_surface_set_input_region(band.s.s, none); /* los eventos siguen yendo al fondo */
    wl_region_destroy(none);
  }
  zwlr_layer_surface_v1_set_margin(band.s.ls, y, 0, 0, x);
  if (w != band.s.w || h != band.s.h) surf_resize(&band.s, w, h);
  else wl_surface_commit(band.s.s);
  surf_dirty(&band.s);
  for (int i = 0; i < D.n; i++) { /* lo que toca el rectangulo queda seleccionado */
    Item *t = D.it[i];
    if (!t->surf.s) continue;
    bool hit = t->x < x + w && t->x + CW > x && t->y < y + h && t->y + CH - 8 > y;
    bool sel = hit || (band.ctrl && t->was);
    if (sel != t->sel) { t->sel = sel; surf_dirty(&t->surf); }
  }
}
void band_end(void) {
  band.on = false;
  if (band.shown) { band.shown = false; surf_destroy(&band.s); }
}
static void wall_press(Surf *f, int x, int y, uint32_t b, uint32_t serial) {
  /* menus, paneles (Wi-Fi, Bluetooth, volumen, bateria...) e Inicio son de este mismo programa: labwc no los cierra solo */
  if (menu_is_open() || pane_open() || launcher_open()) { popups_close(); return; }
  if (rename_st.it) { rename_commit(); return; }
  kb_acquire(); /* el escritorio queda activo: Ctrl+A, Supr, flechas... */
  if (b == BTN_RIGHT) { select_only(NULL); desk_menu(x, y); return; }
  if (b != BTN_LEFT) return;
  band.ctrl = kb_ctrl();
  if (!band.ctrl) select_only(NULL);
  for (int i = 0; i < D.n; i++) D.it[i]->was = D.it[i]->sel;
  band.on = true; band.shown = false;
  band.x0 = band.x1 = x; band.y0 = band.y1 = y - item_top_offset();
}
static void wall_motion(Surf *f, int x, int y) {
  if (!band.on) return;
  band.x1 = x; band.y1 = y - item_top_offset();
  if (band.shown || abs(band.x1 - band.x0) + abs(band.y1 - band.y0) > 4) band_update();
}
static void wall_release(Surf *f, int x, int y, uint32_t b) {
  if (b != BTN_LEFT) return;
  band_end();
  desk_unfocus(f, x, y);
}
/* el fondo de la pantalla con iconos recibe los clics; en las demas siguen llegando a labwc */
void wall_input(Output *o, bool on) {
  if (!o || !o->wall.s) return;
  Surf *w = &o->wall;
  w->press = on ? wall_press : NULL;
  w->motion = on ? wall_motion : NULL;
  w->release = on ? wall_release : NULL;
  struct wl_region *none = on ? NULL : wl_compositor_create_region(G.comp);
  wl_surface_set_input_region(w->s, none);
  if (none) wl_region_destroy(none);
  if (zwlr_layer_shell_v1_get_version(G.layer) >= 4)
    zwlr_layer_surface_v1_set_keyboard_interactivity(w->ls, on ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND
                                                               : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
  wl_surface_commit(w->s);
}

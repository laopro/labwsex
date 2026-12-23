/* launcher/start_paint.c: dibujo del menu Inicio */
#include "launcher/launcher.h"

const char letter_grid[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static void tile_paint(Ctx *c, int t, int x, int y, bool hot) {
  App *a = &L.apps[L.pins[t].app];
  fill(c, x, y, TILE, TILE, hot ? C_HOVER : C_BTN); /* gris neutro; al pasar, mas claro con borde */
  if (hot) {
    fill(c, x, y, TILE, 1, 0xff7a7a7a); fill(c, x, y + TILE - 1, TILE, 1, 0xff7a7a7a);
    fill(c, x, y, 1, TILE, 0xff7a7a7a); fill(c, x + TILE - 1, y, 1, TILE, 0xff7a7a7a);
  }
  app_icon(c, a->icon, x + (TILE - 32) / 2, y + 22, 32);
  text_draw(c, F_NORMAL, x + 6, y + TILE - 26, 22, TILE - 12, C_WHITE, a->name);
}

void start_paint(Surf *f, Ctx *c) {
  if (L.q[0]) {
    search_paint(f, c);
    return;
  }
  fill(c, 0, 0, f->w, f->h, C_BG);
  fill(c, 0, 0, f->w, 1, C_BORDER);
  fill(c, f->w - 1, 0, 1, f->h, C_BORDER);
  if (S.bar_top) fill(c, 0, f->h - 1, f->w, 1, C_BORDER);
  int lx = RAIL_W, lw = S.menu_width - RAIL_W;
  /* lista de apps */
  if (L.grid) { /* cuadricula de letras: las que no tienen apps, apagadas */
    int cw = lw / 4;
    for (int k = 0; k < 27; k++) {
      bool has = false;
      for (int e = 0; e < L.nent && !has; e++) has = L.ent[e].app < 0 && L.ent[e].letter == letter_grid[k];
      int x = lx + (k % 4) * cw, y = PAD + (k / 4) * 48;
      if (L.hz == Z_GRID && L.hi == k && has) fill(c, x + 2, y + 2, cw - 4, 44, C_HOVER);
      char t[2] = {letter_grid[k], 0};
      text_draw(c, F_BOLD, x + (cw - text_width(c, F_BOLD, t)) / 2, y, 48, cw, has ? C_FG : 0xff555555, t);
    }
  } else {
    int y = PAD;
    pixman_region32_t clip; /* el renglon a medias no se sale de la lista */
    pixman_region32_init_rect(&clip, 0, y * c->s, f->w * c->s, start_list_rows() * SROW * c->s);
    pixman_image_set_clip_region32(c->img, &clip);
    for (int r = 0; r <= start_list_rows() && L.top + r < L.nent; r++) {
      int e = L.top + r, ry = y + r * SROW - L.off;
      bool hot = L.hz == Z_LIST && L.hi == e;
      if (L.ent[e].app < 0) {
        if (hot) fill(c, lx + 4, ry, lw - 8, SROW, C_HOVER);
        char t[2] = {L.ent[e].letter, 0};
        text_draw(c, F_BOLD, lx + 14, ry, SROW, lw - 28, C_FG, L.ent[e].letter == '*' ? "Most used" : t);
        continue;
      }
      App *a = &L.apps[L.ent[e].app];
      if ((L.kbd || L.q[0]) && e == L.sel) fill(c, lx + 4, ry, lw - 8, SROW, C_ACTIVE);
      else if (hot) fill(c, lx + 4, ry, lw - 8, SROW, C_HOVER);
      app_icon(c, a->icon, lx + 12, ry + (SROW - 24) / 2, 24);
      text_draw(c, F_NORMAL, lx + 46, ry, SROW, lw - 56, C_FG, a->name);
    }
    pixman_image_set_clip_region32(c->img, NULL);
    pixman_region32_fini(&clip);
    if (!L.nent) text_draw(c, F_NORMAL, lx + 14, y, SROW, lw - 28, C_DIM, "No matches");
    if (L.nent > start_list_rows()) {
      int lh = start_list_rows() * SROW, th = MAX(16, lh * start_list_rows() / L.nent),
          ty = y + (lh - th) * (L.top * SROW + L.off) / MAX(1, (L.nent - start_list_rows()) * SROW);
      fill_round(c, lx + lw - 5, ty, 3, th, 1, C_BTN_LINE);
    }
  }
  /* mosaicos anclados */
  int tx0 = S.menu_width + PAD;
  if (L.moving) { /* casilla donde caera el mosaico que se arrastra */
    int cc, rr;
    tile_cell(L.px, L.py, &cc, &rr);
    if (rr - L.ttop >= 0) fill(c, tx0 + cc * (TILE + TGAP), PAD + (rr - L.ttop) * (TILE + TGAP), TILE, TILE, C_BTN_LINE);
  }
  for (int t = 0; t < L.npins; t++) {
    if (L.moving && t == L.drag) continue;
    int x = tx0 + L.pins[t].c * (TILE + TGAP), y = PAD + (L.pins[t].r - L.ttop) * (TILE + TGAP);
    if (y < 0 || y + TILE > f->h - PAD) continue;
    tile_paint(c, t, x, y, L.hz == Z_TILE && L.hi == t);
  }
  if (L.moving) tile_paint(c, L.drag, L.px - L.dx, L.py - L.dy, true); /* el que va en la mano, encima */
  /* barra lateral: iconos solos */
  for (int i = 0; i < R_N; i++) {
    int y = rail_y(i);
    if (L.hz == Z_RAIL && L.hi == i) fill(c, 0, y, RAIL_W, 48, C_HOVER);
    app_icon(c, rail_items[i], (RAIL_W - 16) / 2, y + 16, 16);
  }
  /* menu chico */
  if (L.pop_n) {
    int w = 180, h = L.pop_n * SROW + 2;
    fill(c, L.pop_x, L.pop_y, w, h, C_BORDER);
    fill(c, L.pop_x + 1, L.pop_y + 1, w - 2, h - 2, C_BG);
    for (int k = 0; k < L.pop_n; k++) {
      int y = L.pop_y + 1 + k * SROW;
      if (L.hz == Z_POP && L.hi == k) fill(c, L.pop_x + 1, y, w - 2, SROW, C_HOVER);
      int inset = L.pop_app < 0 ? 46 : 14;
      if (L.pop_app < 0) app_icon(c, power_items[L.pop_id[k]][1], L.pop_x + 13, y + 9, 18);
      text_draw(c, F_NORMAL, L.pop_x + inset, y, SROW, w - inset - 10, C_FG, L.pop_lbl[k]);
    }
  }
}

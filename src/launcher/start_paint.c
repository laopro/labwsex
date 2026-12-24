/* launcher/start_paint.c: dibujo del menu Inicio */
#include "launcher/launcher.h"

const char letter_grid[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char *const RAIL[R_N] = {"avatar-default-symbolic", "preferences-system-symbolic", "system-shutdown-symbolic"};

static void paint_tile(Ctx *c, int t, int x, int y, bool hot) { /* gris neutro; al pasar, mas claro con borde */
  App *a = &L.apps[L.pins[t].app];
  fill(c, x, y, TILE, TILE, hot ? C_HOVER : C_BTN);
  if (hot) frame(c, x, y, TILE, TILE, C_BTN_LINE);
  app_icon(c, a->icon, x + (TILE - 32) / 2, y + 22, 32);
  text_draw(c, F_NORMAL, x + 6, y + TILE - 26, 22, TILE - 12, C_WHITE, a->name);
}
static void paint_letters(Ctx *c, int x0, int w) { /* cuadricula de letras: las que no tienen apps, apagadas */
  int cw = w / 4;
  for (int k = 0; letter_grid[k]; k++) {
    bool has = false;
    for (int e = 0; e < L.nent && !has; e++) has = L.ent[e].letter == letter_grid[k];
    int x = x0 + k % 4 * cw, y = PAD + k / 4 * 48;
    if (has && L.hz == Z_GRID && L.hi == k) fill(c, x + 2, y + 2, cw - 4, 44, C_HOVER);
    char t[2] = {letter_grid[k], 0};
    text_draw(c, F_BOLD, x + (cw - text_width(c, F_BOLD, t)) / 2, y, 48, cw, has ? C_FG : C_BORDER, t);
  }
}
static void paint_list(Surf *f, Ctx *c, int x, int w) {
  int h = start_rows() * SROW;
  pixman_region32_t clip; /* el renglon a medias no se sale de la lista */
  pixman_region32_init_rect(&clip, 0, PAD * c->s, f->w * c->s, h * c->s);
  pixman_image_set_clip_region32(c->img, &clip);
  for (int r = 0; r <= start_rows() && L.top + r < L.nent; r++) {
    int e = L.top + r, y = PAD + r * SROW - L.off;
    if (L.hz == Z_LIST && L.hi == e) fill(c, x + 4, y, w - 8, SROW, C_HOVER);
    else if (L.kbd && e == L.sel) fill(c, x + 4, y, w - 8, SROW, C_ACTIVE);
    if (L.ent[e].app < 0) {
      char t[2] = {L.ent[e].letter, 0};
      text_draw(c, F_BOLD, x + 14, y, SROW, w - 28, C_FG, *t == '*' ? "Most used" : t);
      continue;
    }
    App *a = &L.apps[L.ent[e].app];
    app_icon(c, a->icon, x + 12, y + (SROW - 24) / 2, 24);
    text_draw(c, F_NORMAL, x + 46, y, SROW, w - 56, C_FG, a->name);
  }
  pixman_image_set_clip_region32(c->img, NULL);
  pixman_region32_fini(&clip);
  scrollbar(c, x + w - 5, PAD, h, L.top * SROW + L.off, L.nent * SROW);
}
void start_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, C_BG);
  fill(c, 0, S.bar_top ? f->h - 1 : 0, f->w, 1, C_BORDER);
  fill(c, f->w - 1, 0, 1, f->h, C_BORDER);
  if (L.grid) paint_letters(c, RAIL_W, S.menu_width - RAIL_W);
  else paint_list(f, c, RAIL_W, S.menu_width - RAIL_W);
  int x, y;
  if (L.moving) { /* casilla donde caera el mosaico que se arrastra */
    int col, row;
    tile_cell(L.px, L.py, &col, &row);
    if (row >= L.ttop) fill(c, S.menu_width + PAD + col * (TILE + TGAP), PAD + (row - L.ttop) * (TILE + TGAP), TILE, TILE, C_BTN_LINE);
  }
  for (int t = 0; t < L.npins; t++)
    if (!(L.moving && t == L.drag) && tile_rect(t, &x, &y)) paint_tile(c, t, x, y, L.hz == Z_TILE && L.hi == t);
  if (L.moving) paint_tile(c, L.drag, L.px - L.dx, L.py - L.dy, true); /* el que va en la mano, encima */
  for (int i = 0; i < R_N; i++) {
    if (L.hz == Z_RAIL && L.hi == i) fill(c, 0, rail_y(i), RAIL_W, RAIL_W, C_HOVER);
    draw_icon(c, RAIL[i], (RAIL_W - 16) / 2, rail_y(i) + 16, 16);
  }
  pop_paint(c);
}

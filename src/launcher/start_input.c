/* launcher/start_input.c: raton y teclado del menu Inicio */
#include "launcher/launcher.h"

enum { EDGE = 6 };
void tile_cell(int x, int y, int *c, int *r) { /* casilla bajo el centro del mosaico que se arrastra */
  *c = CLAMP((x - L.dx + TILE / 2 - MENU_W - PAD) / (TILE + TGAP), 0, L.tcols - 1);
  *r = MAX(0, (y - L.dy + TILE / 2 - PAD) / (TILE + TGAP) + L.ttop);
}
static int hit(int x, int y, int *idx) {
  *idx = -1;
  if (pop_open()) return (*idx = pop_at(x, y)) >= 0 ? Z_POP : Z_NONE;
  if (x < RAIL_W) {
    for (int i = 0; i < R_N; i++) if (y >= rail_y(i) && y < rail_y(i) + RAIL_W) { *idx = i; return Z_RAIL; }
    return Z_NONE;
  }
  if (x < MENU_W) {
    if (y < PAD) return Z_NONE;
    if (L.grid) {
      int cw = (MENU_W - RAIL_W) / 4, c = (x - RAIL_W) / cw, k = (y - PAD) / 48 * 4 + c;
      if (c > 3 || k > 26) return Z_NONE;
      *idx = k;
      return Z_GRID;
    }
    int e = L.top + (y - PAD + L.off) / SROW;
    if (y >= PAD + start_rows() * SROW || e >= L.nent) return Z_NONE;
    *idx = e;
    return Z_LIST;
  }
  int tx, ty;
  for (int t = 0; t < L.npins; t++)
    if (tile_rect(t, &tx, &ty) && x >= tx && x < tx + TILE && y >= ty && y < ty + TILE) { *idx = t; return Z_TILE; }
  return Z_NONE;
}
static int edge_at(int x, int y) { /* 1 borde derecho (columnas de mosaicos), 2 borde de arriba (alto) */
  if (L.npins && x >= L.surf.w - EDGE) return 1;
  return !S.bar_top && y < EDGE ? 2 : 0;
}
static void scroll_to(int px) { /* pixeles desde el principio de la lista */
  px = CLAMP(px, 0, MAX(0, L.nent - start_rows()) * SROW);
  if (px == L.top * SROW + L.off) return;
  L.top = px / SROW; L.off = px % SROW;
  surf_dirty_rect(&L.surf, RAIL_W, PAD, MENU_W - RAIL_W, start_rows() * SROW);
}
static void spot_dirty(int z, int i) { /* solo la fila, el mosaico o el boton */
  int x, y;
  if (z == Z_LIST) surf_dirty_rect(&L.surf, RAIL_W, PAD + (i - L.top) * SROW - L.off, MENU_W - RAIL_W, SROW);
  else if (z == Z_RAIL) surf_dirty_rect(&L.surf, 0, rail_y(i), RAIL_W, RAIL_W);
  else if (z == Z_TILE) { if (tile_rect(i, &x, &y)) surf_dirty_rect(&L.surf, x, y, TILE, TILE); }
  else if (z != Z_NONE) surf_dirty(&L.surf);
}
static void drag_edge(int x, int y) {
  if (L.resizing == 1) {
    int n = CLAMP((x - MENU_W - PAD + TILE / 2) / (TILE + TGAP), 0, 8);
    if (n == (L.no_tiles ? 0 : L.tcols)) return;
    L.no_tiles = !n; /* sin lugar para una columna: solo la lista, y los mosaicos se guardan como estaban */
    if (n && n != L.tcols) tiles_columns(n);
  } else {
    int n = CLAMP((L.surf.h - y - START_H(0) + SROW / 2) / SROW, ROWS_MIN, ROWS_MAX); /* crece hacia arriba: la barra queda abajo */
    if (n == start_rows()) return;
    L.rows = n;
    scroll_to(L.top * SROW);
  }
  start_resize();
}
void start_motion(Surf *f, int x, int y) {
  if (L.resizing) { drag_edge(x, y); return; }
  if (L.drag >= 0) {
    L.moving |= abs(x - L.px) + abs(y - L.py) > EDGE;
    if (L.moving) { L.px = x; L.py = y; surf_dirty(f); }
    return;
  }
  int e = pop_open() ? 0 : edge_at(x, y);
  surf_cursor(f, e == 1 ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE : e == 2 ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE : 0);
  int i, z = hit(x, y, &i);
  if (z != L.hz || i != L.hi) { spot_dirty(L.hz, L.hi); spot_dirty(z, i); L.hz = z; L.hi = i; }
}
void start_leave(Surf *f) { if (L.hz != Z_POP) { spot_dirty(L.hz, L.hi); L.hz = Z_NONE; } }
static void launch(int app) { app_launch(&L.apps[app]); launcher_close(); }
void start_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  int i, z = hit(x, y, &i);
  bool right = button == BTN_RIGHT;
  if (pop_open()) { if (z == Z_POP && !right) pop_run(i); else { pop_close(); surf_dirty(f); } return; }
  if (!right && (L.resizing = edge_at(x, y))) return;
  switch (z) {
  case Z_NONE: if (L.grid && x < MENU_W) { L.grid = false; surf_dirty(f); } break;
  case Z_RAIL:
    if (right) break;
    if (i != R_SETTINGS) { pop_show(1, rail_y(i), i == R_USER ? POP_USER : POP_POWER); break; }
    launcher_close();
    open_settings(NULL);
    break;
  case Z_GRID:
    for (int e = 0; e < L.nent; e++)
      if (L.ent[e].letter == letter_grid[i]) { L.grid = false; scroll_to(e * SROW); surf_dirty(f); break; }
    break;
  case Z_LIST:
    if (L.ent[i].app < 0) { L.grid = !right; L.hz = Z_NONE; surf_dirty(f); } /* letra: cuadricula A-Z */
    else if (right) pop_show(x, y, L.ent[i].app);
    else launch(L.ent[i].app);
    break;
  case Z_TILE: /* se abre al soltar sin moverlo; arrastrado, se cambia de casilla */
    if (right) { pop_show(x, y, L.pins[i].app); break; }
    int tx, ty;
    tile_rect(i, &tx, &ty);
    L.drag = i;
    L.dx = x - tx; L.dy = y - ty;
    L.px = x; L.py = y;
    break;
  }
}
void start_release(Surf *f, int x, int y, uint32_t button) {
  int t = L.drag, c, r;
  bool moved = L.moving;
  L.drag = -1;
  L.moving = false;
  if (L.resizing) L.resizing = 0;
  else if (t < 0) return;
  else if (!moved) { launch(L.pins[t].app); return; }
  else {
    tile_cell(x, y, &c, &r);
    int o = tile_at_cell(c, r);
    if (o >= 0) { L.pins[o].c = L.pins[t].c; L.pins[o].r = L.pins[t].r; } /* ocupada: se cambian */
    L.pins[t].c = c; L.pins[t].r = r;
    surf_dirty(f);
  }
  pins_save_start();
}
void start_scroll(Surf *f, int x, int y, int px) {
  if (pop_open() || L.grid) return;
  if (x >= MENU_W) { /* mosaicos: de renglon en renglon */
    int rows = 0, fit = (f->h - 2 * PAD + TGAP) / (TILE + TGAP);
    for (int i = 0; i < L.npins; i++) rows = MAX(rows, L.pins[i].r + 1);
    L.acc += px;
    int d = L.acc / 60;
    L.acc -= d * 60;
    int was = L.ttop;
    L.ttop = CLAMP(L.ttop + d, 0, MAX(0, rows - fit));
    if (L.ttop != was) surf_dirty(f);
  } else scroll_to(L.top * SROW + L.off + px);
  start_motion(f, x, y);
}
static void move(int d) { /* a la app siguiente, saltando las letras */
  int e = L.sel + d;
  while (e >= 0 && e < L.nent && L.ent[e].app < 0) e += d;
  if (e < 0 || e >= L.nent) return;
  L.sel = e;
  L.kbd = true;
  if (e < L.top || (e == L.top && L.off)) scroll_to(e * SROW);
  else if (e >= L.top + start_rows()) scroll_to((e - start_rows() + 1) * SROW);
  surf_dirty(&L.surf);
}
/* escribir busca; flechas y Enter; Esc cierra lo de encima primero */
void start_key(uint32_t sym, const char *utf8) {
  if (pop_open()) { pop_key(sym); return; }
  switch (sym) {
  case XKB_KEY_Escape: if (L.grid) { L.grid = false; surf_dirty(&L.surf); } else launcher_close(); break;
  case XKB_KEY_Return: case XKB_KEY_KP_Enter: if (!L.grid && L.sel < L.nent) launch(L.ent[L.sel].app); break;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: case XKB_KEY_ISO_Left_Tab: move(-1); break;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: case XKB_KEY_Tab: move(1); break;
  case XKB_KEY_Page_Up: for (int k = 0; k < start_rows(); k++) move(-1); break;
  case XKB_KEY_Page_Down: for (int k = 0; k < start_rows(); k++) move(1); break;
  default: if (text_key(L.q, sizeof L.q, sym, utf8)) search_show();
  }
}

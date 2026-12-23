/* launcher/start_input.c: raton y teclado del menu Inicio */
#include "launcher/launcher.h"

void tile_cell(int x, int y, int *c, int *r) { /* casilla bajo el centro del mosaico que se arrastra */
  int cx = x - L.dx + TILE / 2 - S.menu_width - PAD, cy = y - L.dy + TILE / 2 - PAD;
  *c = CLAMP(cx / (TILE + TGAP), 0, TCOLS - 1);
  *r = MAX(0, cy / (TILE + TGAP) + L.ttop);
}
static int edge_at(int x, int y) { /* 1 borde derecho (ancho de los mosaicos), 2 borde de arriba (alto) */
  if (L.npins && x >= L.surf.w - EDGE) return 1;
  if (!S.bar_top && y < EDGE) return 2;
  return 0;
}
static void start_resize(int x, int y) {
  if (L.resizing == 1) {
    int n = CLAMP((x - S.menu_width - PAD + TILE / 2) / (TILE + TGAP), 1, 8);
    if (n == L.tcols) return;
    L.tcols = n;
    reflow_pins();
  } else {
    int n = CLAMP((L.surf.h - y - 2 * PAD + SROW / 2) / SROW, 8, 24); /* crece hacia arriba: la barra queda abajo */
    if (n == start_rows()) return;
    L.rows = n;
    L.top = CLAMP(L.top, 0, MAX(0, L.nent - start_list_rows()));
    L.off = 0;
  }
  surf_resize(&L.surf, launcher_width(), launcher_height());
  surf_dirty(&L.surf);
}
void start_motion(int x, int y) {
  if (L.resizing) { start_resize(x, y); return; }
  if (L.pressing && L.drag >= 0) {
    if (!L.moving && abs(x - L.px) + abs(y - L.py) > 6) L.moving = true;
    L.px = x; L.py = y;
    if (L.moving) surf_dirty(&L.surf);
    return;
  }
  int e = L.pop_n ? 0 : edge_at(x, y);
  surf_cursor(&L.surf, e == 1 ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE : e == 2 ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE : 0);
  int i, z = start_hit(x, y, &i);
  if (z == Z_LIST && !ent_is_app(i) && L.q[0]) z = Z_NONE;
  if (z != L.hz || i != L.hi) { L.hz = z; L.hi = i; surf_dirty(&L.surf); }
}
void start_press(int x, int y, uint32_t button) {
  int i, z = start_hit(x, y, &i);
  bool right = button == 0x111;
  if (!right && !L.pop_n && (L.resizing = edge_at(x, y))) return;
  if (L.pop_n) { if (z == Z_POP && !right) pop_act(i); else { L.pop_n = 0; surf_dirty(&L.surf); } return; }
  if (z == Z_NONE && L.grid && x < S.menu_width) { L.grid = false; surf_dirty(&L.surf); return; }
  switch (z) {
  case Z_RAIL: if (!right) rail_act(i); break;
  case Z_GRID: {
    for (int e = 0; e < L.nent; e++)
      if (L.ent[e].app < 0 && L.ent[e].letter == letter_grid[i]) { L.grid = false; L.top = CLAMP(e, 0, MAX(0, L.nent - start_list_rows())); L.off = 0; surf_dirty(&L.surf); return; }
    break;
  }
  case Z_LIST:
    if (!ent_is_app(i)) { if (!L.q[0] && !right) { L.grid = true; L.hz = Z_NONE; surf_dirty(&L.surf); } break; } /* letra: cuadricula A-Z */
    if (right) { pop_open(x, y, L.ent[i].app); break; }
    app_launch(&L.apps[L.ent[i].app]);
    launcher_close();
    break;
  case Z_TILE: /* se abre al soltar sin moverlo; arrastrado, se cambia de casilla */
    if (right) { pop_open(x, y, L.pins[i].app); break; }
    L.pressing = true; L.moving = false; L.drag = i;
    L.dx = x - (S.menu_width + PAD + L.pins[i].c * (TILE + TGAP));
    L.dy = y - (PAD + (L.pins[i].r - L.ttop) * (TILE + TGAP));
    L.px = x; L.py = y;
    break;
  }
}
void start_release(int x, int y) {
  if (L.resizing) { L.resizing = 0; save_pins(); return; }
  if (!L.pressing) return;
  int t = L.drag;
  bool moved = L.moving;
  L.pressing = L.moving = false;
  L.drag = -1;
  if (t < 0 || t >= L.npins) return;
  if (!moved) { app_launch(&L.apps[L.pins[t].app]); launcher_close(); return; }
  int c, r, o;
  tile_cell(x, y, &c, &r);
  if ((o = pin_at(c, r)) >= 0 && o != t) { L.pins[o].c = L.pins[t].c; L.pins[o].r = L.pins[t].r; } /* ocupada: se cambian */
  L.pins[t].c = c; L.pins[t].r = r;
  save_pins();
  surf_dirty(&L.surf);
}
void start_wheel(int x, int y, int dir) {
  if (L.pop_n || L.grid) return;
  if (x >= S.menu_width) { /* mosaicos */
    int rows = 0, fit = (L.surf.h - 2 * PAD + TGAP) / (TILE + TGAP);
    for (int i = 0; i < L.npins; i++) rows = MAX(rows, L.pins[i].r + 1);
    int t = CLAMP(L.ttop + dir, 0, MAX(0, rows - fit));
    if (t != L.ttop) { L.ttop = t; surf_dirty(&L.surf); }
    return;
  }
  int t = CLAMP(L.top + dir * 3, 0, MAX(0, L.nent - start_list_rows()));
  if (t != L.top) { L.top = t; L.off = 0; start_motion(x, y); surf_dirty(&L.surf); }
}
/* teclado: escribir busca; flechas y Enter; Esc cierra lo de encima primero */
bool start_key(uint32_t sym, const char *utf8) {
  if (L.q[0]) switch (sym) {
    case XKB_KEY_Home:
      search_move(-search.n);
      return true;
    case XKB_KEY_End:
      search_move(search.n);
      return true;
    case XKB_KEY_Escape:
      L.q[0] = 0;
      search_build(0);
      return true;
    case XKB_KEY_Tab:
    case XKB_KEY_ISO_Left_Tab:
      search_build((search.tab + (sym == XKB_KEY_Tab ? 1 : NTABS - 1)) % NTABS);
      return true;
    case XKB_KEY_Up:
    case XKB_KEY_KP_Up:
      search_move(-1);
      return true;
    case XKB_KEY_Down:
    case XKB_KEY_KP_Down:
      search_move(1);
      return true;
    case XKB_KEY_Page_Up:
      search_move(-search_rows());
      return true;
    case XKB_KEY_Page_Down:
      search_move(search_rows());
      return true;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
      search_open(0);
      return true;
    }
  if (L.pop_n) {
    if (sym == XKB_KEY_Escape) L.pop_n = 0;
    else if (sym == XKB_KEY_Up || sym == XKB_KEY_Down) { L.hz = Z_POP; L.hi = CLAMP((L.hz == Z_POP ? L.hi : -1) + (sym == XKB_KEY_Down ? 1 : -1), 0, L.pop_n - 1); }
    else if ((sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) && L.hz == Z_POP && L.hi >= 0) { pop_act(L.hi); return true; }
    surf_dirty(&L.surf);
    return true;
  }
  if (sym == XKB_KEY_Escape && L.grid) { L.grid = false; surf_dirty(&L.surf); return true; }
  switch (sym) {
  case XKB_KEY_Escape: launcher_close(); return true;
  case XKB_KEY_Return: case XKB_KEY_KP_Enter:
    if (ent_is_app(L.sel)) { app_launch(&L.apps[L.ent[L.sel].app]); launcher_close(); }
    return true;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: case XKB_KEY_ISO_Left_Tab: start_move(-1); return true;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: case XKB_KEY_Tab: start_move(1); return true;
  case XKB_KEY_Page_Up: for (int k = 0; k < start_list_rows(); k++) start_move(-1); return true;
  case XKB_KEY_Page_Down: for (int k = 0; k < start_list_rows(); k++) start_move(1); return true;
  }
  size_t n = strlen(L.q);
  if (sym == XKB_KEY_BackSpace) {
    if (!n) return true;
    while (n > 0 && (L.q[n - 1] & 0xc0) == 0x80) n--;
    if (n > 0) n--;
    L.q[n] = 0;
  } else if (!kb_ctrl() && utf8 && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < sizeof L.q - 1) {
    strcat(L.q, utf8);
  } else return true;
  L.grid = false;
  search_build(n ? search.tab : 0);
  surf_dirty(&L.surf);
  return true;
}

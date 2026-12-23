/* launcher/list_input.c: raton del lanzador */
#include "launcher/launcher.h"

static int list_row_at(int y) {
  int ly = list_y();
  if (y < ly) return -1;
  int r = (y - ly + L.off) / launcher_row_h();
  if ((y - ly) / launcher_row_h() >= rows_visible() || L.top + r >= L.nidx) return -1;
  return L.top + r;
}
void list_motion(Surf *f, int x, int y) {
  if (L.open && L.mode == L_SHUTDOWN) {
    L.py = y; int hit = power_hit(x, y); if (hit != power_hover) { power_hover = hit; surf_dirty(f); }
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    int hit = search_hit(x, y);
    if (search.hot != hit) {
      search.hot = hit;
      surf_dirty(f);
    }
    return;
  }
  if (L.mode == L_APPS) { start_motion(x, y); return; }
  if (L.mode == L_EMOJI) { emoji_motion(f, x, y); return; }
  int r = list_row_at(y);
  if (L.mode == L_CLIP && y < CLIP_HEAD && x > f->w - PAD - 80 && L.nclips) r = -2; /* "Clear all" */
  bool side = L.hx >= f->w - PAD - 34;
  L.hx = x;
  if (r != L.hover || (L.mode == L_CLIP && side != (x >= f->w - PAD - 34))) { L.hover = r; surf_dirty(f); }
}
void list_leave(Surf *f) {
  if (L.open && L.mode == L_SHUTDOWN) {
    power_hover = 0; surf_dirty(f);
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    search.hot = 0;
    surf_dirty(f);
    return;
  }
  if (L.mode == L_APPS) { if (L.hz != Z_POP && L.hz) { L.hz = Z_NONE; surf_dirty(f); } return; }
  if (L.mode == L_EMOJI) { emoji_leave(f); return; }
  if (L.hover >= 0) { L.hover = -1; surf_dirty(f); }
}
void list_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  if (L.open && L.mode == L_SHUTDOWN) {
    if (button != BTN_LEFT) return;
    int hit = power_hit(x, y);
    if (hit == 2) { launcher_activate(); return; }
    if (hit == 3) { launcher_close(); return; }
    if (hit >= 10) L.sel = hit - 10;
    power_list = hit == 1 && !power_list;
    power_focus = power_list ? 1 : 2;
    power_hover = 0;
    surf_dirty(f);
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    if (button == BTN_LEFT) search_press(search_hit(x, y));
    return;
  }
  if (L.mode == L_APPS) { start_press(x, y, button); return; }
  if (L.mode == L_EMOJI) { if (button == BTN_LEFT) emoji_press(f, x, y, L.q); return; }
  if (L.mode == L_CLIP && y < CLIP_HEAD && x > f->w - PAD - 80 && L.nclips && button == 0x110) { clip_clear_all(); return; }
  int r = list_row_at(y);
  if (r < 0) return;
  L.sel = r;
  L.kbd = false;
  if (L.mode == L_CLIP && (button == 0x111 || x >= f->w - PAD - 34)) { clip_menu(f, r, x, y); return; } /* "..." o clic derecho */
  if (button == 0x110) launcher_activate();
}
void list_release(Surf *f, int x, int y, uint32_t button) {
  if (L.mode == L_EMOJI) emoji_release();
  if (L.mode == L_APPS && !L.q[0]) start_release(x, y);
}
void list_scroll_px(Surf *f, int x, int y, double px) {
  if (L.open && L.mode == L_SHUTDOWN) {
    if (fabs(px) > 12) launcher_move_sel(px > 0 ? 1 : -1);
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    L.acc += px;
    int d = (int)(L.acc / 56);
    if (d) {
      L.acc -= 56 * d;
      search_move(d);
    }
    return;
  }
  if (L.mode == L_EMOJI) { /* por renglones de 40 px */
    L.acc += px;
    int d = (int)(L.acc / 20);
    if (d) { L.acc -= 20 * d; emoji_scroll(f, x, y, d); }
    return;
  }
  if (L.mode != L_APPS) { /* Win+V y apagar: igual de fino */
    int rh = launcher_row_h(), max = MAX(0, L.nidx - rows_visible()) * rh, p = CLAMP(L.top * rh + L.off + (int)lround(px), 0, max);
    if (p == L.top * rh + L.off) return;
    L.top = p / rh; L.off = p % rh;
    L.hover = list_row_at(y);
    surf_dirty(f);
    return;
  }
  if (L.pop_n || L.grid || x >= S.menu_width) { /* lo demas sigue por pasos */
    L.acc += px;
    while (fabs(L.acc) >= 10) { int d = L.acc > 0 ? 1 : -1; L.acc -= d * 10; f->scroll(f, x, y, d); }
    return;
  }
  int max = MAX(0, L.nent - start_list_rows()) * SROW, p = CLAMP(L.top * SROW + L.off + (int)lround(px), 0, max);
  if (p == L.top * SROW + L.off) return;
  L.top = p / SROW; L.off = p % SROW;
  start_motion(x, y);
  surf_dirty(f);
}
void list_scroll(Surf *f, int x, int y, int dir) {
  if (L.open && L.mode == L_SHUTDOWN) {
    launcher_move_sel(dir);
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    search_move(dir);
    return;
  }
  if (L.mode == L_APPS) { start_wheel(x, y, dir); return; }
  if (L.mode == L_EMOJI) { emoji_scroll(f, x, y, dir); return; }
  int t = CLAMP(L.top + dir * 3, 0, MAX(0, L.nidx - rows_visible()));
  if (t != L.top) { L.top = t; L.off = 0; L.hover = list_row_at(y); surf_dirty(f); }
}
void launcher_closed(Surf *f) { launcher_close(); }

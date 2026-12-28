/* pane/input.c: raton y teclado de todos los paneles */
#include "pane/pane.h"

static void slider_set(int i, int v);

static bool can_focus(Row *r) {
  return !(r->k == R_TEXT || r->k == R_SEP || r->k == R_GROUP || r->k == R_ENTRY || (r->k == R_TITLE && !r->sub[0]));
}
/* teclado como Windows: flechas/Tab recorren, Enter o espacio activan, izquierda/derecha mueven deslizadores */
static void pane_nav(uint32_t sym) {
  int n = P.n, i = P.hover;
  if (!n) return;
  if (sym == XKB_KEY_Down || sym == XKB_KEY_Tab || sym == XKB_KEY_Up || sym == XKB_KEY_ISO_Left_Tab) {
    int d = sym == XKB_KEY_Up || sym == XKB_KEY_ISO_Left_Tab || (sym == XKB_KEY_Tab && kb_shift()) ? -1 : 1;
    for (int k = 0; k < n; k++) {
      i = i < 0 ? (d > 0 ? 0 : n - 1) : (i + d + n) % n;
      if (can_focus(&P.r[i])) break;
    }
    P.hover = i;
    Row *r = &P.r[i];
    P.hpart = r->k == R_BTNS || r->k == R_TITLE || r->k == R_TILES ? 1 : 0;
    if (i < P.foot) { /* que se vea */
      int y = r->y - P.scroll;
      if (y < 0) P.scroll = r->y;
      else if (y + r->h > body_view()) P.scroll = r->y + r->h - body_view();
    }
    surf_dirty(&P.surf);
    return;
  }
  if (i < 0 || i >= n) return;
  Row *r = &P.r[i];
  if (sym == XKB_KEY_Delete && r->k == R_CARD) { pane_act(r, 2); return; }
  if (sym == XKB_KEY_Left || sym == XKB_KEY_Right) {
    int d = sym == XKB_KEY_Right ? 1 : -1;
    if (r->k == R_CAL) cal_act(r, d < 0 ? 1 : 2);
    else if (r->k == R_STEPS) { int v = CLAMP(r->val + d, 0, 2); if (v != r->val) { r->val = v; pane_act(r, 0); } }
    else if (r->k == R_SLIDER) slider_set(i, r->val + d * 5);
    else if (r->k == R_BTNS && r->sub[0]) { P.hpart = d < 0 ? 2 : 1; surf_dirty(&P.surf); }
    else if (r->k == R_TILES) { P.hpart = CLAMP(P.hpart + d, 1, 4); pane_row_dirty(i); }
    else if (r->k == R_CARD) pane_act(r, 1); /* desplegar o plegar */
    return;
  }
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter || sym == XKB_KEY_space) {
    if (r->k == R_SLIDER) pane_act(r, 1); /* Enter en el volumen: silenciar */
    else if (r->k != R_STEPS) pane_act(r, r->k == R_BTNS || r->k == R_TITLE || r->k == R_TILES ? MAX(P.hpart, 1) : 0);
  }
}
void pane_key(uint32_t sym, const char *utf8) {
  if (!P.kind) return;
  if (!P.asking[0]) { if (sym == XKB_KEY_Escape) pane_close(); else pane_nav(sym); return; }
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) { wifi_send(); return; }
  if (sym == XKB_KEY_Escape) { P.asking[0] = 0; explicit_bzero(P.pw, sizeof P.pw); pane_rebuild(); return; }
  if (text_key(P.pw, sizeof P.pw, sym, utf8)) surf_dirty(&P.surf);
}

/* ================= entrada ================= */
/* que parte de la fila: 1 = boton principal / enlace / icono, 2 = boton secundario */
static int part_at(Row *r, int x, int y) { /* y: desde el principio de la fila */
  if (r->k == R_BTNS) {
    int bx = PW - PAD - btn_w(r->text);
    if (x >= bx) return x < PW - PAD;
    if (r->sub[0] && x < bx - 8 && x >= bx - 8 - btn_w(r->sub)) return 2;
    return 0;
  }
  if (r->k == R_GROUP || r->k == R_CARD || r->k == R_TILES) return notif_part(r, x, y);
  if (r->k == R_TITLE) return r->sub[0] && x > PW - PAD - 90 ? 1 : 0;
  if (r->k == R_SLIDER) return r->icon[0] && x < slider_x0(r) - 8 ? 1 : 0;
  return 0;
}
static void slider_set(int i, int v) { /* v: el valor, en % */
  Row *r = &P.r[i];
  v = CLAMP(v, P.kind == PANE_VOL ? 0 : 1, 100);
  if (v == r->val && !(r->muted && P.kind == PANE_VOL)) return; /* al tope no se vuelve a mandar */
  r->val = v;
  if (r->muted && r->id < 3) vol_unmute[r->id] = true;
  r->muted = false;
  if (P.kind == PANE_VOL) sound_set(r->id, v);
  else set_brightness(v);
  pane_row_dirty(i);
}
static void slider_to(int i, int x) {
  Row *r = &P.r[i];
  if (r->k == R_STEPS) {
    int v = CLAMP(((x - PAD - 6) * 2 + (PW - 2 * PAD - 12) / 2) / MAX(1, PW - 2 * PAD - 12), 0, 2);
    if (v != r->val) { r->val = v; pane_row_dirty(i); }
    return;
  }
  int v = CLAMP((x - slider_x0(r)) * 100 / MAX(1, slider_w(r)), 0, 100);
  if (v != r->val) slider_set(i, v);
}
void pane_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  int i = row_at(y);
  if (i < 0) return;
  Row *r = &P.r[i];
  int part = part_at(r, x, y - row_y(i));
  switch (r->k) {
  case R_SLIDER:
    if (part) { pane_act(r, 1); return; } /* icono: silenciar */
    P.drag = i;
    slider_to(i, x);
    break;
  case R_STEPS: P.drag = i; slider_to(i, x); break;
  case R_ITEM: pane_act(r, 0); break;
  case R_ENTRY: {
    int bw = 78, ew = PW - 2 * PAD - bw - 8 - 30;
    if (x > PW - PAD - bw) pane_act(r, 1);
    else if (x > PAD + ew) pane_act(r, 2);
    break;
  }
  case R_CARD: pane_act(r, part); break;
  case R_BTNS: case R_TITLE: case R_TILES: case R_GROUP: if (part) pane_act(r, part); break;
  case R_CAL: pane_act(r, cal_part(x, y - row_y(i))); break;
  case R_CHOICE: case R_TOGGLE: case R_BUTTON: case R_HEAD: case R_LINK: pane_act(r, 0); break;
  }
}
void pane_release(Surf *f, int x, int y, uint32_t button) {
  if (P.drag < 0) return;
  Row *r = &P.r[P.drag];
  pane_row_dirty(P.drag);
  P.drag = -1;
  if (r->k == R_STEPS) pane_act(r, 0); /* el modo se cambia al soltar: un solo aviso a D-Bus */
}
void pane_motion(Surf *f, int x, int y) {
  if (P.drag >= 0) { slider_to(P.drag, x); return; }
  int i = row_at(y), part = 0;
  if (i >= 0) {
    Row *r = &P.r[i];
    part = r->k == R_CAL ? cal_part(x, y - row_y(i)) : part_at(r, x, y - row_y(i));
    int k = r->k;
    if (k == R_TEXT || k == R_SEP || k == R_ENTRY || k == R_STEPS) i = -1;
    else if ((k == R_SLIDER || k == R_BTNS || k == R_TITLE || k == R_CAL || k == R_TILES) && !part) i = -1;
  }
  if (i != P.hover || part != P.hpart) { pane_row_dirty(P.hover); pane_row_dirty(i); P.hover = i; P.hpart = part; }
}
void pane_leave(Surf *f) {
  P.drag = -1;
  pane_row_dirty(P.hover);
  P.hover = -1;
}
void pane_scroll(Surf *f, int x, int y, int dir) { /* por pasos: calendario y sliders. La lista, en pane_scroll_px */
  int i = row_at(y);
  if (i >= 0 && P.r[i].k == R_CAL) { P.cal += dir > 0 ? 1 : -1; surf_dirty(f); return; } /* rueda: otro mes */
  if (i >= 0 && P.r[i].k == R_SLIDER) slider_set(i, P.r[i].val - dir * 5); /* rueda sobre un slider */
}
void pane_scroll_px(Surf *f, int x, int y, int px) {
  int i = row_at(y);
  if (i >= 0 && (P.r[i].k == R_CAL || P.r[i].k == R_SLIDER)) return;
  int s = CLAMP(P.scroll + px, 0, MAX(0, P.body_h - body_view()));
  if (s != P.scroll) { P.scroll = s; surf_dirty_rect(f, 0, 0, PW, body_view() + 1); } /* 1: la raya del pie */
}

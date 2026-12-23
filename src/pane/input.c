/* pane/input.c: raton y teclado de todos los paneles */
#include "pane/pane.h"

static void slider_to(int i, int x);

static bool can_focus(Row *r) {
  return !(r->k == R_TEXT || r->k == R_SEP || r->k == R_ENTRY || (r->k == R_TITLE && !r->sub[0]));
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
    P.hpart = r->k == R_BTNS || r->k == R_TITLE ? 1 : 0;
    { /* que se vea */
      int y = r->y - P.scroll;
      if (y < 0) P.scroll = r->y;
      else if (y + r->h > body_view()) P.scroll = r->y + r->h - body_view();
    }
    surf_dirty(&P.surf);
    return;
  }
  if (i < 0 || i >= n) return;
  Row *r = &P.r[i];
  if (sym == XKB_KEY_Left || sym == XKB_KEY_Right) {
    int d = sym == XKB_KEY_Right ? 1 : -1;
    if (r->k == R_CAL) cal_act(r, d < 0 ? 1 : 2);
    else if (r->k == R_STEPS) { int v = CLAMP(r->val + d, 0, 2); if (v != r->val) { r->val = v; pane_act(r, 0); } }
    else if (r->k == R_SLIDER) slider_to(i, slider_x0(r) + slider_w(r) * CLAMP(r->val + d * 5, 0, 100) / 100 + (d > 0));
    else if (r->k == R_BTNS && r->sub[0]) { P.hpart = d < 0 ? 2 : 1; surf_dirty(&P.surf); }
    return;
  }
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter || sym == XKB_KEY_space) {
    if (r->k == R_SLIDER) pane_act(r, 1); /* Enter en el volumen: silenciar */
    else if (r->k != R_STEPS) pane_act(r, r->k == R_BTNS || r->k == R_TITLE ? MAX(P.hpart, 1) : 0);
  }
}
void pane_key(uint32_t sym, const char *utf8) {
  if (!P.open) return;
  if (!P.asking[0]) { if (sym == XKB_KEY_Escape) pane_close(); else pane_nav(sym); return; }
  size_t n = strlen(P.pw);
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) { wifi_send(); return; }
  if (sym == XKB_KEY_Escape) { P.asking[0] = 0; explicit_bzero(P.pw, sizeof P.pw); wifi_kb_off(); pane_rebuild(); return; }
  if (sym == XKB_KEY_BackSpace) {
    while (n > 0 && (P.pw[n - 1] & 0xc0) == 0x80) n--; /* borrar el caracter completo */
    if (n > 0) n--;
    P.pw[n] = 0;
  } else if (utf8 && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < sizeof P.pw - 1) {
    strcat(P.pw, utf8);
  } else return;
  surf_dirty(&P.surf);
}

/* ================= entrada ================= */
/* que parte de la fila: 1 = boton principal / enlace / icono, 2 = boton secundario */
static int part_at(Row *r, int x) {
  if (r->k == R_BTNS) {
    int bw = MAX(96, (int)strlen(r->text) * 7 + 28), bx = PW - PAD - bw; /* aprox. al ancho dibujado */
    if (x >= bx) return 1;
    if (r->sub[0] && x >= bx - 8 - MAX(96, (int)strlen(r->sub) * 7 + 28)) return 2;
    return 0;
  }
  if (r->k == R_TITLE) return r->sub[0] && x > PW - PAD - 90 ? 1 : 0;
  if (r->k == R_SLIDER) return r->icon[0] && x < PAD + 24 ? 1 : 0;
  return 0;
}
static void slider_to(int i, int x) {
  Row *r = &P.r[i];
  if (r->k == R_STEPS) {
    int v = CLAMP(((x - PAD - 6) * 2 + (PW - 2 * PAD - 12) / 2) / MAX(1, PW - 2 * PAD - 12), 0, 2);
    if (v != r->val) { r->val = v; surf_dirty(&P.surf); }
    return;
  }
  int v = CLAMP((x - slider_x0(r)) * 100 / MAX(1, slider_w(r)), P.kind == PANE_VOL ? 0 : 1, 100);
  if (v == r->val) return;
  r->val = v;
  if (r->muted && r->id < 3) vol_unmute[r->id] = true;
  r->muted = false;
  if (P.kind == PANE_VOL) sound_set(r->id, v);
  else set_brightness(v);
  surf_dirty(&P.surf);
}
void pane_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  int i = row_at(x, y);
  if (i < 0) return;
  Row *r = &P.r[i];
  int part = part_at(r, x);
  switch (r->k) {
  case R_SLIDER:
    if (part) { pane_act(r, 1); return; } /* icono: silenciar */
    P.drag = i;
    slider_to(i, x);
    break;
  case R_STEPS: P.drag = i; slider_to(i, x); break;
  case R_ITEM: pane_act(r, r->trash && x > PW - PAD - 28 ? 1 : 0); break;
  case R_ENTRY: {
    int bw = 78, ew = PW - 2 * PAD - bw - 8 - 30;
    if (x > PW - PAD - bw) pane_act(r, 1);
    else if (x > PAD + ew) pane_act(r, 2);
    break;
  }
  case R_BTNS: case R_TITLE: if (part) pane_act(r, part); break;
  case R_CAL: pane_act(r, cal_part(x, y - row_y(i))); break;
  case R_CHOICE: case R_TOGGLE: case R_BUTTON: case R_HEAD: case R_LINK: pane_act(r, 0); break;
  }
}
void pane_release(Surf *f, int x, int y, uint32_t button) {
  if (P.drag < 0) return;
  Row *r = &P.r[P.drag];
  P.drag = -1;
  if (r->k == R_STEPS) { pane_act(r, 0); return; } /* el modo se cambia al soltar: un solo aviso a D-Bus */
  if (P.kind == PANE_VOL) bar_refresh_volume();
  surf_dirty(f);
}
void pane_motion(Surf *f, int x, int y) {
  if (P.drag >= 0) { slider_to(P.drag, x); return; }
  int i = row_at(x, y), part = 0;
  if (i >= 0) {
    Row *r = &P.r[i];
    part = r->k == R_CAL ? cal_part(x, y - row_y(i)) : part_at(r, x);
    int k = r->k;
    if (k == R_TEXT || k == R_SEP || k == R_ENTRY || k == R_STEPS) i = -1;
    else if ((k == R_SLIDER || k == R_BTNS || k == R_TITLE || k == R_CAL) && !part) i = -1;
  }
  if (i != P.hover || part != P.hpart) { P.hover = i; P.hpart = part; surf_dirty(f); }
}
void pane_leave(Surf *f) {
  P.drag = -1;
  if (P.hover >= 0) { P.hover = -1; surf_dirty(f); }
}
void pane_scroll(Surf *f, int x, int y, int dir) {
  int i = row_at(x, y);
  if (i >= 0 && P.r[i].k == R_CAL) { P.cal += dir > 0 ? 1 : -1; surf_dirty(f); return; } /* rueda: otro mes */
  if (i >= 0 && P.r[i].k == R_SLIDER) { /* rueda sobre un slider: cambia el valor */
    Row *r = &P.r[i];
    r->val = CLAMP(r->val - dir * 5, P.kind == PANE_VOL ? 0 : 1, 100);
    if (P.kind == PANE_VOL) { if (r->muted && r->id < 3) vol_unmute[r->id] = true; r->muted = false; sound_set(r->id, r->val); }
    else set_brightness(r->val);
    surf_dirty(f);
    return;
  }
  int max = MAX(0, content_h() - body_view());
  int s = CLAMP(P.scroll + dir * 44, 0, max);
  if (s != P.scroll) { P.scroll = s; surf_dirty(f); }
}
void pane_scroll_px(Surf *f, int x, int y, double px) { /* fino, salvo sliders y calendario (por pasos) */
  static double acc;
  int i = row_at(x, y);
  if (i >= 0 && (P.r[i].k == R_CAL || P.r[i].k == R_SLIDER)) {
    acc += px;
    while (fabs(acc) >= 10) { int d = acc > 0 ? 1 : -1; acc -= d * 10; pane_scroll(f, x, y, d); }
    return;
  }
  int s = CLAMP(P.scroll + (int)lround(px), 0, MAX(0, content_h() - body_view()));
  if (s != P.scroll) { P.scroll = s; surf_dirty(f); }
}

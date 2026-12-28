/* pane/paint.c: dibujo de todos los paneles (cada tipo de fila R_*) */
#include "pane/pane.h"

static void draw_switch(Ctx *c, int x, int y, bool on) {
  if (on) {
    fill_round(c, x, y, 38, 20, 10, C_ACCENT);
    fill_round(c, x + 23, y + 5, 10, 10, 5, C_FG);
  } else {
    fill_round(c, x, y, 38, 20, 10, C_FG);  /* apagado: contorno claro, como Windows 10 */
    fill_round(c, x + 2, y + 2, 34, 16, 8, C_BG);
    fill_round(c, x + 5, y + 5, 10, 10, 5, C_FG);
  }
}
/* en el de sonido, las medidas de Windows 10 */
int slider_x0(Row *r) { return P.kind == PANE_VOL ? 65 : PAD + (r->icon[0] ? 30 : 2); }
int slider_w(Row *r) { return P.kind == PANE_VOL ? 232 : PW - PAD - VAL_W - 4 - slider_x0(r); }

static void paint_title(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, w = PW - 2 * PAD;
  if (P.kind == PANE_PROJ) { text_draw(c, F_BOLD, PAD, y, 32, w, C_FG, r->text); return; }
  int tx = PAD;
  if (P.kind == PANE_BAT && r->icon[0]) { /* porcentaje grande, como en Windows 10 */
    draw_icon(c, r->icon, PAD, y + 4, 40);
    text_px(c, 30, true, PAD + 50, y, h, C_FG, r->text);
    return;
  }
  if (r->icon[0]) { draw_icon(c, r->icon, PAD, y + (h - 20) / 2, 20); tx += 28; }
  if (P.kind == PANE_CAL && r == P.r)
    cal_clock(c, y);
  else
    text_draw(c, F_BOLD, tx, y, h, w - (tx - PAD) - 70, C_FG, r->text);
  if (r->sub[0]) { /* enlace a la derecha ("Clear all") */
    int lw = text_width(c, F_NORMAL, r->sub);
    text_draw(c, F_NORMAL, PW - PAD - lw, y, h, lw, hot ? C_FG : C_LINK, r->sub);
  }
}
/* texto gris o enlace */
static void paint_text(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, left = P.kind == PANE_CAL || P.kind == PANE_LANG ? 24 : PAD;
  if (P.kind == PANE_NOTIF) { /* enlaces a la derecha; "No new notifications", al centro */
    int tw = text_width(c, F_NORMAL, r->text);
    if (r->k == R_TEXT) text_draw(c, F_NORMAL, (PW - tw) / 2, y, h, 0, C_DIM, r->text);
    else text_draw(c, F_NORMAL, PW - 16 - tw, y, r->id == 1 ? 28 : 38, 0, hot ? C_FG : C_LINK, r->text);
    return;
  }
  if (P.kind == PANE_CAL) { text_px(c, 14, false, left, y, h, hot ? C_FG : C_LINK, r->text); return; }
  text_draw(c, F_NORMAL, left, y, h, PW - 2 * left, r->k == R_TEXT ? C_DIM : hot ? C_FG : C_LINK, r->text);
}
/* dispositivo de sonido: clic despliega la lista, con flecha como en Windows 10 */
static void paint_head(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, w = PW - 2 * PAD;
  if (hot) fill(c, PAD - 6, y + 2, w + 12, h - 4, C_HOVER);
  if (text_px_width(c, 15, r->text) <= w - 24) text_px(c, 15, false, PAD, y, h, C_FG, r->text);
  else text_draw(c, F_NORMAL, PAD, y, h, w - 24, C_FG, r->text); /* no cabe: letra normal, que si se corta con "…" */
  for (int k = 0; k < 5; k++) { /* flecha de 9 px: hacia arriba desplegado, hacia abajo plegado */
    int yy = y + h / 2 + (r->on ? 2 - k : k - 2);
    fill(c, PW - PAD - 10 + k, yy, 1, 1, C_FG);
    fill(c, PW - PAD - 2 - k, yy, 1, 1, C_FG);
  }
}
/* botones a la derecha: el principal con color */
static void paint_btns(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, bw = btn_w(r->text), bx = PW - PAD - bw;
  fill(c, bx, y + 4, bw, h - 8, hot && P.hpart == 1 ? C_ACCENT_HI : C_ACCENT);
  text_draw(c, F_NORMAL, bx + (bw - text_width(c, F_NORMAL, r->text)) / 2, y + 4, h - 8, bw, C_FG, r->text);
  if (r->sub[0]) {
    int sw = btn_w(r->sub), sx = bx - 8 - sw;
    fill(c, sx, y + 4, sw, h - 8, hot && P.hpart == 2 ? C_BTN_HOT : C_BTN);
    text_draw(c, F_NORMAL, sx + (sw - text_width(c, F_NORMAL, r->sub)) / 2, y + 4, h - 8, sw, C_FG, r->sub);
  }
}
/* modo de energia: 3 paradas, como el deslizador de Windows 10 */
static void paint_steps(Ctx *c, Row *r, int y, bool hot) {
  int w = PW - 2 * PAD, x0 = PAD + 6, sw = PW - 2 * PAD - 12, cy = y + 14, fx = x0 + sw * r->val / 2;
  fill(c, x0, cy - 1, sw, 2, C_LINE);
  fill(c, x0, cy - 1, fx - x0, 2, C_ACCENT);
  for (int k = 0; k < 3; k++) fill(c, x0 + sw * k / 2 - (k == 2), cy + 6, 1, 5, C_LINE);
  fill_round(c, fx - 4, cy - 12, 8, 24, 4, r - P.r == P.drag ? C_FG : C_ACCENT);
  text_draw(c, F_NORMAL, PAD, y + 28, 20, w / 2, C_DIM, "Best battery life");
  int lw = text_width(c, F_NORMAL, "Best performance");
  text_draw(c, F_NORMAL, PW - PAD - lw, y + 28, 20, lw, C_DIM, "Best performance");
}
static void paint_cal(Ctx *c, Row *r, int y, bool hot) { cal_paint(c, y); }
static void paint_sep(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, w = PW - 2 * PAD;
  if (P.kind == PANE_CAL) fill(c, 1, y + h / 2, PW - 2, 1, C_BORDER);
  else fill(c, PAD, y + h / 2, w, 1, C_BORDER);
}
static void paint_toggle(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, w = PW - 2 * PAD;
  if (hot) fill(c, PAD - 6, y + 2, w + 12, h - 4, C_HOVER);
  if (r == P.r) text_px(c, 18, false, PAD, y, h, C_FG, r->text); /* titulo del panel (Wi-Fi, Bluetooth) */
  else text_draw(c, F_NORMAL, PAD, y, h, w - 50, C_FG, r->text);
  draw_switch(c, PW - PAD - 38, y + (h - 20) / 2, r->on);
}
static void paint_slider(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, x0 = slider_x0(r), sw = slider_w(r), cy = y + h / 2, fx = x0 + sw * CLAMP(r->val, 0, 100) / 100;
  if (r->icon[0]) {
    int px = P.kind == PANE_VOL ? 24 : 18, ix = P.kind == PANE_VOL ? 23 : PAD;
    if (hot && P.drag < 0) fill(c, ix - 4, cy - px / 2 - 4, px + 8, px + 8, C_HOVER);
    draw_icon(c, r->icon, ix, cy - px / 2, px);
  }
  fill(c, x0, cy - 1, sw, 2, C_LINE);                       /* deslizador de Windows 10 */
  if (!r->muted) fill(c, x0, cy - 1, fx - x0, 2, C_ACCENT);
  fill_round(c, fx - 4, cy - 12, 8, 24, 4, r->muted ? C_LINE : r - P.r == P.drag ? C_FG : C_ACCENT);
  char t[16];
  if (P.kind == PANE_VOL && !r->muted) { /* solo el numero, grande */
    snprintf(t, sizeof t, "%d", r->val);
    text_px(c, 24, false, 327 - text_px_width(c, 24, t) / 2, y, h, C_FG, t);
    return;
  }
  snprintf(t, sizeof t, r->muted ? "Muted" : "%d%%", r->val);
  text_draw(c, F_NORMAL, PW - PAD - VAL_W + 6, y, h, VAL_W, r->muted ? C_DIM : C_FG, t);
}
static void paint_choice(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, w = PW - 2 * PAD;
  if (hot) fill(c, PAD - 6, y + 2, w + 12, h - 4, C_HOVER);
  if (r->on) fill(c, PAD - 6, y + 10, 3, h - 20, C_ACCENT);
  if (r->sub[0]) {
    text_draw(c, r->on ? F_BOLD : F_NORMAL, PAD + 4, y + 4, 20, w - 4, C_FG, r->text);
    text_draw(c, F_NORMAL, PAD + 4, y + 22, 18, w - 4, C_DIM, r->sub);
  } else text_draw(c, r->on ? F_BOLD : F_NORMAL, PAD + 4, y, h, w - 4, C_FG, r->text);
}
/* Idioma y Proyectar: filas altas, de lado a lado y con el color de acento la elegida */
static void paint_wide_item(Ctx *c, Row *r, int y, bool hot) {
  if (r->on || (hot && !r->off)) fill(c, 1, y, PW - 2, r->h, r->on ? C_ACCENT : C_HOVER);
  if (P.kind == PANE_LANG) {
    text_draw(c, F_NORMAL, 20, y, r->h, 48, C_FG, r->icon);
    text_draw(c, F_NORMAL, 78, y + 9, 23, PW - 90, C_FG, r->text);
    text_draw(c, F_NORMAL, 78, y + 32, 23, PW - 90, r->on ? C_FG : C_DIM, r->sub);
    return;
  }
  uint32_t col = r->off && !r->on ? C_DIM : C_FG;
  proj_glyph(c, PAD + 4, y + r->h / 2 - 9, r->id - 1, col, r->on ? C_ACCENT : hot && !r->off ? C_HOVER : C_BG);
  text_px(c, 15, false, 82, y, r->h, col, r->text);
}
static void paint_item(Ctx *c, Row *r, int y, bool hot) {
  if (P.kind == PANE_LANG || P.kind == PANE_PROJ) { paint_wide_item(c, r, y, hot); return; }
  int h = r->h, w = PW - 2 * PAD;
  if (hot && !r->off) fill(c, PAD - 6, y + 2, w + 12, h - 4, C_HOVER);
  if (r->on) fill(c, PAD - 6, y + 10, 3, h - 20, C_ACCENT);
  int ix = r->icon[0] ? 32 : 4, tw = w - ix;
  if (r->icon[0]) draw_icon(c, r->icon, PAD + 2, y + (h - 20) / 2, 20);
  if (!r->sub[0]) text_draw(c, F_NORMAL, PAD + ix, y, h, tw, r->off ? C_DIM : C_FG, r->text);
  else {
    text_draw(c, F_NORMAL, PAD + ix, y + 4, 20, tw, C_FG, r->text);
    text_draw(c, F_NORMAL, PAD + ix, y + 22, 18, tw, C_DIM, r->sub);
  }
}
static void paint_button(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, bw = text_width(c, F_NORMAL, r->text) + 32, bx = (PW - bw) / 2;
  fill(c, bx, y + 5, bw, h - 10, hot ? C_BTN_HOT : C_BTN);
  text_draw(c, F_NORMAL, bx + 16, y + 5, h - 10, bw - 32, C_FG, r->text);
}
/* contrasena del Wi-Fi: caja, ojo y Connect */
static void paint_entry(Ctx *c, Row *r, int y, bool hot) {
  int h = r->h, w = PW - 2 * PAD, bw = 78, ew = w - bw - 8 - 30;
  fill(c, PAD, y + 6, ew, h - 12, C_ACCENT);
  fill(c, PAD + 1, y + 7, ew - 2, h - 14, C_BTN);
  char shown[160];
  if (P.show_pw) snprintf(shown, sizeof shown, "%s", P.pw);
  else {
    size_t n = 0;
    for (const char *s = P.pw; *s && n + 4 < sizeof shown; s++) if ((*s & 0xc0) != 0x80) { memcpy(shown + n, "\xe2\x80\xa2", 3); n += 3; }
    shown[n] = 0;
  }
  int tx = PAD + 10, tw = text_draw(c, F_NORMAL, tx, y + 6, h - 12, ew - 24, *P.pw ? C_FG : C_DIM, *P.pw ? shown : "Password");
  if (*P.pw) fill(c, MIN(tx + tw + 1, PAD + ew - 8), y + 14, 1, h - 28, C_FG);
  else fill(c, tx, y + 14, 1, h - 28, C_FG);
  draw_icon(c, P.show_pw ? "view-conceal-symbolic" : "view-reveal-symbolic", PAD + ew + 6, y + (h - 18) / 2, 18);
  fill(c, PW - PAD - bw, y + 6, bw, h - 12, C_ACCENT);
  text_draw(c, F_NORMAL, PW - PAD - bw + 10, y + 6, h - 12, bw - 20, C_FG, "Connect");
}
static void (*const PAINT[])(Ctx *c, Row *r, int y, bool hot) = {
  [R_TITLE] = paint_title, [R_TEXT] = paint_text, [R_LINK] = paint_text, [R_HEAD] = paint_head, [R_BTNS] = paint_btns, [R_STEPS] = paint_steps,
  [R_CAL] = paint_cal, [R_SEP] = paint_sep, [R_TOGGLE] = paint_toggle, [R_SLIDER] = paint_slider, [R_CHOICE] = paint_choice, [R_ITEM] = paint_item,
  [R_BUTTON] = paint_button, [R_ENTRY] = paint_entry, [R_GROUP] = paint_group, [R_CARD] = paint_card, [R_TILES] = paint_tiles,
};
void pane_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, C_BG);
  for (int i = 0; i < P.n; i++) {
    if (i == P.foot) { /* tapa lo que quedo a medias, con una raya si hay mas abajo */
      fill(c, 0, body_view(), f->w, P.foot_h, C_BG);
      if (P.body_h - P.scroll > body_view()) fill(c, 0, body_view(), f->w, 1, C_BORDER);
    }
    int y = row_y(i);
    if (y + P.r[i].h >= 0 && y <= f->h && row_seen(c, y, P.r[i].h)) PAINT[P.r[i].k](c, &P.r[i], y, i == P.hover);
  }
  frame(c, 0, S.bar_top ? -1 : 0, f->w, f->h + 1, C_BORDER); /* sin raya en el lado que toca la barra */
}

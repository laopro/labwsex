/* launcher/clip_list.c: ventana de Win+V: dibujo, raton y teclado (los datos, en clips.c) */
#include "launcher/launcher.h"

enum { W = 380, HEAD = 44, ROW = 76, CARD = ROW - 6, DOTS = 34 }; /* tarjetas como las de Windows 10; DOTS: donde responde el "..." */

/* hasta 2 renglones que caben en w (corta por palabras; el segundo termina en "…" si no cabe) */
static void text2(Ctx *c, int x, int y, int w, uint32_t col, const char *t) {
  char buf[512];
  snprintf(buf, sizeof buf, "%s", t ? t : "");
  for (char *q = buf; *q; q++) if (*q == '\n' || *q == '\t') *q = ' ';
  size_t n = strlen(buf), cut = n;
  if (text_width(c, F_NORMAL, buf) > w) {
    for (cut = n; cut > 1; cut--) { char k = buf[cut]; buf[cut] = 0; int tw = text_width(c, F_NORMAL, buf); buf[cut] = k; if (tw <= w) break; }
    size_t sp = cut; while (sp > cut / 2 && buf[sp] != ' ') sp--; /* cortar en un espacio si hay uno cerca */
    if (buf[sp] == ' ') cut = sp;
  }
  char a = buf[cut]; buf[cut] = 0;
  text_draw(c, F_NORMAL, x, y, 20, w, col, buf);
  buf[cut] = a;
  const char *rest = buf + cut; while (*rest == ' ') rest++;
  if (*rest) text_draw(c, F_NORMAL, x, y + 20, 20, w, col, rest); /* text_draw ya pone "…" si no cabe */
}
static void draw_fit(Ctx *c, pixman_image_t *img, int x, int y, int bw, int bh) { /* imagen entera dentro de bw x bh, sin deformar */
  int iw = pixman_image_get_width(img), ih = pixman_image_get_height(img), S = c->s;
  if (iw <= 0 || ih <= 0) return;
  double k = MIN(1.0, MIN((double)bw * S / iw, (double)bh * S / ih));
  int dw = (int)(iw * k), dh = (int)(ih * k);
  pixman_transform_t t;
  pixman_transform_init_scale(&t, pixman_double_to_fixed(1 / k), pixman_double_to_fixed(1 / k));
  pixman_image_set_transform(img, &t);
  pixman_image_set_filter(img, PIXMAN_FILTER_BILINEAR, NULL, 0);
  pixman_image_composite32(PIXMAN_OP_OVER, img, NULL, c->img, 0, 0, 0, 0, x * S, y * S + (bh * S - dh) / 2, dw, dh);
  pixman_image_set_transform(img, NULL);
}
static int rows(void) { return MAX(3, S.clip_rows * 2 / 3); }
static void paint(Surf *f, Ctx *c) { /* titulo, "Clear all" y una tarjeta por elemento */
  fill(c, 0, 0, f->w, f->h, C_BG);
  frame(c, 0, 0, f->w, f->h, C_BORDER);
  int w = f->w - 2 * PAD;
  if (L.q[0]) { draw_icon(c, "system-search-symbolic", PAD + 2, (HEAD - 16) / 2, 16); text_draw(c, F_NORMAL, PAD + 26, 0, HEAD, w - 110, C_FG, L.q); }
  else text_draw(c, F_BOLD, PAD + 2, 0, HEAD, w - 100, C_FG, "Clipboard");
  if (L.nclips) {
    int cw = text_width(c, F_NORMAL, "Clear all");
    text_draw(c, F_NORMAL, f->w - PAD - cw - 2, 0, HEAD, cw + 4, L.hover == -2 ? C_FG : C_LINK, "Clear all");
  }
  if (!L.nidx) {
    if (clip_loading) return; /* aun no llega la lista */
    text_draw(c, F_NORMAL, PAD + 2, HEAD, 30, w, C_FG, L.nclips ? "No matches" : "Nothing here");
    if (!L.nclips) text_draw(c, F_NORMAL, PAD + 2, HEAD + 26, 20, w, C_DIM, "Things you copy will show up here.");
    return;
  }
  pixman_box32_t all = clip_to(c, 0, HEAD, f->w, rows() * ROW);
  for (int r = 0; r <= rows() && L.top + r < L.nidx; r++) {
    int i = L.top + r, y = HEAD + r * ROW - L.off;
    bool sel = i == L.sel, hot = i == L.hover;
    Clip *k = &L.clips[L.idx[i]];
    fill(c, PAD, y, w, CARD, hot || sel ? C_HOVER : C_BTN);
    if (sel && L.kbd) { frame(c, PAD, y, w, CARD, C_FG); frame(c, PAD + 1, y + 1, w - 2, CARD - 2, C_FG); } /* con el teclado: marco blanco */
    int tx = PAD + 12, tw = w - 12 - 40;
    if (k->image) {
      clip_thumb(k, 320 * c->s);
      if (k->thumb) draw_fit(c, k->thumb, tx, y + 7, tw, CARD - 14);
      else draw_icon(c, "image-x-generic", tx, y + (CARD - 24) / 2, 24);
    } else text2(c, tx, y + (CARD - 40) / 2, tw, C_FG, k->text);
    /* "..." arriba a la derecha (menu) y el alfiler si esta anclado */
    if (hot && L.hx >= PAD + w - DOTS) fill(c, PAD + w - DOTS, y + 4, 30, 24, C_BORDER);
    text_draw(c, F_BOLD, PAD + w - 28, y + 4, 24, 24, C_FG, "···");
    if (k->pin) draw_icon(c, "pin-symbolic", PAD + w - 26, y + CARD - 24, 16);
  }
  clip_set(c, all);
  scrollbar(c, f->w - PAD + 3, HEAD, rows() * ROW, L.top * ROW + L.off, L.nidx * ROW);
}

/* ---------- raton y teclado ---------- */
static int row_at(int y) {
  int r = (y - HEAD + L.off) / ROW;
  return y < HEAD || y >= HEAD + rows() * ROW || L.top + r >= L.nidx ? -1 : L.top + r;
}
static void row_dirty(int r) { /* -2: "Clear all" */
  if (r != -1) surf_dirty_rect(&L.surf, 0, r < 0 ? 0 : HEAD + (r - L.top) * ROW - L.off, L.surf.w, r < 0 ? HEAD : ROW);
}
static bool on_clear(Surf *f, int x, int y) { return y < HEAD && x > f->w - PAD - 80 && L.nclips; }
static bool on_dots(Surf *f, int x) { return x >= f->w - PAD - DOTS; }
static void motion(Surf *f, int x, int y) {
  int r = on_clear(f, x, y) ? -2 : row_at(y);
  if (r != L.hover || on_dots(f, L.hx) != on_dots(f, x)) { row_dirty(L.hover); row_dirty(r); }
  L.hx = x;
  L.hover = r;
}
static void leave(Surf *f) { row_dirty(L.hover); L.hover = -1; }
static void use(void) {
  if (L.sel >= L.nidx) return;
  clip_use(&L.clips[L.idx[L.sel]]);
  launcher_close();
}
static void press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  if (on_clear(f, x, y) && button == BTN_LEFT) { clip_clear_all(); return; }
  int r = row_at(y);
  if (r < 0) return;
  L.sel = r;
  L.kbd = false;
  if (button == BTN_RIGHT || on_dots(f, x)) clip_menu(f, r, x, y);
  else if (button == BTN_LEFT) use();
}
static void scroll_px(Surf *f, int x, int y, int px) {
  int at = L.top * ROW + L.off, p = CLAMP(at + px, 0, MAX(0, L.nidx - rows()) * ROW);
  if (p == at) return;
  L.top = p / ROW; L.off = p % ROW;
  L.hover = row_at(y);
  surf_dirty_rect(f, 0, HEAD, f->w, rows() * ROW);
}
static void show_sel(void) {
  L.sel = CLAMP(L.sel, 0, MAX(0, L.nidx - 1));
  if (L.sel < L.top) L.top = L.sel;
  if (L.sel >= L.top + rows()) L.top = L.sel - rows() + 1;
  L.top = CLAMP(L.top, 0, MAX(0, L.nidx - rows()));
  L.off = 0;
  surf_dirty(&L.surf);
}
void clips_filter(void) { /* cambio la lista o lo escrito */
  free(L.idx);
  L.idx = malloc(MAX(1, L.nclips) * sizeof *L.idx);
  L.nidx = 0;
  for (int i = 0; L.idx && i < L.nclips; i++) if (!L.q[0] || strcasestr(L.clips[i].text, L.q)) L.idx[L.nidx++] = i;
  show_sel();
}
static void key(uint32_t sym, const char *utf8) {
  Clip *k = L.nidx ? &L.clips[L.idx[L.sel]] : NULL;
  int d = 0;
  switch (sym) {
  case XKB_KEY_Escape: launcher_close(); return;
  case XKB_KEY_Return: case XKB_KEY_KP_Enter: use(); return;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: case XKB_KEY_ISO_Left_Tab: d = -1; break;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: case XKB_KEY_Tab: d = 1; break;
  case XKB_KEY_Page_Up: d = -rows(); break;
  case XKB_KEY_Page_Down: d = rows(); break;
  case XKB_KEY_Home: d = -L.nidx; break;
  case XKB_KEY_End: d = L.nidx; break;
  case XKB_KEY_Delete: case XKB_KEY_KP_Delete:
    if (kb_ctrl() && kb_shift()) clip_clear_all(); else if (k) clip_delete(k);
    return;
  case XKB_KEY_p: case XKB_KEY_P: if (kb_ctrl()) { if (k) clip_pin(k); return; } break;
  }
  if (d) { L.kbd = true; L.sel += d; show_sel(); return; }
  if (!text_key(L.q, sizeof L.q, sym, utf8)) return; /* como Windows 10, sin caja de busqueda; pero escribir filtra */
  L.sel = 0;
  clips_filter();
}
void clips_open(int *w, int *h) {
  L.hover = -1;
  L.hx = 0;
  L.key = key;
  L.surf.paint = paint; L.surf.motion = motion; L.surf.leave = leave; L.surf.press = press; L.surf.scroll_px = scroll_px;
  clips_load();
  *w = W; *h = HEAD + rows() * ROW + PAD;
}

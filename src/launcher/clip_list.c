/* launcher/clip_list.c: ventana de Win+V: dibujo, raton y teclado (los datos, en clips.c) */
#include "launcher/launcher.h"

enum { W = 292, EDGE = 16, HEAD = 44, ROW = 76, ROWS = 5, CARD = ROW - 8, DOTS = 34 }; /* tarjetas como las de Windows 10; DOTS: donde responde el "..." */

/* hasta 2 renglones que caben en w (corta por palabras; el segundo termina en "…" si no cabe) */
static void text2(Ctx *c, int x, int y, int w, uint32_t col, const char *t) {
  char buf[512];
  snprintf(buf, sizeof buf, "%s", t ? t : "");
  for (char *q = buf; *q; q++) if (*q == '\n' || *q == '\t') *q = ' ';
  size_t cut = text_fit(c, F_NORMAL, buf, w);
  if (buf[cut]) {
    size_t sp = cut; while (sp > cut / 2 && buf[sp] != ' ') sp--; /* cortar en un espacio si hay uno cerca */
    if (buf[sp] == ' ') cut = sp;
  }
  char a = buf[cut]; buf[cut] = 0;
  text_draw(c, F_NORMAL, x, y, 20, w, col, buf);
  buf[cut] = a;
  const char *rest = buf + cut; while (*rest == ' ') rest++;
  if (*rest) text_draw(c, F_NORMAL, x, y + 20, 20, w, col, rest); /* text_draw ya pone "…" si no cabe */
}
static void draw_thumb(Ctx *c, pixman_image_t *img, int x, int y, int h) { /* ya viene del tamano justo */
  int ih = pixman_image_get_height(img), S = c->s;
  pixman_image_composite32(PIXMAN_OP_OVER, img, NULL, c->img, 0, 0, 0, 0, x * S, y * S + (h * S - ih) / 2, pixman_image_get_width(img), ih);
}
static void paint(Surf *f, Ctx *c) { /* titulo, "Clear all" y una tarjeta por elemento */
  fill(c, 0, 0, f->w, f->h, C_BG);
  int w = f->w - 2 * EDGE;
  if (L.q[0]) { draw_icon(c, "system-search-symbolic", EDGE + 2, (HEAD - 16) / 2, 16); text_draw(c, F_NORMAL, EDGE + 26, 0, HEAD, w - 110, C_FG, L.q); }
  else text_px(c, 15, false, EDGE, 0, HEAD, C_DIM, "Clipboard");
  if (L.nclips) {
    int cw = text_width(c, F_NORMAL, "Clear all");
    text_draw(c, F_NORMAL, f->w - EDGE - cw - 2, 0, HEAD, cw + 4, L.hover == -2 ? C_FG : C_LINK, "Clear all");
  }
  if (!L.nidx) {
    if (clip_loading) return; /* aun no llega la lista */
    text_draw(c, F_NORMAL, EDGE + 2, HEAD, 30, w, C_FG, L.nclips ? "No matches" : "Nothing here");
    if (!L.nclips) text_draw(c, F_NORMAL, EDGE + 2, HEAD + 26, 20, w, C_DIM, "Things you copy will show up here.");
    return;
  }
  pixman_box32_t all = clip_to(c, 0, HEAD, f->w, ROWS * ROW);
  for (int r = 0; r <= ROWS && L.top + r < L.nidx; r++) {
    int i = L.top + r, y = HEAD + r * ROW - L.off;
    if (!row_seen(c, y, ROW)) continue;
    bool sel = i == L.sel, hot = i == L.hover;
    Clip *k = &L.clips[L.idx[i]];
    fill(c, EDGE, y, w, CARD, hot || sel ? C_MENU_HOT : C_BTN);
    if (sel) { frame(c, EDGE, y, w, CARD, C_ACCENT); frame(c, EDGE + 1, y + 1, w - 2, CARD - 2, C_ACCENT); }
    int tx = EDGE + 12, tw = w - 52;
    if (k->image) {
      clip_thumb(k, tw * c->s, (CARD - 14) * c->s);
      if (k->thumb) draw_thumb(c, k->thumb, tx, y + 7, CARD - 14);
      else draw_icon(c, "image-x-generic", tx, y + (CARD - 24) / 2, 24);
    } else text2(c, tx, y + 6, tw, C_FG, k->text);
    /* "..." arriba a la derecha (menu) y el alfiler si esta anclado */
    if (hot && L.hx >= EDGE + w - DOTS) fill(c, EDGE + w - DOTS, y + 4, 30, 24, C_BORDER);
    text_draw(c, F_BOLD, EDGE + w - 28, y + 4, 24, 24, C_FG, "···");
    if (k->pin) draw_icon(c, "pin-symbolic", EDGE + w - 26, y + CARD - 24, 16);
  }
  for (int i = L.top + ROWS + 1; i < MIN(L.nidx, L.top + ROWS + 3); i++) /* las dos que siguen, para que al bajar ya esten */
    clip_thumb(&L.clips[L.idx[i]], (w - 52) * c->s, (CARD - 14) * c->s);
  for (int i = 0; i < L.nidx; i++) { /* las que quedaron lejos se sueltan; al volver se leen otra vez */
    Clip *k = &L.clips[L.idx[i]];
    if (!k->thumb || (i >= L.top - 6 && i <= L.top + ROWS + 6)) continue;
    pixman_image_unref(k->thumb);
    k->thumb = NULL; k->tried = false;
  }
  clip_set(c, all);
  scrollbar(c, f->w - EDGE + 3, HEAD, ROWS * ROW, L.top * ROW + L.off, L.nidx * ROW);
}

/* ---------- raton y teclado ---------- */
static int row_at(int y) {
  int r = (y - HEAD + L.off) / ROW;
  return y < HEAD || y >= HEAD + ROWS * ROW || L.top + r >= L.nidx ? -1 : L.top + r;
}
static void row_dirty(int r) { /* -2: "Clear all" */
  if (r != -1) surf_dirty_rect(&L.surf, 0, r < 0 ? 0 : HEAD + (r - L.top) * ROW - L.off, L.surf.w, r < 0 ? HEAD : ROW);
}
static bool on_clear(Surf *f, int x, int y) { return y < HEAD && x > f->w - EDGE - 80 && L.nclips; }
static bool on_dots(Surf *f, int x) { return x >= f->w - EDGE - DOTS; }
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
  if (button == BTN_RIGHT || on_dots(f, x)) clip_menu(f, r, x, y);
  else if (button == BTN_LEFT) use();
}
static void scroll_px(Surf *f, int x, int y, int px) {
  int at = L.top * ROW + L.off, p = CLAMP(at + px, 0, MAX(0, L.nidx - ROWS) * ROW);
  if (p == at) return;
  L.top = p / ROW; L.off = p % ROW;
  L.hover = row_at(y);
  surf_dirty_rect(f, 0, HEAD, f->w, ROWS * ROW);
}
static void show_sel(void) {
  L.sel = CLAMP(L.sel, 0, MAX(0, L.nidx - 1));
  L.top = CLAMP(L.top, L.sel - ROWS + 1, L.sel);
  L.top = CLAMP(L.top, 0, MAX(0, L.nidx - ROWS));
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
  case XKB_KEY_Page_Up: d = -ROWS; break;
  case XKB_KEY_Page_Down: d = ROWS; break;
  case XKB_KEY_Home: d = -L.nidx; break;
  case XKB_KEY_End: d = L.nidx; break;
  case XKB_KEY_Delete: case XKB_KEY_KP_Delete:
    if (kb_ctrl() && kb_shift()) clip_clear_all(); else if (k) clip_delete(k);
    return;
  case XKB_KEY_p: case XKB_KEY_P: if (kb_ctrl()) { if (k) clip_pin(k); return; } break;
  }
  if (d) { L.sel += d; show_sel(); return; }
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
  *w = W; *h = HEAD + ROWS * ROW + EDGE;
}

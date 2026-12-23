/* launcher/list_paint.c: dibujo del lanzador: Win+V y lista de energia; reparte a Inicio, busqueda y emojis */
#include "launcher/launcher.h"

void app_icon(Ctx *c, const char *name, int x, int y, int px) {
  if (!name || !*name) name = "application-x-executable";
  pixman_image_t *img = icon_get(name, px * c->s, NULL);
  if (!img) img = icon_get("application-x-executable", px * c->s, NULL);
  if (img) icon_draw(c, img, x, y, px);
}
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
static void clip_paint(Surf *f, Ctx *c) { /* Win+V de Windows 10: titulo, "Clear all" y una tarjeta por elemento */
  fill(c, 0, 0, f->w, f->h, C_BG);
  frame(c, 0, 0, f->w, f->h, C_BORDER);
  int w = f->w - 2 * PAD;
  if (L.q[0]) { draw_icon(c, "system-search-symbolic", PAD + 2, (CLIP_HEAD - 16) / 2, 16); text_draw(c, F_NORMAL, PAD + 26, 0, CLIP_HEAD, w - 110, C_FG, L.q); }
  else text_draw(c, F_BOLD, PAD + 2, 0, CLIP_HEAD, w - 100, C_FG, "Clipboard");
  if (L.nclips) {
    int cw = text_width(c, F_NORMAL, "Clear all");
    text_draw(c, F_NORMAL, f->w - PAD - cw - 2, 0, CLIP_HEAD, cw + 4, L.hover == -2 ? C_FG : C_LINK, "Clear all");
  }
  int y = list_y(), rh = launcher_row_h();
  if (!L.nidx) {
    text_draw(c, F_NORMAL, PAD + 2, y, 30, w, C_FG, L.nclips ? "No matches" : "Nothing here");
    if (!L.nclips) text_draw(c, F_NORMAL, PAD + 2, y + 26, 20, w, C_DIM, "Things you copy will show up here.");
    return;
  }
  pixman_region32_t clip;
  pixman_region32_init_rect(&clip, 0, y * c->s, f->w * c->s, rows_visible() * rh * c->s);
  pixman_image_set_clip_region32(c->img, &clip);
  for (int r = 0; r <= rows_visible() && L.top + r < L.nidx; r++) {
    int i = L.idx[L.top + r], ry = y + r * rh - L.off, ch = rh - 6;
    bool sel = L.top + r == L.sel, hot = L.top + r == L.hover;
    Clip *k = &L.clips[i];
    fill(c, PAD, ry, w, ch, hot || sel ? C_HOVER : C_BTN);
    if (sel && L.kbd) { /* elegido con el teclado: marco blanco, como Windows */
      fill(c, PAD, ry, w, 2, C_WHITE); fill(c, PAD, ry + ch - 2, w, 2, C_WHITE);
      fill(c, PAD, ry, 2, ch, C_WHITE); fill(c, PAD + w - 2, ry, 2, ch, C_WHITE);
    }
    int tx = PAD + 12, tw = w - 12 - 40;
    if (k->image) {
      clip_thumb(k, 320 * c->s);
      if (k->thumb) draw_fit(c, k->thumb, tx, ry + 7, tw, ch - 14);
      else draw_icon(c, "image-x-generic", tx, ry + (ch - 24) / 2, 24);
    } else text2(c, tx, ry + (ch - 40) / 2, tw, C_FG, k->text);
    /* "..." arriba a la derecha (menu) y el alfiler si esta anclado */
    bool mh = hot && L.hx >= PAD + w - 34;
    if (mh) fill(c, PAD + w - 34, ry + 4, 30, 24, C_BORDER);
    text_draw(c, F_BOLD, PAD + w - 28, ry + 4, 24, 24, C_FG, "···");
    if (k->pin) draw_icon(c, "pin-symbolic", PAD + w - 26, ry + ch - 24, 16);
  }
  pixman_image_set_clip_region32(c->img, NULL);
  pixman_region32_fini(&clip);
  if (L.nidx > rows_visible()) {
    int lh = rows_visible() * rh, th = MAX(16, lh * rows_visible() / L.nidx), ty = y + (lh - th) * (L.top * rh + L.off) / MAX(1, (L.nidx - rows_visible()) * rh);
    fill_round(c, f->w - PAD + 3, ty, 3, th, 1, C_BTN_LINE);
  }
}
void list_paint(Surf *f, Ctx *c) {
  if (L.mode == L_SHUTDOWN) { shutdown_paint(c); return; }
  if (L.mode == L_APPS) { start_paint(f, c); return; }
  if (L.mode == L_CLIP) { clip_paint(f, c); return; }
  if (L.mode == L_EMOJI) { emoji_paint(f, c, L.q); return; }
  fill(c, 0, 0, f->w, f->h, C_BG);
  frame(c, 0, 0, f->w, f->h, C_BORDER);
  int y = PAD, w = f->w - 2 * PAD;
  if (has_search()) {
    fill(c, PAD, y, w, SEARCH_H, C_ACCENT);              /* caja de texto de Windows 10: recta, borde de color al escribir */
    fill(c, PAD + 2, y + 2, w - 4, SEARCH_H - 4, C_BTN);
    draw_icon(c, "system-search-symbolic", PAD + 10, y + (SEARCH_H - 16) / 2, 16);
    const char *ph = L.mode == L_APPS ? "Type to search" : "Search clipboard";
    int tw = text_draw(c, F_NORMAL, PAD + 34, y, SEARCH_H, w - 44, L.q[0] ? C_FG : C_DIM, L.q[0] ? L.q : ph);
    fill(c, PAD + 34 + (L.q[0] ? tw + 1 : 0), y + 11, 1, SEARCH_H - 22, C_FG);
    y += SEARCH_H + 6;
  }
  if (L.msg[0]) { text_draw(c, L.mode == L_SHUTDOWN ? F_BOLD : F_NORMAL, PAD + 2, y, MSG_H, w, L.mode == L_SHUTDOWN ? C_FG : C_DIM, L.msg); y += MSG_H; }
  int rh = launcher_row_h();
  if (!L.nidx) {
    const char *e = L.mode == L_CLIP ? (clip_loading ? "Loading clipboard…" : L.nclips ? "No matches" : "Clipboard history is empty") : "No matches";
    text_draw(c, F_NORMAL, PAD + 6, y, rh, w, C_DIM, e);
    return;
  }
  pixman_region32_t clip; /* el renglon a medias no se sale de la lista */
  pixman_region32_init_rect(&clip, 0, y * c->s, f->w * c->s, rows_visible() * rh * c->s);
  pixman_image_set_clip_region32(c->img, &clip);
  for (int r = 0; r <= rows_visible() && L.top + r < L.nidx; r++) {
    int i = L.idx[L.top + r], ry = y + r * rh - L.off;
    bool sel = L.top + r == L.sel, hot = L.top + r == L.hover;
    if (sel) {
      fill(c, PAD, ry, w, rh, C_ACTIVE);
    } else if (hot) fill(c, PAD, ry, w, rh, C_HOVER);
    if (L.mode == L_APPS) {
      App *a = &L.apps[i];
      app_icon(c, a->icon, PAD + 10, ry + (rh - 24) / 2, 24);
      text_draw(c, F_NORMAL, PAD + 44, ry, rh, w - 54, C_FG, a->name);
    } else if (L.mode == L_CLIP) {
      Clip *k = &L.clips[i];
      if (k->image) {
        clip_thumb(k, 40 * c->s);
        if (k->thumb) icon_draw(c, k->thumb, PAD + 8, ry + (rh - 40) / 2, 40);
        else draw_icon(c, "image-x-generic", PAD + 16, ry + (rh - 24) / 2, 24);
      } else app_icon(c, k->pin ? "pin" : "edit-paste", PAD + 16, ry + (rh - 24) / 2, 24);
      if (k->pin) text_draw(c, F_BOLD, PAD + 58, ry + 4, 18, w - 68, C_LINK, "Pinned");
      text_draw(c, F_NORMAL, PAD + 58, k->pin ? ry + 20 : ry, k->pin ? rh - 24 : rh, w - 68, C_FG, k->text);
    } else {
      app_icon(c, power_items[i][1], PAD + 10, ry + (rh - 24) / 2, 24);
      text_draw(c, F_NORMAL, PAD + 44, ry, rh, w - 54, C_FG, power_items[i][0]);
    }
  }
  pixman_image_set_clip_region32(c->img, NULL);
  pixman_region32_fini(&clip);
  if (L.nidx > rows_visible()) { /* barra de desplazamiento fina */
    int lh = rows_visible() * rh, th = MAX(16, lh * rows_visible() / L.nidx), ty = y + (lh - th) * (L.top * rh + L.off) / MAX(1, (L.nidx - rows_visible()) * rh);
    fill_round(c, f->w - PAD + 3, ty, 3, th, 1, C_BTN_LINE);
  }
}

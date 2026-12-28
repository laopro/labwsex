/* launcher/search_view.c: busqueda de Inicio: pestanas, resultados, vista previa y cuadro de texto (dibujo, raton y teclado) */
#include "launcher/launcher.h"

#define C_SOFT 0xffdcdcdc /* pestanas y subtitulos: casi blanco, como Windows 10 */
enum { TABH = 52, TOPW = 42, BOXH = 40, HDR = 32, BEST = 64, ROW = 36, PREV_ACT = 200, ACT_H = 32, MAXV = 64 };
enum { H_NONE, H_TAB, H_CLEAR = 9, H_ACT, H_MORE = 15, H_CLOSE, H_ROW = 20 }; /* bajo el puntero: pestana, borrar, accion, "...", cerrar o resultado (+ indice) */
static const char *const TABS[NTABS] = {"All", "Apps", "Documents", "Folders", "Settings"};
static const char *const TYPES[NTABS] = {"", "App", "File", "Folder", "Setting"};

static const char *icon_of(Match *m) {
  if (m->app) return m->app->icon;
  if (m->page) return "preferences-system";
  if (m->kind == FOLDERS) return "folder";
  static const char *const map[][2] = { /* por la extension: barato y suficiente para un icono */
    {"png jpg jpeg webp gif svg avif bmp", "image-x-generic"}, {"mp3 flac ogg opus wav m4a", "audio-x-generic"},
    {"mp4 mkv webm avi mov", "video-x-generic"}, {"pdf", "application-pdf"}, {"zip 7z rar gz xz zst tar", "package-x-generic"},
    {"doc docx odt", "x-office-document"}, {"xls xlsx ods", "x-office-spreadsheet"}, {"ppt pptx odp", "x-office-presentation"}};
  const char *e = strrchr(m->name, '.');
  size_t n = e ? strlen(++e) : 0;
  for (size_t i = 0; n && i < sizeof map / sizeof *map; i++)
    for (const char *p = map[i][0]; *p; p += strcspn(p, " "), p += *p == ' ')
      if (strcspn(p, " ") == n && !strncasecmp(p, e, n)) return map[i][1];
  return "text-x-generic";
}

/* ---------- medidas ---------- */
static bool has_header(int i) { return !i || (i == 1 && *L.q) || i == search.top || search.items[i].kind != search.items[i - 1].kind; }
static int layout(int *ys) { /* y de cada resultado visible (con sus titulos de seccion) */
  int y = TABH, n = 0;
  for (int i = search.top; i < search.n && n < MAXV; i++) {
    if (has_header(i)) y += HDR;
    int h = i ? ROW : BEST;
    if (y + h > L.surf.h - BOXH) break;
    ys[n++] = y;
    y += h;
  }
  return n;
}
static int visible(void) { int ys[MAXV], n = layout(ys); return MAX(1, n); }
static int tab_x(Ctx *c, int i, int *w) { /* pegadas a la izquierda, del ancho de su texto */
  int x = 10;
  for (int k = 0; k < i; k++) x += text_width(c, F_MID, TABS[k]) + 27;
  *w = text_width(c, F_MID, TABS[i]) + 27;
  return x;
}
static int split_x(void) { return L.surf.w < 520 ? L.surf.w : L.surf.w * 44 / 100; }
static int nactions(void) { return MIN(search_actions(), (L.surf.h - BOXH - TABH - PREV_ACT) / ACT_H); }
static int hit(int x, int y) {
  if (y < TABH) {
    if (x >= L.surf.w - 2 * TOPW - 11) return x >= L.surf.w - 11 ? H_NONE : x >= L.surf.w - TOPW - 11 ? H_CLOSE : H_MORE;
    Ctx t = {NULL, MAX(1, L.surf.scale)};
    for (int i = 0, w; i < NTABS; i++) { int tx = tab_x(&t, i, &w); if (x >= tx && x < tx + w) return H_TAB + i; }
    return H_NONE;
  }
  if (y >= L.surf.h - BOXH) return x >= L.surf.w - 44 ? H_CLEAR : H_NONE;
  if (x < split_x()) {
    int ys[MAXV], n = layout(ys);
    for (int k = 0; k < n; k++) if (y >= ys[k] && y < ys[k] + (search.top + k ? ROW : BEST)) return H_ROW + search.top + k;
    return H_NONE;
  }
  int a = (y - TABH - PREV_ACT) / ACT_H;
  return y >= TABH + PREV_ACT && a < nactions() ? H_ACT + a : H_NONE;
}

/* ---------- dibujo ---------- */
static uint32_t sel_color(void) { /* el acento a tres decimas sobre el gris de la lista */
  uint32_t o = 0xff000000;
  for (int k = 0; k < 24; k += 8) o |= ((C_MENU >> k & 255) * 7 + (C_ACCENT >> k & 255) * 3) / 10 << k;
  return o;
}
static void paint_result(Ctx *c, int i, int y, int w) {
  Match *m = &search.items[i];
  bool sel = i == search.sel, hot = search.hot == H_ROW + i;
  if (has_header(i)) text_draw(c, F_MID_BOLD, 12, y - HDR, HDR, w - 30, C_FG, i ? TABS[m->kind] : *L.q ? "Best match" : search.tab ? TABS[search.tab] : "Top apps");
  if (sel || hot) fill(c, 0, y, w, i ? ROW : BEST, hot && !sel ? C_HOVER : sel_color());
  if (!i) { /* la mejor: grande, con su tipo debajo */
    app_icon(c, icon_of(m), 11, y + 16, 32);
    if (text_px_width(c, 15, m->name) <= w - 80) text_px(c, 15, false, 56, y + 9, 24, C_FG, m->name);
    else text_draw(c, F_MID, 56, y + 9, 24, w - 80, C_FG, m->name);
    text_draw(c, F_MID, 56, y + 33, 22, w - 80, C_SOFT, TYPES[m->kind]);
    return;
  }
  app_icon(c, icon_of(m), 15, y + 6, 24);
  text_draw(c, F_MID, 56, y, ROW, w - 88, C_FG, m->name);
  if (sel || hot) text_draw(c, F_MID, w - 26, y, ROW, 16, C_DIM, "›");
}
static void middle(Ctx *c, FontKind k, int x, int y, int h, int w, uint32_t col, const char *s) {
  text_draw(c, k, x + MAX(16, (w - text_width(c, k, s)) / 2), y, h, w - 32, col, s);
}
static void paint_preview(Ctx *c, int x, int w, int h) { /* de arriba abajo, un tono mas claro */
  Match *m = &search.items[search.sel];
  fill(c, x, TABH, w, h, 0xff11100f); /* tarjeta sobre un fondo casi negro */
  x += 12; w -= 24;
  fill(c, x, TABH + 12, w, h - 12, 0xff1b1a19);
  app_icon(c, icon_of(m), x + w / 2 - 32, TABH + 28, 64);
  int nw = text_px_width(c, 18, m->name);
  if (nw <= w - 32) text_px(c, 18, false, x + (w - nw) / 2, TABH + 110, 30, C_FG, m->name); else middle(c, F_MID, x, TABH + 110, 30, w, C_FG, m->name);
  char where[300];
  const char *sub = TYPES[m->kind], *labels[] = {"Open", "Open file location", "Properties"};
  const char *icons[] = {"document-open-symbolic", "folder-symbolic", "help-about-symbolic"};
  if (m->path) { /* "~/Documents" */
    size_t home = strlen(G.home);
    bool in = !strncmp(m->path, G.home, home) && m->path[home] == '/';
    const char *from = m->path + (in ? home : 0);
    snprintf(where, sizeof where, "%s%.*s", in ? "~" : "", (int)(m->name - from) - 1, from);
    sub = where;
  } else if (m->app) {
    labels[1] = tile_of(m->app - L.apps) >= 0 ? "Unpin from Start" : "Pin to Start";
    labels[2] = taskbar_pinned(m->app->id) ? "Unpin from taskbar" : "Pin to taskbar";
    icons[1] = "pin-symbolic";
    icons[2] = "focus-windows-symbolic";
  }
  middle(c, F_MID, x, TABH + 139, 24, w, C_SOFT, sub);
  fill(c, x, TABH + 188, w, 2, C_LINE);
  for (int i = 0; i < nactions(); i++) {
    int y = TABH + PREV_ACT + i * ACT_H;
    if (search.hot == H_ACT + i) fill(c, x, y, w, ACT_H, C_HOVER);
    draw_icon(c, icons[i], x + 24, y + 8, 16);
    text_draw(c, F_MID, x + 52, y, ACT_H, w - 64, C_FG, labels[i]);
  }
}
static void paint(Surf *f, Ctx *c) {
  int w = f->w, h = f->h, left = split_x(), ys[MAXV], n = layout(ys);
  fill(c, 0, 0, w, h, C_BG);
  fill(c, 0, TABH, left, h - TABH, C_MENU);
  for (int i = 0, tw; i < NTABS; i++) { /* texto gris; la activa, blanca y subrayada del color de acento */
    int x = tab_x(c, i, &tw);
    bool on = i == search.tab;
    text_draw(c, on ? F_MID_BOLD : F_MID, x + 14, 0, TABH, tw, on || search.hot == H_TAB + i ? C_FG : C_SOFT, TABS[i]);
    if (on) fill(c, x + 2, TABH - 4, tw - 3, 4, C_ACCENT);
  }
  if (search.hot == H_MORE || search.hot == H_CLOSE) fill(c, w - 11 - (search.hot == H_MORE ? 2 : 1) * TOPW, 0, TOPW, TABH, C_HOVER);
  for (int i = 0; i < 3; i++) fill(c, w - 81 + 6 * i, 24, 2, 2, C_SOFT);
  cross(c, w - 38, 19, 13, 1, C_SOFT);
  if (!search.n) text_draw(c, F_MID, 12, TABH, HDR, left - 30, C_DIM, search.pending ? "Searching…" : *L.q ? "No results" : "Type to search");
  for (int k = 0; k < n; k++) if (row_seen(c, ys[k] - HDR, BEST + HDR)) paint_result(c, search.top + k, ys[k], left);
  if (left < w && search.n && (c->clip.y2 <= 0 || c->clip.x2 > left * c->s)) paint_preview(c, left, w - left, h - TABH - BOXH);
  /* cuadro de texto: blanco con borde de acento, como el de Windows 10 al escribir */
  fill(c, 0, h - BOXH, w, BOXH, C_ACCENT);
  fill(c, 2, h - BOXH + 2, w - 4, BOXH - 4, C_FG);
  draw_icon(c, "system-search-dark-symbolic", 14, h - 28, 16);
  int len = text_draw(c, F_MID, 40, h - BOXH, BOXH, w - 88, C_INK, L.q);
  if (!*L.q) text_draw(c, F_MID, 44, h - BOXH, BOXH, w - 92, C_BORDER, "Type here to search");
  fill(c, 41 + len, h - 30, 1, 20, C_INK);
  if (*L.q) text_draw(c, F_MID, w - 30, h - BOXH, BOXH, 24, C_BORDER, "✕");
}

/* ---------- raton y teclado ---------- */
static void clear(void) { L.q[0] = 0; search_run(search.tab); } /* sigue abierta, como en Windows 10 */
static void hot_dirty(int h) { /* solo el resultado, la accion o las pestanas */
  int left = split_x();
  if (h >= H_ROW) { int ys[MAXV], n = layout(ys), k = h - H_ROW - search.top; if (k >= 0 && k < n) surf_dirty_rect(&L.surf, 0, ys[k], left, h > H_ROW ? ROW : BEST); }
  else if (h >= H_MORE) surf_dirty_rect(&L.surf, 0, 0, L.surf.w, TABH);
  else if (h >= H_ACT) surf_dirty_rect(&L.surf, left, TABH + PREV_ACT + (h - H_ACT) * ACT_H, L.surf.w - left, ACT_H);
  else if (h >= H_TAB && h < H_CLEAR) surf_dirty_rect(&L.surf, 0, 0, L.surf.w, TABH);
}
static void motion(Surf *f, int x, int y) {
  int h = hit(x, y);
  if (h != search.hot) { hot_dirty(search.hot); hot_dirty(h); search.hot = h; }
}
static void leave(Surf *f) { hot_dirty(search.hot); search.hot = H_NONE; }
static void press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  int h = button == BTN_LEFT ? hit(x, y) : H_NONE;
  if (h >= H_ROW) { search.sel = h - H_ROW; search_open(0); }
  else if (h == H_CLOSE) launcher_close();
  else if (h == H_MORE) { launcher_close(); open_settings("Start menu"); }
  else if (h >= H_ACT) search_open(h - H_ACT);
  else if (h == H_CLEAR) clear();
  else if (h && h - H_TAB != search.tab) search_run(h - H_TAB);
}
static void move(int d) {
  if (!search.n) return;
  search.sel = CLAMP(search.sel + d, 0, search.n - 1);
  search.top = MIN(search.top, search.sel);
  while (search.sel >= search.top + visible()) search.top++;
  search.hot = H_NONE;
  surf_dirty(&L.surf);
}
static void scroll_px(Surf *f, int x, int y, int px) {
  L.acc += px;
  int d = L.acc / 60;
  L.acc -= d * 60;
  if (d) move(d);
}
static void key(uint32_t sym, const char *utf8) {
  switch (sym) {
  case XKB_KEY_Escape: launcher_close(); break;
  case XKB_KEY_Return: case XKB_KEY_KP_Enter: search_open(0); break;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: move(-1); break;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: move(1); break;
  case XKB_KEY_Page_Up: move(-visible()); break;
  case XKB_KEY_Page_Down: move(visible()); break;
  case XKB_KEY_Home: move(-search.n); break;
  case XKB_KEY_End: move(search.n); break;
  case XKB_KEY_Tab: search_run((search.tab + 1) % NTABS); break;
  case XKB_KEY_ISO_Left_Tab: search_run((search.tab + NTABS - 1) % NTABS); break;
  default:
    if (!text_key(L.q, sizeof L.q, sym, utf8)) break;
    search_run(search.tab);
  }
}
void search_show(void) { /* se escribio algo en Inicio: los resultados en lugar de la lista */
  L.key = key;
  L.surf.paint = paint; L.surf.motion = motion; L.surf.leave = leave; L.surf.press = press; L.surf.scroll_px = scroll_px;
  L.surf.release = NULL;
  surf_cursor(&L.surf, 0);
  int left = BAR_H < 40 ? 36 : 48; /* lo que mide el boton de Inicio de Windows 10 (barra chica o normal), mida lo que mida el nuestro */
  int w = left + 784, h = START_H(start_rows()); /* tan alta como Inicio */
  launcher_fit(&w, &h);
  w -= left;
  zwlr_layer_surface_v1_set_margin(L.surf.ls, 0, 0, 0, left);
  surf_resize(&L.surf, w, h);
  search_run(ANY);
}

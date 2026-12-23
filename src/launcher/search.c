/* launcher/search.c: busqueda de Inicio: resultados por secciones, dibujo y teclado */
#include "launcher/launcher.h"

static const char *search_tabs[] = {"All", "Apps", "Documents", "Folders", "Settings"};
static const char *search_types[] = {"", "App", "File", "Folder", "Setting"};
struct SearchState search;

/* como Windows 10: la mejor coincidencia arriba y luego por secciones (apps, ajustes, documentos, carpetas) */
static int search_rank(int k) { return k == APPS ? 0 : k == SETTINGS ? 1 : k == FILES ? 2 : 3; }
static void sort_from(int a) {
  for (int i = MAX(a, 1) + 1; i < search.n; i++)
    for (int j = i; j > MAX(a, 1) && search_rank(search.items[j].kind) < search_rank(search.items[j - 1].kind); j--) {
      Match t = search.items[j]; search.items[j] = search.items[j - 1]; search.items[j - 1] = t;
    }
}
void search_reset(void) {
  search.timer = sd_event_source_disable_unref(search.timer);
  search.generation++;
  for (int i = 0; i < search.n; i++)
    free(search.items[i].path);
  free(search.items);
  search.items = NULL;
  search.n = search.sel = search.top = search.hot = 0;
  search.pending = false;
}
static void found_files(const char *out, int status, void *token) {
  if ((uintptr_t)token != search.generation) return;
  search.pending = false;
  char *copy = strdup(out ? out : ""), *p = copy, *line;
  int limit = search.n + 48, first = search.n;
  while (search.n < limit && (line = strsep(&p, "\n"))) {
    if (!*line || line[1] != '/') continue;
    int k = *line == 'D' ? FOLDERS : FILES;
    if (!search.tab || search.tab == k) search.items[search.n++] = (Match){NULL, strdup(line + 1), k};
  }
  free(copy);
  sort_from(first ? first : 1);
  surf_dirty(&L.surf);
}
static int find_files(sd_event_source *s, uint64_t t, void *data) {
  search.timer = sd_event_source_unref(s);
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  const char *argv[] = {bin, "--find", L.q, NULL};
  capture(argv, found_files, (void *)search.generation);
  free(bin);
  return 0;
}
void search_build(int tab) {
  search_reset();
  search.tab = tab;
  start_build();
  if (!L.q[0]) {
    surf_resize(&L.surf, launcher_width(), launcher_height());
  } else {
    int w = 760, h = 524;
    Output *o;
    wl_list_for_each(o, &G.outputs, link) {
      if (o->wall.w > 0) w = MIN(w, o->wall.w);
      if (o->wall.h > BAR_H) h = MIN(h, o->wall.h - BAR_H);
    }
    if (w != L.surf.w || h != L.surf.h) surf_resize(&L.surf, w, h);
    search.items = calloc(L.nent + 48, sizeof(Match));
    if (!search.items) return;
    for (int i = 0; i < L.nent; i++) {
      App *a = &L.apps[L.ent[i].app];
      int k = a->setting ? SETTINGS : APPS;
      if (!tab || tab == k) search.items[search.n++] = (Match){a, NULL, k};
    }
    sort_from(1);
    if ((!tab || tab == FILES || tab == FOLDERS) && L.q[1]) {
      search.timer = timer_after(220, find_files, NULL);
      search.pending = search.timer != NULL;
    }
  }
  surf_dirty(&L.surf);
}
static const char *match_name(Match *m) { return m->app ? m->app->name : strrchr(m->path, '/') + 1; }
static const char *match_icon(Match *m) {
  if (m->app) return m->app->icon;
  if (m->kind == FOLDERS) return "folder";
  const char *e = strrchr(m->path, '.');
  static const char *const map[][2] = { /* por la extension: barato y suficiente para un icono */
    {"png", "image-x-generic"}, {"jpg", "image-x-generic"}, {"jpeg", "image-x-generic"}, {"webp", "image-x-generic"}, {"gif", "image-x-generic"}, {"svg", "image-x-generic"},
    {"mp3", "audio-x-generic"}, {"flac", "audio-x-generic"}, {"ogg", "audio-x-generic"}, {"wav", "audio-x-generic"}, {"m4a", "audio-x-generic"},
    {"mp4", "video-x-generic"}, {"mkv", "video-x-generic"}, {"webm", "video-x-generic"}, {"avi", "video-x-generic"}, {"mov", "video-x-generic"},
    {"pdf", "application-pdf"}, {"zip", "package-x-generic"}, {"7z", "package-x-generic"}, {"rar", "package-x-generic"}, {"gz", "package-x-generic"}, {"xz", "package-x-generic"},
    {"doc", "x-office-document"}, {"docx", "x-office-document"}, {"odt", "x-office-document"}, {"xls", "x-office-spreadsheet"}, {"xlsx", "x-office-spreadsheet"},
    {"ods", "x-office-spreadsheet"}, {"ppt", "x-office-presentation"}, {"pptx", "x-office-presentation"}, {"odp", "x-office-presentation"}};
  if (e && !strchr(e, '/'))
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcasecmp(e + 1, map[i][0])) return map[i][1];
  return "text-x-generic";
}
enum { TABH = 48, BOXH = 44, HDR = 34, BEST = 64, ROW = 40, PREV_ACT = 186, ACT_H = 40 };
static const char *search_sect[] = {"", "Apps", "Documents", "Folders", "Settings"};
static bool search_has_hdr(int i) { return i <= 1 || i == search.top || search.items[i].kind != search.items[i - 1].kind; }
static int search_layout(int *ys) { /* y de cada resultado visible desde Q.top (con sus titulos de seccion) */
  int y = TABH + 4, n = 0;
  for (int i = search.top; i < search.n && n < 64; i++) {
    if (search_has_hdr(i)) y += HDR;
    int rh = i ? ROW : BEST;
    if (y + rh > L.surf.h - BOXH) break;
    ys[n++] = y;
    y += rh;
  }
  return n;
}
int search_rows(void) { int ys[64]; return MAX(1, search_layout(ys)); }
static int search_tab_x(Ctx *c, int i, int *w) { /* pestanas pegadas a la izquierda, del ancho de su texto */
  int x = 8;
  for (int k = 0; k < i; k++) x += text_width(c, F_NORMAL, search_tabs[k]) + 28;
  *w = text_width(c, F_NORMAL, search_tabs[i]) + 28;
  return x;
}
void search_move(int delta) {
  if (!search.n) return;
  search.sel = CLAMP(search.sel + delta, 0, search.n - 1);
  if (search.sel < search.top) search.top = search.sel;
  while (search.sel >= search.top + search_rows() && search.top < search.sel) search.top++;
  search.hot = 0;
  surf_dirty(&L.surf);
}
static int action_count(Match *m) {
  if (m->app) return m->app->setting ? 1 : 3;
  return file_properties_ok() ? 3 : 2;
}
void search_open(int action) {
  if (!search.n) return;
  Match *m = &search.items[search.sel];
  if (m->app && action) {
    L.pop_app = m->app - L.apps;
    L.pop_id[0] = 9 + action;
    pop_act(0);
    surf_dirty(&L.surf);
    return;
  }
  if (m->app)
    app_launch(m->app);
  else if (action == 2)
    file_properties(m->path);
  else if (action || m->kind == FOLDERS) {
    char *bin = path_join(G.cfg, "files"), *path = strdup(m->path);
    if (action) {
      char *slash = strrchr(path, '/');
      slash[slash == path] = 0;
    }
    const char *argv[] = {bin, path, NULL};
    spawn(argv, -1);
    free(bin);
    free(path);
  } else {
    const char *argv[] = {"gio", "open", m->path, NULL};
    spawn(argv, -1);
  }
  launcher_close();
}
static int split_x(void) { return L.surf.w < 520 ? L.surf.w : L.surf.w * 46 / 100; }
int search_hit(int x, int y) {
  if (x < 0 || y < 0 || x >= L.surf.w || y >= L.surf.h) return 0;
  if (y < TABH) {
    Ctx t = {NULL, L.surf.scale > 0 ? L.surf.scale : 1};
    for (int i = 0, w; i < NTABS; i++) { int tx = search_tab_x(&t, i, &w); if (x >= tx && x < tx + w) return 1 + i; }
    return 0;
  }
  if (y >= L.surf.h - BOXH) return x >= L.surf.w - 44 ? 9 : 0;
  int ys[64], n = search_layout(ys);
  if (x < split_x()) {
    for (int k = 0; k < n; k++) if (y >= ys[k] && y < ys[k] + (search.top + k ? ROW : BEST)) return 20 + search.top + k;
    return 0;
  }
  if (search.n && y >= TABH + PREV_ACT) {
    int i = (y - TABH - PREV_ACT) / ACT_H;
    if (TABH + PREV_ACT + (i + 1) * ACT_H > L.surf.h - BOXH) return 0;
    if (i < action_count(&search.items[search.sel])) return 10 + i;
  }
  return 0;
}
void search_press(int hit) {
  if (hit >= 20) {
    search.sel = hit - 20;
    search_open(0);
  } else if (hit >= 10)
    search_open(hit - 10);
  else if (hit == 9) {
    L.q[0] = 0;
    search_build(0);
  } else if (hit)
    search_build(hit - 1);
}
void search_paint(Surf *f, Ctx *c) {
  int w = f->w, h = f->h, left = split_x();
  fill(c, 0, 0, w, h, C_BG);
  fill(c, 0, 0, w, 1, C_BORDER);
  for (int i = 0, tw; i < NTABS; i++) { /* pestanas: texto gris, la activa blanca y subrayada del color de acento */
    int x = search_tab_x(c, i, &tw);
    bool on = i == search.tab;
    text_draw(c, F_NORMAL, x + 14, 0, TABH, tw - 14, on || search.hot == i + 1 ? C_FG : 0xffa6a6a6, search_tabs[i]);
    if (on) fill(c, x + 14, TABH - 5, tw - 28, 3, S.accent);
  }
  fill(c, 0, TABH - 1, w, 1, C_BORDER);
  int ys[64], n = search_layout(ys);
  if (!search.n) text_draw(c, F_NORMAL, 20, TABH + 8, HDR, left - 30, C_DIM, search.pending ? "Searching…" : "No results");
  for (int k = 0; k < n; k++) {
    int i = search.top + k, y = ys[k], rh = i ? ROW : BEST;
    Match *m = &search.items[i];
    if (search_has_hdr(i)) text_draw(c, F_BOLD, 20, y - HDR + 6, HDR - 6, left - 30, C_FG, i ? search_sect[m->kind] : "Best match");
    if (i == search.sel) fill(c, 0, y, left, rh, C_HOVER);
    else if (search.hot == 20 + i) fill(c, 0, y, left, rh, C_BTN);
    if (!i) { /* la mejor: grande, con su tipo debajo */
      app_icon(c, match_icon(m), 20, y + 16, 32);
      text_draw(c, F_NORMAL, 66, y + 10, 24, left - 80, C_FG, match_name(m));
      text_draw(c, F_NORMAL, 66, y + 32, 22, left - 80, 0xffa6a6a6, search_types[m->kind]);
    } else {
      app_icon(c, match_icon(m), 20, y + 8, 24);
      text_draw(c, F_NORMAL, 58, y, rh, left - 90, C_FG, match_name(m));
      if (i == search.sel || search.hot == 20 + i) text_draw(c, F_NORMAL, left - 26, y, rh, 16, 0xffa6a6a6, "›");
    }
  }
  if (left < w && search.n) { /* vista previa: de arriba abajo, un tono mas claro */
    Match *m = &search.items[search.sel];
    int x = left, pw = w - x, cx = x + pw / 2;
    fill(c, x, TABH, pw, h - TABH - BOXH, 0xff333333);
    app_icon(c, match_icon(m), cx - 32, TABH + 28, 64);
    const char *name = match_name(m);
    char loc[300] = "";
    if (m->path) { /* "Location: ~/Documents" como Windows */
      const char *home = getenv("HOME"), *p = m->path, *e = strrchr(p, '/');
      size_t hl = home ? strlen(home) : 0;
      bool inhome = hl && !strncmp(p, home, hl) && p[hl] == '/';
      snprintf(loc, sizeof loc, "%s%.*s", inhome ? "~" : "", (int)(e - p - (inhome ? hl : 0)), p + (inhome ? hl : 0));
    }
    const char *sub = m->path ? loc : search_types[m->kind];
    text_draw(c, F_BOLD, x + MAX(16, (pw - text_width(c, F_BOLD, name)) / 2), TABH + 104, 28, pw - 32, C_FG, name);
    text_draw(c, F_NORMAL, x + MAX(16, (pw - text_width(c, F_NORMAL, sub)) / 2), TABH + 132, 24, pw - 32, 0xffa6a6a6, sub);
    fill(c, x + 20, TABH + 172, pw - 40, 1, C_BORDER);
    const char *actions[] = {"Open", "Open file location", "Properties"};
    const char *icons[] = {"document-open", "folder", "document-properties"};
    if (m->app && !m->app->setting) {
      actions[1] = tile_pin_of(m->app - L.apps) >= 0 ? "Unpin from Start" : "Pin to Start";
      actions[2] = taskbar_pinned(m->app->id) ? "Unpin from taskbar" : "Pin to taskbar";
      icons[1] = "view-grid";
      icons[2] = "view-list-details";
    }
    for (int i = 0; i < action_count(m) && TABH + PREV_ACT + (i + 1) * ACT_H <= h - BOXH; i++) {
      int y = TABH + PREV_ACT + i * ACT_H;
      if (search.hot == 10 + i) fill(c, x, y, pw, ACT_H, C_HOVER);
      app_icon(c, icons[i], x + 24, y + 12, 16);
      text_draw(c, F_NORMAL, x + 52, y, ACT_H, pw - 64, C_FG, actions[i]);
    }
  }
  /* cuadro de busqueda: blanco con borde de acento, como el de Windows 10 al escribir */
  fill(c, 0, h - BOXH, w, BOXH, S.accent);
  fill(c, 2, h - BOXH + 2, w - 4, BOXH - 4, 0xfffafafa);
  draw_icon(c, "system-search", 12, h - 33, 22);
  int len = text_draw(c, F_NORMAL, 46, h - BOXH, BOXH, w - 94, C_BAR, L.q);
  fill(c, 47 + len, h - 33, 1, 22, C_BAR);
  text_draw(c, F_NORMAL, w - 30, h - BOXH, BOXH, 24, 0xff555555, "✕");
}

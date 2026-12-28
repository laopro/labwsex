/* launcher/start.c: menu Inicio: abrir, medir y sus filas (apps, mosaicos y riel) */
/* Todo va en una sola superficie (el menu chico tambien) y al cerrar se suelta */
#include "launcher/launcher.h"

/* ---------- medidas ---------- */
int start_rows(void) { /* los que quepan en la pantalla */
  int w = 0, h = START_H(L.rows ? L.rows : ROWS_STD);
  launcher_fit(&w, &h);
  return (h - START_H(0)) / SROW;
}
static void start_size(int *w, int *h) {
  *w = MENU_W + (L.npins && !L.no_tiles ? 2 * PAD + L.tcols * (TILE + TGAP) - TGAP : 0);
  *h = START_H(start_rows());
}
void start_resize(void) {
  if (!L.open) return;
  int w, h;
  start_size(&w, &h);
  surf_resize(&L.surf, w, h);
  surf_dirty(&L.surf);
}
int rail_y(int i) { return L.surf.h - (R_N - i) * RAIL_W; }
bool tile_rect(int t, int *x, int *y) { /* false: no se ve */
  *x = MENU_W + PAD + L.pins[t].c * (TILE + TGAP);
  *y = PAD + (L.pins[t].r - L.ttop) * (TILE + TGAP);
  return !L.no_tiles && *y >= 0 && *y + TILE <= L.surf.h - PAD;
}

/* ---------- mosaicos ---------- */
int tile_at_cell(int c, int r) { for (int i = 0; i < L.npins; i++) if (L.pins[i].c == c && L.pins[i].r == r) return i; return -1; }
static void tile_free_cell(int i) { /* primera casilla libre, renglon por renglon */
  for (int r = 0;; r++)
    for (int c = 0; c < L.tcols; c++) if (tile_at_cell(c, r) < 0) { L.pins[i].c = c; L.pins[i].r = r; return; }
}
int tile_of(int app) { for (int i = 0; i < L.npins; i++) if (L.pins[i].app == app) return i; return -1; }
static void tile_add(int app, int c, int r) { /* c = -1: donde quepa */
  void *p = reallocarray(L.pins, L.npins + 1, sizeof *L.pins);
  if (!p) return;
  L.pins = p;
  L.pins[L.npins].app = app; L.pins[L.npins].c = c; L.pins[L.npins].r = r;
  L.npins++;
  if (c < 0) tile_free_cell(L.npins - 1);
}
/* start-pins: "#size columnas renglones" y luego "columna renglon id.desktop" (o solo el id: se acomoda solo) */
static void tiles_load(void) {
  L.npins = 0;
  L.tcols = 3; L.rows = 0; L.no_tiles = false;
  char *s = read_in(G.cfg, "start-pins"), *rest = s, *l;
  while ((l = strsep(&rest, "\n"))) {
    int c = -1, r = -1, n = 0, app = 0;
    if (sscanf(l, "#size %d %d", &c, &r) == 2) { /* columnas en negativo: escondidas */
      c = CLAMP(c, -8, 8); L.no_tiles = c < 0; L.tcols = MAX(1, abs(c)); L.rows = r ? CLAMP(r, ROWS_MIN, ROWS_MAX) : 0;
      continue;
    }
    if (sscanf(l, "%d %d %n", &c, &r, &n) < 2) n = 0;
    while (app < L.napps && strcmp(L.apps[app].id, l + n)) app++;
    if (app == L.napps) continue;
    bool ok = n && c >= 0 && c < L.tcols && r >= 0 && tile_at_cell(c, r) < 0;
    tile_add(app, ok ? c : -1, r);
  }
  free(s);
}
void pins_save_start(void) {
  char *p = path_join(G.cfg, "start-pins");
  FILE *f = save_begin(p);
  if (f) fprintf(f, "#size %d %d\n", L.no_tiles ? -L.tcols : L.tcols, L.rows);
  for (int i = 0; f && i < L.npins; i++) fprintf(f, "%d %d %s\n", L.pins[i].c, L.pins[i].r, L.apps[L.pins[i].app].id);
  save_end(f, p, true);
  free(p);
}
void tile_toggle(int app) { /* anclar o quitar */
  int t = tile_of(app);
  if (t >= 0) memmove(&L.pins[t], &L.pins[t + 1], (--L.npins - t) * sizeof *L.pins);
  else { tile_add(app, -1, 0); L.no_tiles = false; } /* que se vea donde quedo */
  L.ttop = 0;
  pins_save_start();
}
void tiles_columns(int n) { /* menos columnas: los que quedan fuera buscan lugar */
  L.tcols = n;
  for (int i = 0; i < L.npins; i++) if (L.pins[i].c >= n) L.pins[i].c = L.pins[i].r = -1;
  for (int i = 0; i < L.npins; i++) if (L.pins[i].c < 0) tile_free_cell(i);
}

/* ---------- lista ---------- */
static char letter_of(const char *n) { int c = toupper((unsigned char)*n); return c >= 'A' && c <= 'Z' ? c : '#'; }
static int cmp_name(const void *x, const void *y) {
  App *a = &L.apps[*(const int *)x], *b = &L.apps[*(const int *)y];
  char la = letter_of(a->name), lb = letter_of(b->name);
  return la != lb ? la - lb : strcasecmp(a->name, b->name); /* '#' va antes que 'A' */
}
static int cmp_uses(const void *x, const void *y) { return L.apps[*(const int *)y].uses - L.apps[*(const int *)x].uses; }
static void ent_add(int app, char letter) { L.ent[L.nent].app = app; L.ent[L.nent++].letter = letter; }
/* recien instalado: navegador, archivos, terminal, editor y Settings, como Windows trae sus fijas */
static int seeds(int *out) {
  static const char *const seed[][5] = {
    {"firefox.desktop", "librewolf.desktop", "chromium.desktop", "brave-browser.desktop", "google-chrome.desktop"},
    {"org.kde.dolphin.desktop", "thunar.desktop", "pcmanfm.desktop", "org.gnome.Nautilus.desktop", "nemo.desktop"},
    {"foot.desktop", "org.kde.konsole.desktop", "Alacritty.desktop", "kitty.desktop", "org.gnome.Console.desktop"},
    {"org.kde.kate.desktop", "org.xfce.mousepad.desktop", "org.gnome.TextEditor.desktop", "org.kde.kwrite.desktop", "gedit.desktop"},
    {"labwc-settings.desktop"}};
  int k = 0;
  for (int g = 0; g < 5; g++) {
    int f = -1;
    for (int j = 0; j < 5 && seed[g][j] && f < 0; j++)
      for (int i = 0; i < L.napps && f < 0; i++) if (!strcmp(L.apps[i].id, seed[g][j])) f = i;
    if (f >= 0) out[k++] = f;
  }
  return k;
}
static void list_build(void) {
  L.nent = 0;
  L.ent = calloc(2 * L.napps + 6, sizeof *L.ent); /* a lo mas un encabezado por app, y "Most used" con sus 5 */
  int *ix = malloc(MAX(5, L.napps) * sizeof *ix), n = 0;
  if (!L.ent || !ix) { free(ix); return; }
  if (S.menu_frequent) {
    for (int i = 0; i < L.napps; i++) if (L.apps[i].uses > 0) ix[n++] = i;
    qsort(ix, n, sizeof *ix, cmp_uses);
    if (!n) n = seeds(ix);
    if (n) ent_add(-1, '*');
    for (int i = 0; i < MIN(n, 5); i++) ent_add(ix[i], 0);
  }
  for (n = 0; n < L.napps; n++) ix[n] = n;
  qsort(ix, n, sizeof *ix, cmp_name);
  char last = 0;
  for (int i = 0; i < n; i++) {
    char l = letter_of(L.apps[ix[i]].name);
    if (l != last) ent_add(-1, last = l);
    ent_add(ix[i], 0);
  }
  free(ix);
}

/* ---------- abrir y cerrar ---------- */
void start_open(int *w, int *h) {
  apps_load();
  tiles_load();
  list_build();
  L.grid = L.kbd = L.moving = false;
  L.resizing = L.ttop = L.top = L.off = L.sel = 0;
  L.drag = -1;
  L.hz = Z_NONE;
  while (L.sel < L.nent && L.ent[L.sel].app < 0) L.sel++;
  L.key = start_key;
  L.surf.paint = start_paint; L.surf.motion = start_motion; L.surf.leave = start_leave;
  L.surf.press = start_press; L.surf.release = start_release; L.surf.scroll_px = start_scroll;
  start_size(w, h);
}
void start_free(void) {
  search_reset();
  pop_close();
  free(L.ent); L.ent = NULL; L.nent = 0;
  free(L.pins); L.pins = NULL; L.npins = 0;
  apps_idle();
}

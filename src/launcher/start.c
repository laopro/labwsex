/* launcher/start.c: menu Inicio: lista por letras, mosaicos anclados y menu chico */
#include "launcher/launcher.h"

const char *const rail_items[R_N] = {"avatar-default-symbolic", "preferences-system-symbolic", "system-shutdown-symbolic"};
void pwr_run(int i) {
  const char *cmd = power_items[i][2];
  if (cmd[0] == '@') { launcher_close(); power_do(cmd + 1); return; }
  if (i == 3 && !getenv("LABWC_PID")) cmd = "pkill -x dwl-bin || pkill -x dwl";
  const char *v[] = {"sh", "-c", cmd, NULL};
  launcher_close();
  spawn(v, -1);
}
static char *pins_path(void) { return path_join(G.cfg, "start-pins"); }
int pin_at(int c, int r) { for (int i = 0; i < L.npins; i++) if (L.pins[i].c == c && L.pins[i].r == r) return i; return -1; }
static void pin_free_cell(int i) { /* primera casilla libre, renglon por renglon */
  for (int r = 0;; r++)
    for (int c = 0; c < TCOLS; c++) if (pin_at(c, r) < 0) { L.pins[i].c = c; L.pins[i].r = r; return; }
}
/* start-pins: "#size columnas renglones" y luego "columna renglon id.desktop" (o solo el id: se acomoda solo) */
void load_pins(void) {
  free(L.pins);
  L.pins = NULL;
  L.npins = 0;
  L.tcols = 3; L.rows = 0;
  char *p = pins_path(), *s = read_file(p, NULL), *sv;
  for (char *l = s ? strtok_r(s, "\n", &sv) : NULL; l; l = strtok_r(NULL, "\n", &sv)) {
    int c = -1, r = -1, n = 0;
    if (sscanf(l, "#size %d %d", &c, &r) == 2) { L.tcols = CLAMP(c, 1, 8); L.rows = r ? CLAMP(r, 8, 24) : 0; continue; }
    if (sscanf(l, "%d %d %n", &c, &r, &n) < 2 || !n) { c = r = -1; n = 0; }
    for (int i = 0; i < L.napps; i++)
      if (!strcmp(L.apps[i].id, l + n)) {
        L.pins = realloc(L.pins, (L.npins + 1) * sizeof *L.pins);
        L.pins[L.npins].app = i; L.pins[L.npins].c = -1; L.pins[L.npins].r = -1;
        if (c >= 0 && c < TCOLS && r >= 0 && pin_at(c, r) < 0) { L.pins[L.npins].c = c; L.pins[L.npins].r = r; }
        L.npins++;
        break;
      }
  }
  for (int i = 0; i < L.npins; i++) if (L.pins[i].c < 0) pin_free_cell(i);
  free(s); free(p);
}
void save_pins(void) {
  char *p = pins_path(), *tmp;
  if (asprintf(&tmp, "%s.tmp", p) >= 0) {
    FILE *f = fopen(tmp, "we");
    if (f) {
      fprintf(f, "#size %d %d\n", L.tcols, L.rows);
      for (int i = 0; i < L.npins; i++) fprintf(f, "%d %d %s\n", L.pins[i].c, L.pins[i].r, L.apps[L.pins[i].app].id);
      fclose(f);
      rename(tmp, p);
    }
    free(tmp);
  }
  free(p);
}
int tile_pin_of(int app) { for (int i = 0; i < L.npins; i++) if (L.pins[i].app == app) return i; return -1; }
void reflow_pins(void) { /* menos columnas: los que quedan fuera buscan lugar */
  for (int i = 0; i < L.npins; i++) if (L.pins[i].c >= TCOLS) { L.pins[i].c = L.pins[i].r = -1; }
  for (int i = 0; i < L.npins; i++) if (L.pins[i].c < 0) pin_free_cell(i);
}
static char letter_of(const char *n) { int c = toupper((unsigned char)(n && *n ? *n : '#')); return c >= 'A' && c <= 'Z' ? c : '#'; }
static int cmp_name(const void *x, const void *y) {
  App *a = &L.apps[*(const int *)x], *b = &L.apps[*(const int *)y];
  char la = letter_of(a->name), lb = letter_of(b->name);
  if (la != lb) return la == '#' ? -1 : lb == '#' ? 1 : la - lb;
  return strcasecmp(a->name, b->name);
}
static int cmp_uses(const void *x, const void *y) { return L.apps[*(const int *)y].uses - L.apps[*(const int *)x].uses; }
static void ent_add(int app, char letter) {
  L.ent[L.nent].app = app; L.ent[L.nent++].letter = letter;
}
int start_list_rows(void) { return start_rows() - (L.q[0] ? 1 : 0); }
bool ent_is_app(int e) { return e >= 0 && e < L.nent && L.ent[e].app >= 0; }
void start_build(void) {
  /* Each app needs at most one heading and one row, plus six frequent rows. */
  if (!L.ent) L.ent = calloc(2 * L.napps + 6, sizeof *L.ent);
  L.nent = 0;
  if (!L.ent) return;
  int *ix = malloc(MAX(1, L.napps) * sizeof *ix), n = 0;
  if (!ix) return;
  for (int i = 0; i < L.napps; i++) if ((L.apps[i].score = app_score(&L.apps[i])) > 0) ix[n++] = i;
  if (L.q[0]) { /* buscando: los resultados, el mejor primero */
    qsort(ix, n, sizeof *ix, cmp_app);
    for (int i = 0; i < n; i++) ent_add(ix[i], 0);
  } else {
    if (S.menu_frequent) { /* "Most used": las 5 mas abiertas */
      int *u = malloc(MAX(1, n) * sizeof *u), k = 0;
      for (int i = 0; i < n; i++) if (L.apps[ix[i]].uses > 0) u[k++] = ix[i];
      qsort(u, k, sizeof *u, cmp_uses);
      if (!k) { /* recien instalado: navegador, archivos, terminal, editor y Settings, como Windows trae sus fijas */
        static const char *seed[][5] = {
          {"firefox.desktop", "librewolf.desktop", "chromium.desktop", "brave-browser.desktop", "google-chrome.desktop"},
          {"org.kde.dolphin.desktop", "thunar.desktop", "pcmanfm.desktop", "org.gnome.Nautilus.desktop", "nemo.desktop"},
          {"foot.desktop", "org.kde.konsole.desktop", "Alacritty.desktop", "kitty.desktop", "org.gnome.Console.desktop"},
          {"org.kde.kate.desktop", "org.xfce.mousepad.desktop", "org.gnome.TextEditor.desktop", "org.kde.kwrite.desktop", "gedit.desktop"},
          {"labwc-settings.desktop"}};
        for (int g = 0; g < 5; g++)
          for (int j = 0; j < 5 && seed[g][j]; j++) {
            int f = -1;
            for (int i = 0; i < n && f < 0; i++) if (!strcmp(L.apps[ix[i]].id, seed[g][j])) f = ix[i];
            if (f >= 0) { u[k++] = f; break; }
          }
      }
      if (k) ent_add(-1, '*');
      for (int i = 0; i < MIN(k, 5); i++) ent_add(u[i], 0);
      free(u);
    }
    qsort(ix, n, sizeof *ix, cmp_name);
    char last = 0;
    for (int i = 0; i < n; i++) {
      char l = letter_of(L.apps[ix[i]].name);
      if (l != last) { ent_add(-1, l); last = l; }
      ent_add(ix[i], 0);
    }
  }
  free(ix);
  L.top = 0; L.off = 0;
  L.sel = 0;
  while (L.sel < L.nent && !ent_is_app(L.sel)) L.sel++;
}
static void start_scroll_to(int e) {
  if (e < L.top) L.top = e;
  if (e >= L.top + start_list_rows()) L.top = e - start_list_rows() + 1;
  L.top = CLAMP(L.top, 0, MAX(0, L.nent - start_list_rows()));
  L.off = 0;
}
void start_move(int d) {
  int e = L.sel;
  for (int k = 0; k < L.nent; k++) {
    e += d;
    if (e < 0 || e >= L.nent) return;
    if (ent_is_app(e)) break;
  }
  if (!ent_is_app(e)) return;
  L.sel = e;
  L.kbd = true;
  start_scroll_to(e);
  surf_dirty(&L.surf);
}
void pop_open(int x, int y, int app) {
  L.pop_n = 0;
  L.pop_app = app;
  #define POP(l, id) (L.pop_lbl[L.pop_n] = l, L.pop_id[L.pop_n++] = id)
  pop_free_actions();
  if (app >= 0) { /* primero lo de la app, como la lista de saltos de Windows */
    load_actions(&L.apps[app]);
    for (int i = 0; i < L.pop_nact; i++) POP(L.pop_name[i], 100 + i);
  }
  if (app >= 0) POP(tile_pin_of(app) >= 0 ? "Unpin from Start" : "Pin to Start", 10);
  if (app >= 0) POP(taskbar_pinned(L.apps[app].id) ? "Unpin from taskbar" : "Pin to taskbar", 11);
  if (app >= 0) { if (strstr(L.apps[app].exec, "flatpak run")) POP("Uninstall", 12); } /* Flatpak: se quita sin contrasena */
  else if (app == -2) { POP("Lock", 0); POP("Sign out", 3); }
  else { POP("Sleep", 1); if (can_hibernate()) POP("Hibernate", 2); POP("Shut down", 5); POP("Restart", 4); }
  #undef POP
  int w = 180, h = L.pop_n * SROW + 2;
  L.pop_x = CLAMP(x, 0, L.surf.w - w);
  L.pop_y = CLAMP(y - (app < 0 ? h : 0), 0, L.surf.h - h); /* los de la barra lateral se abren hacia arriba */
  L.hz = Z_POP; L.hi = 0;
  surf_dirty(&L.surf);
}
void pop_act(int k) {
  int id = L.pop_id[k], app = L.pop_app;
  L.pop_n = 0;
  if (id >= 100 && id - 100 < L.pop_nact && app >= 0) {
    app_exec(L.pop_exec[id - 100], L.apps[app].term);
    save_use(&L.apps[app]);
    launcher_close();
    return;
  }
  if (id == 10 && app >= 0) {
    int p = tile_pin_of(app);
    if (p >= 0) { memmove(&L.pins[p], &L.pins[p + 1], (L.npins - p - 1) * sizeof *L.pins); L.npins--; }
    else {
      L.pins = realloc(L.pins, (L.npins + 1) * sizeof *L.pins);
      L.pins[L.npins].app = app; L.pins[L.npins].c = -1;
      L.npins++;
      pin_free_cell(L.npins - 1);
    }
    save_pins();
    L.ttop = 0;
    if (!L.q[0]) surf_resize(&L.surf, launcher_width(), launcher_height()); /* aparece o se va la columna de mosaicos */
  } else if (id == 11 && app >= 0) taskbar_pin(L.apps[app].id, !taskbar_pinned(L.apps[app].id));
  else if (id == 12 && app >= 0) { /* en una terminal: flatpak pregunta antes de borrar */
    char fid[256];
    snprintf(fid, sizeof fid, "%s", L.apps[app].id);
    char *d = strstr(fid, ".desktop");
    if (d) *d = 0;
    const char *v[] = {term_path, "-e", "sh", "-c", "flatpak uninstall \"$1\"; echo; echo 'Press Enter to close'; read x", "sh", fid, NULL};
    spawn(v, -1);
    launcher_close();
    return;
  }
  else if (id < 6) { pwr_run(id); return; }
  surf_dirty(&L.surf);
}
void rail_act(int i) {
  switch (i) {
  case R_USER: case R_POWER: pop_open(1, rail_y(i), i == R_USER ? -2 : -1); return;
  case R_SETTINGS: launcher_close(); open_settings(NULL); return;
  }
}
int rail_y(int i) { return L.surf.h - PAD - (R_N - i) * 48; }
/* que hay en x,y */
int start_hit(int x, int y, int *idx) {
  *idx = -1;
  if (L.pop_n) {
    if (x >= L.pop_x && x < L.pop_x + 180 && y >= L.pop_y + 1 && y < L.pop_y + 1 + L.pop_n * SROW) { *idx = (y - L.pop_y - 1) / SROW; return Z_POP; }
    return Z_NONE;
  }
  if (x < RAIL_W) {
    for (int i = 0; i < R_N; i++) if (y >= rail_y(i) && y < rail_y(i) + 48) { *idx = i; return Z_RAIL; }
    return Z_NONE;
  }
  int lx = RAIL_W, lw = S.menu_width - RAIL_W;
  if (x < lx + lw) {
    if (L.grid) {
      int cw = lw / 4, c = (x - lx) / cw, r = (y - PAD) / 48;
      if (y >= PAD && c < 4 && r * 4 + c < 27) { *idx = r * 4 + c; return Z_GRID; }
      return Z_NONE;
    }
    int y0 = PAD + (L.q[0] ? SROW : 0);
    if (y < y0) return Z_NONE;
    int e = L.top + (y - y0 + L.off) / SROW;
    if ((y - y0) / SROW < start_list_rows() && e < L.nent) { *idx = e; return Z_LIST; }
    return Z_NONE;
  }
  int tx = x - S.menu_width - PAD, ty = y - PAD;
  if (tx < 0 || ty < 0) return Z_NONE;
  int c = tx / (TILE + TGAP), r = ty / (TILE + TGAP) + L.ttop, t = pin_at(c, r);
  if (c < TCOLS && tx % (TILE + TGAP) < TILE && ty % (TILE + TGAP) < TILE && t >= 0) { *idx = t; return Z_TILE; }
  return Z_NONE;
}

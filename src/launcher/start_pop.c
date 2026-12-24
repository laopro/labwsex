/* launcher/start_pop.c: menu chico dentro de Inicio: energia, usuario, y anclar o acciones de una app */
#include "launcher/launcher.h"

enum { W = 180, MAXN = 16, DO_APP = P_N, DO_TILE, DO_TASKBAR, DO_UNINSTALL };
static struct { int n, x, y, app; struct { int act; const char *label; char *name, *exec; } it[MAXN]; } pop;

bool pop_open(void) { return pop.n; }
void pop_close(void) {
  for (int i = 0; i < pop.n; i++) { free(pop.it[i].name); free(pop.it[i].exec); }
  pop.n = 0;
}
static void add(int act, const char *label) {
  if (pop.n == MAXN) return;
  memset(&pop.it[pop.n], 0, sizeof *pop.it);
  pop.it[pop.n].act = act;
  pop.it[pop.n++].label = label;
}
/* acciones del .desktop (Firefox: New Window...): Actions=a;b; y sus [Desktop Action a] con Name y Exec */
static void add_actions(App *a) {
  FILE *f = fopen(a->path, "re");
  if (!f) return;
  char line[1024], *list = NULL, *name = NULL, *exec = NULL;
  int best = 1, rank;
  bool entry = false, act = false;
  for (;;) {
    bool eof = !fgets(line, sizeof line, f);
    line[strcspn(line, "\r\n")] = 0;
    if (eof || line[0] == '[') {
      if (act && name && exec && pop.n < 8) { /* cierra la accion anterior */
        add(DO_APP, name);
        pop.it[pop.n - 1].name = name; pop.it[pop.n - 1].exec = exec;
        name = exec = NULL;
      }
      free(name); free(exec);
      name = exec = NULL;
      best = 1;
      if (eof) break;
      entry = !strcmp(line, "[Desktop Entry]");
      char id[256] = "";
      if (!strncmp(line, "[Desktop Action ", 16)) snprintf(id, sizeof id, ";%.*s;", (int)strcspn(line + 16, "]"), line + 16);
      act = *id && list && strstr(list, id);
      continue;
    }
    char *v = strchr(line, '=');
    if (!v) continue;
    *v++ = 0;
    if (entry && !strcmp(line, "Actions")) { free(list); if (asprintf(&list, ";%s;", v) < 0) list = NULL; }
    else if (act && (rank = name_rank(line)) >= best) { free(name); name = strdup(v); best = rank; }
    else if (act && !strcmp(line, "Exec")) { free(exec); exec = strdup(v); }
  }
  free(list);
  fclose(f);
}
void pop_show(int x, int y, int app) {
  pop_close();
  pop.app = app;
  if (app >= 0) { /* primero lo de la app, como la lista de saltos de Windows */
    App *a = &L.apps[app];
    add_actions(a);
    add(DO_TILE, tile_of(app) >= 0 ? "Unpin from Start" : "Pin to Start");
    add(DO_TASKBAR, taskbar_pinned(a->id) ? "Unpin from taskbar" : "Pin to taskbar");
    if (strstr(a->exec, "flatpak run")) add(DO_UNINSTALL, "Uninstall"); /* Flatpak: se quita sin contrasena */
  } else {
    static const int USER[] = {P_LOCK, P_SIGN_OUT, -1}, POWER_MENU[] = {P_SLEEP, P_HIBERNATE, P_SHUT_DOWN, P_RESTART, -1};
    for (const int *p = app == POP_USER ? USER : POWER_MENU; *p >= 0; p++)
      if (*p != P_HIBERNATE || can_hibernate()) add(*p, POWER[*p].label);
  }
  int h = pop.n * SROW + 2;
  pop.x = CLAMP(x, 0, L.surf.w - W);
  pop.y = CLAMP(y - (app < 0 ? h : 0), 0, L.surf.h - h); /* los de la barra lateral se abren hacia arriba */
  L.hz = Z_NONE;
  L.hi = -1;
  surf_dirty(&L.surf);
}
int pop_at(int x, int y) {
  int k = (y - pop.y - 1) / SROW;
  return x >= pop.x && x < pop.x + W && y > pop.y && k < pop.n ? k : -1;
}
void pop_run(int k) {
  int act = pop.it[k].act;
  App *a = pop.app >= 0 ? &L.apps[pop.app] : NULL;
  char *exec = pop.it[k].exec;
  pop.it[k].exec = NULL;
  pop_close();
  if (act == DO_TILE || act == DO_TASKBAR) {
    if (act == DO_TILE) tile_toggle(pop.app); else taskbar_pin(a->id, !taskbar_pinned(a->id));
    start_resize(); /* aparece o se va la columna de mosaicos */
    return;
  }
  if (act == DO_APP) { app_exec(exec, a->term); app_used(a); }
  else if (act == DO_UNINSTALL) { /* en una terminal: flatpak pregunta antes de borrar */
    char id[256];
    snprintf(id, sizeof id, "%.*s", (int)(strlen(a->id) - strlen(".desktop")), a->id);
    const char *v[] = {term_path, "-e", "sh", "-c", "flatpak uninstall \"$1\"; echo; echo 'Press Enter to close'; read x", "sh", id, NULL};
    spawn(v, -1);
  }
  free(exec);
  launcher_close();
  if (act < P_N) power_do(POWER[act].act);
}
void pop_key(uint32_t sym) {
  int d = sym == XKB_KEY_Down || sym == XKB_KEY_KP_Down || sym == XKB_KEY_Tab ? 1 : sym == XKB_KEY_Up || sym == XKB_KEY_KP_Up ? -1 : 0;
  bool on = L.hz == Z_POP && L.hi >= 0;
  if (sym == XKB_KEY_Escape) pop_close();
  else if (d) { L.hi = on ? (L.hi + d + pop.n) % pop.n : d > 0 ? 0 : pop.n - 1; L.hz = Z_POP; }
  else if ((sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) && on) { pop_run(L.hi); return; }
  surf_dirty(&L.surf);
}
void pop_paint(Ctx *c) {
  if (!pop.n) return;
  int h = pop.n * SROW + 2, inset = pop.app < 0 ? 46 : 14;
  fill(c, pop.x, pop.y, W, h, C_BG);
  frame(c, pop.x, pop.y, W, h, C_BORDER);
  for (int k = 0; k < pop.n; k++) {
    int y = pop.y + 1 + k * SROW;
    if (L.hz == Z_POP && L.hi == k) fill(c, pop.x + 1, y, W - 2, SROW, C_HOVER);
    if (pop.app < 0) app_icon(c, POWER[pop.it[k].act].icon, pop.x + 13, y + 9, 18);
    text_draw(c, F_NORMAL, pop.x + inset, y, SROW, W - inset - 10, C_FG, pop.it[k].label);
  }
}

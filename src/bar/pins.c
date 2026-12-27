/* bar/pins.c: apps ancladas: archivo taskbar-pins, abrirlas, moverlas y su menu */
#include "bar/bar.h"

TPin *pins;
int npins;
static char *pin_key(const char *id) { /* "firefox.desktop" -> "firefox" para desktop_lookup */
  size_t n = strlen(id);
  return n > 8 && !strcmp(id + n - 8, ".desktop") ? strndup(id, n - 8) : strdup(id);
}
static void pin_add(const char *id) {
  char *k = pin_key(id), *icon = desktop_lookup(k, "Icon"), *name = desktop_lookup(k, "Name");
  free(k);
  if (!name) { free(icon); return; } /* desinstalada */
  pins = realloc(pins, (npins + 1) * sizeof *pins);
  pins[npins++] = (TPin){strdup(id), icon ? icon : strdup("application-x-executable"), name};
}
void pins_load(void) {
  char *s = read_in(G.cfg, "taskbar-pins"), *rest = s, *l;
  while ((l = strsep(&rest, "\n"))) if (*l) pin_add(l);
  free(s);
}
void pins_save(void) {
  char *p = path_join(G.cfg, "taskbar-pins");
  FILE *f = save_begin(p);
  for (int i = 0; f && i < npins; i++) fprintf(f, "%s\n", pins[i].id);
  save_end(f, p, true);
  free(p);
}
int pin_of(const char *id) {
  for (int i = 0; id && i < npins; i++) if (!strcmp(pins[i].id, id)) return i;
  return -1;
}
bool taskbar_pinned(const char *id) { return pin_of(id) >= 0; }
void taskbar_pin(const char *id, bool on) {
  int i = pin_of(id);
  if (on && i < 0) pin_add(id);
  else if (!on && i >= 0) {
    free(pins[i].id); free(pins[i].icon); free(pins[i].name);
    memmove(&pins[i], &pins[i + 1], (npins - i - 1) * sizeof *pins);
    npins--;
  } else return;
  pins_save();
  bar_dirty_all();
}
/* agrupar: queda el primer boton de cada app */
static int group_slots(Slot *sl, int n) {
  int m = 0;
  for (int k = 0; k < n; k++) {
    bool dup = false;
    for (int j = 0; j < m && sl[k].w; j++) dup |= sl[j].w && win_same_app(sl[j].w, sl[k].w);
    if (!dup) sl[m++] = sl[k];
  }
  return m;
}
int task_slots(Slot *out, int max) { /* los botones de la barra en su orden: lo mismo que se dibuja y que cuentan Win+1..9 */
  int n = 0, i;
  Win *w;
  for (int p = 0; p < npins && n < max; p++) {
    bool any = false;
    i = 0;
    wl_list_for_each(w, &wins, link) {
      if (n < max && w->desk && !strcmp(w->desk, pins[p].id)) { out[n++] = (Slot){w, p, i}; any = true; }
      i++;
    }
    if (!any && n < max) out[n++] = (Slot){NULL, p, -1};
  }
  i = 0;
  wl_list_for_each(w, &wins, link) { if (n < max && (!npins || pin_of(w->desk) < 0)) out[n++] = (Slot){w, -1, i}; i++; }
  return S.task_group ? group_slots(out, n) : n;
}
/* el anclado p pasa al lugar del anclado que esta bajo el raton; devuelve su nuevo numero */
int pin_move(int p, int to) {
  if (p < 0 || to < 0 || p == to || p >= npins || to >= npins) return p;
  TPin t = pins[p];
  if (p < to) memmove(&pins[p], &pins[p + 1], (to - p) * sizeof *pins);
  else memmove(&pins[to + 1], &pins[to], (p - to) * sizeof *pins);
  pins[to] = t;
  bar_dirty_all();
  return to;
}
void pin_launch(int p) {
  char *k = pin_key(pins[p].id);
  launch_desktop(k);
  free(k);
}
/* clic derecho en una anclada cerrada: abrirla o quitarla */
static void pin_action(int id, void *data) {
  int p = (int)(intptr_t)data;
  if (p >= npins) return;
  if (id == 1) pin_launch(p);
  else if (id == 2) taskbar_pin(pins[p].id, false);
}
void pin_menu(Surf *bar, int p, int x, int width) {
  MItem *it = calloc(2, sizeof *it);
  it[0] = (MItem){strdup(pins[p].name), 1, true};
  it[1] = (MItem){strdup("Unpin from taskbar"), 2, true};
  menu_show(bar, x, width, it, 2, pin_action, (void *)(intptr_t)p, NULL);
}

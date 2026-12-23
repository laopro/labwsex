/* bar/layouts.c: idioma del teclado: lista, cual esta activo, cambiarlo y su menu */
#include "bar/bar.h"

char layout_text[8];
static void xkb_env(void);

char *layouts[4];
int nlayouts;
void refresh_layout(void) {
  bool second = false;
  for (int i = 0; i < nleds && !second; i++) {
    char *v = first_line(led_paths[i]);
    second = v && atoi(v);
    free(v);
  }
  const char *s = nlayouts > 1 ? layouts[second ? 1 : 0] : "";
  if (strcmp(s, layout_text)) {
    snprintf(layout_text, sizeof layout_text, "%s", s);
    bar_dirty_all();
    lock_dirty();
    if (session_ready && *s) session_put("keyboard", s);
  }
}
void layouts_load(void) {
  xkb_env();
  for (int i = 0; i < nlayouts; i++) free(layouts[i]);
  nlayouts = 0;
  const char *l = getenv("XKB_DEFAULT_LAYOUT");
  char *ls = strdup(l && *l ? l : "us"), *save, *t;
  for (t = strtok_r(ls, ",", &save); t && nlayouts < 4; t = strtok_r(NULL, ",", &save)) {
    char *u = strndup(t, 2);
    for (char *q = u; *q; q++) *q = *q >= 'a' && *q <= 'z' ? *q - 32 : *q;
    layouts[nlayouts++] = u;
  }
  free(ls);
}
bool layout_told; /* Win+Espacio avisa por el fifo ("labwc-msg layout"): no hace falta mirar cada segundo */
static int layout_later(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  layouts_load();
  refresh_layout();
  return 0;
}
void bar_layout_changed(void) { timer_after(150, layout_later, NULL); }

/* los teclados se leen de environment (lo que carga labwc): las variables de la barra se quedan viejas
 * si se cambiaron en Settings o desde el menu del idioma antes de que la barra se reiniciara */
static void xkb_env(void) {
  char *p = path_join(G.cfg, "environment"), *s = read_file(p, NULL);
  free(p);
  for (char *l = s, *e; l && *l; l = e) {
    e = l + strcspn(l, "\n");
    if (*e) *e++ = 0;
    char *eq = strchr(l, '=');
    if (eq && !strncmp(l, "XKB_DEFAULT_", 12)) { *eq = 0; setenv(l, eq + 1, 1); }
  }
  free(s);
}
void bt_watch(void) {
  if (!G.sys) return;
  sd_bus_match_signal(G.sys, NULL, "org.bluez", NULL, "org.freedesktop.DBus.Properties", "PropertiesChanged", bt_changed, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", bt_owner, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager'", bt_owner, NULL); /* adaptador conectado o quitado */
  bt_query();
}
/* elegir teclado desde la barra: el elegido pasa al primer lugar del environment y labwc --reconfigure
 * lo carga (labwc vuelve al primero al recargar); Win+Espacio sigue alternando */
static void swap_field(char *list, int i, char *out, size_t n) { /* "a,b,c": el campo i pasa a ser el primero */
  char *f[4] = {0}, *c = strdup(list), *q = c, *t;
  int k = 0;
  while (k < 4 && (t = strsep(&q, ","))) f[k++] = t;
  if (i < k) { char *t = f[0]; f[0] = f[i]; f[i] = t; }
  out[0] = 0;
  for (int j = 0; j < k; j++) { if (j) strncat(out, ",", n - strlen(out) - 1); strncat(out, f[j], n - strlen(out) - 1); }
  free(c);
}
void layout_pick(int i) {
  if (i <= 0 || i >= nlayouts || !strcmp(layout_text, layouts[i])) {
    if (i == 0 && strcmp(layout_text, layouts[0])) { const char *v[] = {"labwc", "--reconfigure", NULL}; spawn(v, -1); bar_layout_changed(); }
    return;
  }
  char *p = path_join(G.cfg, "environment"), *src = read_file(p, NULL);
  if (!src) { free(p); return; }
  size_t n = strlen(src) + 64;
  char *o = malloc(n), *d = o;
  for (char *l = src, *e; *l; l = e) {
    e = l + strcspn(l, "\n");
    char line[512];
    snprintf(line, sizeof line, "%.*s", (int)(e - l), l);
    if (*e) e++;
    char *eq = strchr(line, '=');
    if (eq && (!strncmp(line, "XKB_DEFAULT_LAYOUT=", 19) || !strncmp(line, "XKB_DEFAULT_VARIANT=", 20))) {
      char v[256];
      *eq = 0;
      swap_field(eq + 1, i, v, sizeof v);
      setenv(line, v, 1);
      d += snprintf(d, n - (d - o), "%s=%s\n", line, v);
    } else d += snprintf(d, n - (d - o), "%s\n", line);
  }
  char *tmp = path_join(G.cfg, ".environment.tmp");
  FILE *f = fopen(tmp, "we");
  if (f) { fputs(o, f); fclose(f); rename(tmp, p); }
  free(tmp); free(p); free(src); free(o);
  char *t = layouts[0]; layouts[0] = layouts[i]; layouts[i] = t;
  const char *v[] = {"labwc", "--reconfigure", NULL};
  spawn(v, -1);
  bar_layout_changed();
}
/* pantalla de bloqueo: el idioma actual y pasar al siguiente con un clic */
const char *bar_layout_name(void) { return nlayouts > 1 ? layout_text : ""; }
const char *layout_code(int i) { return i >= 0 && i < nlayouts ? layouts[i] : NULL; }
void layout_menu(Surf *bar, int x, int w) {
  layouts_load();
  refresh_layout();
  if (nlayouts > 1) pane_toggle(PANE_LANG, bar, x, w);
}

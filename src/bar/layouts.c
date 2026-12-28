/* bar/layouts.c: idioma del teclado: lista, cual esta activo, cambiarlo, recordarlo entre sesiones y su menu */
#include "bar/bar.h"

char layout_text[8];
static void xkb_env(void);
static char *layouts[4];
int nlayouts;
static char *led_paths[8]; /* luz de Bloq Despl: encendida con el segundo teclado (grp_led:scroll) */
static int nleds;
static void leds_find(void) {
  DIR *d = opendir("/sys/class/leds");
  struct dirent *e;
  while (d && (e = readdir(d)) && nleds < 8)
    if (strstr(e->d_name, "::scrolllock") && asprintf(&led_paths[nleds], "/sys/class/leds/%s/brightness", e->d_name) > 0) nleds++;
  if (d) closedir(d);
}
/* el ultimo usado: "keyboard=US" en ~/.config/labwc/state. Wi-Fi y Bluetooth los recuerda el sistema */
static bool restored; /* ya se puso el de la sesion anterior: desde aqui se guardan los cambios */
static void remember(void) {
  char line[32];
  snprintf(line, sizeof line, "keyboard=%s\n", layout_text);
  save_cfg("state", line);
}
void refresh_layout(void) {
  bool second = false;
  for (int i = 0; nlayouts > 1 && i < nleds && !second; i++) {
    char *v = read_file(led_paths[i], NULL);
    second = v && atoi(v);
    free(v);
  }
  const char *s = nlayouts > 1 ? layouts[second ? 1 : 0] : "";
  if (strcmp(s, layout_text)) {
    snprintf(layout_text, sizeof layout_text, "%s", s);
    bar_dirty_all();
    lock_dirty();
    if (restored && *s) remember();
  }
}
static void layouts_load(void) {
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
void layouts_init(void) {
  layouts_load();
  leds_find();
  const char *opt = getenv("XKB_DEFAULT_OPTIONS");
  char *rc = read_in(G.cfg, "rc.xml");
  layout_told = opt && strstr(opt, "grp:win_space_toggle") && rc && strstr(rc, "labwc-msg layout");
  free(rc);
}
static int layout_later(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  layouts_load();
  refresh_layout();
  return 0;
}
int layout_restore(sd_event_source *src, uint64_t t, void *u) {
  sd_event_source_unref(src);
  refresh_layout();
  char *s = read_in(G.cfg, "state"), *v = s ? strstr(s, "keyboard=") : NULL;
  if (v) {
    v += 9;
    v[strcspn(v, "\n")] = 0;
    layouts_load();
    for (int i = 1; i < nlayouts; i++) if (!strcmp(layout_code(i), v) && strcmp(layout_text, v)) { layout_pick(i); break; }
  } else if (*layout_text) remember();
  free(s);
  restored = true;
  return 0;
}
void bar_layout_changed(void) { timer_after(150, layout_later, NULL); }

/* los teclados se leen de environment (lo que carga labwc): las variables de la barra se quedan viejas
 * si se cambiaron en Settings o desde el menu del idioma antes de que la barra se reiniciara */
static void xkb_env(void) {
  char *s = read_in(G.cfg, "environment"), *rest = s, *l;
  while ((l = strsep(&rest, "\n"))) {
    char *eq = strchr(l, '=');
    if (eq && !strncmp(l, "XKB_DEFAULT_", 12)) { *eq = 0; setenv(l, eq + 1, 1); }
  }
  free(s);
}
/* elegir teclado desde la barra: el elegido pasa al primer lugar del environment y labwc --reconfigure
 * lo carga (labwc vuelve al primero al recargar); Win+Espacio sigue alternando */
static void swap_field(char *list, int i, char *out, size_t n) { /* "a,b,c": el campo i pasa a ser el primero */
  char *f[4] = {0}, *t;
  int k = 0;
  while (k < 4 && (t = strsep(&list, ","))) f[k++] = t;
  while (k <= i && k < 4) f[k++] = ""; /* variantes que no se escribieron: vacias */
  if (i < k) { char *t = f[0]; f[0] = f[i]; f[i] = t; }
  out[0] = 0;
  for (int j = 0; j < k; j++) { if (j) strncat(out, ",", n - strlen(out) - 1); strncat(out, f[j], n - strlen(out) - 1); }
}
static void layout_reload(void) {
  const char *v[] = {"labwc", "--reconfigure", NULL};
  spawn(v, -1);
  bar_layout_changed();
}
void layout_pick(int i) {
  if (i <= 0 || i >= nlayouts || !strcmp(layout_text, layouts[i])) {
    if (i == 0 && strcmp(layout_text, layouts[0])) layout_reload();
    return;
  }
  char *src = read_in(G.cfg, "environment");
  if (!src) return;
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
    } else { memcpy(d, l, e - l); d += e - l; if (d[-1] != '\n') *d++ = '\n'; *d = 0; }
  }
  save_cfg("environment", o);
  free(src); free(o);
  char *t = layouts[0]; layouts[0] = layouts[i]; layouts[i] = t;
  layout_reload();
}
/* pantalla de bloqueo: el idioma actual y pasar al siguiente con un clic */
const char *bar_layout_name(void) { return nlayouts > 1 ? layout_text : ""; }
const char *layout_code(int i) { return i >= 0 && i < nlayouts ? layouts[i] : NULL; }
void layout_menu(Surf *bar) {
  layouts_load();
  refresh_layout();
  if (nlayouts > 1) pane_toggle(PANE_LANG, bar);
}

/* launcher/search.c: busqueda de Inicio: que coincide (apps, paginas de Settings y archivos), en que orden y que hace cada una */
#include "draw/draw.h"
#include "launcher/launcher.h"

struct SearchState search;
static uintptr_t generation; /* lo que llegue de una busqueda anterior no cuenta */
static sd_event_source *timer;

/* paginas de Settings: nombre, pagina y otras palabras (tambien en espanol) */
static const struct { const char *name, *page, *words; } PAGES[] = {
    {"Settings", "Home", "configuracion ajustes opciones"},
    {"Accent color", "Personalization", "color acento tema theme apariencia personalizar"},
    {"Wallpaper", "Personalization", "fondo de pantalla background lock screen bloqueo"},
    {"Icons and mouse pointer", "Personalization", "iconos cursor puntero tema"},
    {"Move windows with Alt", "Personalization", "mover ventanas arrastrar"},
    {"Desktop icons", "Personalization", "iconos del escritorio papelera recycle bin"},
    {"Taskbar", "Taskbar", "barra de tareas reloj clock bandeja tray bateria battery boton inicio"},
    {"Keyboard", "Keyboard & mouse", "teclado idioma language layout distribucion"},
    {"Mouse and touchpad", "Keyboard & mouse", "raton velocidad aceleracion scroll tap"},
    {"Keyboard shortcuts", "Shortcuts", "atajos de teclado teclas keybinds"},
    {"Start menu", "Start menu", "menu inicio"},
    {"Alt+Tab", "Personalization", "cambiar de ventana switch windows super tab"},
    {"Power and sleep", "Power", "energia suspender apagar pantalla bloquear bateria"},
    {"Display", "Display", "pantalla monitor resolucion escala scale refresh hz brillo"},
    {"Notifications", "Notifications", "notificaciones no molestar do not disturb"},
    {"Clipboard history", "Clipboard", "portapapeles historial copiar pegar"},
    {"Default apps", "Default apps", "aplicaciones predeterminadas por defecto navegador browser abrir con"},
    {"Printers", "Printers", "print queue impresoras cups"},
    {"Startup apps", "Startup apps", "login polkit inicio automatico"},
    {"Sound", "Sound", "speakers microphone audio volumen microfono"},
    {"Network", "Network", "wifi sign in red internet"},
    {"Updates and memory", "About", "actualizar version acerca de ram"},
};
enum { NPAGES = sizeof PAGES / sizeof *PAGES, MAX_FILES = 48, TOP_APPS = 8 };

static bool has(const char *s) { return s && strcasestr(s, L.q); }
static int score(const char *name, const char *generic, const char *words, const char *exec) {
  size_t n = strlen(L.q);
  if (!strncasecmp(name, L.q, n)) return 100;
  for (const char *p = name; *p; p++) if ((*p == ' ' || *p == '-') && !strncasecmp(p + 1, L.q, n)) return 80; /* inicio de una palabra */
  return has(name) ? 60 : has(generic) || has(words) ? 40 : has(exec) ? 20 : 0;
}
static int uses(const Match *m) { return m->app && S.menu_frequent ? m->app->uses : 0; }
static int section(int kind) { return kind == APPS ? 0 : kind == SETTINGS ? 1 : kind == FILES ? 2 : 3; }
static int cmp_best(const Match *a, const Match *b) { /* a igual coincidencia, primero las apps y las mas usadas */
  if (a->score != b->score) return b->score - a->score;
  if (a->kind != b->kind) return section(a->kind) - section(b->kind);
  return uses(a) != uses(b) ? uses(b) - uses(a) : strcasecmp(a->name, b->name);
}
static int cmp_section(const void *x, const void *y) {
  const Match *a = x, *b = y;
  return a->kind != b->kind ? section(a->kind) - section(b->kind) : cmp_best(a, b);
}
/* como Windows 10: la mejor coincidencia arriba y luego por secciones (apps, ajustes, documentos, carpetas) */
static void arrange(void) {
  int best = 0;
  for (int i = 1; i < search.n; i++) if (cmp_best(&search.items[i], &search.items[best]) < 0) best = i;
  if (search.n < 2) return;
  Match t = search.items[0]; search.items[0] = search.items[best]; search.items[best] = t;
  qsort(search.items + 1, search.n - 1, sizeof t, cmp_section);
}
static void add(Match m) { if (m.score) search.items[search.n++] = m; }
void search_reset(void) {
  timer = sd_event_source_disable_unref(timer);
  generation++;
  for (int i = 0; i < search.n; i++) free(search.items[i].path);
  free(search.items);
  search = (struct SearchState){0};
}
static void found_files(const char *out, int status, void *token) {
  if ((uintptr_t)token != generation) return;
  search.pending = false;
  int had = search.n;
  char *copy = strdup(out), *p = copy, *line;
  for (int i = 1; i <= MAX_FILES && (line = strsep(&p, "\n")); i++) {
    if (!*line || line[1] != '/') continue;
    int kind = *line == 'D' ? FOLDERS : FILES;
    if (search.tab && search.tab != kind) continue;
    char *path = strdup(line + 1);
    add((Match){kind, -i, strrchr(path, '/') + 1, .path = path}); /* -i: en el orden en que llegan */
  }
  free(copy);
  if (search.n > had) arrange();
  surf_dirty(&L.surf);
}
static int find_files(sd_event_source *s, uint64_t t, void *data) {
  timer = sd_event_source_unref(s);
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  const char *argv[] = {bin, "--find", L.q, NULL};
  capture(argv, found_files, (void *)generation);
  free(bin);
  return 0;
}
void search_run(int tab) {
  search_reset();
  search.tab = tab;
  search.items = calloc(L.napps + NPAGES + MAX_FILES, sizeof *search.items);
  if (!search.items) return;
  for (int i = 0; (!tab || tab == APPS) && i < L.napps; i++) {
    App *a = &L.apps[i];
    add((Match){APPS, score(a->name, a->generic, a->keywords, a->exec), a->name, .app = a});
  }
  for (int i = 0; (tab == SETTINGS || (!tab && *L.q)) && i < NPAGES; i++)
    add((Match){SETTINGS, score(PAGES[i].name, "Settings", PAGES[i].words, NULL), PAGES[i].name, .page = PAGES[i].page});
  arrange();
  if (!tab && !*L.q) search.n = MIN(search.n, TOP_APPS); /* sin texto: las mas usadas, como Windows 10 */
  const char *second = L.q;
  if (*second) utf8_next(&second);
  if (tab != APPS && tab != SETTINGS && *second) { /* los archivos, al dejar de escribir */
    timer = timer_after(220, find_files, NULL);
    search.pending = timer;
  }
  surf_dirty(&L.surf);
}
int search_actions(void) { /* cuantas acciones tiene el elegido (la vista previa) */
  Match *m = &search.items[search.sel];
  return !search.n ? 0 : m->page ? 1 : m->app || file_properties_ok() ? 3 : 2;
}
void search_open(int action) { /* 0: abrir; app: 1 mosaico, 2 barra; archivo: 1 su carpeta, 2 propiedades */
  if (!search.n) return;
  Match *m = &search.items[search.sel];
  if (m->app && action) {
    if (action == 1) tile_toggle(m->app - L.apps);
    else taskbar_pin(m->app->id, !taskbar_pinned(m->app->id));
    surf_dirty(&L.surf);
    return;
  }
  if (m->app) app_launch(m->app);
  else if (m->page) open_settings(m->page);
  else if (action == 2) file_properties(m->path);
  else {
    char *bin = path_join(G.cfg, "files");
    if (action) m->path[MAX(1, m->name - m->path - 1)] = 0; /* su carpeta */
    const char *argv[] = {bin, m->path, NULL};
    spawn(argv, -1);
    free(bin);
  }
  launcher_close();
}

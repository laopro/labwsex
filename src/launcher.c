/* Lanzador propio (reemplaza a fuzzel): menu Inicio, menu de energia y historial del portapapeles (Win+V).
 * Vive dentro de labwc-shell: abrirlo no crea ningun proceso y al cerrarlo se libera todo
 * (lista de apps, iconos, miniaturas y teclado). */
#include "shell.h"
#include <math.h>
#include <errno.h>
#include <linux/input-event-codes.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <locale.h>
#include <sys/stat.h>
#include <sys/inotify.h>
#include <time.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { L_APPS = 1, L_POWER, L_SHUTDOWN, L_CLIP, L_EMOJI };

typedef struct {
  char *id, *name, *generic, *exec, *icon, *keywords, *path; /* path: su .desktop (acciones del clic derecho) */
  bool term, setting; /* setting: una pagina de Settings, solo sale al buscar */
  int uses, score;
} App;
typedef struct {
  char *text, *line; /* line: linea de cliphist o ruta del anclado */
  bool pin, image;
  pixman_image_t *thumb;
  bool tried;
} Clip;

static struct {
  bool open;
  int mode, sel, top, hover;
  int off; /* Inicio: pixeles bajados dentro del renglon de arriba (desplazamiento fino) */
  double acc;
  Surf surf;
  char q[128], msg[160];
  int *idx, nidx;
  App *apps;
  int napps, app_capacity;
  Clip *clips;
  int nclips;
  /* menu Inicio (Windows 10): barra lateral, lista con letras y mosaicos anclados */
  struct { int app; char letter; } *ent; /* app = -1: encabezado */
  int nent;
  struct { int app, c, r; } *pins; /* mosaicos anclados: app y casilla (columna, fila) */
  int npins, ttop, tcols, rows;    /* desplazamiento, columnas de mosaicos y alto (renglones), a gusto */
  int drag, dx, dy, px, py;        /* mosaico que se arrastra (-1 ninguno), donde se agarro y donde va */
  bool pressing, moving;
  int resizing;                    /* 1 ancho (columnas), 2 alto */
  bool grid, kbd;           /* cuadricula de letras, se movio con el teclado */
  int hz, hi;               /* bajo el puntero: zona e indice */
  int hx;                   /* Win+V: x del puntero (para el boton "...") */
  int pop_n, pop_x, pop_y, pop_app, pop_id[16]; /* menu chico dentro del Inicio (energia, anclar, acciones de la app) */
  const char *pop_lbl[16];
  char *pop_name[8], *pop_exec[8]; /* acciones del .desktop (Sober: Settings; Firefox: New Window...) */
  int pop_nact;
} L = {.hover = -1};

#define W_CLIP 380
#define W_POWER 218
#define PAD 10
#define SEARCH_H 40
#define MSG_H 26
#define ROW_H 40
#define CLIP_ROW_H 76 /* tarjeta de 70 y 6 de separacion, como Windows 10 */
#define CLIP_HEAD 44

bool launcher_open(void) { return L.open; }
bool launcher_start(void) { return L.open && L.mode == L_APPS; }
bool launcher_owns(Surf *f) { return L.open && f == &L.surf; }

static int rows_visible(void) { return L.mode == L_APPS ? S.menu_rows : L.mode == L_CLIP ? MAX(3, S.clip_rows * 2 / 3) : MAX(1, L.nidx); }
static int row_h(void) { return L.mode == L_CLIP ? CLIP_ROW_H : ROW_H; }
static bool has_search(void) { return L.mode == L_APPS; }
static int list_y(void) { return L.mode == L_CLIP ? CLIP_HEAD : PAD + (has_search() ? SEARCH_H + 6 : 0) + (L.msg[0] ? MSG_H : 0); }
#define RAIL_W 48
#define SROW 36
#define TILE 100
#define TGAP 4
#define TCOLS L.tcols
#define EDGE 6
static int start_rows(void) { return L.rows ? L.rows : MAX(S.menu_rows, 8); }
static int tiles_w(void) { return L.npins ? 2 * PAD + TCOLS * TILE + (TCOLS - 1) * TGAP : 0; }
static int width(void) { return L.mode == L_EMOJI ? emoji_w() : L.mode == L_SHUTDOWN ? 440 : L.mode == L_APPS ? S.menu_width + tiles_w() : L.mode == L_CLIP ? W_CLIP : W_POWER; }
static int height(void) { return L.mode == L_EMOJI ? emoji_h() : L.mode == L_SHUTDOWN ? 304 : L.mode == L_APPS ? 2 * PAD + start_rows() * SROW : list_y() + rows_visible() * row_h() + PAD; }

/* ================= apps (.desktop) ================= */
static bool list_has(const char *list, const char *word) { /* "a;b;c" contiene word */
  size_t n = strlen(word);
  for (const char *p = list; p && *p;) {
    const char *e = strchr(p, ';');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    if (l == n && !strncmp(p, word, n)) return true;
    p = e ? e + 1 : NULL;
  }
  return false;
}
static bool desktop_match(const char *list) { /* alguno de XDG_CURRENT_DESKTOP (labwc:wlroots) */
  const char *cd = getenv("XDG_CURRENT_DESKTOP");
  char buf[128], *sv;
  snprintf(buf, sizeof buf, "%s", cd ? cd : "labwc");
  for (char *t = strtok_r(buf, ":", &sv); t; t = strtok_r(NULL, ":", &sv))
    if (list_has(list, t)) return true;
  return false;
}
static App *new_app(void) {
  if (L.napps == L.app_capacity) {
    int cap = L.app_capacity ? L.app_capacity * 2 : 64;
    App *apps = reallocarray(L.apps, cap, sizeof *apps);
    if (!apps) return NULL;
    L.apps = apps;
    L.app_capacity = cap;
  }
  return &L.apps[L.napps++];
}
static void load_desktop(const char *path, const char *id, const char *lang, const char *lang2) {
  for (int i = 0; i < L.napps; i++) if (!strcmp(L.apps[i].id, id)) return; /* el del usuario gana */
  DEntry e;
  if (!dentry_read(path, lang, lang2, &e)) return;
  if (e.app && !e.hidden && !e.nodisplay && e.name && e.exec && (!e.only || desktop_match(e.only)) && !(e.not && desktop_match(e.not))) {
    App *a = new_app();
    if (!a) { dentry_free(&e); return; }
    a->id = strdup(id);
    a->path = strdup(path);
    a->name = e.name; a->generic = e.generic; a->exec = e.exec; a->icon = e.icon; a->keywords = e.keywords;
    e.name = e.generic = e.exec = e.icon = e.keywords = NULL;
    a->term = e.term;
    a->setting = false;
    a->uses = 0;
  }
  dentry_free(&e);
}
/* Watch only during use and the short reopen interval. Drain on demand. */
static int app_watch = -1;
static sd_event_source *app_expiry;
static void release_apps(void) {
  if (app_watch >= 0) close(app_watch);
  app_watch = -1;
  for (int i = 0; i < L.napps; i++) {
    App *a = &L.apps[i];
    free(a->id); free(a->name); free(a->generic); free(a->exec); free(a->icon); free(a->keywords); free(a->path);
  }
  free(L.apps);
  L.apps = NULL;
  L.napps = L.app_capacity = 0;
}
static int expire_apps(sd_event_source *src, uint64_t t, void *data) {
  app_expiry = sd_event_source_unref(src);
  release_apps();
  malloc_trim(0);
  return 0;
}
static void scan_dir(const char *dir, const char *lang, const char *lang2) {
  DIR *d = opendir(dir);
  if (d && app_watch >= 0 && inotify_add_watch(app_watch, dir, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO |
      IN_CLOSE_WRITE | IN_ATTRIB | IN_MOVE_SELF | IN_DELETE_SELF) < 0) {
    close(app_watch);
    app_watch = -1;
  }
  struct dirent *e;
  while (d && (e = readdir(d))) {
    size_t n = strlen(e->d_name);
    if (n < 9 || strcmp(e->d_name + n - 8, ".desktop")) continue;
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
    load_desktop(p, e->d_name, lang, lang2);
  }
  if (d) closedir(d);
}
static char *counts_path(void) {
  char *base = xdg_dir("XDG_CACHE_HOME", ".cache");
  char *dir = path_join(base, "labwc-shell");
  mkdir(dir, 0700);
  char *p = path_join(dir, "launch-counts");
  free(base); free(dir);
  return p;
}
/* paginas de Settings en la busqueda del menu Inicio: {nombre, pagina, otras palabras (tambien en espanol)} */
static void load_settings(void) {
  static const char *const SET[][3] = {
      {"Settings", "Personalization", "configuracion ajustes opciones"},
      {"Accent color", "Personalization", "color acento tema theme apariencia personalizar"},
      {"Wallpaper", "Personalization", "fondo de pantalla background lock screen bloqueo"},
      {"Icons and mouse pointer", "Personalization", "iconos cursor puntero tema"},
      {"Window title bar and text size", "Personalization", "barra de titulo tamano letra fuente font ventanas"},
      {"Move windows with Alt", "Personalization", "mover ventanas arrastrar"},
      {"Desktop icons", "Personalization", "iconos del escritorio papelera recycle bin"},
      {"Taskbar", "Taskbar", "barra de tareas reloj clock bandeja tray bateria battery boton inicio"},
      {"Keyboard", "Keyboard & mouse", "teclado idioma language layout distribucion"},
      {"Mouse and touchpad", "Keyboard & mouse", "raton velocidad aceleracion scroll tap"},
      {"Keyboard shortcuts", "Shortcuts", "atajos de teclado teclas keybinds"},
      {"Start menu and Alt+Tab", "Start menu", "menu inicio cambiar de ventana"},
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
  for (size_t i = 0; i < sizeof SET / sizeof *SET; i++) {
    App *a = new_app();
    if (!a) return;
    char id[32], exec[128];
    snprintf(id, sizeof id, "cfg:%zu", i);
    snprintf(exec, sizeof exec, "\"$HOME\"/.config/labwc/bin/labwc-settings '%s'", SET[i][1]);
    *a = (App){.id = strdup(id), .name = strdup(SET[i][0]), .generic = strdup("Settings"), .exec = strdup(exec),
               .icon = strdup("preferences-system"), .keywords = strdup(SET[i][2]), .setting = true};
  }
}
static void load_apps(void) {
  app_expiry = sd_event_source_disable_unref(app_expiry);
  char events[4096];
  if (L.apps && app_watch >= 0 && read(app_watch, events, sizeof events) < 0 && errno == EAGAIN) return;
  release_apps();
  app_watch = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
  const char *lc = getenv("LC_MESSAGES");
  if (!lc || !*lc) lc = getenv("LC_ALL");
  if (!lc || !*lc) lc = getenv("LANG");
  char lang[16] = "", lang2[8] = "";
  if (lc) {
    snprintf(lang, sizeof lang, "%s", lc);
    lang[strcspn(lang, ".@")] = 0;
    snprintf(lang2, sizeof lang2, "%s", lang);
    lang2[strcspn(lang2, "_")] = 0;
  }
  char *home = xdg_dir("XDG_DATA_HOME", ".local/share");
  char *ud = path_join(home, "applications");
  scan_dir(ud, lang, lang2);
  free(ud); free(home);
  const char *dd = getenv("XDG_DATA_DIRS");
  char buf[2048], *sv;
  snprintf(buf, sizeof buf, "%s", dd && *dd ? dd : "/usr/local/share:/usr/share");
  for (char *t = strtok_r(buf, ":", &sv); t; t = strtok_r(NULL, ":", &sv)) {
    char p[1024];
    snprintf(p, sizeof p, "%s/applications", t);
    scan_dir(p, lang, lang2);
  }
  load_settings();
  /* veces que se abrio cada app: las mas usadas salen primero */
  char *cp = counts_path(), *s = read_file(cp, NULL);
  char *sv3;
  for (char *l = s ? strtok_r(s, "\n", &sv3) : NULL; l; l = strtok_r(NULL, "\n", &sv3)) {
    char id[512];
    int n;
    if (sscanf(l, "%d %511s", &n, id) == 2)
      for (int i = 0; i < L.napps; i++) if (!strcmp(L.apps[i].id, id)) L.apps[i].uses = n;
  }
  free(s); free(cp);
}
static void save_use(App *a) {
  a->uses++;
  char *cp = counts_path(), *tmp;
  if (asprintf(&tmp, "%s.tmp", cp) < 0) { free(cp); return; }
  FILE *f = fopen(tmp, "we");
  if (f) {
    for (int i = 0; i < L.napps; i++) if (L.apps[i].uses > 0) fprintf(f, "%d %s\n", L.apps[i].uses, L.apps[i].id);
    fclose(f);
    rename(tmp, cp);
  }
  free(tmp); free(cp);
}
static bool ci_starts(const char *s, const char *q) { return s && !strncasecmp(s, q, strlen(q)); }
static bool ci_has(const char *s, const char *q) { return s && strcasestr(s, q); }
static int app_score(App *a) {
  if (!L.q[0]) return a->setting ? 0 : 1;
  if (ci_starts(a->name, L.q)) return 100;
  for (const char *p = a->name; p && *p; p++) /* inicio de una palabra */
    if ((p == a->name || p[-1] == ' ' || p[-1] == '-') && ci_starts(p, L.q)) return 80;
  if (ci_has(a->name, L.q)) return 60;
  if (ci_has(a->generic, L.q) || ci_has(a->keywords, L.q)) return 40;
  if (!a->setting && ci_has(a->exec, L.q)) return 20;
  return 0;
}
static int cmp_app(const void *x, const void *y) {
  App *a = &L.apps[*(const int *)x], *b = &L.apps[*(const int *)y];
  int sa = a->score, sb = b->score;
  if (sa != sb) return sb - sa;
  if (a->setting != b->setting) return a->setting - b->setting; /* a igual coincidencia, primero las apps */
  if (S.menu_frequent && a->uses != b->uses) return b->uses - a->uses;
  return strcasecmp(a->name, b->name);
}
static void run_exec(const char *exec, bool term) {
  /* quitar los codigos %f %u etc. del Exec */
  size_t n = strlen(exec);
  char *cmd = malloc(n + 1), *o = cmd;
  for (const char *s = exec; *s; s++) {
    if (*s == '%' && s[1]) { if (s[1] == '%') *o++ = '%'; s++; continue; }
    *o++ = *s;
  }
  *o = 0;
  if (term) { const char *v[] = {"foot", "-e", "sh", "-c", cmd, NULL}; spawn(v, -1); }
  else { const char *v[] = {"sh", "-c", cmd, NULL}; spawn(v, -1); }
  free(cmd);
}
static void launch(App *a) {
  static struct timespec last;
  static char *prev;
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  if (prev && !strcmp(prev, a->exec) && (now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000 < 500) return;
  free(prev);
  prev = strdup(a->exec);
  last = now;
  run_exec(a->exec, a->term);
  save_use(a);
}
/* acciones del .desktop: Actions=a;b; y sus [Desktop Action a] con Name y Exec */
static void pop_free_actions(void) {
  for (int i = 0; i < L.pop_nact; i++) { free(L.pop_name[i]); free(L.pop_exec[i]); }
  L.pop_nact = 0;
}
static void load_actions(App *a) {
  pop_free_actions();
  FILE *f = a->path ? fopen(a->path, "re") : NULL;
  if (!f) return;
  const char *lc = getenv("LC_MESSAGES");
  if (!lc || !*lc) lc = getenv("LANG");
  char lk[16] = "";
  if (lc && strlen(lc) >= 2) snprintf(lk, sizeof lk, "Name[%.2s]", lc);
  char line[1024], *list = NULL, *name = NULL, *lname = NULL, *exec = NULL;
  bool entry = false, act = false;
  for (;;) {
    bool eof = !fgets(line, sizeof line, f);
    line[strcspn(line, "\r\n")] = 0;
    if (eof || line[0] == '[') {
      if (act && (lname || name) && exec && L.pop_nact < 8) { /* cierra la accion anterior */
        L.pop_name[L.pop_nact] = strdup(lname ? lname : name); L.pop_exec[L.pop_nact++] = exec; exec = NULL;
      }
      free(name); free(lname); free(exec); name = lname = exec = NULL;
      if (eof) break;
      entry = !strcmp(line, "[Desktop Entry]");
      act = false;
      if (!strncmp(line, "[Desktop Action ", 16) && list) { /* solo las que estan en Actions=, en su orden no importa */
        char id[256];
        snprintf(id, sizeof id, ";%.*s;", (int)(strlen(line) - 17), line + 16);
        act = strstr(list, id) != NULL;
      }
      continue;
    }
    char *eq = strchr(line, '=');
    if (!eq) continue;
    *eq = 0;
    char *v = eq + 1;
    if (entry && !strcmp(line, "Actions")) { free(list); list = malloc(strlen(v) + 3); sprintf(list, ";%s;", v); }
    else if (act && !strcmp(line, "Name")) { free(name); name = strdup(v); }
    else if (act && lk[0] && !strcmp(line, lk)) { free(lname); lname = strdup(v); }
    else if (act && !strcmp(line, "Exec")) { free(exec); exec = strdup(v); }
  }
  free(list);
  fclose(f);
}

/* ================= menu de energia ================= */
static const char *const PWR[][3] = {
    {"Lock", "system-lock-screen", "\"$HOME\"/.config/labwc/lock"},
    {"Sleep", "system-suspend", "@suspend"},
    {"Hibernate", "system-hibernate", "@hibernate"}, /* solo si el equipo puede */
    {"Sign out", "system-log-out", "labwc --exit"},
    {"Restart", "system-reboot", "systemctl reboot"},
    {"Shut down", "system-shutdown", "systemctl poweroff"},
};

/* ================= portapapeles ================= */
static char *clip_dir(const char *sub, bool cache) {
  char *base = cache ? xdg_dir("XDG_CACHE_HOME", ".cache") : xdg_dir("XDG_DATA_HOME", ".local/share");
  char *d = path_join(base, "labwc-clip"), *r = sub ? path_join(d, sub) : strdup(d);
  free(base); free(d);
  return r;
}
static uintptr_t clip_epoch;
static bool thumb_busy, clip_loading;
static void refilter(void);
static void clips_free(void) {
  clip_epoch++;
  thumb_busy = clip_loading = false;
  for (int i = 0; i < L.nclips; i++) {
    free(L.clips[i].text); free(L.clips[i].line);
    if (L.clips[i].thumb) pixman_image_unref(L.clips[i].thumb);
  }
  free(L.clips);
  L.clips = NULL;
  L.nclips = 0;
}
typedef struct { char *path; struct timespec modified; } PinFile;
static int cmp_mtime(const void *a, const void *b) {
  const PinFile *x = a, *y = b;
  if (x->modified.tv_sec != y->modified.tv_sec)
    return x->modified.tv_sec < y->modified.tv_sec ? 1 : -1;
  return (y->modified.tv_nsec > x->modified.tv_nsec) - (y->modified.tv_nsec < x->modified.tv_nsec);
}
static Clip *clip_add(void) {
  L.clips = realloc(L.clips, (L.nclips + 1) * sizeof *L.clips);
  Clip *c = &L.clips[L.nclips++];
  memset(c, 0, sizeof *c);
  return c;
}
static void clip_listed(const char *text, int status, void *token) {
  if ((uintptr_t)token != clip_epoch) return;
  clip_loading = false;
  char *out = strdup(text);
  char *sv;
  for (char *l = out ? strtok_r(out, "\n", &sv) : NULL; l; l = strtok_r(NULL, "\n", &sv)) {
    char *tab = strchr(l, '\t');
    if (!tab) continue;
    Clip *c = clip_add();
    c->line = strdup(l);
    const char *t = tab + 1;
    c->image = !strncmp(t, "[[ binary data ", 15);
    if (c->image) { /* "[[ binary data 120 KiB png 1920x1080 ]]" -> "Image 1920x1080" */
      char buf[96] = "Image", cp[256], *sv2;
      snprintf(cp, sizeof cp, "%s", t);
      for (char *k = strtok_r(cp, " ", &sv2); k; k = strtok_r(NULL, " ", &sv2)) {
        int a, b;
        char x;
        if (sscanf(k, "%d%c%d", &a, &x, &b) == 3 && x == 'x') snprintf(buf, sizeof buf, "Image %dx%d", a, b);
      }
      c->text = strdup(buf);
    } else c->text = strdup(t);
  }
  free(out);
  if (L.open && L.mode == L_CLIP) { refilter(); surf_dirty(&L.surf); }
}
static void load_clips(void) {
  clips_free();
  /* anclados primero, el mas nuevo arriba */
  char *pd = clip_dir("pins", false);
  mkdir(pd, 0700);
  DIR *d = opendir(pd);
  struct dirent *e;
  PinFile *files = NULL;
  int nf = 0, cap = 0;
  while (d && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    struct stat st;
    if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) continue;
    if (nf == cap) {
      cap = cap ? cap * 2 : 16;
      PinFile *next = reallocarray(files, cap, sizeof *next);
      if (!next) break;
      files = next;
    }
    files[nf++] = (PinFile){path_join(pd, e->d_name), st.st_mtim};
  }
  if (d) closedir(d);
  if (nf > 1) qsort(files, nf, sizeof *files, cmp_mtime);
  for (int i = 0; i < nf; i++) {
    Clip *c = clip_add();
    c->pin = true;
    c->line = files[i].path;
    size_t n = strlen(c->line);
    c->image = n > 4 && !strcmp(c->line + n - 4, ".png");
    if (c->image) c->text = strdup("Pinned image");
    else {
      char t[220] = {0};
      int fd = open(c->line, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
      if (fd >= 0) { if (read(fd, t, sizeof t - 1) < 0) t[0] = 0; close(fd); }
      for (char *p = t; *p; p++) if (*p == '\n' || *p == '\t') *p = ' ';
      c->text = strdup(t);
    }
  }
  free(files);
  free(pd);
  clip_loading = true;
  const char *a[] = {"cliphist", "list", NULL};
  capture(a, clip_listed, (void *)clip_epoch);
}
static pixman_image_t *trim(pixman_image_t *im) { /* quitar el marco transparente (las miniaturas vienen en un cuadrado) */
  if (!im) return NULL;
  int w = pixman_image_get_width(im), h = pixman_image_get_height(im), st = pixman_image_get_stride(im) / 4;
  uint32_t *d = pixman_image_get_data(im);
  int x0 = w, y0 = h, x1 = -1, y1 = -1;
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (d[y * st + x] >> 24) { x0 = MIN(x0, x); x1 = MAX(x1, x); y0 = MIN(y0, y); y1 = MAX(y1, y); }
  if (x1 < 0 || (x0 == 0 && y0 == 0 && x1 == w - 1 && y1 == h - 1)) return im;
  pixman_image_t *o = pixman_image_create_bits(PIXMAN_a8r8g8b8, x1 - x0 + 1, y1 - y0 + 1, NULL, 0);
  pixman_image_composite32(PIXMAN_OP_SRC, im, NULL, o, x0, y0, 0, 0, 0, 0, x1 - x0 + 1, y1 - y0 + 1);
  pixman_image_unref(im);
  return o;
}
/* A short-lived decoder returns tightly packed ARGB rows. */
int clip_worker(const char *kind, const char *id, int px) {
  if (px < 1 || px > 1280) return 1;
  alarm(5);
  pixman_image_t *im;
  if (!strcmp(kind, "pin")) im = icon_load_file(id, px);
  else {
    const char *a[] = {"cliphist", "decode", id, NULL};
    size_t n = 0;
    char *buf = run_out_len(a, &n);
    im = icon_from_memory((const uint8_t *)buf, n, px);
    free(buf);
  }
  im = trim(im);
  if (!im) return 1;
  int dim[] = {pixman_image_get_width(im), pixman_image_get_height(im)};
  fwrite(dim, sizeof dim, 1, stdout);
  for (int i = 0; i < dim[1]; i++)
    fwrite((uint8_t *)pixman_image_get_data(im) + i * pixman_image_get_stride(im), 4, dim[0], stdout);
  pixman_image_unref(im);
  return 0;
}
static int thumb_index;
static void thumb_done(const void *data, size_t size, void *token) {
  if ((uintptr_t)token != clip_epoch) return;
  thumb_busy = false;
  int dim[2];
  if (size >= sizeof dim && thumb_index < L.nclips) {
    memcpy(dim, data, sizeof dim);
    int w = dim[0], h = dim[1];
    if (w > 0 && h > 0 && w <= 1280 && h <= 1280 && size == sizeof dim + w * h * 4) {
      pixman_image_t *im = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h, NULL, 0);
      if (im) memcpy(pixman_image_get_data(im), (const char *)data + sizeof dim, w * h * 4);
      L.clips[thumb_index].thumb = im;
    }
  }
  surf_dirty(&L.surf);
}
static void clip_thumb(Clip *c, int px) {
  if (thumb_busy || c->tried || !c->image) return;
  thumb_busy = c->tried = true;
  thumb_index = c - L.clips;
  char id[32], width[16];
  snprintf(id, sizeof id, "%.*s", (int)strcspn(c->line, "\t"), c->line);
  snprintf(width, sizeof width, "%d", MIN(1280, px));
  const char *v[] = {"/proc/self/exe", "--clip-thumbnail", c->pin ? "pin" : "history", c->pin ? c->line : id, width, NULL};
  capture_binary(v, thumb_done, (void *)clip_epoch);
}
/* copia y despues pega en la ventana que vuelve a tener el foco, como Windows.
 * Todo en un solo proceso: el atajo de pegar sale solo cuando la copia ya termino. */
#define PASTE "[ \"$3\" = 1 ] && command -v wtype >/dev/null || exit 0\n" \
              "sleep 0.25; app=$(cat \"$2\" 2>/dev/null)\n" \
              "case $app in foot|footclient|*onsole|*erminal*|kitty|Alacritty|*term|org.wezfurlong.wezterm) wtype -M ctrl -M shift -k v -m shift -m ctrl ;;\n" \
              "*) wtype -M ctrl -k v -m ctrl ;; esac"
static void clip_use(Clip *c) {
  char *act = path_join(G.rt, "labwc-active");
  const char *how = !c->pin ? "printf '%s' \"$1\" | cliphist decode | wl-copy\n" PASTE
                    : c->image ? "wl-copy -t image/png < \"$1\"\n" PASTE : "wl-copy < \"$1\"\n" PASTE;
  const char *v[] = {"sh", "-c", how, "sh", c->line, act, S.clip_paste ? "1" : "0", NULL};
  spawn(v, -1);
  free(act);
}
static void clip_delete(Clip *c) {
  if (c->pin) unlink(c->line);
  else { const char *v[] = {"sh", "-c", "printf '%s' \"$1\" | cliphist delete", "sh", c->line, NULL}; char *o = run_out(v); free(o); }
}
static void clip_pin(Clip *c) {
  if (c->pin) { unlink(c->line); return; }
  char *pd = clip_dir("pins", false), *top = clip_dir(NULL, false), name[64];
  mkdir(top, 0700); mkdir(pd, 0700); /* la primera vez no existen */
  free(top);
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  snprintf(name, sizeof name, "%lld%09ld%s", (long long)ts.tv_sec, ts.tv_nsec, c->image ? ".png" : ".txt");
  char *f = path_join(pd, name);
  const char *v[] = {"sh", "-c", "printf '%s' \"$1\" | cliphist decode > \"$2\"", "sh", c->line, f, NULL};
  char *o = run_out(v);
  free(o); free(f); free(pd);
}

/* ================= filtro ================= */
static void refilter(void) {
  free(L.idx);
  L.idx = NULL;
  L.nidx = 0;
  int total = L.mode == L_APPS ? L.napps : L.mode == L_CLIP ? L.nclips : 6;
  L.idx = malloc(MAX(1, total) * sizeof *L.idx);
  for (int i = 0; i < total; i++) {
    bool ok = true;
    if (L.mode == L_APPS) ok = (L.apps[i].score = app_score(&L.apps[i])) > 0;
    else if (L.mode == L_CLIP && L.q[0]) ok = ci_has(L.clips[i].text, L.q);
    else if (L.mode != L_CLIP && i == 2) ok = can_hibernate();
    if (ok) L.idx[L.nidx++] = i;
  }
  if (L.mode == L_APPS) qsort(L.idx, L.nidx, sizeof *L.idx, cmp_app);
  L.sel = CLAMP(L.sel, 0, MAX(0, L.nidx - 1));
  if (L.sel < L.top) L.top = L.sel;
  if (L.sel >= L.top + rows_visible()) L.top = L.sel - rows_visible() + 1;
  L.top = CLAMP(L.top, 0, MAX(0, L.nidx - rows_visible()));
  L.off = 0;
}

/* ================= dibujo ================= */
static void app_icon(Ctx *c, const char *name, int x, int y, int px) {
  if (!name || !*name) name = "application-x-executable";
  pixman_image_t *img = icon_get(name, px * c->s, NULL);
  if (!img) img = icon_get("application-x-executable", px * c->s, NULL);
  if (img) icon_draw(c, img, x, y, px);
}
static void start_paint(Surf *f, Ctx *c);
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
#define CARD 0xff333333
#define CARD_HOT 0xff3d3d3d
static void clip_paint(Surf *f, Ctx *c) { /* Win+V de Windows 10: titulo, "Clear all" y una tarjeta por elemento */
  fill(c, 0, 0, f->w, f->h, 0xff262626);
  frame(c, 0, 0, f->w, f->h, C_BORDER);
  int w = f->w - 2 * PAD;
  if (L.q[0]) { draw_icon(c, "system-search-symbolic", PAD + 2, (CLIP_HEAD - 16) / 2, 16); text_draw(c, F_NORMAL, PAD + 26, 0, CLIP_HEAD, w - 110, C_FG, L.q); }
  else text_draw(c, F_BOLD, PAD + 2, 0, CLIP_HEAD, w - 100, C_FG, "Clipboard");
  if (L.nclips) {
    int cw = text_width(c, F_NORMAL, "Clear all");
    text_draw(c, F_NORMAL, f->w - PAD - cw - 2, 0, CLIP_HEAD, cw + 4, L.hover == -2 ? C_FG : C_ACCENT_HI, "Clear all");
  }
  int y = list_y(), rh = row_h();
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
    fill(c, PAD, ry, w, ch, hot || sel ? CARD_HOT : CARD);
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
    if (mh) fill(c, PAD + w - 34, ry + 4, 30, 24, 0xff4a4a4a);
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
static bool power_list;
static int power_focus, power_hover;
/* El "Apagar Windows" de Alt+F4 en Windows 10, en oscuro: franja azul arriba, lista desplegable y botones clasicos */
enum { SD_W = 440, SD_H = 304, SD_TB = 32, SD_BAN = 72, SD_CX = 68, SD_CY = 146, SD_CW = 340, SD_CH = 26, SD_IH = 20, SD_BY = 264, SD_BW = 80, SD_BH = 26 };
static int power_hit(int x, int y) {
  if (power_list && x >= SD_CX && x < SD_CX + SD_CW && y >= SD_CY + SD_CH && y < SD_CY + SD_CH + L.nidx * SD_IH) return 10 + (y - SD_CY - SD_CH) / SD_IH;
  if (x >= SD_CX && x < SD_CX + SD_CW && y >= SD_CY && y < SD_CY + SD_CH) return 1;
  if (power_list) return 0;
  if (x >= SD_W - 46 && y < SD_TB) return 3;
  if (y >= SD_BY && y < SD_BY + SD_BH) {
    if (x >= SD_W - 16 - 2 * SD_BW - 8 && x < SD_W - 16 - SD_BW - 8) return 2;
    if (x >= SD_W - 16 - SD_BW && x < SD_W - 16) return 3;
  }
  return 0;
}
static void sd_box(Ctx *c, int x, int y, int w, int h, uint32_t line, uint32_t bg) {
  fill(c, x, y, w, h, line);
  fill(c, x + 1, y + 1, w - 2, h - 2, bg);
}
static void shutdown_paint(Ctx *c) {
  const char *const detail[] = {"Locks your session.", "Keeps your session in memory and uses less power.",
    "Saves your session to disk and turns off the PC.", "Closes your apps and signs you out.",
    "Closes all apps and restarts the PC.", "Closes all apps and turns off the PC."};
  const uint32_t INK = C_FG, FACE = C_MENU, BLUE = S.accent; /* oscuro, con la barra de titulo de las demas ventanas */
  int id = L.idx[L.sel];
  sd_box(c, 0, 0, SD_W, SD_H, C_BORDER, FACE);
  fill(c, 1, 1, SD_W - 2, SD_TB - 1, 0xff202020);
  text_draw(c, F_NORMAL, 10, 1, SD_TB - 1, SD_W - 70, INK, "Shut Down labwsex");
  bool xh = power_hover == 3 && L.py < SD_TB;
  if (xh) fill(c, SD_W - 46, 1, 45, SD_TB - 1, 0xffe81123);
  text_draw(c, F_NORMAL, SD_W - 29, 1, SD_TB - 1, 20, xh ? C_WHITE : INK, "✕");
  for (int x = 1; x < SD_W - 1; x++) { /* franja azul con degradado, como la de Windows */
    int t = x * 255 / SD_W;
    uint32_t r = 0x00 + (0x1a - 0x00) * t / 255, g = 0x2b + (0x6e - 0x2b) * t / 255, b = 0x6e + (0xd6 - 0x6e) * t / 255;
    fill(c, x, SD_TB, 1, SD_BAN, 0xff000000 | r << 16 | g << 8 | b);
  }
  app_icon(c, S.start_icon[0] ? S.start_icon : "start-here", 24, SD_TB + (SD_BAN - 32) / 2, 32);
  text_draw(c, F_BOLD, 66, SD_TB, SD_BAN, SD_W - 90, C_WHITE, "labwsex");
  draw_icon(c, "computer", 20, SD_CY - 26, 32);
  text_draw(c, F_NORMAL, SD_CX, SD_CY - 30, 26, SD_CW, INK, "What do you want the computer to do?");
  bool ch = power_focus == 1 || power_hover == 1 || power_list;
  sd_box(c, SD_CX, SD_CY, SD_CW, SD_CH, ch ? BLUE : 0xff8a8a8a, C_BG);
  text_draw(c, F_NORMAL, SD_CX + 6, SD_CY, SD_CH, SD_CW - 30, INK, PWR[id][0]);
  for (int k = 0; k < 4; k++) fill(c, SD_CX + SD_CW - 18 + k, SD_CY + 11 + k, 1, 1, 0xffcccccc), fill(c, SD_CX + SD_CW - 11 - k, SD_CY + 11 + k, 1, 1, 0xffcccccc);
  fill(c, SD_CX + SD_CW - 14, SD_CY + 14, 2, 1, 0xffcccccc);
  text_draw(c, F_NORMAL, SD_CX, SD_CY + SD_CH + 8, 24, SD_CW, INK, detail[id]);
  for (int i = 0; i < 2; i++) {
    int x = SD_W - 16 - (2 - i) * SD_BW - (1 - i) * 8;
    const char *label = i ? "Cancel" : "OK";
    bool hov = power_hover == i + 2, foc = power_focus == i + 2;
    sd_box(c, x, SD_BY, SD_BW, SD_BH, hov || foc ? BLUE : C_BTN_LINE, hov ? 0xff454545 : 0xff333333);
    if (foc) sd_box(c, x + 1, SD_BY + 1, SD_BW - 2, SD_BH - 2, BLUE, hov ? 0xff454545 : 0xff333333); /* el boton con el foco: borde azul doble */
    text_draw(c, F_NORMAL, x + (SD_BW - text_width(c, F_NORMAL, label)) / 2, SD_BY, SD_BH, SD_BW - 4, INK, label);
  }
  if (power_list) { /* la lista abierta: la opcion elegida del color de acento */
    int y0 = SD_CY + SD_CH;
    sd_box(c, SD_CX, y0, SD_CW, L.nidx * SD_IH + 2, 0xff8a8a8a, C_MENU);
    for (int i = 0; i < L.nidx; i++) {
      int y = y0 + 1 + i * SD_IH;
      bool on = power_hover >= 10 ? power_hover == i + 10 : i == L.sel;
      if (on) fill(c, SD_CX + 1, y, SD_CW - 2, SD_IH, BLUE);
      text_draw(c, F_NORMAL, SD_CX + 6, y, SD_IH, SD_CW - 12, on ? C_WHITE : INK, PWR[L.idx[i]][0]);
    }
  }
}
static void l_paint(Surf *f, Ctx *c) {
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
  int rh = row_h();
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
      if (k->pin) text_draw(c, F_BOLD, PAD + 58, ry + 4, 18, w - 68, C_ACCENT_HI, "Pinned");
      text_draw(c, F_NORMAL, PAD + 58, k->pin ? ry + 20 : ry, k->pin ? rh - 24 : rh, w - 68, C_FG, k->text);
    } else {
      app_icon(c, PWR[i][1], PAD + 10, ry + (rh - 24) / 2, 24);
      text_draw(c, F_NORMAL, PAD + 44, ry, rh, w - 54, C_FG, PWR[i][0]);
    }
  }
  pixman_image_set_clip_region32(c->img, NULL);
  pixman_region32_fini(&clip);
  if (L.nidx > rows_visible()) { /* barra de desplazamiento fina */
    int lh = rows_visible() * rh, th = MAX(16, lh * rows_visible() / L.nidx), ty = y + (lh - th) * (L.top * rh + L.off) / MAX(1, (L.nidx - rows_visible()) * rh);
    fill_round(c, f->w - PAD + 3, ty, 3, th, 1, C_BTN_LINE);
  }
}


/* ================= menu Inicio como Windows 10 =================
 * Todo se dibuja en la misma superficie (los menus chicos de energia y anclar tambien): nada de procesos ni ventanas
 * extra, y al cerrar se suelta la lista, los anclados y los iconos. */
enum { Z_NONE, Z_LIST, Z_RAIL, Z_TILE, Z_GRID, Z_POP };
/* barra lateral: solo iconos (usuario, Settings y apagar), sin menu que se despliega */
enum { R_USER, R_SETTINGS, R_POWER, R_N };
static const char *const RAIL[R_N] = {"avatar-default-symbolic", "preferences-system-symbolic", "system-shutdown-symbolic"};
static void pwr_run(int i) {
  const char *cmd = PWR[i][2];
  if (cmd[0] == '@') { launcher_close(); power_do(cmd + 1); return; }
  if (i == 3 && !getenv("LABWC_PID")) cmd = "pkill -x dwl-bin || pkill -x dwl";
  const char *v[] = {"sh", "-c", cmd, NULL};
  launcher_close();
  spawn(v, -1);
}
static char *pins_path(void) { return path_join(G.cfg, "start-pins"); }
static int pin_at(int c, int r) { for (int i = 0; i < L.npins; i++) if (L.pins[i].c == c && L.pins[i].r == r) return i; return -1; }
static void pin_free_cell(int i) { /* primera casilla libre, renglon por renglon */
  for (int r = 0;; r++)
    for (int c = 0; c < TCOLS; c++) if (pin_at(c, r) < 0) { L.pins[i].c = c; L.pins[i].r = r; return; }
}
/* start-pins: "#size columnas renglones" y luego "columna renglon id.desktop" (o solo el id: se acomoda solo) */
static void load_pins(void) {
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
static void save_pins(void) {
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
static int pin_of(int app) { for (int i = 0; i < L.npins; i++) if (L.pins[i].app == app) return i; return -1; }
static void reflow_pins(void) { /* menos columnas: los que quedan fuera buscan lugar */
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
static int list_rows(void) { return start_rows() - (L.q[0] ? 1 : 0); }
static bool is_app(int e) { return e >= 0 && e < L.nent && L.ent[e].app >= 0; }
static void start_build(void) {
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
  while (L.sel < L.nent && !is_app(L.sel)) L.sel++;
}
static void start_scroll_to(int e) {
  if (e < L.top) L.top = e;
  if (e >= L.top + list_rows()) L.top = e - list_rows() + 1;
  L.top = CLAMP(L.top, 0, MAX(0, L.nent - list_rows()));
  L.off = 0;
}
static void start_move(int d) {
  int e = L.sel;
  for (int k = 0; k < L.nent; k++) {
    e += d;
    if (e < 0 || e >= L.nent) return;
    if (is_app(e)) break;
  }
  if (!is_app(e)) return;
  L.sel = e;
  L.kbd = true;
  start_scroll_to(e);
  surf_dirty(&L.surf);
}
static void pop_open(int x, int y, int app) {
  L.pop_n = 0;
  L.pop_app = app;
  #define POP(l, id) (L.pop_lbl[L.pop_n] = l, L.pop_id[L.pop_n++] = id)
  pop_free_actions();
  if (app >= 0) { /* primero lo de la app, como la lista de saltos de Windows */
    load_actions(&L.apps[app]);
    for (int i = 0; i < L.pop_nact; i++) POP(L.pop_name[i], 100 + i);
  }
  if (app >= 0) POP(pin_of(app) >= 0 ? "Unpin from Start" : "Pin to Start", 10);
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
static void pop_act(int k) {
  int id = L.pop_id[k], app = L.pop_app;
  L.pop_n = 0;
  if (id >= 100 && id - 100 < L.pop_nact && app >= 0) {
    run_exec(L.pop_exec[id - 100], L.apps[app].term);
    save_use(&L.apps[app]);
    launcher_close();
    return;
  }
  if (id == 10 && app >= 0) {
    int p = pin_of(app);
    if (p >= 0) { memmove(&L.pins[p], &L.pins[p + 1], (L.npins - p - 1) * sizeof *L.pins); L.npins--; }
    else {
      L.pins = realloc(L.pins, (L.npins + 1) * sizeof *L.pins);
      L.pins[L.npins].app = app; L.pins[L.npins].c = -1;
      L.npins++;
      pin_free_cell(L.npins - 1);
    }
    save_pins();
    L.ttop = 0;
    if (!L.q[0]) surf_resize(&L.surf, width(), height()); /* aparece o se va la columna de mosaicos */
  } else if (id == 11 && app >= 0) taskbar_pin(L.apps[app].id, !taskbar_pinned(L.apps[app].id));
  else if (id == 12 && app >= 0) { /* en una terminal: flatpak pregunta antes de borrar */
    char fid[256];
    snprintf(fid, sizeof fid, "%s", L.apps[app].id);
    char *d = strstr(fid, ".desktop");
    if (d) *d = 0;
    const char *v[] = {"foot", "-e", "sh", "-c", "flatpak uninstall \"$1\"; echo; echo 'Press Enter to close'; read x", "sh", fid, NULL};
    spawn(v, -1);
    launcher_close();
    return;
  }
  else if (id < 6) { pwr_run(id); return; }
  surf_dirty(&L.surf);
}
static int rail_y(int i);
static void rail_act(int i) {
  switch (i) {
  case R_USER: case R_POWER: pop_open(1, rail_y(i), i == R_USER ? -2 : -1); return;
  case R_SETTINGS: launcher_close(); open_settings(NULL); return;
  }
}
static int rail_y(int i) { return L.surf.h - PAD - (R_N - i) * 48; }
/* que hay en x,y */
static int start_hit(int x, int y, int *idx) {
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
    if ((y - y0) / SROW < list_rows() && e < L.nent) { *idx = e; return Z_LIST; }
    return Z_NONE;
  }
  int tx = x - S.menu_width - PAD, ty = y - PAD;
  if (tx < 0 || ty < 0) return Z_NONE;
  int c = tx / (TILE + TGAP), r = ty / (TILE + TGAP) + L.ttop, t = pin_at(c, r);
  if (c < TCOLS && tx % (TILE + TGAP) < TILE && ty % (TILE + TGAP) < TILE && t >= 0) { *idx = t; return Z_TILE; }
  return Z_NONE;
}
static const char GRID[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static void tile_paint(Ctx *c, int t, int x, int y, bool hot) {
  App *a = &L.apps[L.pins[t].app];
  fill(c, x, y, TILE, TILE, hot ? 0xff404040 : 0xff333333); /* gris neutro; al pasar, mas claro con borde */
  if (hot) {
    fill(c, x, y, TILE, 1, 0xff7a7a7a); fill(c, x, y + TILE - 1, TILE, 1, 0xff7a7a7a);
    fill(c, x, y, 1, TILE, 0xff7a7a7a); fill(c, x + TILE - 1, y, 1, TILE, 0xff7a7a7a);
  }
  app_icon(c, a->icon, x + (TILE - 32) / 2, y + 22, 32);
  text_draw(c, F_NORMAL, x + 6, y + TILE - 26, 22, TILE - 12, C_WHITE, a->name);
}
static void tile_cell(int x, int y, int *c, int *r) { /* casilla bajo el centro del mosaico que se arrastra */
  int cx = x - L.dx + TILE / 2 - S.menu_width - PAD, cy = y - L.dy + TILE / 2 - PAD;
  *c = CLAMP(cx / (TILE + TGAP), 0, TCOLS - 1);
  *r = MAX(0, cy / (TILE + TGAP) + L.ttop);
}
static int edge_at(int x, int y) { /* 1 borde derecho (ancho de los mosaicos), 2 borde de arriba (alto) */
  if (L.npins && x >= L.surf.w - EDGE) return 1;
  if (!S.bar_top && y < EDGE) return 2;
  return 0;
}
static void start_resize(int x, int y) {
  if (L.resizing == 1) {
    int n = CLAMP((x - S.menu_width - PAD + TILE / 2) / (TILE + TGAP), 1, 8);
    if (n == L.tcols) return;
    L.tcols = n;
    reflow_pins();
  } else {
    int n = CLAMP((L.surf.h - y - 2 * PAD + SROW / 2) / SROW, 8, 24); /* crece hacia arriba: la barra queda abajo */
    if (n == start_rows()) return;
    L.rows = n;
    L.top = CLAMP(L.top, 0, MAX(0, L.nent - list_rows()));
    L.off = 0;
  }
  surf_resize(&L.surf, width(), height());
  surf_dirty(&L.surf);
}
enum { ANY, APPS, FILES, FOLDERS, SETTINGS, NTABS };
static const char *tabs[] = {"All", "Apps", "Documents", "Folders", "Settings"};
static const char *types[] = {"", "App", "File", "Folder", "Setting"};
typedef struct {
  App *app;
  char *path;
  int kind;
} Match;
static struct {
  Match *items;
  int n, sel, top, tab, hot;
  sd_event_source *timer;
  bool pending;
  uintptr_t generation;
} Q;

/* como Windows 10: la mejor coincidencia arriba y luego por secciones (apps, ajustes, documentos, carpetas) */
static int rank(int k) { return k == APPS ? 0 : k == SETTINGS ? 1 : k == FILES ? 2 : 3; }
static void sort_from(int a) {
  for (int i = MAX(a, 1) + 1; i < Q.n; i++)
    for (int j = i; j > MAX(a, 1) && rank(Q.items[j].kind) < rank(Q.items[j - 1].kind); j--) {
      Match t = Q.items[j]; Q.items[j] = Q.items[j - 1]; Q.items[j - 1] = t;
    }
}
static void search_reset(void) {
  Q.timer = sd_event_source_disable_unref(Q.timer);
  Q.generation++;
  for (int i = 0; i < Q.n; i++)
    free(Q.items[i].path);
  free(Q.items);
  Q.items = NULL;
  Q.n = Q.sel = Q.top = Q.hot = 0;
  Q.pending = false;
}
static void found_files(const char *out, int status, void *token) {
  if ((uintptr_t)token != Q.generation) return;
  Q.pending = false;
  char *copy = strdup(out ? out : ""), *p = copy, *line;
  int limit = Q.n + 48, first = Q.n;
  while (Q.n < limit && (line = strsep(&p, "\n"))) {
    if (!*line || line[1] != '/') continue;
    int k = *line == 'D' ? FOLDERS : FILES;
    if (!Q.tab || Q.tab == k) Q.items[Q.n++] = (Match){NULL, strdup(line + 1), k};
  }
  free(copy);
  sort_from(first ? first : 1);
  surf_dirty(&L.surf);
}
static int find_files(sd_event_source *s, uint64_t t, void *data) {
  Q.timer = sd_event_source_unref(s);
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  const char *argv[] = {bin, "--find", L.q, NULL};
  capture(argv, found_files, (void *)Q.generation);
  free(bin);
  return 0;
}
static void search_build(int tab) {
  search_reset();
  Q.tab = tab;
  start_build();
  if (!L.q[0]) {
    surf_resize(&L.surf, width(), height());
  } else {
    int w = 760, h = 524;
    Output *o;
    wl_list_for_each(o, &G.outputs, link) {
      if (o->wall.w > 0) w = MIN(w, o->wall.w);
      if (o->wall.h > BAR_H) h = MIN(h, o->wall.h - BAR_H);
    }
    if (w != L.surf.w || h != L.surf.h) surf_resize(&L.surf, w, h);
    Q.items = calloc(L.nent + 48, sizeof(Match));
    if (!Q.items) return;
    for (int i = 0; i < L.nent; i++) {
      App *a = &L.apps[L.ent[i].app];
      int k = a->setting ? SETTINGS : APPS;
      if (!tab || tab == k) Q.items[Q.n++] = (Match){a, NULL, k};
    }
    sort_from(1);
    if ((!tab || tab == FILES || tab == FOLDERS) && L.q[1]) {
      Q.timer = timer_after(220, find_files, NULL);
      Q.pending = Q.timer != NULL;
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
static const char *sect[] = {"", "Apps", "Documents", "Folders", "Settings"};
static bool has_hdr(int i) { return i <= 1 || i == Q.top || Q.items[i].kind != Q.items[i - 1].kind; }
static int layout(int *ys) { /* y de cada resultado visible desde Q.top (con sus titulos de seccion) */
  int y = TABH + 4, n = 0;
  for (int i = Q.top; i < Q.n && n < 64; i++) {
    if (has_hdr(i)) y += HDR;
    int rh = i ? ROW : BEST;
    if (y + rh > L.surf.h - BOXH) break;
    ys[n++] = y;
    y += rh;
  }
  return n;
}
static int search_rows(void) { int ys[64]; return MAX(1, layout(ys)); }
static int tab_x(Ctx *c, int i, int *w) { /* pestanas pegadas a la izquierda, del ancho de su texto */
  int x = 8;
  for (int k = 0; k < i; k++) x += text_width(c, F_NORMAL, tabs[k]) + 28;
  *w = text_width(c, F_NORMAL, tabs[i]) + 28;
  return x;
}
static void search_move(int delta) {
  if (!Q.n) return;
  Q.sel = CLAMP(Q.sel + delta, 0, Q.n - 1);
  if (Q.sel < Q.top) Q.top = Q.sel;
  while (Q.sel >= Q.top + search_rows() && Q.top < Q.sel) Q.top++;
  Q.hot = 0;
  surf_dirty(&L.surf);
}
static int action_count(Match *m) {
  if (m->app) return m->app->setting ? 1 : 3;
  return file_properties_ok() ? 3 : 2;
}
static void search_open(int action) {
  if (!Q.n) return;
  Match *m = &Q.items[Q.sel];
  if (m->app && action) {
    L.pop_app = m->app - L.apps;
    L.pop_id[0] = 9 + action;
    pop_act(0);
    surf_dirty(&L.surf);
    return;
  }
  if (m->app)
    launch(m->app);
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
static int search_hit(int x, int y) {
  if (x < 0 || y < 0 || x >= L.surf.w || y >= L.surf.h) return 0;
  if (y < TABH) {
    Ctx t = {NULL, L.surf.scale > 0 ? L.surf.scale : 1};
    for (int i = 0, w; i < NTABS; i++) { int tx = tab_x(&t, i, &w); if (x >= tx && x < tx + w) return 1 + i; }
    return 0;
  }
  if (y >= L.surf.h - BOXH) return x >= L.surf.w - 44 ? 9 : 0;
  int ys[64], n = layout(ys);
  if (x < split_x()) {
    for (int k = 0; k < n; k++) if (y >= ys[k] && y < ys[k] + (Q.top + k ? ROW : BEST)) return 20 + Q.top + k;
    return 0;
  }
  if (Q.n && y >= TABH + PREV_ACT) {
    int i = (y - TABH - PREV_ACT) / ACT_H;
    if (TABH + PREV_ACT + (i + 1) * ACT_H > L.surf.h - BOXH) return 0;
    if (i < action_count(&Q.items[Q.sel])) return 10 + i;
  }
  return 0;
}
static void search_press(int hit) {
  if (hit >= 20) {
    Q.sel = hit - 20;
    search_open(0);
  } else if (hit >= 10)
    search_open(hit - 10);
  else if (hit == 9) {
    L.q[0] = 0;
    search_build(0);
  } else if (hit)
    search_build(hit - 1);
}
static void search_paint(Surf *f, Ctx *c) {
  int w = f->w, h = f->h, left = split_x();
  fill(c, 0, 0, w, h, C_BG);
  fill(c, 0, 0, w, 1, C_BORDER);
  for (int i = 0, tw; i < NTABS; i++) { /* pestanas: texto gris, la activa blanca y subrayada del color de acento */
    int x = tab_x(c, i, &tw);
    bool on = i == Q.tab;
    text_draw(c, F_NORMAL, x + 14, 0, TABH, tw - 14, on || Q.hot == i + 1 ? C_FG : 0xffa6a6a6, tabs[i]);
    if (on) fill(c, x + 14, TABH - 5, tw - 28, 3, S.accent);
  }
  fill(c, 0, TABH - 1, w, 1, 0xff333333);
  int ys[64], n = layout(ys);
  if (!Q.n) text_draw(c, F_NORMAL, 20, TABH + 8, HDR, left - 30, C_DIM, Q.pending ? "Searching…" : "No results");
  for (int k = 0; k < n; k++) {
    int i = Q.top + k, y = ys[k], rh = i ? ROW : BEST;
    Match *m = &Q.items[i];
    if (has_hdr(i)) text_draw(c, F_BOLD, 20, y - HDR + 6, HDR - 6, left - 30, C_FG, i ? sect[m->kind] : "Best match");
    if (i == Q.sel) fill(c, 0, y, left, rh, 0xff3d3d3d);
    else if (Q.hot == 20 + i) fill(c, 0, y, left, rh, C_HOVER);
    if (!i) { /* la mejor: grande, con su tipo debajo */
      app_icon(c, match_icon(m), 20, y + 16, 32);
      text_draw(c, F_NORMAL, 66, y + 10, 24, left - 80, C_FG, match_name(m));
      text_draw(c, F_NORMAL, 66, y + 32, 22, left - 80, 0xffa6a6a6, types[m->kind]);
    } else {
      app_icon(c, match_icon(m), 20, y + 8, 24);
      text_draw(c, F_NORMAL, 58, y, rh, left - 90, C_FG, match_name(m));
      if (i == Q.sel || Q.hot == 20 + i) text_draw(c, F_NORMAL, left - 26, y, rh, 16, 0xffa6a6a6, "›");
    }
  }
  if (left < w && Q.n) { /* vista previa: de arriba abajo, un tono mas claro */
    Match *m = &Q.items[Q.sel];
    int x = left, pw = w - x, cx = x + pw / 2;
    fill(c, x, TABH, pw, h - TABH - BOXH, C_BTN);
    app_icon(c, match_icon(m), cx - 32, TABH + 28, 64);
    const char *name = match_name(m);
    char loc[300] = "";
    if (m->path) { /* "Location: ~/Documents" como Windows */
      const char *home = getenv("HOME"), *p = m->path, *e = strrchr(p, '/');
      size_t hl = home ? strlen(home) : 0;
      bool inhome = hl && !strncmp(p, home, hl) && p[hl] == '/';
      snprintf(loc, sizeof loc, "%s%.*s", inhome ? "~" : "", (int)(e - p - (inhome ? hl : 0)), p + (inhome ? hl : 0));
    }
    const char *sub = m->path ? loc : types[m->kind];
    text_draw(c, F_BOLD, x + MAX(16, (pw - text_width(c, F_BOLD, name)) / 2), TABH + 104, 28, pw - 32, C_FG, name);
    text_draw(c, F_NORMAL, x + MAX(16, (pw - text_width(c, F_NORMAL, sub)) / 2), TABH + 132, 24, pw - 32, 0xffa6a6a6, sub);
    fill(c, x + 20, TABH + 172, pw - 40, 1, 0xff404040);
    const char *actions[] = {"Open", "Open file location", "Properties"};
    const char *icons[] = {"document-open", "folder", "document-properties"};
    if (m->app && !m->app->setting) {
      actions[1] = pin_of(m->app - L.apps) >= 0 ? "Unpin from Start" : "Pin to Start";
      actions[2] = taskbar_pinned(m->app->id) ? "Unpin from taskbar" : "Pin to taskbar";
      icons[1] = "view-grid";
      icons[2] = "view-list-details";
    }
    for (int i = 0; i < action_count(m) && TABH + PREV_ACT + (i + 1) * ACT_H <= h - BOXH; i++) {
      int y = TABH + PREV_ACT + i * ACT_H;
      if (Q.hot == 10 + i) fill(c, x, y, pw, ACT_H, C_MENU_HOT);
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

static void start_paint(Surf *f, Ctx *c) {
  if (L.q[0]) {
    search_paint(f, c);
    return;
  }
  fill(c, 0, 0, f->w, f->h, C_BG);
  fill(c, 0, 0, f->w, 1, C_BORDER);
  fill(c, f->w - 1, 0, 1, f->h, C_BORDER);
  if (S.bar_top) fill(c, 0, f->h - 1, f->w, 1, C_BORDER);
  int lx = RAIL_W, lw = S.menu_width - RAIL_W;
  /* lista de apps */
  if (L.grid) { /* cuadricula de letras: las que no tienen apps, apagadas */
    int cw = lw / 4;
    for (int k = 0; k < 27; k++) {
      bool has = false;
      for (int e = 0; e < L.nent && !has; e++) has = L.ent[e].app < 0 && L.ent[e].letter == GRID[k];
      int x = lx + (k % 4) * cw, y = PAD + (k / 4) * 48;
      if (L.hz == Z_GRID && L.hi == k && has) fill(c, x + 2, y + 2, cw - 4, 44, C_HOVER);
      char t[2] = {GRID[k], 0};
      text_draw(c, F_BOLD, x + (cw - text_width(c, F_BOLD, t)) / 2, y, 48, cw, has ? C_FG : 0xff555555, t);
    }
  } else {
    int y = PAD;
    pixman_region32_t clip; /* el renglon a medias no se sale de la lista */
    pixman_region32_init_rect(&clip, 0, y * c->s, f->w * c->s, list_rows() * SROW * c->s);
    pixman_image_set_clip_region32(c->img, &clip);
    for (int r = 0; r <= list_rows() && L.top + r < L.nent; r++) {
      int e = L.top + r, ry = y + r * SROW - L.off;
      bool hot = L.hz == Z_LIST && L.hi == e;
      if (L.ent[e].app < 0) {
        if (hot) fill(c, lx + 4, ry, lw - 8, SROW, C_HOVER);
        char t[2] = {L.ent[e].letter, 0};
        text_draw(c, F_BOLD, lx + 14, ry, SROW, lw - 28, C_FG, L.ent[e].letter == '*' ? "Most used" : t);
        continue;
      }
      App *a = &L.apps[L.ent[e].app];
      if ((L.kbd || L.q[0]) && e == L.sel) fill(c, lx + 4, ry, lw - 8, SROW, C_ACTIVE);
      else if (hot) fill(c, lx + 4, ry, lw - 8, SROW, C_HOVER);
      app_icon(c, a->icon, lx + 12, ry + (SROW - 24) / 2, 24);
      text_draw(c, F_NORMAL, lx + 46, ry, SROW, lw - 56, C_FG, a->name);
    }
    pixman_image_set_clip_region32(c->img, NULL);
    pixman_region32_fini(&clip);
    if (!L.nent) text_draw(c, F_NORMAL, lx + 14, y, SROW, lw - 28, C_DIM, "No matches");
    if (L.nent > list_rows()) {
      int lh = list_rows() * SROW, th = MAX(16, lh * list_rows() / L.nent), ty = y + (lh - th) * (L.top * SROW + L.off) / MAX(1, (L.nent - list_rows()) * SROW);
      fill_round(c, lx + lw - 5, ty, 3, th, 1, C_BTN_LINE);
    }
  }
  /* mosaicos anclados */
  int tx0 = S.menu_width + PAD;
  if (L.moving) { /* casilla donde caera el mosaico que se arrastra */
    int cc, rr;
    tile_cell(L.px, L.py, &cc, &rr);
    if (rr - L.ttop >= 0) fill(c, tx0 + cc * (TILE + TGAP), PAD + (rr - L.ttop) * (TILE + TGAP), TILE, TILE, C_BTN_LINE);
  }
  for (int t = 0; t < L.npins; t++) {
    if (L.moving && t == L.drag) continue;
    int x = tx0 + L.pins[t].c * (TILE + TGAP), y = PAD + (L.pins[t].r - L.ttop) * (TILE + TGAP);
    if (y < 0 || y + TILE > f->h - PAD) continue;
    tile_paint(c, t, x, y, L.hz == Z_TILE && L.hi == t);
  }
  if (L.moving) tile_paint(c, L.drag, L.px - L.dx, L.py - L.dy, true); /* el que va en la mano, encima */
  /* barra lateral: iconos solos */
  for (int i = 0; i < R_N; i++) {
    int y = rail_y(i);
    if (L.hz == Z_RAIL && L.hi == i) fill(c, 0, y, RAIL_W, 48, C_HOVER);
    app_icon(c, RAIL[i], (RAIL_W - 16) / 2, y + 16, 16);
  }
  /* menu chico */
  if (L.pop_n) {
    int w = 180, h = L.pop_n * SROW + 2;
    fill(c, L.pop_x, L.pop_y, w, h, C_BORDER);
    fill(c, L.pop_x + 1, L.pop_y + 1, w - 2, h - 2, C_MENU);
    for (int k = 0; k < L.pop_n; k++) {
      int y = L.pop_y + 1 + k * SROW;
      if (L.hz == Z_POP && L.hi == k) fill(c, L.pop_x + 1, y, w - 2, SROW, C_MENU_HOT);
      int inset = L.pop_app < 0 ? 46 : 14;
      if (L.pop_app < 0) app_icon(c, PWR[L.pop_id[k]][1], L.pop_x + 13, y + 9, 18);
      text_draw(c, F_NORMAL, L.pop_x + inset, y, SROW, w - inset - 10, C_FG, L.pop_lbl[k]);
    }
  }
}
static void start_motion(int x, int y) {
  if (L.resizing) { start_resize(x, y); return; }
  if (L.pressing && L.drag >= 0) {
    if (!L.moving && abs(x - L.px) + abs(y - L.py) > 6) L.moving = true;
    L.px = x; L.py = y;
    if (L.moving) surf_dirty(&L.surf);
    return;
  }
  int e = L.pop_n ? 0 : edge_at(x, y);
  surf_cursor(&L.surf, e == 1 ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE : e == 2 ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE : 0);
  int i, z = start_hit(x, y, &i);
  if (z == Z_LIST && !is_app(i) && L.q[0]) z = Z_NONE;
  if (z != L.hz || i != L.hi) { L.hz = z; L.hi = i; surf_dirty(&L.surf); }
}
static void start_press(int x, int y, uint32_t button) {
  int i, z = start_hit(x, y, &i);
  bool right = button == 0x111;
  if (!right && !L.pop_n && (L.resizing = edge_at(x, y))) return;
  if (L.pop_n) { if (z == Z_POP && !right) pop_act(i); else { L.pop_n = 0; surf_dirty(&L.surf); } return; }
  if (z == Z_NONE && L.grid && x < S.menu_width) { L.grid = false; surf_dirty(&L.surf); return; }
  switch (z) {
  case Z_RAIL: if (!right) rail_act(i); break;
  case Z_GRID: {
    for (int e = 0; e < L.nent; e++)
      if (L.ent[e].app < 0 && L.ent[e].letter == GRID[i]) { L.grid = false; L.top = CLAMP(e, 0, MAX(0, L.nent - list_rows())); L.off = 0; surf_dirty(&L.surf); return; }
    break;
  }
  case Z_LIST:
    if (!is_app(i)) { if (!L.q[0] && !right) { L.grid = true; L.hz = Z_NONE; surf_dirty(&L.surf); } break; } /* letra: cuadricula A-Z */
    if (right) { pop_open(x, y, L.ent[i].app); break; }
    launch(&L.apps[L.ent[i].app]);
    launcher_close();
    break;
  case Z_TILE: /* se abre al soltar sin moverlo; arrastrado, se cambia de casilla */
    if (right) { pop_open(x, y, L.pins[i].app); break; }
    L.pressing = true; L.moving = false; L.drag = i;
    L.dx = x - (S.menu_width + PAD + L.pins[i].c * (TILE + TGAP));
    L.dy = y - (PAD + (L.pins[i].r - L.ttop) * (TILE + TGAP));
    L.px = x; L.py = y;
    break;
  }
}
static void start_release(int x, int y) {
  if (L.resizing) { L.resizing = 0; save_pins(); return; }
  if (!L.pressing) return;
  int t = L.drag;
  bool moved = L.moving;
  L.pressing = L.moving = false;
  L.drag = -1;
  if (t < 0 || t >= L.npins) return;
  if (!moved) { launch(&L.apps[L.pins[t].app]); launcher_close(); return; }
  int c, r, o;
  tile_cell(x, y, &c, &r);
  if ((o = pin_at(c, r)) >= 0 && o != t) { L.pins[o].c = L.pins[t].c; L.pins[o].r = L.pins[t].r; } /* ocupada: se cambian */
  L.pins[t].c = c; L.pins[t].r = r;
  save_pins();
  surf_dirty(&L.surf);
}
static void start_wheel(int x, int y, int dir) {
  if (L.pop_n || L.grid) return;
  if (x >= S.menu_width) { /* mosaicos */
    int rows = 0, fit = (L.surf.h - 2 * PAD + TGAP) / (TILE + TGAP);
    for (int i = 0; i < L.npins; i++) rows = MAX(rows, L.pins[i].r + 1);
    int t = CLAMP(L.ttop + dir, 0, MAX(0, rows - fit));
    if (t != L.ttop) { L.ttop = t; surf_dirty(&L.surf); }
    return;
  }
  int t = CLAMP(L.top + dir * 3, 0, MAX(0, L.nent - list_rows()));
  if (t != L.top) { L.top = t; L.off = 0; start_motion(x, y); surf_dirty(&L.surf); }
}
/* teclado: escribir busca; flechas y Enter; Esc cierra lo de encima primero */
static bool start_key(uint32_t sym, const char *utf8) {
  if (L.q[0]) switch (sym) {
    case XKB_KEY_Home:
      search_move(-Q.n);
      return true;
    case XKB_KEY_End:
      search_move(Q.n);
      return true;
    case XKB_KEY_Escape:
      L.q[0] = 0;
      search_build(0);
      return true;
    case XKB_KEY_Tab:
    case XKB_KEY_ISO_Left_Tab:
      search_build((Q.tab + (sym == XKB_KEY_Tab ? 1 : NTABS - 1)) % NTABS);
      return true;
    case XKB_KEY_Up:
    case XKB_KEY_KP_Up:
      search_move(-1);
      return true;
    case XKB_KEY_Down:
    case XKB_KEY_KP_Down:
      search_move(1);
      return true;
    case XKB_KEY_Page_Up:
      search_move(-search_rows());
      return true;
    case XKB_KEY_Page_Down:
      search_move(search_rows());
      return true;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
      search_open(0);
      return true;
    }
  if (L.pop_n) {
    if (sym == XKB_KEY_Escape) L.pop_n = 0;
    else if (sym == XKB_KEY_Up || sym == XKB_KEY_Down) { L.hz = Z_POP; L.hi = CLAMP((L.hz == Z_POP ? L.hi : -1) + (sym == XKB_KEY_Down ? 1 : -1), 0, L.pop_n - 1); }
    else if ((sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) && L.hz == Z_POP && L.hi >= 0) { pop_act(L.hi); return true; }
    surf_dirty(&L.surf);
    return true;
  }
  if (sym == XKB_KEY_Escape && L.grid) { L.grid = false; surf_dirty(&L.surf); return true; }
  switch (sym) {
  case XKB_KEY_Escape: launcher_close(); return true;
  case XKB_KEY_Return: case XKB_KEY_KP_Enter:
    if (is_app(L.sel)) { launch(&L.apps[L.ent[L.sel].app]); launcher_close(); }
    return true;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: case XKB_KEY_ISO_Left_Tab: start_move(-1); return true;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: case XKB_KEY_Tab: start_move(1); return true;
  case XKB_KEY_Page_Up: for (int k = 0; k < list_rows(); k++) start_move(-1); return true;
  case XKB_KEY_Page_Down: for (int k = 0; k < list_rows(); k++) start_move(1); return true;
  }
  size_t n = strlen(L.q);
  if (sym == XKB_KEY_BackSpace) {
    if (!n) return true;
    while (n > 0 && (L.q[n - 1] & 0xc0) == 0x80) n--;
    if (n > 0) n--;
    L.q[n] = 0;
  } else if (!kb_ctrl() && utf8 && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < sizeof L.q - 1) {
    strcat(L.q, utf8);
  } else return true;
  L.grid = false;
  search_build(n ? Q.tab : 0);
  surf_dirty(&L.surf);
  return true;
}

/* ================= acciones ================= */
static void activate(void) {
  if (L.sel < 0 || L.sel >= L.nidx) return;
  int i = L.idx[L.sel];
  if (L.mode == L_CLIP) { clip_use(&L.clips[i]); launcher_close(); return; }
  pwr_run(i);
}
static void run_selected_app(void) {
  if (L.mode != L_APPS || L.sel < 0 || L.sel >= L.nidx) { activate(); return; }
  App *a = &L.apps[L.idx[L.sel]];
  launch(a);
  launcher_close();
}
static void move_sel(int d) {
  if (!L.nidx) return;
  L.sel = CLAMP(L.sel + d, 0, L.nidx - 1);
  if (L.sel < L.top) L.top = L.sel;
  if (L.sel >= L.top + rows_visible()) L.top = L.sel - rows_visible() + 1;
  L.off = 0;
  surf_dirty(&L.surf);
}
static void reload_clips_keep(void) {
  int sel = L.sel;
  load_clips();
  L.sel = sel;
  refilter();
  surf_dirty(&L.surf);
}
static void clip_clear_all(void) { const char *v[] = {"cliphist", "wipe", NULL}; char *o = run_out(v); free(o); L.sel = 0; reload_clips_keep(); } /* los anclados se quedan */
static void clip_menu_act(int id, void *u) {
  int r = (int)(intptr_t)u;
  if (!L.open || L.mode != L_CLIP || r < 0 || r >= L.nidx) return;
  Clip *k = &L.clips[L.idx[r]];
  if (id == 1) clip_delete(k);
  else if (id == 2) clip_pin(k);
  else if (id == 3) { clip_clear_all(); return; }
  L.sel = 0;
  reload_clips_keep();
}
static void clip_menu(Surf *f, int r, int x, int y) { /* como Windows 10: Delete, Pin/Unpin, Clear all */
  MItem *it = calloc(4, sizeof *it);
  int n = 0;
  it[n++] = (MItem){strdup("Delete"), 1, true};
  it[n++] = (MItem){strdup(L.clips[L.idx[r]].pin ? "Unpin" : "Pin"), 2, true};
  it[n++] = (MItem){strdup("Clear all"), 3, true};
  menu_show_at(f, x, y, it, n, clip_menu_act, (void *)(intptr_t)r, NULL);
}
void launcher_key(uint32_t sym, const char *utf8) {
  if (L.open && L.mode == L_SHUTDOWN) {
    switch (sym) {
    case XKB_KEY_Escape: if (!power_list) { launcher_close(); return; } power_list = false; break;
    case XKB_KEY_Tab: case XKB_KEY_ISO_Left_Tab: power_list = false; power_focus = (power_focus + (kb_shift() ? 1 : 0)) % 3 + 1; break;
    case XKB_KEY_Up: case XKB_KEY_Down: move_sel(sym == XKB_KEY_Up ? -1 : 1); break;
    case XKB_KEY_space: case XKB_KEY_Return: case XKB_KEY_KP_Enter:
      if (power_list) { power_list = false; power_focus = 2; }
      else if (power_focus == 1) power_list = true;
      else if (power_focus == 3) { launcher_close(); return; }
      else { activate(); return; }
      break;
    }
    surf_dirty(&L.surf);
    return;
  }
  if (!L.open) return;
  if (L.mode == L_APPS) { start_key(sym, utf8); return; }
  if (L.mode == L_EMOJI && sym != XKB_KEY_Escape) { emoji_key(&L.surf, sym, utf8, L.q, sizeof L.q); return; }
  size_t n = strlen(L.q);
  switch (sym) {
  case XKB_KEY_Escape: launcher_close(); return;
  case XKB_KEY_Return: case XKB_KEY_KP_Enter: run_selected_app(); return;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: case XKB_KEY_ISO_Left_Tab: L.kbd = true; move_sel(-1); return;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: case XKB_KEY_Tab: L.kbd = true; move_sel(1); return;
  case XKB_KEY_Page_Up: move_sel(-rows_visible()); return;
  case XKB_KEY_Page_Down: move_sel(rows_visible()); return;
  case XKB_KEY_Home: if (!n) { move_sel(-L.nidx); return; } break;
  case XKB_KEY_End: if (!n) { move_sel(L.nidx); return; } break;
  case XKB_KEY_Delete: case XKB_KEY_KP_Delete:
    if (L.mode == L_CLIP) {
      if (kb_ctrl() && kb_shift()) { const char *v[] = {"cliphist", "wipe", NULL}; char *o = run_out(v); free(o); reload_clips_keep(); }
      else if (L.nidx) { clip_delete(&L.clips[L.idx[L.sel]]); reload_clips_keep(); }
      return;
    }
    break;
  }
  if (L.mode == L_CLIP && kb_ctrl() && (sym == XKB_KEY_p || sym == XKB_KEY_P)) {
    if (L.nidx) { clip_pin(&L.clips[L.idx[L.sel]]); L.sel = 0; reload_clips_keep(); }
    return;
  }
  if (!has_search() && L.mode != L_CLIP) return; /* Win+V: sin caja, pero escribir filtra */
  if (sym == XKB_KEY_BackSpace) {
    if (!n) return;
    while (n > 0 && (L.q[n - 1] & 0xc0) == 0x80) n--;
    if (n > 0) n--;
    L.q[n] = 0;
  } else if (!kb_ctrl() && utf8 && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < sizeof L.q - 1) {
    strcat(L.q, utf8);
  } else return;
  L.sel = 0;
  L.top = 0; L.off = 0;
  refilter();
  surf_dirty(&L.surf);
}

/* ================= raton ================= */
static int row_at(int y) {
  int ly = list_y();
  if (y < ly) return -1;
  int r = (y - ly + L.off) / row_h();
  if ((y - ly) / row_h() >= rows_visible() || L.top + r >= L.nidx) return -1;
  return L.top + r;
}
static void l_motion(Surf *f, int x, int y) {
  if (L.open && L.mode == L_SHUTDOWN) {
    L.py = y; int hit = power_hit(x, y); if (hit != power_hover) { power_hover = hit; surf_dirty(f); }
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    int hit = search_hit(x, y);
    if (Q.hot != hit) {
      Q.hot = hit;
      surf_dirty(f);
    }
    return;
  }
  if (L.mode == L_APPS) { start_motion(x, y); return; }
  if (L.mode == L_EMOJI) { emoji_motion(f, x, y); return; }
  int r = row_at(y);
  if (L.mode == L_CLIP && y < CLIP_HEAD && x > f->w - PAD - 80 && L.nclips) r = -2; /* "Clear all" */
  bool side = L.hx >= f->w - PAD - 34;
  L.hx = x;
  if (r != L.hover || (L.mode == L_CLIP && side != (x >= f->w - PAD - 34))) { L.hover = r; surf_dirty(f); }
}
static void l_leave(Surf *f) {
  if (L.open && L.mode == L_SHUTDOWN) {
    power_hover = 0; surf_dirty(f);
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    Q.hot = 0;
    surf_dirty(f);
    return;
  }
  if (L.mode == L_APPS) { if (L.hz != Z_POP && L.hz) { L.hz = Z_NONE; surf_dirty(f); } return; }
  if (L.mode == L_EMOJI) { emoji_leave(f); return; }
  if (L.hover >= 0) { L.hover = -1; surf_dirty(f); }
}
static void l_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  if (L.open && L.mode == L_SHUTDOWN) {
    if (button != BTN_LEFT) return;
    int hit = power_hit(x, y);
    if (hit == 2) { activate(); return; }
    if (hit == 3) { launcher_close(); return; }
    if (hit >= 10) L.sel = hit - 10;
    power_list = hit == 1 && !power_list;
    power_focus = power_list ? 1 : 2;
    power_hover = 0;
    surf_dirty(f);
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    if (button == BTN_LEFT) search_press(search_hit(x, y));
    return;
  }
  if (L.mode == L_APPS) { start_press(x, y, button); return; }
  if (L.mode == L_EMOJI) { if (button == BTN_LEFT) emoji_press(f, x, y, L.q); return; }
  if (L.mode == L_CLIP && y < CLIP_HEAD && x > f->w - PAD - 80 && L.nclips && button == 0x110) { clip_clear_all(); return; }
  int r = row_at(y);
  if (r < 0) return;
  L.sel = r;
  L.kbd = false;
  if (L.mode == L_CLIP && (button == 0x111 || x >= f->w - PAD - 34)) { clip_menu(f, r, x, y); return; } /* "..." o clic derecho */
  if (button == 0x110) run_selected_app();
}
static void l_release(Surf *f, int x, int y, uint32_t button) {
  if (L.mode == L_EMOJI) emoji_release();
  if (L.mode == L_APPS && !L.q[0]) start_release(x, y);
}
static void l_scroll_px(Surf *f, int x, int y, double px) {
  if (L.open && L.mode == L_SHUTDOWN) {
    if (fabs(px) > 12) move_sel(px > 0 ? 1 : -1);
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    L.acc += px;
    int d = (int)(L.acc / 56);
    if (d) {
      L.acc -= 56 * d;
      search_move(d);
    }
    return;
  }
  if (L.mode == L_EMOJI) { /* por renglones de 40 px */
    L.acc += px;
    int d = (int)(L.acc / 20);
    if (d) { L.acc -= 20 * d; emoji_scroll(f, x, y, d); }
    return;
  }
  if (L.mode != L_APPS) { /* Win+V y apagar: igual de fino */
    int rh = row_h(), max = MAX(0, L.nidx - rows_visible()) * rh, p = CLAMP(L.top * rh + L.off + (int)lround(px), 0, max);
    if (p == L.top * rh + L.off) return;
    L.top = p / rh; L.off = p % rh;
    L.hover = row_at(y);
    surf_dirty(f);
    return;
  }
  if (L.pop_n || L.grid || x >= S.menu_width) { /* lo demas sigue por pasos */
    L.acc += px;
    while (fabs(L.acc) >= 10) { int d = L.acc > 0 ? 1 : -1; L.acc -= d * 10; f->scroll(f, x, y, d); }
    return;
  }
  int max = MAX(0, L.nent - list_rows()) * SROW, p = CLAMP(L.top * SROW + L.off + (int)lround(px), 0, max);
  if (p == L.top * SROW + L.off) return;
  L.top = p / SROW; L.off = p % SROW;
  start_motion(x, y);
  surf_dirty(f);
}
static void l_scroll(Surf *f, int x, int y, int dir) {
  if (L.open && L.mode == L_SHUTDOWN) {
    move_sel(dir);
    return;
  }
  if (L.mode == L_APPS && L.q[0]) {
    search_move(dir);
    return;
  }
  if (L.mode == L_APPS) { start_wheel(x, y, dir); return; }
  if (L.mode == L_EMOJI) { emoji_scroll(f, x, y, dir); return; }
  int t = CLAMP(L.top + dir * 3, 0, MAX(0, L.nidx - rows_visible()));
  if (t != L.top) { L.top = t; L.off = 0; L.hover = row_at(y); surf_dirty(f); }
}
static void l_closed(Surf *f) { launcher_close(); }

/* ================= abrir / cerrar ================= */
static int close_later(sd_event_source *s, uint64_t t, void *u) { launcher_close(); return 0; }
void launcher_focus_lost(struct wl_surface *s) {
  /* se fue el foco (clic en otra ventana): cerrar, como fuzzel */
  if (L.open && s && (s == L.surf.s || emoji_has_keys(s))) timer_after(0, close_later, NULL);
}

void launcher_close(void) {
  search_reset();
  if (!L.open) return;
  pop_free_actions();
  L.open = false;
  kb_release();
  surf_destroy(&L.surf);
  if (L.mode == L_APPS) {
    if (app_watch >= 0) app_expiry = timer_after(30000, expire_apps, NULL);
    if (!app_expiry) release_apps();
  }
  clips_free();
  if (L.mode == L_EMOJI) emoji_free();
  free(L.ent); L.ent = NULL; L.nent = 0;
  free(L.pins); L.pins = NULL; L.npins = 0;
  free(L.idx);
  L.idx = NULL;
  L.nidx = 0;
  icons_reset(); /* los iconos de las apps no se quedan en memoria (la barra recarga los suyos) */
  bar_dirty_all();
  bar_set_layer();
  char *up = path_join(G.rt, "labwc-bar-up");
  unlink(up);
  free(up);
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}

static void open_mode(int mode) {
  L.mode = mode;
  L.q[0] = 0;
  L.msg[0] = 0;
  L.sel = L.top = 0; L.off = 0;
  L.hover = -1;
  L.grid = L.kbd = false;
  L.pop_n = L.ttop = L.resizing = 0;
  L.drag = -1;
  L.pressing = L.moving = false;
  L.hz = Z_NONE;
  if (mode == L_APPS) { load_apps(); load_pins(); start_build(); }
  else if (mode == L_CLIP) {
    load_clips(); /* como Windows 10: sin buscador ni ayuda; escribir igual filtra */
  } else if (mode == L_EMOJI) { emoji_open(); L.acc = 0; }
  else if (mode == L_SHUTDOWN) {
    snprintf(L.msg, sizeof L.msg, "What do you want to do?");
    L.sel = 99;
  }
  if (mode != L_APPS && mode != L_EMOJI) refilter();
  if (mode == L_SHUTDOWN) { power_focus = 2; power_hover = 0; power_list = false; L.sel = L.nidx - 1; L.top = 0; L.off = 0; } /* "Shut down" marcado */
  L.open = true;
  surf_init(&L.surf);
  L.surf.paint = l_paint;
  L.surf.motion = l_motion;
  L.surf.leave = l_leave;
  L.surf.press = l_press;
  L.surf.release = l_release;
  L.surf.scroll = l_scroll;
  L.surf.scroll_px = l_scroll_px;
  L.surf.closed = l_closed;
  uint32_t edge = S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
  uint32_t anchor = mode == L_SHUTDOWN ? 0
                    : mode != L_APPS ? edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT
                                      : edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
  surf_layer(&L.surf, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, anchor, width(), height(), 0, "labwc-launcher");
  zwlr_layer_surface_v1_set_keyboard_interactivity(L.surf.ls, mode == L_EMOJI ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
  wl_surface_commit(L.surf.s);
  kb_acquire();
  bar_set_layer();
}

void shell_command(const char *what) {
  if (!strcmp(what, "reload-shell")) {
    if (!lock_active() && !getenv("LABWC_SHELL_NO_RESTART")) sd_event_exit(G.ev, 75);
    return;
  }
  if (!strncmp(what, "desk ", 5)) { desk_command(what + 5); return; }
  if (!strcmp(what, "lock")) { lock_now(); return; }
  if (!strcmp(what, "powerkey")) { power_key(); return; }
  if (!strncmp(what, "osd ", 4)) { bar_osd(what + 4); return; }
  if (!strcmp(what, "layout")) { bar_layout_changed(); return; }
  if (!strcmp(what, "volume")) { bar_refresh_volume(); return; } /* lo avisa "osd" tras las teclas */
  if (!strncmp(what, "task ", 5) || !strcmp(what, "up") || !strcmp(what, "alttab") || !strcmp(what, "showdesk")) { bar_key(what); return; }
  if (!strncmp(what, "pane ", 5)) { snip_close(); launcher_close(); menu_close(); bar_key(what); return; }
  int mode = !strcmp(what, "menu") || !strcmp(what, "start") ? L_APPS : !strcmp(what, "power") ? L_POWER
             : !strcmp(what, "shutdown") ? L_SHUTDOWN : !strcmp(what, "clip") ? L_CLIP : !strcmp(what, "emoji") ? L_EMOJI : 0;
  bool was = L.open, same = L.open && L.mode == mode;
  bool any = was || pane_open() || snip_open();
  if (!strcmp(what, "snip")) { snip_start(false); return; }
  snip_close();
  pane_close();
  launcher_close();
  menu_close();
  if (!mode) return; /* "close" u orden desconocida */
  if (!strcmp(what, "menu") && any) return; /* la tecla Win solo cierra si habia algo abierto */
  if (same) return;  /* repetir el mismo boton cierra */
  menu_close();
  if (!wl_list_empty(&G.outputs)) open_mode(mode);
}

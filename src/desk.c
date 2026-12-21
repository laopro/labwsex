/* Escritorio como Windows 10: los archivos de la carpeta Escritorio como iconos sobre el fondo, con Papelera de reciclaje.
 * Cada icono es una superficie chiquita (76x94) en la capa de abajo, no una capa de pantalla completa: los clics en el
 * resto del escritorio siguen llegando a labwc (su menu) y no hay un buffer del tamano de la pantalla.
 * La carpeta solo se vuelve a leer cuando cambia (inotify): quieto no gasta nada.
 * Clic: seleccionar (Ctrl+clic: varios). Doble clic o Enter: abrir. Arrastrar: mover (sobre una carpeta: meterlo; sobre
 * la Papelera: borrarlo). Supr: a la Papelera. F2: cambiar nombre. Ctrl+C/X/V: copiar, cortar, pegar. Clic derecho: menu. */
#include "shell.h"
#include <xkbcommon/xkbcommon-keysyms.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CW 76   /* celda, como Windows 10 con iconos medianos */
#define CH 94
#define ICON 48
#define GX 2
#define GY 2
#define BTN_LEFT 0x110
#define BTN_RIGHT 0x111

typedef struct Item {
  Surf surf;  /* primero: los eventos llegan con el Surf */
  char *file; /* nombre dentro de la carpeta; NULL = Papelera */
  char *label, *icon, *icon2, *exec, *url;
  bool dir, app, term, sel, hover, keep, was, thumb; /* thumb: imagen/video/PDF, se intenta su miniatura */ /* was: seleccionado antes de encerrar con el raton */
  pixman_image_t *thumbnail;
  struct timespec thumb_ctime;
  ino_t thumb_ino;
  dev_t thumb_dev;
  int thumb_px, thumb_pending;
  int col, row; /* celda; -1 sin lugar todavia */
  int x, y;     /* posicion actual en px (cambia al arrastrar) */
  int sx, sy;   /* donde estaba al empezar a arrastrar */
  bool mv;      /* se esta arrastrando (con los demas seleccionados) */
  long long sk; /* al ordenar: su tamano o fecha */
  bool tmp;     /* lugar prestado: su lugar guardado no cabe ahora (pantalla mas chica); no se guarda encima */
} Item;

static struct {
  Item **it;
  int n;
  char *dir, *trash, *db;
  Output *out;
  int cols, rows;
  bool scanned, kfocus, trash_full;
  char **undo; int nundo;
  struct Item *kitem; /* icono con el teclado */
  sd_event_source *refocus_t;
  sd_event_source *timer, *leave_t, *thumb_timer;
  Item *last; uint64_t last_ms; /* doble clic */
  Item *drag; int ox, oy, gx0, gy0; bool moving;
  uint32_t serial; /* del clic: para empezar a arrastrar hacia otras apps */
  char lang[16], lang2[8];
} D;

static struct {
  Item *it;
  char s[256];
  int cur, a, b; /* cursor y seleccion (bytes) */
  Surf box, catcher;
  struct wp_viewport *vp;
} R;

static uint64_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static char *item_path(Item *t) { return t->file ? path_join(D.dir, t->file) : NULL; }
static void mkdirs(const char *p) {
  char b[1024];
  snprintf(b, sizeof b, "%s", p);
  for (char *s = b + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(b, 0755); *s = '/'; }
  mkdir(b, 0755);
}

/* ---------- posiciones guardadas: "col fila nombre" por linea ---------- */
static bool db_get(const char *name, int *c, int *r) {
  for (const char *p = D.db; p && *p;) {
    const char *e = p + strcspn(p, "\n");
    int a, b, n = 0;
    if (sscanf(p, "%d %d %n", &a, &b, &n) == 2 && n && (size_t)(e - p - n) == strlen(name) && !strncmp(p + n, name, e - p - n)) {
      *c = a; *r = b;
      return true;
    }
    p = *e ? e + 1 : e;
  }
  return false;
}
static void db_save(void) {
  size_t len = 0, cap = 256;
  char *s = malloc(cap);
  s[0] = 0;
  for (int i = 0; i < D.n; i++) {
    Item *t = D.it[i];
    const char *nm = t->file ? t->file : "::trash";
    int c = t->col, r = t->row;
    if (t->tmp || c < 0) { if (!db_get(nm, &c, &r)) continue; } /* sin lugar o prestado: se conserva el guardado */
    size_t need = len + strlen(nm) + 32;
    if (need > cap) s = realloc(s, cap = need * 2);
    len += sprintf(s + len, "%d %d %s\n", c, r, nm);
  }
  free(D.db);
  D.db = s;
  char *p = path_join(G.cfg, "desktop-icons"), *tmp = path_join(G.cfg, ".desktop-icons.tmp");
  FILE *f = fopen(tmp, "we");
  if (f) { fputs(s, f); fclose(f); rename(tmp, p); }
  free(p); free(tmp);
}

/* ---------- que icono y nombre lleva cada archivo ---------- */
static char *globs, *generic; /* /usr/share/mime: se leen al revisar la carpeta y se sueltan */
static char *mime_of(const char *name) {
  char low[256];
  size_t n = 0;
  for (; name[n] && n < sizeof low - 1; n++) low[n] = name[n] >= 'A' && name[n] <= 'Z' ? name[n] + 32 : name[n];
  low[n] = 0;
  int bw = -1;
  size_t bl = 0;
  const char *bm = NULL, *bme = NULL;
  for (const char *p = globs; p && *p;) {
    const char *e = p + strcspn(p, "\n"), *c1 = memchr(p, ':', e - p), *c2 = c1 ? memchr(c1 + 1, ':', e - c1 - 1) : NULL;
    if (*p != '#' && c2 && c2[1] == '*' && c2[2] == '.') {
      const char *pat = c2 + 2, *pe = memchr(pat, ':', e - pat);
      if (!pe) pe = e;
      size_t pl = pe - pat;
      int w = atoi(p);
      if (pl <= n && !memchr(pat, '*', pl) && !memchr(pat, '[', pl) && !memchr(pat, '?', pl) && !strncmp(low + n - pl, pat, pl) &&
          (w > bw || (w == bw && pl > bl))) { bw = w; bl = pl; bm = c1 + 1; bme = c2; }
    }
    p = *e ? e + 1 : e;
  }
  return bm ? strndup(bm, bme - bm) : NULL;
}
static void file_icon(Item *t, const char *path, struct stat *st) {
  char *m = mime_of(t->file);
  if (!m) { t->icon = strdup(st->st_mode & S_IXUSR ? "application-x-executable" : "text-x-generic"); return; }
  size_t ml = strlen(m);
  for (const char *p = generic; p && *p;) { /* "mime:icono-generico" */
    const char *e = p + strcspn(p, "\n");
    if ((size_t)(e - p) > ml && p[ml] == ':' && !strncmp(p, m, ml)) { t->icon2 = strndup(p + ml + 1, e - p - ml - 1); break; }
    p = *e ? e + 1 : e;
  }
  t->thumb = !strncmp(m, "image/", 6) || !strncmp(m, "video/", 6) || !strcmp(m, "application/pdf");
  for (char *c = m; *c; c++) if (*c == '/') *c = '-';
  t->icon = m;
  if (!t->icon2) t->icon2 = strdup(!strncmp(m, "text-", 5) ? "text-x-generic" : "unknown");
}
/* acceso directo .desktop: nombre traducido, icono y orden. Solo se ejecuta si tiene permiso de ejecucion (como KDE) */
static bool desktop_entry(Item *t, const char *path, struct stat *st) {
  DEntry e;
  if (!dentry_read(path, D.lang, D.lang2, &e)) return false;
  free(t->icon); free(t->exec); free(t->url);
  t->label = e.name; t->icon = e.icon; t->exec = e.exec; t->url = e.link ? e.url : NULL;
  if (!e.link) free(e.url);
  t->term = e.term;
  e.name = e.icon = e.exec = e.url = NULL;
  bool link = e.link;
  dentry_free(&e);
  t->app = (t->exec || t->url) && (st->st_mode & S_IXUSR);
  if (!t->icon) t->icon = strdup(link ? "text-html" : "application-x-executable");
  t->icon2 = strdup("application-x-executable");
  return t->label != NULL;
}
static void item_thumb_clear(Item *t) {
  if (t->thumbnail) pixman_image_unref(t->thumbnail);
  t->thumbnail = NULL;
  t->thumb_px = t->thumb_pending = 0;
}
static void item_fill(Item *t) {
  free(t->label); free(t->icon); free(t->icon2); free(t->exec); free(t->url);
  t->label = t->icon = t->icon2 = t->exec = t->url = NULL;
  t->dir = t->app = t->term = t->thumb = false;
  if (!t->file) {
    t->label = strdup("Recycle Bin");
    t->icon = strdup(D.trash_full ? "user-trash-full" : "user-trash");
    t->icon2 = strdup("user-trash");
    return;
  }
  char *p = item_path(t);
  struct stat st;
  if (stat(p, &st) < 0) memset(&st, 0, sizeof st);
  size_t n = strlen(t->file);
  if (S_ISDIR(st.st_mode)) { t->dir = true; t->icon = strdup("folder"); }
  else if (n > 8 && !strcmp(t->file + n - 8, ".desktop") && desktop_entry(t, p, &st)) {}
  else {
    free(t->icon); free(t->icon2); free(t->exec); free(t->url);
    t->icon = t->icon2 = t->exec = t->url = NULL;
    t->app = false;
    file_icon(t, p, &st);
  }
  if (!t->thumb || !S_ISREG(st.st_mode) || t->thumb_dev != st.st_dev || t->thumb_ino != st.st_ino ||
      t->thumb_ctime.tv_sec != st.st_ctim.tv_sec || t->thumb_ctime.tv_nsec != st.st_ctim.tv_nsec)
    item_thumb_clear(t);
  t->thumb = t->thumb && S_ISREG(st.st_mode);
  t->thumb_dev = st.st_dev;
  t->thumb_ino = st.st_ino;
  t->thumb_ctime = st.st_ctim;
  if (!t->label) t->label = strdup(t->file);
  free(p);
}

/* ---------- dibujo ---------- */
/* Carga una miniatura por turno para poder atender Wayland entre archivos. */
static int thumb_fire(sd_event_source *s, uint64_t now, void *data) {
  sd_event_source_unref(s);
  D.thumb_timer = NULL;
  for (int i = 0; i < D.n; i++) {
    Item *t = D.it[i];
    if (!t->surf.s || !t->thumb_pending) continue;
    int px = t->thumb_pending;
    item_thumb_clear(t);
    t->thumb_px = px;
    char *path = item_path(t);
    t->thumbnail = thumb_create(path, px);
    free(path);
    if (t->thumbnail) surf_dirty(&t->surf);
    for (int j = i + 1; j < D.n; j++) {
      if (D.it[j]->surf.s && D.it[j]->thumb_pending) {
        D.thumb_timer = timer_after(16, thumb_fire, NULL);
        break;
      }
    }
    break;
  }
  return 0;
}
static pixman_image_t *item_img(Item *t, int px) {
  pixman_image_t *img = NULL;
  if (t->thumb && t->thumb_px == px) img = t->thumbnail;
  else if (t->thumb && t->surf.s && px == ICON * t->surf.scale) {
    t->thumb_pending = px;
    if (!D.thumb_timer) D.thumb_timer = timer_after(16, thumb_fire, NULL);
  }
  if (!img) img = icon_get(t->icon, px, NULL);
  if (!img && t->icon2) img = icon_get(t->icon2, px, NULL);
  return img;
}
static void item_paint(Surf *f, Ctx *c) {
  Item *t = (Item *)f;
  char *ln[2] = {0};
  int n = text_wrap(c, F_NORMAL, t->label, CW - 6, ln, 2), lh = font_line(c, F_NORMAL);
  if ((t->sel || t->hover) && t != R.it) { /* Windows 10: azul translucido seleccionado, blanco tenue al pasar */
    uint32_t bg = t->sel ? 0x66000000 | (S.accent & 0xffffff) : 0x26ffffff, bd = t->sel ? 0xb4000000 | (S.accent_hi & 0xffffff) : 0x40ffffff;
    int h = MIN(CH - 2, 5 + ICON + 4 + n * lh + 3);
    fill(c, 1, 1, CW - 2, h, bg);
    fill(c, 1, 1, CW - 2, 1, bd); fill(c, 1, h, CW - 2, 1, bd);
    fill(c, 1, 1, 1, h, bd); fill(c, CW - 2, 1, 1, h, bd);
  }
  pixman_image_t *img = item_img(t, ICON * c->s);
  if (!img) img = icon_get(t->dir ? "folder" : "text-x-generic", ICON * c->s, NULL);
  if (img) icon_draw(c, img, (CW - ICON) / 2, 5, ICON);
  int y = 5 + ICON + 3;
  for (int i = 0; i < n; i++) {
    int w = MIN(text_width(c, F_NORMAL, ln[i]), CW - 6), x = (CW - w) / 2;
    text_draw(c, F_NORMAL, x + 1, y + 1, lh, CW - 6, 0xb4000000, ln[i]); /* sombra, como Windows */
    text_draw(c, F_NORMAL, x, y, lh, CW - 6, C_WHITE, ln[i]);
    y += lh;
    free(ln[i]);
  }
}

/* ---------- lugar en la cuadricula ---------- */
static Output *pick_output(void) {
  Output *o;
  wl_list_for_each(o, &G.outputs, link) if (o->wall.configured && o->wall.w) return o;
  return NULL;
}
static Item *item_at(int c, int r, Item *skip) {
  for (int i = 0; i < D.n; i++) if (D.it[i] != skip && D.it[i]->col == c && D.it[i]->row == r) return D.it[i];
  return NULL;
}
static void item_hide(Item *t) {
  item_thumb_clear(t);
  if (t == R.it) R.it = NULL;
  if (t == D.drag) D.drag = NULL;
  if (t == D.last) D.last = NULL;
  if (t->surf.s) surf_destroy(&t->surf);
}
static void item_closed(Surf *f) { surf_destroy(f); }
static bool drag_start(Item *t);
static void item_press(Surf *f, int x, int y, uint32_t b, uint32_t serial);
static void item_release(Surf *f, int x, int y, uint32_t b);
static void item_motion(Surf *f, int x, int y);
static void item_leave(Surf *f);
static bool is_item(Surf *f);
static int refocus_fire(sd_event_source *s, uint64_t t, void *u);
static void place(Item *t, int x, int y) {
  if (x == t->x && y == t->y) return;
  t->x = x; t->y = y;
  zwlr_layer_surface_v1_set_margin(t->surf.ls, y, 0, 0, x);
  wl_surface_commit(t->surf.s);
}
static void item_show(Item *t) {
  if (!t->surf.s) {
    surf_init(&t->surf);
    t->surf.paint = item_paint;
    t->surf.press = item_press;
    t->surf.release = item_release;
    t->surf.motion = item_motion;
    t->surf.leave = item_leave;
    t->surf.closed = item_closed;
    surf_layer(&t->surf, D.out, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, CW, CH, 0, "desktop");
    if (zwlr_layer_shell_v1_get_version(G.layer) >= 4) /* Supr, F2, Enter tras un clic */
      zwlr_layer_surface_v1_set_keyboard_interactivity(t->surf.ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
    t->x = t->y = -1;
  }
  place(t, GX + t->col * CW, GY + t->row * CH);
  surf_dirty(&t->surf);
}
static void band_end(void);
static void wall_input(Output *o, bool on);
static void layout(void) {
  Output *o = S.desk_icons ? pick_output() : NULL;
  if (!o || o != D.out) {
    for (int i = 0; i < D.n; i++) item_hide(D.it[i]);
    band_end();
    wall_input(D.out, false);
    wall_input(o, true);
  }
  D.out = o;
  if (!o) return;
  D.cols = MAX(1, (o->wall.w - GX) / CW);
  D.rows = MAX(1, (o->wall.h - BAR_H - GY) / CH);
  bool changed = false;
  for (int i = 0; i < D.n; i++) { /* su lugar guardado si cabe; los prestados vuelven a intentarlo */
    Item *t = D.it[i];
    int c, r;
    bool saved = db_get(t->file ? t->file : "::trash", &c, &r);
    if (t->col < 0 || t->tmp) { if (saved) { t->col = c; t->row = r; t->tmp = false; } else t->col = -1; }
    if (t->col >= D.cols || t->row >= D.rows || t->row < 0) { t->col = -1; t->tmp = saved; }
    for (int j = 0; j < i && t->col >= 0; j++) if (D.it[j]->col == t->col && D.it[j]->row == t->row) t->col = -1; /* dos en la misma celda */
  }
  for (int i = 0; i < D.n; i++) { /* lo nuevo (y lo que no cabe): primer hueco libre, por columnas como Windows */
    Item *t = D.it[i];
    if (t->col >= 0) continue;
    for (int c = 0; c < D.cols && t->col < 0; c++)
      for (int r = 0; r < D.rows && t->col < 0; r++)
        if (!item_at(c, r, t)) { t->col = c; t->row = r; changed |= !t->tmp; }
  }
  for (int i = 0; i < D.n; i++) if (D.it[i]->col >= 0) item_show(D.it[i]); else item_hide(D.it[i]);
  if (changed) db_save();
}

/* ---------- leer la carpeta ---------- */
static int cmp_item(const void *a, const void *b) {
  const Item *x = *(Item *const *)a, *y = *(Item *const *)b;
  if (!x->file != !y->file) return x->file ? 1 : -1; /* la Papelera primero */
  if (x->dir != y->dir) return x->dir ? -1 : 1;
  return strcasecmp(x->label, y->label);
}
static Item *find(const char *file) {
  for (int i = 0; i < D.n; i++)
    if (file ? D.it[i]->file && !strcmp(D.it[i]->file, file) : !D.it[i]->file) return D.it[i];
  return NULL;
}
static Item *keep(const char *file) {
  Item *t = find(file);
  if (!t) {
    t = calloc(1, sizeof *t);
    t->file = file ? strdup(file) : NULL;
    t->col = -1;
    D.it = realloc(D.it, (D.n + 1) * sizeof *D.it);
    D.it[D.n++] = t;
  }
  t->keep = true;
  return t;
}
static void item_free(Item *t) {
  if (D.kitem == t && D.kfocus) { /* se borro el icono con el teclado (Supr): labwc activaria otra ventana */
    D.kitem = NULL;
    if (!D.refocus_t) D.refocus_t = timer_after(60, refocus_fire, NULL);
  }
  item_hide(t);
  free(t->file); free(t->label); free(t->icon); free(t->icon2); free(t->exec); free(t->url);
  free(t);
}
static void trash_check(void) {
  DIR *d = opendir(D.trash);
  struct dirent *e;
  bool full = false;
  while (d && !full && (e = readdir(d))) full = strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
  if (d) closedir(d);
  D.trash_full = full;
}
static void rescan(void) {
  D.scanned = true;
  for (int i = 0; i < D.n; i++) D.it[i]->keep = false;
  if (S.desk_icons) {
    globs = read_file("/usr/share/mime/globs2", NULL);
    generic = read_file("/usr/share/mime/generic-icons", NULL);
    if (S.desk_trash) { trash_check(); item_fill(keep(NULL)); }
    DIR *d = opendir(D.dir);
    struct dirent *e;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.') item_fill(keep(e->d_name));
    if (d) closedir(d);
    free(globs); free(generic);
    globs = generic = NULL;
  }
  int n = 0;
  for (int i = 0; i < D.n; i++) if (D.it[i]->keep) D.it[n++] = D.it[i]; else item_free(D.it[i]);
  D.n = n;
  if (n) qsort(D.it, n, sizeof *D.it, cmp_item);
  layout();
  for (int i = 0; i < D.n; i++) if (D.it[i]->surf.s) surf_dirty(&D.it[i]->surf);
  malloc_trim(0);
}
static int rescan_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  D.timer = NULL;
  rescan();
  return 0;
}
static int on_dir(sd_event_source *s, const struct inotify_event *e, void *u) {
  if (!D.timer) D.timer = timer_after(150, rescan_fire, NULL); /* juntar varios cambios seguidos */
  return 0;
}

/* ---------- abrir, borrar, mover ---------- */
static void run_files(const char *arg) {
  char *f = path_join(G.cfg, "files");
  const char *v[] = {f, arg, NULL};
  spawn(v, -1);
  free(f);
}
/* Ejecutable con permiso (como Windows con un .exe/.bat): un script (#!) abre en una terminal que se queda
 * abierta solo si fallo; un programa (ELF, AppImage) se ejecuta directo. Se mira el contenido y no solo el
 * permiso: en discos NTFS/FAT todo tiene permiso de ejecucion */
static bool run_exec(const char *p) {
  struct stat st;
  if (stat(p, &st) || !S_ISREG(st.st_mode) || access(p, X_OK)) return false;
  unsigned char h[4] = {0};
  int fd = open(p, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  ssize_t n = read(fd, h, sizeof h);
  close(fd);
  bool script = n >= 2 && h[0] == '#' && h[1] == '!';
  bool elf = n == 4 && !memcmp(h, "\x7f" "ELF", 4);
  if (!script && !elf) return false;
  if (script) {
    const char *v[] = {"foot", "-T", p, "sh", "-c",
      "cd \"$(dirname \"$1\")\" && \"$1\"; r=$?; [ $r = 0 ] || { printf '\\n[Termino con error %d. Enter para cerrar]' $r; read x; }", "sh", p, NULL};
    spawn(v, -1);
  } else {
    const char *v[] = {"sh", "-c", "cd \"$(dirname \"$1\")\" && exec \"$1\"", "sh", p, NULL};
    spawn(v, -1);
  }
  return true;
}
static void item_open(Item *t) {
  if (!t->file) { run_files("trash:///"); return; }
  char *p = item_path(t);
  if (t->dir) run_files(p);
  else if (t->app && t->url) { const char *v[] = {"xdg-open", t->url, NULL}; spawn(v, -1); }
  else if (t->app) {
    char *cmd = malloc(strlen(t->exec) + 16), *d = cmd;
    if (t->term) d += sprintf(d, "foot -e ");
    for (const char *o = t->exec; *o; o++) { /* quitar %f %u %k ... */
      if (*o == '%' && o[1]) { if (o[1] == '%') *d++ = '%'; o++; continue; }
      *d++ = *o;
    }
    *d = 0;
    spawn_sh(cmd);
    free(cmd);
  } else if (!run_exec(p)) { const char *v[] = {"xdg-open", p, NULL}; spawn(v, -1); }
  free(p);
}
static bool trash_busy, undo_pending;
static void undo_trash(void);
static void undo_clear(void) {
  for (int i = 0; i < D.nundo; i++) free(D.undo[i]);
  free(D.undo); D.undo = NULL; D.nundo = 0;
}
static void trash_done(int status, void *data) {
  trash_busy = false;
  if (status) notify_local("dialog-error", "Some items could not be moved to the Recycle Bin", "Check the selected files and permissions.");
  if (undo_pending) { undo_pending = false; undo_trash(); }
}
static void trash_selected(void) {
  if (trash_busy) return;
  const char **v = calloc(D.n + 4, sizeof *v);
  if (!v) return;
  v[0] = "gio"; v[1] = "trash"; v[2] = "--";
  int n = 0;
  for (int i = 0; i < D.n; i++) {
    Item *t = D.it[i];
    if (!t->sel || !t->file) continue;
    char *path = item_path(t);
    struct stat st;
    if (!path || lstat(path, &st)) { free(path); continue; }
    if (!n) {
      undo_clear();
      D.undo = calloc(2 * D.n, sizeof *D.undo);
      if (!D.undo) { free(path); break; }
    }
    char id[64];
    snprintf(id, sizeof id, "%llu-%llu", (unsigned long long)st.st_dev, (unsigned long long)st.st_ino);
    v[3 + n++] = D.undo[D.nundo++] = path;
    D.undo[D.nundo++] = strdup(id);
  }
  if (n) {
    pid_t pid = spawn(v, -1);
    if (pid > 0) { trash_busy = true; wait_child(pid, trash_done, NULL); }
    else { undo_clear(); trash_done(-1, NULL); }
  }
  free(v);
}
static void restored(int status, void *data) {
  trash_busy = undo_pending = false;
  if (status) notify_local("dialog-warning", "Some items could not be restored",
                           "Check the Recycle Bin and any files with the same name.");
  else undo_clear();
}
static void undo_trash(void) {
  if (!D.nundo) return;
  if (trash_busy) { undo_pending = true; return; }
  const char **v = calloc(D.nundo + 3, sizeof *v);
  if (!v) return;
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  v[0] = bin; v[1] = "--restore-trash";
  for (int i = 0; i < D.nundo; i++) v[i + 2] = D.undo[i];
  pid_t pid = spawn(v, -1);
  if (pid > 0) { trash_busy = true; wait_child(pid, restored, NULL); }
  else restored(-1, NULL);
  free(bin); free(v);
}
static void emptied(int status, void *data) {
  if (status) notify_local("dialog-error", "Could not empty the Recycle Bin", "Check file permissions.");
}
/* Ctrl+C / Ctrl+X: los seleccionados al portapapeles, para pegarlos en cualquier gestor de archivos o en otra carpeta */
static void copy_selected(bool cut) {
  char **v = calloc(D.n + 1, sizeof *v);
  int k = 0;
  for (int i = 0; i < D.n; i++) if (D.it[i]->sel && D.it[i]->file) v[k++] = item_path(D.it[i]);
  clip_files(v, k, cut);
  for (int i = 0; i < k; i++) free(v[i]);
  free(v);
}
static void select_only(Item *t) {
  for (int i = 0; i < D.n; i++) {
    Item *x = D.it[i];
    if (x->sel != (x == t)) { x->sel = x == t; if (x->surf.s) surf_dirty(&x->surf); }
  }
}
/* soltar lo arrastrado (el icono y los demas seleccionados): cada uno a la celda libre mas cercana;
 * sobre una carpeta se meten, sobre la Papelera se borran */
static void nearest_free(Item *t, int c, int r) {
  if (!item_at(c, r, t)) { t->col = c; t->row = r; return; }
  int best = -1;
  for (int cc = 0; cc < D.cols; cc++)
    for (int rr = 0; rr < D.rows; rr++) {
      int dist = (cc - c) * (cc - c) * 4 + (rr - r) * (rr - r) * 3;
      if (!item_at(cc, rr, t) && (best < 0 || dist < best)) { best = dist; t->col = cc; t->row = rr; }
    }
}
static void cell_of(Item *t, int *c, int *r) {
  *c = CLAMP((t->x - GX + CW / 2) / CW, 0, D.cols - 1);
  *r = CLAMP((t->y - GY + CH / 2) / CH, 0, D.rows - 1);
}
static void drop(Item *t) {
  int c, r;
  cell_of(t, &c, &r);
  Item *on = item_at(c, r, t);
  if (on && on->mv) on = NULL;
  if (on && (!on->file || on->dir)) {
    if (!on->file) { for (int i = 0; i < D.n; i++) D.it[i]->sel = D.it[i]->mv; trash_selected(); }
    else
      for (int i = 0; i < D.n; i++) {
        Item *x = D.it[i];
        if (!x->mv || !x->file) continue;
        char *src = item_path(x), *dd = item_path(on), *dst = path_join(dd, x->file);
        if (renameat2(AT_FDCWD, src, AT_FDCWD, dst, RENAME_NOREPLACE) < 0) notify_local("dialog-error", "Couldn't move", x->label);
        free(src); free(dd); free(dst);
      }
    for (int i = 0; i < D.n; i++) if (D.it[i]->mv) { D.it[i]->mv = false; item_show(D.it[i]); } /* vuelven hasta que la carpeta avise */
    return;
  }
  int sc[D.n], sr[D.n];
  for (int i = 0; i < D.n; i++) { sc[i] = D.it[i]->col; sr[i] = D.it[i]->row; if (D.it[i]->mv) D.it[i]->col = -1; }
  nearest_free(t, c, r); /* el que se arrastro manda; los demas guardan su distancia */
  for (int i = 0; i < D.n; i++) {
    Item *x = D.it[i];
    if (!x->mv || x == t) continue;
    int xc, xr;
    cell_of(x, &xc, &xr);
    nearest_free(x, xc, xr);
    if (x->col < 0) { x->col = sc[i]; x->row = sr[i]; } /* sin lugar: se queda donde estaba */
  }
  for (int i = 0; i < D.n; i++) if (D.it[i]->mv) { D.it[i]->mv = false; D.it[i]->tmp = false; item_show(D.it[i]); }
  db_save();
}

/* ---------- cambiar nombre (como Windows: el nombre sin la extension ya seleccionado) ---------- */
static void rename_end(void);
static void box_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, 0xff7a7a7a);
  fill(c, 1, 1, f->w - 2, f->h - 2, C_WHITE);
  int a = MIN(R.a, R.b), b = MAX(R.a, R.b), lh = f->h - 2;
  char tmp[256];
  #define W(n) (snprintf(tmp, sizeof tmp, "%.*s", (int)(n), R.s), text_width(c, F_NORMAL, tmp))
  int cx = W(R.cur), off = MAX(0, cx - (f->w - 10)), x = 4 - off;
  int xa = x + W(a), xb = x + W(b);
  if (a != b) fill(c, xa, 2, xb - xa, lh - 2, C_ACCENT);
  snprintf(tmp, sizeof tmp, "%.*s", a, R.s);
  text_draw(c, F_NORMAL, x, 1, lh, 0, 0xff000000, tmp);
  snprintf(tmp, sizeof tmp, "%.*s", b - a, R.s + a);
  text_draw(c, F_NORMAL, xa, 1, lh, 0, a != b ? C_WHITE : 0xff000000, tmp);
  text_draw(c, F_NORMAL, xb, 1, lh, 0, 0xff000000, R.s + b);
  if (a == b) fill(c, x + cx, 3, 1, lh - 4, 0xff000000);
  #undef W
}
static struct wl_buffer *clear_buf(void) { /* 1x1 transparente estirado: atrapa clics fuera sin gastar memoria */
  int fd = memfd_create("desk", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, 4) < 0) { if (fd >= 0) close(fd); return NULL; }
  struct wl_shm_pool *p = wl_shm_create_pool(G.shm, fd, 4);
  struct wl_buffer *b = wl_shm_pool_create_buffer(p, 0, 1, 1, 4, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(p);
  close(fd);
  return b;
}
static struct wl_buffer *clear;
static void catcher_conf(Surf *f) {
  if (!R.vp || !(clear || (clear = clear_buf()))) return;
  wp_viewport_set_destination(R.vp, f->w, f->h);
  wl_surface_attach(f->s, clear, 0, 0);
  wl_surface_damage_buffer(f->s, 0, 0, 1, 1);
  wl_surface_commit(f->s);
}
static void rename_commit(void);
static void catcher_press(Surf *f, int x, int y, uint32_t b, uint32_t serial) { rename_commit(); }
static void rename_start(Item *t) {
  if (!t || !t->file || !t->surf.s || R.it) return;
  R.it = t;
  snprintf(R.s, sizeof R.s, "%s", t->app ? t->label : t->file);
  char *dot = strrchr(R.s, '.');
  R.a = 0;
  R.b = R.cur = !t->dir && !t->app && dot && dot > R.s ? (int)(dot - R.s) : (int)strlen(R.s);
  Ctx tc = {NULL, t->surf.scale};
  int w = 150, h = font_line(&tc, F_NORMAL) + 6;
  surf_init(&R.box);
  R.box.paint = box_paint;
  surf_layer(&R.box, D.out, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, 0, "desktop-rename");
  zwlr_layer_surface_v1_set_margin(R.box.ls, t->y + 5 + ICON + 2, 0, 0, MAX(0, t->x + CW / 2 - w / 2));
  zwlr_layer_surface_v1_set_keyboard_interactivity(R.box.ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(R.box.s);
  surf_init(&R.catcher); /* un clic fuera termina, como en Windows */
  R.catcher.on_configure = catcher_conf;
  R.catcher.press = catcher_press;
  surf_layer(&R.catcher, D.out, ZWLR_LAYER_SHELL_V1_LAYER_TOP, 15, 0, 0, -1, "desktop-rename");
  if (G.vp) R.vp = wp_viewporter_get_viewport(G.vp, R.catcher.s);
  kb_acquire();
  surf_dirty(&t->surf);
}
static void rename_end(void) {
  Item *t = R.it;
  R.it = NULL;
  if (R.vp) { wp_viewport_destroy(R.vp); R.vp = NULL; }
  if (R.catcher.s) surf_destroy(&R.catcher);
  if (R.box.s) surf_destroy(&R.box);
  if (t && t->surf.s) surf_dirty(&t->surf);
  kb_release();
}
/* acceso directo: se cambia el Name= de adentro (y se quitan las traducciones) */
static bool rename_entry(const char *path, const char *name) {
  char *s = read_file(path, NULL);
  struct stat st;
  if (!s || stat(path, &st) < 0) { free(s); return false; }
  char *tmp = malloc(strlen(path) + 8);
  sprintf(tmp, "%s.tmp~", path);
  FILE *f = fopen(tmp, "we");
  bool in = false, ok = f != NULL;
  for (char *p = s; f && *p;) {
    char *e = p + strcspn(p, "\n");
    int len = e - p;
    if (*p == '[') in = !strncmp(p, "[Desktop Entry]", 15);
    if (in && !strncmp(p, "Name=", 5)) fprintf(f, "Name=%s\n", name);
    else if (!(in && !strncmp(p, "Name[", 5))) fprintf(f, "%.*s\n", len, p);
    p = *e ? e + 1 : e;
  }
  if (f) { ok = !fclose(f) && ok; chmod(tmp, st.st_mode & 07777); }
  ok = ok && !rename(tmp, path);
  if (!ok) unlink(tmp);
  free(tmp); free(s);
  return ok;
}
static void rename_commit(void) {
  Item *t = R.it;
  if (!t) return;
  char nm[256];
  snprintf(nm, sizeof nm, "%s", R.s);
  for (int n = strlen(nm); n && (nm[n - 1] == ' ' || nm[n - 1] == '.'); n--) nm[n - 1] = 0; /* como Windows */
  char *start = nm;
  while (*start == ' ') start++;
  if (*start && strcmp(start, t->app ? t->label : t->file)) {
    char *p = item_path(t);
    if (t->app) { if (!rename_entry(p, start)) notify_local("dialog-error", "Couldn't rename", t->label); }
    else if (strchr(start, '/')) notify_local("dialog-error", "Couldn't rename", "A name can't contain /");
    else {
      char *np = path_join(D.dir, start);
      if (!access(np, F_OK)) notify_local("dialog-error", "Couldn't rename", "There's already a file with that name");
      else if (renameat2(AT_FDCWD, p, AT_FDCWD, np, RENAME_NOREPLACE) < 0) notify_local("dialog-error", "Couldn't rename", t->label);
      else { free(t->file); t->file = strdup(start); free(t->label); t->label = strdup(start); t->tmp = false; db_save(); } /* conserva su lugar */
      free(np);
    }
    free(p);
  }
  rename_end();
}
static int u8_prev(int i) { while (i > 0 && (R.s[--i] & 0xc0) == 0x80); return i; }
static int u8_next(int i) { int n = strlen(R.s); if (i < n) i++; while (i < n && (R.s[i] & 0xc0) == 0x80) i++; return i; }
static void cut_sel(void) {
  int a = MIN(R.a, R.b), b = MAX(R.a, R.b);
  memmove(R.s + a, R.s + b, strlen(R.s + b) + 1);
  R.cur = R.a = R.b = a;
}
static void rename_key(uint32_t sym, const char *u) {
  int n = strlen(R.s);
  bool sel = R.a != R.b;
  if (sym == XKB_KEY_Escape) { rename_end(); return; }
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) { rename_commit(); return; }
  if (sym == XKB_KEY_BackSpace || sym == XKB_KEY_Delete) {
    if (!sel) { R.a = R.cur; R.b = sym == XKB_KEY_BackSpace ? u8_prev(R.cur) : u8_next(R.cur); }
    cut_sel();
  } else if (sym == XKB_KEY_Left) R.cur = sel ? MIN(R.a, R.b) : u8_prev(R.cur), R.a = R.b = R.cur;
  else if (sym == XKB_KEY_Right) R.cur = sel ? MAX(R.a, R.b) : u8_next(R.cur), R.a = R.b = R.cur;
  else if (sym == XKB_KEY_Home) R.cur = R.a = R.b = 0;
  else if (sym == XKB_KEY_End) R.cur = R.a = R.b = n;
  else if (kb_ctrl() && (sym == XKB_KEY_a || sym == XKB_KEY_A)) { R.a = 0; R.b = R.cur = n; }
  else if ((unsigned char)u[0] >= 0x20 && u[0] != 0x7f && !kb_ctrl()) {
    if (sel) cut_sel();
    size_t l = strlen(u);
    if (strlen(R.s) + l >= sizeof R.s) return;
    memmove(R.s + R.cur + l, R.s + R.cur, strlen(R.s + R.cur) + 1);
    memcpy(R.s + R.cur, u, l);
    R.cur += l;
    R.a = R.b = R.cur;
  } else return;
  surf_dirty(&R.box);
}

/* ---------- raton ---------- */
/* "Open with ›": las apps que dicen abrir ese tipo de archivo (mimeapps.list + mimeinfo.cache), la predeterminada primero */
typedef struct { char *name, *icon, *exec; bool term; } OApp;
static OApp ow[16];
static int ow_n;
static char *ow_path;
static void ow_clear(void) {
  for (int i = 0; i < ow_n; i++) { free(ow[i].name); free(ow[i].icon); free(ow[i].exec); }
  ow_n = 0;
  free(ow_path); ow_path = NULL;
}
/* busca la .desktop "id" en las carpetas de apps; true si sirve para abrir archivos */
static bool ow_load(const char *id) {
  const char *dd = getenv("XDG_DATA_DIRS");
  char dirs[2048], *sv;
  const char *xh = getenv("XDG_DATA_HOME");
  char *home = xh && *xh ? strdup(xh) : path_join(G.home, ".local/share");
  snprintf(dirs, sizeof dirs, "%s:%s", home, dd && *dd ? dd : "/usr/local/share:/usr/share");
  free(home);
  for (char *d = strtok_r(dirs, ":", &sv); d; d = strtok_r(NULL, ":", &sv)) {
    char p[1024];
    snprintf(p, sizeof p, "%s/applications/%s", d, id);
    DEntry e;
    if (!dentry_read(p, D.lang, D.lang2, &e)) continue;
    bool ok = !e.hidden && e.name && e.exec && ow_n < 16;
    for (int i = 0; ok && i < ow_n; i++) if (!strcmp(ow[i].name, e.name)) ok = false; /* la misma app dos veces */
    if (ok) { ow[ow_n++] = (OApp){e.name, e.icon, e.exec, e.term}; e.name = e.icon = e.exec = NULL; }
    dentry_free(&e);
    return ok; /* la primera carpeta que la tiene manda (la del usuario tapa a la del sistema) */
  }
  return false;
}
/* "mime=a.desktop;b.desktop;" de la seccion "sec" (NULL: cualquiera) del archivo */
static void ow_from(const char *file, const char *sec, const char *mime) {
  char *s = read_file(file, NULL);
  if (!s) return;
  size_t ml = strlen(mime);
  bool in = !sec;
  for (char *p = s; *p;) {
    char *e = p + strcspn(p, "\n");
    if (*e) *e++ = 0;
    if (*p == '[') in = !sec || !strcmp(p, sec);
    else if (in && !strncmp(p, mime, ml) && p[ml] == '=') {
      char *sv;
      for (char *id = strtok_r(p + ml + 1, ";", &sv); id; id = strtok_r(NULL, ";", &sv)) if (*id) ow_load(id);
    }
    p = e;
  }
  free(s);
}
static void ow_find(const char *mime) {
  const char *ch = getenv("XDG_CONFIG_HOME");
  char *cfg = ch && *ch ? strdup(ch) : path_join(G.home, ".config"), *ma = path_join(cfg, "mimeapps.list");
  ow_from(ma, "[Default Applications]", mime);
  ow_from(ma, "[Added Associations]", mime);
  free(ma); free(cfg);
  const char *dd = getenv("XDG_DATA_DIRS"), *xh = getenv("XDG_DATA_HOME");
  char dirs[2048], *sv;
  char *home = xh && *xh ? strdup(xh) : path_join(G.home, ".local/share");
  snprintf(dirs, sizeof dirs, "%s:%s", home, dd && *dd ? dd : "/usr/local/share:/usr/share");
  free(home);
  for (char *d = strtok_r(dirs, ":", &sv); d; d = strtok_r(NULL, ":", &sv)) {
    char p[1024];
    snprintf(p, sizeof p, "%s/applications/mimeinfo.cache", d);
    ow_from(p, NULL, mime);
  }
}
static void ow_run(int i) {
  if (i < 0 || i >= ow_n || !ow_path) return;
  /* %f %F %u %U -> "$1"; los demas codigos se quitan */
  char *cmd = malloc(strlen(ow[i].exec) * 2 + 32), *d = cmd;
  bool put = false;
  if (ow[i].term) d += sprintf(d, "foot -e ");
  for (const char *o = ow[i].exec; *o; o++) {
    if (*o == '%' && o[1]) {
      o++;
      if (*o == '%') *d++ = '%';
      else if (strchr("fFuU", *o)) { d += sprintf(d, "\"$1\""); put = true; }
      continue;
    }
    *d++ = *o;
  }
  if (!put) d += sprintf(d, " \"$1\"");
  *d = 0;
  const char *v[] = {"/bin/sh", "-c", cmd, "sh", ow_path, NULL};
  spawn(v, -1);
  free(cmd);
}
enum { DM_OPEN = 1, DM_DELETE, DM_RENAME, DM_EMPTY, DM_CUT, DM_COPY, DM_PROPS, DM_RESTORE, DM_BULK, DM_WITH = 100 };
static void menu_pick(int id, void *data) {
  Item *t = data;
  bool alive = false;
  for (int i = 0; i < D.n; i++) alive |= D.it[i] == t;
  if (!alive) return;
  if (id == DM_OPEN) { for (int i = 0; i < D.n; i++) if (D.it[i]->sel) item_open(D.it[i]);
  } else if (id == DM_RESTORE) {
    const char *v[] = {"thunar", "trash:///", NULL};
    spawn(v, -1);
  } else if (id == DM_BULK) {
    char **v = calloc(D.n + 3, sizeof *v);
    if (!v) return;
    v[0] = "thunar";
    v[1] = "-B";
    int n = 2;
    for (int i = 0; i < D.n; i++)
      if (D.it[i]->sel && D.it[i]->file) v[n++] = item_path(D.it[i]);
    if (n > 2) spawn((const char *const *)v, -1);
    while (n > 2)
      free(v[--n]);
    free(v);
  } else if (id == DM_DELETE)
    trash_selected();
  else if (id == DM_RENAME) rename_start(t);
  else if (id == DM_CUT || id == DM_COPY) copy_selected(id == DM_CUT);
  else if (id == DM_EMPTY) {
    char *bin = path_join(G.cfg, "bin/labwc-settings");
    const char *v[] = {bin, "--empty-trash", NULL};
    pid_t pid = spawn(v, -1);
    if (pid > 0) wait_child(pid, emptied, NULL); else emptied(-1, NULL);
    free(bin);
  }
  else if (id == DM_PROPS) { char *p = item_path(t); file_properties(p); free(p); }
  else if (id >= DM_WITH) ow_run(id - DM_WITH);
}
static void item_menu(Item *t, int x, int y) {
  MItem *m = calloc(16 + 16, sizeof *m);
  int n = 0;
  m[n++] = (MItem){strdup("Open"), DM_OPEN, true};
  ow_clear();
  if (t->file && !t->app) {
    char *mime = NULL;
    if (t->dir) mime = strdup("inode/directory");
    else {
      globs = read_file("/usr/share/mime/globs2", NULL);
      mime = mime_of(t->file);
      free(globs); globs = NULL;
    }
    if (mime) ow_find(mime);
    if (mime && strcmp(mime, "text/plain") && (!strncmp(mime, "text/", 5) || strstr(mime, "script")))
      ow_find("text/plain"); /* scripts, codigo...: tambien los editores de texto (como Thunar) */
    free(mime);
    if (ow_n) {
      ow_path = item_path(t);
      m[n++] = (MItem){strdup("Open with"), 0, true, .submenu = true};
      for (int i = 0; i < ow_n; i++) m[n++] = (MItem){strdup(ow[i].name), DM_WITH + i, true, .indent = 1, .icon = ow[i].icon};
    }
  }
  m[n++] = (MItem){strdup(""), 0, false, true};
  if (!t->file && file_properties_ok()) m[n++] = (MItem){strdup("Restore items in Thunar…"), DM_RESTORE, D.trash_full};
  if (!t->file) m[n++] = (MItem){strdup("Empty Recycle Bin"), DM_EMPTY, D.trash_full};
  else {
    m[n++] = (MItem){strdup("Cut"), DM_CUT, true};
    m[n++] = (MItem){strdup("Copy"), DM_COPY, true};
    m[n++] = (MItem){strdup(""), 0, false, true};
    m[n++] = (MItem){strdup("Delete"), DM_DELETE, true};
    int count = 0;
    for (int i = 0; i < D.n; i++)
      if (D.it[i]->sel && D.it[i]->file) count++;
    if (count > 1 && file_properties_ok())
      m[n++] = (MItem){strdup("Rename in Thunar…"), DM_BULK, true};
    else
      m[n++] = (MItem){strdup("Rename"), DM_RENAME, true};
  }
  if (file_properties_ok()) { /* como Windows: al final */
    m[n++] = (MItem){strdup(""), 0, false, true};
    m[n++] = (MItem){strdup("Properties"), DM_PROPS, true};
  }
  menu_show_at(&t->surf, x, y, m, n, menu_pick, t, NULL);
}
/* Como Windows: tocar el escritorio deja la ventana activa sin foco (titulo gris) */
static void desk_unfocus(Surf *f, int x, int y) {
  if (x < 0 || y < 0 || x >= f->w || y >= f->h || G.focus != f) return; /* el raton ya se fue a otra cosa */
  if (bar_win_active()) unfocus_windows();
}
static int refocus_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  D.refocus_t = NULL;
  if (G.focus && is_item(G.focus)) unfocus_windows();
  return 0;
}
static void item_press(Surf *f, int x, int y, uint32_t b, uint32_t serial) {
  Item *t = (Item *)f;
  if (pane_open() || launcher_open()) { panel("close"); return; } /* Wi-Fi, volumen, Inicio...: se cierran como en Windows */
  if (menu_is_open() && b != BTN_RIGHT) { menu_close(); return; }
  if (R.it) { rename_commit(); return; }
  kb_acquire();
  if (b == BTN_RIGHT) {
    if (!t->sel) select_only(t);
    item_menu(t, x, y);
    return;
  }
  if (b != BTN_LEFT) return;
  if (kb_ctrl()) { t->sel = !t->sel; surf_dirty(f); return; }
  uint64_t now = now_ms();
  if (D.last == t && now - D.last_ms < 450) { D.last = NULL; select_only(t); item_open(t); return; }
  D.last = t; D.last_ms = now;
  if (!t->sel) select_only(t);
  D.drag = t; D.ox = x; D.oy = y; D.gx0 = t->x + x; D.gy0 = t->y + y; D.moving = false; D.serial = serial;
}
static void item_motion(Surf *f, int x, int y) {
  Item *t = (Item *)f;
  if (!t->hover) {
    t->hover = true;
    surf_dirty(f);
  }
  if (D.drag != t) return;
  int gx = t->x + x, gy = t->y + y;
  if (!D.moving && abs(gx - D.gx0) + abs(gy - D.gy0) > 5) {
    D.moving = true;
    for (int i = 0; i < D.n; i++) { /* se arrastran todos los seleccionados juntos */
      Item *o = D.it[i];
      o->mv = o->surf.s && (o == t || (t->sel && o->sel));
      o->sx = o->x; o->sy = o->y;
    }
    if (drag_start(t)) return; /* desde aqui lo lleva el compositor: se puede soltar en cualquier app */
  }
  if (D.moving)
    for (int i = 0; i < D.n; i++) if (D.it[i]->mv) place(D.it[i], D.it[i]->sx + gx - D.gx0, D.it[i]->sy + gy - D.gy0);
}
static void item_release(Surf *f, int x, int y, uint32_t b) {
  Item *t = (Item *)f;
  if (D.drag != t || b != BTN_LEFT) return;
  D.drag = NULL;
  if (D.moving) { D.moving = false; D.last = NULL; drop(t); }
  else if (!kb_ctrl()) select_only(t);
  desk_unfocus(f, x, y);
}
static void item_leave(Surf *f) {
  Item *t = (Item *)f;
  if (t->hover) { t->hover = false; surf_dirty(f); }
}

/* ---------- escritorio vacio: encerrar con el raton para seleccionar, menu del clic derecho ---------- */
static struct { bool on, shown, ctrl; int x0, y0, x1, y1; Surf s; } B;
static void band_paint(Surf *f, Ctx *c) { /* Windows 10: rectangulo del color de acento, translucido */
  fill(c, 0, 0, f->w, f->h, 0x4d000000 | (S.accent & 0xffffff));
  uint32_t bd = 0xff000000 | (S.accent_hi & 0xffffff);
  fill(c, 0, 0, f->w, 1, bd); fill(c, 0, f->h - 1, f->w, 1, bd);
  fill(c, 0, 0, 1, f->h, bd); fill(c, f->w - 1, 0, 1, f->h, bd);
}
static int top_off(void) { return S.bar_top ? BAR_H : 0; } /* el fondo cubre la barra; los iconos no */
static void band_update(void) {
  int x = MIN(B.x0, B.x1), y = MIN(B.y0, B.y1), w = MAX(1, abs(B.x1 - B.x0)), h = MAX(1, abs(B.y1 - B.y0));
  if (!B.shown) {
    B.shown = true;
    surf_init(&B.s);
    B.s.paint = band_paint;
    surf_layer(&B.s, D.out, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, 0, "desktop-select");
    struct wl_region *none = wl_compositor_create_region(G.comp);
    wl_surface_set_input_region(B.s.s, none); /* los eventos siguen yendo al fondo */
    wl_region_destroy(none);
  }
  zwlr_layer_surface_v1_set_margin(B.s.ls, y, 0, 0, x);
  if (w != B.s.w || h != B.s.h) surf_resize(&B.s, w, h);
  else wl_surface_commit(B.s.s);
  surf_dirty(&B.s);
  for (int i = 0; i < D.n; i++) { /* lo que toca el rectangulo queda seleccionado */
    Item *t = D.it[i];
    if (!t->surf.s) continue;
    bool hit = t->x < x + w && t->x + CW > x && t->y < y + h && t->y + CH - 8 > y;
    bool sel = hit || (B.ctrl && t->was);
    if (sel != t->sel) { t->sel = sel; surf_dirty(&t->surf); }
  }
}
static void band_end(void) {
  B.on = false;
  if (B.shown) { B.shown = false; surf_destroy(&B.s); }
}
/* clic derecho en el escritorio: el menu de labwc (menu.xml), dibujado aqui porque el escritorio ahora recibe los clics */
typedef struct { char **cmd; int n; } DMenu;
static char *xml_attr(const char *tag, const char *end, const char *name) {
  char pat[32];
  snprintf(pat, sizeof pat, "%s=\"", name);
  const char *p = strstr(tag, pat);
  if (!p || p > end) return NULL;
  p += strlen(pat);
  const char *q = strchr(p, '"');
  if (!q || q > end) return NULL;
  char *out = malloc(q - p + 1), *o = out;
  while (p < q) { /* entidades XML */
    static const char *const ent[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}};
    int k = 0;
    for (; k < 5; k++) if (!strncmp(p, ent[k][0], strlen(ent[k][0]))) { *o++ = ent[k][1][0]; p += strlen(ent[k][0]); break; }
    if (k == 5) *o++ = *p++;
  }
  *o = 0;
  return out;
}
static void dmenu_free(void *d) {
  DMenu *m = d;
  for (int i = 0; i < m->n; i++) free(m->cmd[i]);
  free(m->cmd); free(m);
}
#define DM_PASTE 10000
static void dmenu_pick(int id, void *d) {
  DMenu *m = d;
  if (id == DM_PASTE) { clip_paste_files(D.dir); return; }
  if (id <= 0 || id > m->n || !m->cmd[id - 1]) return;
  const char *c = m->cmd[id - 1], *k = strstr(c, "/labwc-msg ");
  if (k && !strpbrk(k, "\"'$;&|<>`")) shell_command(k + 11); /* orden para la barra misma: sin abrir procesos */
  else spawn_sh(c);
}
static void desk_menu(int x, int y) {
  char *p = path_join(G.cfg, "menu.xml"), *xml = read_file(p, NULL);
  free(p);
  char *r = xml ? strstr(xml, "id=\"root-menu\"") : NULL;
  if (!r) { free(xml); return; }
  r = strchr(r, '>');
  MItem *it = NULL;
  int n = 0, depth = 0;
  DMenu *m = calloc(1, sizeof *m);
  char *label = NULL;
  bool paste = false;
  for (char *t = r ? strchr(r + 1, '<') : NULL; t && depth >= 0; t = strchr(t + 1, '<')) {
    char *e = strchr(t, '>');
    if (!e) break;
    bool self = e[-1] == '/';
    it = realloc(it, (n + 1) * sizeof *it);
    if (!strncmp(t, "</menu", 6)) depth--;
    else if (!strncmp(t, "<menu", 5) && !self) {
      char *l = xml_attr(t, e, "label");
      it[n++] = (MItem){l ? l : strdup(""), 0, true, .indent = depth, .submenu = true};
      depth++;
    } else if (!strncmp(t, "<separator", 10)) {
      it[n++] = (MItem){strdup(""), 0, false, true};
      if (!depth && !paste) { /* como Windows: Pegar despues de lo primero del menu */
        paste = true;
        it = realloc(it, (n + 2) * sizeof *it);
        it[n++] = (MItem){strdup("Paste"), DM_PASTE, clip_has_files()};
        it[n++] = (MItem){strdup(""), 0, false, true};
      }
    }
    else if (!strncmp(t, "<item", 5)) { free(label); label = xml_attr(t, e, "label"); }
    else if (!strncmp(t, "<action", 7) && label) {
      char *nm = xml_attr(t, e, "name"), *cmd = nm && !strcmp(nm, "Execute") ? xml_attr(t, e, "command") : NULL;
      free(nm);
      if (cmd) {
        m->cmd = realloc(m->cmd, (m->n + 1) * sizeof *m->cmd);
        m->cmd[m->n++] = cmd;
        it[n++] = (MItem){label, m->n, true, false, false, false, false, depth};
        label = NULL;
      }
    }
  }
  free(label); free(xml);
  if (!n) { free(it); dmenu_free(m); return; }
  menu_show_at(&D.out->wall, x, y, it, n, dmenu_pick, m, dmenu_free);
}
static void wall_press(Surf *f, int x, int y, uint32_t b, uint32_t serial) {
  /* menus, paneles (Wi-Fi, Bluetooth, volumen, bateria...) e Inicio son de este mismo programa: labwc no los cierra solo */
  if (menu_is_open() || pane_open() || launcher_open()) { panel("close"); return; }
  if (R.it) { rename_commit(); return; }
  kb_acquire(); /* el escritorio queda activo: Ctrl+A, Supr, flechas... */
  if (b == BTN_RIGHT) { select_only(NULL); desk_menu(x, y); return; }
  if (b != BTN_LEFT) return;
  B.ctrl = kb_ctrl();
  if (!B.ctrl) select_only(NULL);
  for (int i = 0; i < D.n; i++) D.it[i]->was = D.it[i]->sel;
  B.on = true; B.shown = false;
  B.x0 = B.x1 = x; B.y0 = B.y1 = y - top_off();
}
static void wall_motion(Surf *f, int x, int y) {
  if (!B.on) return;
  B.x1 = x; B.y1 = y - top_off();
  if (B.shown || abs(B.x1 - B.x0) + abs(B.y1 - B.y0) > 4) band_update();
}
static void wall_release(Surf *f, int x, int y, uint32_t b) {
  if (b != BTN_LEFT) return;
  band_end();
  desk_unfocus(f, x, y);
}
/* el fondo de la pantalla con iconos recibe los clics; en las demas siguen llegando a labwc */
static void wall_input(Output *o, bool on) {
  if (!o || !o->wall.s) return;
  Surf *w = &o->wall;
  w->press = on ? wall_press : NULL;
  w->motion = on ? wall_motion : NULL;
  w->release = on ? wall_release : NULL;
  struct wl_region *none = on ? NULL : wl_compositor_create_region(G.comp);
  wl_surface_set_input_region(w->s, none);
  if (none) wl_region_destroy(none);
  if (zwlr_layer_shell_v1_get_version(G.layer) >= 4)
    zwlr_layer_surface_v1_set_keyboard_interactivity(w->ls, on ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND
                                                               : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
  wl_surface_commit(w->s);
}

/* ---------- teclado ---------- */
static bool is_item(Surf *f) {
  if (D.out && f == &D.out->wall) return true; /* clic en el escritorio vacio */
  for (int i = 0; i < D.n; i++) if (&D.it[i]->surf == f) return true;
  return false;
}
static int leave_fire(sd_event_source *src, uint64_t t, void *u) {
  sd_event_source_unref(src);
  D.leave_t = NULL;
  if (D.kfocus || menu_is_open() || R.it || D.drag) return 0; /* sigue en el escritorio, o el menu/cuadro de nombre lo tiene */
  select_only(NULL); /* clic en otra ventana: como Windows, nada seleccionado */
  kb_release();
  return 0;
}
void desk_kfocus(struct wl_surface *s, bool in) {
  Surf *f = s ? wl_surface_get_user_data(s) : NULL;
  if (!s && !in) { D.kfocus = false; return; } /* el icono con el teclado se borro */
  if (!f || !is_item(f)) return;
  if (in) { D.kfocus = true; D.kitem = NULL; for (int i = 0; i < D.n; i++) if (&D.it[i]->surf == f) D.kitem = D.it[i]; return; }
  D.kfocus = false;
  /* Al pasar del escritorio a un icono (o de icono a icono) labwc quita el teclado y lo vuelve a dar:
   * esperar un momento antes de deseleccionar, si no se pierde la seleccion de varios al arrastrarlos */
  if (!D.leave_t) D.leave_t = timer_after(80, leave_fire, NULL);
}
bool desk_wants_kb(void) { return D.kfocus || R.it; }
static void move_sel(int dc, int dr) {
  Item *cur = NULL, *best = NULL;
  for (int i = 0; i < D.n && !cur; i++) if (D.it[i]->sel) cur = D.it[i];
  if (!cur) { if (D.n) select_only(D.it[0]); return; }
  int bd = 1 << 30;
  for (int i = 0; i < D.n; i++) {
    Item *x = D.it[i];
    int c = x->col - cur->col, r = x->row - cur->row;
    if (x == cur || x->col < 0 || (dc && (c * dc <= 0)) || (dr && (r * dr <= 0))) continue;
    int d = dc ? abs(c) * 8 + abs(r) * 20 : abs(r) * 8 + abs(c) * 20;
    if (d < bd) { bd = d; best = x; }
  }
  if (best) select_only(best);
}
/* escribir una letra salta al siguiente icono que empieza con ella, como en Windows */
static void type_select(const char *u) {
  size_t l = strlen(u);
  int cur = -1;
  for (int i = 0; i < D.n; i++) if (D.it[i]->sel) { cur = i; break; }
  for (int k = 1; k <= D.n; k++) {
    Item *t = D.it[(cur + k + D.n) % D.n];
    if (t->label && !strncasecmp(t->label, u, l)) { select_only(t); return; }
  }
}
bool desk_key(uint32_t sym, const char *u) {
  if (R.it) { rename_key(sym, u); return true; }
  if (!D.kfocus) return false;
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) { for (int i = 0; i < D.n; i++) if (D.it[i]->sel) item_open(D.it[i]); }
  else if (sym == XKB_KEY_Delete) trash_selected();
  else if (kb_ctrl() && (sym == XKB_KEY_z || sym == XKB_KEY_Z)) undo_trash();
  else if (sym == XKB_KEY_F2) { for (int i = 0; i < D.n; i++) if (D.it[i]->sel) { rename_start(D.it[i]); break; } }
  else if (sym == XKB_KEY_Escape) select_only(NULL);
  else if (kb_ctrl() && (sym == XKB_KEY_c || sym == XKB_KEY_C || sym == XKB_KEY_x || sym == XKB_KEY_X)) copy_selected(sym == XKB_KEY_x || sym == XKB_KEY_X);
  else if (kb_ctrl() && (sym == XKB_KEY_v || sym == XKB_KEY_V)) clip_paste_files(D.dir);
  else if (kb_ctrl() && (sym == XKB_KEY_a || sym == XKB_KEY_A)) for (int i = 0; i < D.n; i++) { D.it[i]->sel = true; if (D.it[i]->surf.s) surf_dirty(&D.it[i]->surf); }
  else if (sym == XKB_KEY_Left) move_sel(-1, 0);
  else if (sym == XKB_KEY_Right) move_sel(1, 0);
  else if (sym == XKB_KEY_Up) move_sel(0, -1);
  else if (sym == XKB_KEY_Down) move_sel(0, 1);
  else if (u && (unsigned char)u[0] > 0x20 && u[0] != 0x7f && !kb_ctrl()) type_select(u);
  return true;
}

/* ---------- desde fuera ---------- */
/* menu del escritorio de labwc: "panel desk new-folder" / "panel desk new-text" */
/* Ordenar por (clic derecho > Sort by): se reacomodan por columnas desde la esquina, la Papelera primero */
static int sort_by;
static const char *item_ext(const Item *t) {
  const char *d = t->file ? strrchr(t->file, '.') : NULL;
  return d && d != t->file ? d + 1 : "";
}
static int cmp_sort(const void *a, const void *b) {
  Item *x = *(Item *const *)a, *y = *(Item *const *)b;
  if (!x->file != !y->file) return x->file ? 1 : -1;
  if (x->dir != y->dir) return x->dir ? -1 : 1; /* carpetas antes, como Windows */
  int r = 0;
  if (sort_by == 1) { long long u = x->sk, v = y->sk; r = (u > v) - (u < v); }
  else if (sort_by == 2) r = strcasecmp(item_ext(x), item_ext(y));
  else if (sort_by == 3) { long long u = x->sk, v = y->sk; r = (v > u) - (v < u); } /* lo mas nuevo primero */
  return r ? r : strcasecmp(x->label ? x->label : "", y->label ? y->label : "");
}
static void desk_sort(int by) {
  if (!D.out || !D.n) return;
  sort_by = by;
  for (int i = 0; i < D.n && (by == 1 || by == 3); i++) { /* un stat por archivo, no en cada comparacion */
    char *p = item_path(D.it[i]);
    struct stat st;
    D.it[i]->sk = p && !stat(p, &st) ? (by == 1 ? (long long)st.st_size : (long long)st.st_mtime) : 0;
    free(p);
  }
  Item **v = malloc(D.n * sizeof *v);
  memcpy(v, D.it, D.n * sizeof *v);
  qsort(v, D.n, sizeof *v, cmp_sort);
  for (int i = 0; i < D.n; i++) { /* los que no caben: layout les busca hueco */
    v[i]->tmp = false;
    v[i]->col = i / D.rows < D.cols ? i / D.rows : -1;
    v[i]->row = i % D.rows;
  }
  free(v);
  free(D.db); D.db = NULL; /* el orden nuevo reemplaza los lugares guardados */
  db_save();
  layout();
}
void desk_command(const char *what) {
  if (!strncmp(what, "sort-", 5)) {
    static const char *const by[] = {"name", "size", "type", "date"};
    for (int i = 0; i < 4; i++) if (!strcmp(what + 5, by[i])) desk_sort(i);
    return;
  }
  if (!strcmp(what, "paste")) { clip_paste_files(D.dir); return; }
  bool folder = !strcmp(what, "new-folder");
  if (!folder && strcmp(what, "new-text")) return;
  char name[96], *p = NULL;
  for (int i = 1; i < 1000; i++) {
    if (folder) snprintf(name, sizeof name, i == 1 ? "New folder" : "New folder (%d)", i);
    else snprintf(name, sizeof name, i == 1 ? "New Text Document.txt" : "New Text Document (%d).txt", i);
    free(p);
    p = path_join(D.dir, name);
    if (access(p, F_OK)) break;
  }
  int ok = folder ? mkdir(p, 0755) : (close(open(p, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644)), 0);
  free(p);
  if (ok < 0) return;
  rescan();
  Item *t = find(name);
  if (t && t->surf.s) { select_only(t); rename_start(t); }
}
void desk_screen(void) { if (D.dir) { if (D.scanned) layout(); else rescan(); } }
void desk_reload(void) { if (D.dir) rescan(); }
void desk_redraw(void) { for (int i = 0; i < D.n; i++) if (D.it[i]->surf.s) surf_dirty(&D.it[i]->surf); }
void desk_output_gone(Output *o) {
  if (D.out != o) return;
  if (R.it) rename_end();
  band_end();
  for (int i = 0; i < D.n; i++) item_hide(D.it[i]);
  D.out = NULL;
}
void desk_init(void) {
  /* carpeta Escritorio de user-dirs.dirs (traducida si el sistema esta en otro idioma) */
  char *ud = path_join(G.cfg, "../user-dirs.dirs"), *s = read_file(ud, NULL), *v = s ? strstr(s, "XDG_DESKTOP_DIR=\"") : NULL;
  free(ud);
  if (v) {
    v += 17;
    v[strcspn(v, "\"")] = 0;
    D.dir = !strncmp(v, "$HOME/", 6) ? path_join(G.home, v + 6) : *v == '/' ? strdup(v) : NULL;
  }
  free(s);
  if (!D.dir || !strcmp(D.dir, G.home)) { free(D.dir); D.dir = path_join(G.home, "Desktop"); }
  mkdirs(D.dir);
  const char *dh = getenv("XDG_DATA_HOME");
  char *data = dh && *dh ? strdup(dh) : path_join(G.home, ".local/share");
  D.trash = path_join(data, "Trash/files");
  free(data);
  mkdirs(D.trash);
  char *db = path_join(G.cfg, "desktop-icons");
  D.db = read_file(db, NULL);
  free(db);
  const char *lc = getenv("LC_ALL");
  if (!lc || !*lc) lc = getenv("LC_MESSAGES");
  if (!lc || !*lc) lc = getenv("LANG");
  if (lc && *lc && strcmp(lc, "C") && strcmp(lc, "POSIX")) {
    snprintf(D.lang, sizeof D.lang, "%s", lc);
    D.lang[strcspn(D.lang, ".@")] = 0;
    snprintf(D.lang2, sizeof D.lang2, "%.*s", (int)strcspn(D.lang, "_"), D.lang);
    if (!strcmp(D.lang, D.lang2)) D.lang2[0] = 0;
  }
  uint32_t m = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB;
  sd_event_add_inotify(G.ev, NULL, D.dir, m, on_dir, NULL);
  sd_event_add_inotify(G.ev, NULL, D.trash, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO, on_dir, NULL);
}

/* ---------- arrastrar a otras apps (y soltar archivos de otras apps en el escritorio) ----------
 * Al empezar a arrastrar se hace un arrastre de Wayland de verdad: un icono sigue al raton y se puede soltar en
 * cualquier ventana (Thunar, el navegador, un chat...). Al pasar sobre un boton de la barra esa ventana sale al frente.
 * Si se suelta en el mismo escritorio se acomoda como antes (o va a la carpeta / la Papelera). */
static struct {
  struct wl_data_source *src;
  Surf icon;
  char *uris, *text;
  Item *t;
  int n;            /* cuantos se arrastran */
  bool over;        /* el arrastre (propio o de otra app) esta sobre el escritorio */
  Surf *surf; int x, y;
} DD;
static bool alive(Item *t) { for (int i = 0; i < D.n; i++) if (D.it[i] == t) return true; return false; }
static void ghost_paint(Surf *f, Ctx *c) {
  int sz = ICON + 8;
  fill_round(c, 0, 0, sz, sz, 4, 0x55000000 | (S.accent & 0xffffff));
  Item *t = alive(DD.t) ? DD.t : NULL;
  pixman_image_t *img = t ? item_img(t, ICON * c->s) : NULL;
  if (!img) img = icon_get(t && t->dir ? "folder" : "text-x-generic", ICON * c->s, NULL);
  if (img) icon_draw(c, img, 4, 4, ICON);
  if (DD.n > 1) { /* cuantos van, como Windows */
    char b[8];
    snprintf(b, sizeof b, "%d", MIN(DD.n, 99));
    int w = MAX(16, text_width(c, F_NORMAL, b) + 8);
    fill_round(c, sz - w, sz - 16, w, 16, 8, 0xff000000 | (S.accent & 0xffffff));
    text_draw(c, F_NORMAL, sz - w + (w - text_width(c, F_NORMAL, b)) / 2, sz - 16, 16, 0, C_WHITE, b);
  }
}
static void drag_end(void) {
  if (DD.src) wl_data_source_destroy(DD.src);
  DD.src = NULL;
  if (DD.icon.s) surf_destroy(&DD.icon);
  free(DD.uris); free(DD.text);
  DD.uris = DD.text = NULL;
  DD.t = NULL;
  for (int i = 0; i < D.n; i++) if (D.it[i]->mv) { D.it[i]->mv = false; if (D.it[i]->surf.s) item_show(D.it[i]); }
  D.drag = NULL; D.moving = false; D.last = NULL;
}
static void ds_target(void *d, struct wl_data_source *s, const char *mime) {}
static void ds_send(void *d, struct wl_data_source *s, const char *mime, int fd) {
  const char *p = !strcmp(mime, "text/uri-list") ? DD.uris : DD.text;
  for (size_t n = p ? strlen(p) : 0; n;) {
    ssize_t w = write(fd, p, n);
    if (w <= 0) break;
    p += w; n -= w;
  }
  close(fd);
}
static void ds_cancelled(void *d, struct wl_data_source *s) { if (s == DD.src) drag_end(); else wl_data_source_destroy(s); }
static void ds_performed(void *d, struct wl_data_source *s) {}
static void ds_finished(void *d, struct wl_data_source *s) { if (s == DD.src) drag_end(); else wl_data_source_destroy(s); }
static void ds_action(void *d, struct wl_data_source *s, uint32_t a) {}
static const struct wl_data_source_listener DS_EV = {ds_target, ds_send, ds_cancelled, ds_performed, ds_finished, ds_action};
static bool drag_start(Item *t) {
  if (!G.ddev || !G.ddm || DD.src) return false;
  char **v = calloc(D.n + 1, sizeof *v);
  int k = 0;
  DD.n = 0;
  for (int i = 0; i < D.n; i++) if (D.it[i]->mv) { DD.n++; if (D.it[i]->file) v[k++] = item_path(D.it[i]); }
  DD.uris = file_uris(v, k);
  size_t tl = 1;
  for (int i = 0; i < k; i++) tl += strlen(v[i]) + 1;
  DD.text = calloc(1, tl);
  for (int i = 0; i < k; i++) { if (i) strcat(DD.text, "\n"); strcat(DD.text, v[i]); free(v[i]); }
  free(v);
  DD.src = wl_data_device_manager_create_data_source(G.ddm);
  wl_data_source_add_listener(DD.src, &DS_EV, NULL);
  wl_data_source_offer(DD.src, "text/uri-list");
  if (k) { wl_data_source_offer(DD.src, "text/plain;charset=utf-8"); wl_data_source_offer(DD.src, "text/plain"); }
  wl_data_source_set_actions(DD.src, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY | WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
  DD.t = t;
  surf_init(&DD.icon);
  DD.icon.out = D.out;
  DD.icon.paint = ghost_paint;
  surf_plain(&DD.icon, ICON + 8, ICON + 8);
  wl_data_device_start_drag(G.ddev, DD.src, t->surf.s, DD.icon.s, D.serial);
  if (t->hover) { t->hover = false; surf_dirty(&t->surf); }
  return true;
}
bool desk_dnd_enter(Surf *f, int x, int y, struct wl_data_offer *o, uint32_t serial, bool uris) {
  DD.over = D.out && is_item(f);
  if (!DD.over) return false;
  DD.surf = f; DD.x = x; DD.y = y;
  uint32_t both = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY | WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
  if (DD.src || uris) { /* propio: se mueve; de otra app: se copia aqui */
    wl_data_offer_accept(o, serial, "text/uri-list");
    wl_data_offer_set_actions(o, both, DD.src ? WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE : WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  } else wl_data_offer_accept(o, serial, NULL);
  return true;
}
void desk_dnd_motion(int x, int y) { if (DD.over) { DD.x = x; DD.y = y; } }
void desk_dnd_leave(void) { DD.over = false; }
bool desk_dnd_drop(struct wl_data_offer *o) {
  if (!DD.over || !D.out) return false;
  DD.over = false;
  if (DD.src) { /* soltado en el mismo escritorio: acomodar, o a la carpeta / Papelera de abajo */
    Item *t = alive(DD.t) ? DD.t : NULL;
    if (t) {
      int gx = DD.x, gy = DD.y - top_off();
      if (DD.surf != &D.out->wall) { Item *u = (Item *)DD.surf; if (alive(u)) { gx = u->x + DD.x; gy = u->y + DD.y; } }
      for (int i = 0; i < D.n; i++) if (D.it[i]->mv) place(D.it[i], D.it[i]->sx + gx - D.gx0, D.it[i]->sy + gy - D.gy0);
      drop(t);
    }
  } else { /* archivos de otra app: se copian al Escritorio */
    int p[2];
    if (pipe2(p, O_CLOEXEC | O_NONBLOCK)) return false;
    wl_data_offer_receive(o, "text/uri-list", p[1]);
    wl_display_flush(G.dpy);
    close(p[1]);
    files_receive(p[0], D.dir);
  }
  wl_data_offer_finish(o);
  return true;
}

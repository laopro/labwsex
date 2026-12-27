/* draw/icon_theme.c: buscar iconos en el tema (icon_get) y su cache */
#include "draw/draw.h"

void draw_icon(Ctx *c, const char *name, int x, int y, int px) {
  pixman_image_t *img = icon_get(name, px * c->s, NULL);
  if (img) icon_draw(c, img, x, y, px);
}

pixman_image_t *app_icon_get(const char *name, int px) {
  pixman_image_t *img = icon_get(name, px, NULL);
  return img ? img : icon_get("application-x-executable", px, NULL);
}
void app_icon(Ctx *c, const char *name, int x, int y, int px) { icon_draw(c, app_icon_get(name, px * c->s), x, y, px); }

/* ---------- tema de iconos ---------- */
typedef struct { char *path; int size, min, max, scale, thr; char type; } IDir;
typedef struct Theme {
  char *name;
  char **bases;
  int nbases;
  IDir *dirs;
  int ndirs;
  char **inherits;
  int ninherits;
} Theme;
static char **icon_bases;
static int nicon_bases;
static Theme *themes[16];
static int nthemes;

static void add_base(const char *p) {
  struct stat st;
  if (stat(p, &st) || !S_ISDIR(st.st_mode)) return;
  icon_bases = realloc(icon_bases, sizeof(char *) * (nicon_bases + 1));
  icon_bases[nicon_bases++] = strdup(p);
}
static void init_bases(void) {
  if (icon_bases) return;
  char *p = path_join(G.home, ".icons");
  add_base(p); free(p);
  const char *dh = getenv("XDG_DATA_HOME");
  p = dh && *dh ? path_join(dh, "icons") : path_join(G.home, ".local/share/icons");
  add_base(p); free(p);
  char *dirs = data_dirs(false), *save, *t;
  for (t = strtok_r(dirs, ":", &save); t; t = strtok_r(NULL, ":", &save)) { p = path_join(t, "icons"); add_base(p); free(p); }
  free(dirs);
  add_base("/var/lib/flatpak/exports/share/icons");
}
char *ini_get(const char *text, const char *section, const char *key) {
  const char *p = text;
  bool in = false;
  size_t kl = strlen(key);
  while (*p) {
    const char *e = p + strcspn(p, "\n");
    if (*p == '[') in = (size_t)(e - p) >= strlen(section) + 2 && !strncmp(p + 1, section, strlen(section)) && p[1 + strlen(section)] == ']';
    else if (in && !strncmp(p, key, kl)) {
      const char *q = p + kl;
      while (*q == ' ') q++;
      if (*q == '=') {
        q++;
        while (*q == ' ') q++;
        return strndup(q, e - q);
      }
    }
    p = *e ? e + 1 : e;
  }
  return NULL;
}
static Theme *theme_load(const char *name) {
  for (int i = 0; i < nthemes; i++) if (!strcmp(themes[i]->name, name)) return themes[i];
  if (nthemes >= 16) return NULL;
  init_bases();
  Theme *t = calloc(1, sizeof *t);
  t->name = strdup(name);
  char *index = NULL;
  for (int i = 0; i < nicon_bases; i++) {
    char *d = path_join(icon_bases[i], name);
    struct stat st;
    if (!stat(d, &st) && S_ISDIR(st.st_mode)) {
      t->bases = realloc(t->bases, sizeof(char *) * (t->nbases + 1));
      t->bases[t->nbases++] = d;
      if (!index) index = read_in(d, "index.theme");
    } else free(d);
  }
  if (index) {
    char *dl = ini_get(index, "Icon Theme", "Directories"), *sl = ini_get(index, "Icon Theme", "ScaledDirectories");
    char *all = NULL;
    if (asprintf(&all, "%s,%s", dl ? dl : "", sl ? sl : "") < 0) all = NULL;
    char *save, *tok;
    int cap = 0;
    for (tok = all ? strtok_r(all, ",", &save) : NULL; tok; tok = strtok_r(NULL, ",", &save)) {
      if (t->ndirs == cap) t->dirs = realloc(t->dirs, sizeof(IDir) * (cap += 64));
      t->dirs[t->ndirs++] = (IDir){strdup(tok), 0, 0, 0, 1, 2, 'T'};
    }
    /* una sola pasada: hicolor trae cientos de carpetas, y buscar cada dato desde el principio costaba ~180 ms */
    IDir *d = NULL;
    int at = 0;
    for (const char *l = index; *l; l += strcspn(l, "\n"), l += *l == '\n') {
      if (*l == '[') { /* casi siempre vienen en el mismo orden que la lista */
        size_t n = strcspn(++l, "]\n");
        d = NULL;
        for (int k = 0; k < t->ndirs && !d; k++) {
          IDir *q = &t->dirs[(at + k) % t->ndirs];
          if (!strncmp(q->path, l, n) && !q->path[n]) { d = q; at = (at + k + 1) % t->ndirs; }
        }
        continue;
      }
      size_t kn = strcspn(l, " =\n");
      const char *v = l + kn + strspn(l + kn, " =");
      if (!d) continue;
#define KEY(k) (kn == sizeof k - 1 && !strncmp(l, k, kn))
      if (KEY("Size")) d->size = atoi(v);
      else if (KEY("Scale")) d->scale = atoi(v);
      else if (KEY("Type")) d->type = *v;
      else if (KEY("MinSize")) d->min = atoi(v);
      else if (KEY("MaxSize")) d->max = atoi(v);
      else if (KEY("Threshold")) d->thr = atoi(v);
#undef KEY
    }
    int kept = 0;
    for (int i = 0; i < t->ndirs; i++) {
      IDir q = t->dirs[i];
      if (!q.size) { free(q.path); continue; }
      if (!q.min) q.min = q.size;
      if (!q.max) q.max = q.size;
      t->dirs[kept++] = q;
    }
    t->ndirs = kept;
    free(all); free(dl); free(sl);
    char *inh = ini_get(index, "Icon Theme", "Inherits");
    for (tok = inh ? strtok_r(inh, ",", &save) : NULL; tok; tok = strtok_r(NULL, ",", &save)) {
      t->inherits = realloc(t->inherits, sizeof(char *) * (t->ninherits + 1));
      t->inherits[t->ninherits++] = strdup(tok);
    }
    free(inh);
    free(index);
  }
  themes[nthemes++] = t;
  return t;
}
static int dir_dist(IDir *d, int size) {
  int s = size; /* tamano logico ya multiplicado; las carpetas @2x cuentan doble */
  int lo = d->min * d->scale, hi = d->max * d->scale, sz = d->size * d->scale;
  if (d->type == 'F') return abs(sz - s);
  if (d->type == 'S') return s < lo ? lo - s : s > hi ? s - hi : 0;
  return s < sz - d->thr ? sz - d->thr - s : s > sz + d->thr ? s - sz - d->thr : 0;
}
static char *exists(const char *base, const char *dir, const char *name) {
  static const char *EXT[] = {".svg", ".png"};
  char p[1024];
  for (int e = 0; e < 2; e++) {
    snprintf(p, sizeof p, "%s/%s/%s%s", base, dir, name, EXT[e]);
    if (!access(p, R_OK)) return strdup(p);
  }
  return NULL;
}
static int *dsort_d; /* para ordenar carpetas por cercania al tamano pedido */
static int cmp_dist(const void *a, const void *b) { return dsort_d[*(const int *)a] - dsort_d[*(const int *)b]; }
static char *theme_find(Theme *t, const char *name, int px, int depth) {
  if (!t || depth > 6) return NULL;
  char *best = NULL;
  /* carpetas de la mas cercana al tamano a la mas lejana: la primera que tenga el icono gana
   * (antes se miraban todas; con temas grandes eran cientos de accesos al disco por icono) */
  int *ord = malloc(MAX(1, t->ndirs) * sizeof *ord), *dist = malloc(MAX(1, t->ndirs) * sizeof *dist);
  for (int i = 0; i < t->ndirs; i++) { ord[i] = i; dist[i] = dir_dist(&t->dirs[i], px); }
  dsort_d = dist;
  qsort(ord, t->ndirs, sizeof *ord, cmp_dist);
  for (int k = 0; k < t->ndirs && !best; k++)
    for (int b = 0; b < t->nbases && !best; b++) best = exists(t->bases[b], t->dirs[ord[k]].path, name);
  free(ord); free(dist);
  if (best) return best;
  for (int i = 0; i < t->ninherits; i++)
    if ((best = theme_find(theme_load(t->inherits[i]), name, px, depth + 1))) return best;
  return NULL;
}
static char *user_theme_name;
static char *user_theme(void) {
  if (user_theme_name) return user_theme_name;
  char *s = read_in(G.cfg, "settings.ini"); /* el de labwc-settings primero */
  user_theme_name = s ? ini_get(s, "appearance", "icon_theme") : NULL;
  free(s);
  if (!user_theme_name) {
    s = read_in(G.home, ".config/gtk-3.0/settings.ini");
    user_theme_name = s ? ini_get(s, "Settings", "gtk-icon-theme-name") : NULL;
    free(s);
  }
  if (!user_theme_name) user_theme_name = strdup("Papirus-Dark");
  return user_theme_name;
}
static char *search_dir(const char *dir, const char *name, int depth) {
  char *f = exists(dir, ".", name);
  if (f || depth > 3) return f;
  DIR *d = opendir(dir);
  struct dirent *e;
  while (d && !f && (e = readdir(d))) {
    if (e->d_name[0] == '.' || e->d_type != DT_DIR) continue;
    char *sub = path_join(dir, e->d_name);
    f = search_dir(sub, name, depth + 1);
    free(sub);
  }
  if (d) closedir(d);
  return f;
}
char *icon_path(const char *name, int px, const char *extra) {
  char *f = NULL;
  if (extra && *extra) f = search_dir(extra, name, 0);
  if (!f) f = theme_find(theme_load(user_theme()), name, px, 0);
  if (!f) f = theme_find(theme_load("hicolor"), name, px, 0);
  if (!f) f = theme_find(theme_load("Adwaita"), name, px, 0);
  if (!f) f = exists("/usr/share/pixmaps", ".", name);
  if (!f && strchr(name, '-') && !strstr(name, "-symbolic")) { /* "audio-volume-high-x" -> "audio-volume-high" */
    char *n = strdup(name);
    *strrchr(n, '-') = 0;
    f = icon_path(n, px, extra);
    free(n);
  }
  return f;
}
typedef struct ICache { struct ICache *next; char *key; pixman_image_t *img; } ICache;
enum { ICON_BUCKETS = 128 };
static ICache *icache[ICON_BUCKETS];
/* donde quedo cada icono (tema|nombre|tamano -> archivo) en ~/.cache: abrir el Inicio otra vez no busca nada.
 * Se lee al primer icono y se suelta con lo demas; no ocupa memoria con todo cerrado. */
static char *paths, *paths_file;
static bool paths_read;
static char *path_cached(const char *key) {
  if (!paths_read) {
    paths_read = true;
    paths_file = cache_file("icon-paths");
    paths = read_file(paths_file, NULL);
  }
  size_t kl = strlen(key);
  for (const char *p = paths; p && *p;) {
    const char *e = p + strcspn(p, "\n");
    if ((size_t)(e - p) > kl && p[kl] == '\t' && !strncmp(p, key, kl)) {
      char *f = strndup(p + kl + 1, e - p - kl - 1);
      if (!strcmp(f, "-") || !access(f, R_OK)) return f; /* "-": no existe en ningun tema */
      free(f); /* ese archivo ya no esta: mas abajo puede estar donde quedo despues */
    }
    p = *e ? e + 1 : e;
  }
  return NULL;
}
static void path_remember(const char *key, const char *f) {
  FILE *o = paths_file ? fopen(paths_file, "ae") : NULL;
  if (o) { fprintf(o, "%s\t%s\n", key, f ? f : "-"); fclose(o); }
}
void icons_reset(void) { /* otro tema de iconos: olvidar lo cargado */
  for (int i = 0; i < ICON_BUCKETS; i++) while (icache[i]) {
    ICache *c = icache[i];
    icache[i] = c->next;
    if (c->img) pixman_image_unref(c->img);
    free(c->key);
    free(c);
  }
  while (nthemes) { /* cada tema son cientos de carpetas; casi siempre basta con la lista de rutas */
    Theme *t = themes[--nthemes];
    for (int i = 0; i < t->nbases; i++) free(t->bases[i]);
    for (int i = 0; i < t->ndirs; i++) free(t->dirs[i].path);
    for (int i = 0; i < t->ninherits; i++) free(t->inherits[i]);
    free(t->bases); free(t->dirs); free(t->inherits); free(t->name); free(t);
  }
  free(user_theme_name);
  user_theme_name = NULL;
  free(paths); paths = NULL;
  free(paths_file); paths_file = NULL;
  paths_read = false;
}
static pixman_image_t *find(const char *name, int px, const char *extra, bool mono) { /* mono: del color del texto */
  if (!name || !*name) return NULL;
  char key[600];
  if (strpbrk(name, "\r\n\t") || snprintf(key, sizeof key, "%s|%d|%s|%d", name, px, extra ? extra : "", mono) >= (int)sizeof key) return NULL;
  unsigned hash = 0;
  for (const unsigned char *k = (const unsigned char *)key; *k; k++) hash = hash * 31 + *k;
  ICache **bucket = &icache[hash % ICON_BUCKETS];
  for (ICache *c = *bucket; c; c = c->next) if (!strcmp(c->key, key)) return c->img;
  pixman_image_t *img = NULL;
  if (*name == '/') img = icon_load_file(name, px);
  else {
    char *f = NULL, pk[700];
    if (!extra || !*extra) {
      snprintf(pk, sizeof pk, "%s|%s|%d", user_theme(), name, px);
      if ((f = path_cached(pk)) && !strcmp(f, "-")) { free(f); f = NULL; goto done; }
    }
    if (!f) {
      f = icon_path(name, px, extra);
      if (!extra || !*extra) path_remember(pk, f);
    }
    if (f) img = icon_load_file(f, px);
  done:
    if (img && (mono || strstr(name, "-symbolic"))) image_tint(img);
    free(f);
  }
  ICache *c = calloc(1, sizeof *c);
  c->key = strdup(key); c->img = img; c->next = *bucket; *bucket = c;
  return img;
}
pixman_image_t *icon_get(const char *name, int px, const char *extra) { return find(name, px, extra, false); }
pixman_image_t *icon_mono(const char *name, int px) { return find(name, px, NULL, true); }

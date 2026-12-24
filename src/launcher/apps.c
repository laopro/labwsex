/* launcher/apps.c: lista de apps instaladas, abrirlas y cuantas veces se abre cada una */
#include "launcher/launcher.h"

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
static App *app_new(void) {
  if (L.napps == L.app_capacity) {
    int cap = L.app_capacity ? L.app_capacity * 2 : 64;
    App *apps = reallocarray(L.apps, cap, sizeof *apps);
    if (!apps) return NULL;
    L.apps = apps;
    L.app_capacity = cap;
  }
  return &L.apps[L.napps++];
}
static void load_desktop(const char *path, const char *id) {
  for (int i = 0; i < L.napps; i++) if (!strcmp(L.apps[i].id, id)) return; /* el del usuario gana */
  DEntry e;
  if (!dentry_read(path, &e)) return;
  if (e.app && !e.hidden && !e.nodisplay && e.name && e.exec && (!e.only || desktop_match(e.only)) && !(e.not && desktop_match(e.not))) {
    App *a = app_new();
    if (!a) { dentry_free(&e); return; }
    a->id = strdup(id);
    a->path = strdup(path);
    a->name = e.name; a->generic = e.generic; a->exec = e.exec; a->icon = e.icon; a->keywords = e.keywords;
    e.name = e.generic = e.exec = e.icon = e.keywords = NULL;
    a->term = e.term;
    a->uses = 0;
  }
  dentry_free(&e);
}
/* la lista se queda 30 s tras cerrar Inicio, por si se vuelve a abrir; mientras, inotify avisa si cambio algo */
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
void apps_idle(void) {
  if (app_watch >= 0) app_expiry = timer_after(30000, expire_apps, NULL);
  if (!app_expiry) release_apps();
}
static void scan_dir(const char *dir) {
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
    load_desktop(p, e->d_name);
  }
  if (d) closedir(d);
}
void apps_load(void) {
  app_expiry = sd_event_source_disable_unref(app_expiry);
  char events[4096];
  if (L.apps && app_watch >= 0 && read(app_watch, events, sizeof events) < 0 && errno == EAGAIN) return;
  release_apps();
  app_watch = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
  char *dirs = data_dirs(true), *sv;
  for (char *d = strtok_r(dirs, ":", &sv); d; d = strtok_r(NULL, ":", &sv)) {
    char *p = path_join(d, "applications");
    scan_dir(p);
    free(p);
  }
  free(dirs);
  char *cp = cache_file("launch-counts"), *s = read_file(cp, NULL), *rest = s, *l;
  while ((l = strsep(&rest, "\n"))) {
    char id[512];
    int n;
    if (sscanf(l, "%d %511s", &n, id) == 2)
      for (int i = 0; i < L.napps; i++) if (!strcmp(L.apps[i].id, id)) L.apps[i].uses = n;
  }
  free(s); free(cp);
}
void app_exec(const char *exec, bool term) {
  char *cmd = exec_line(exec, false);
  const char *v[] = {term_path, "-e", "sh", "-c", cmd, NULL};
  spawn(term ? v : v + 2, -1);
  free(cmd);
}
void app_used(App *a) { /* las mas usadas salen primero (Most used y al buscar) */
  a->uses++;
  char *p = cache_file("launch-counts");
  FILE *f = save_begin(p);
  for (int i = 0; f && i < L.napps; i++) if (L.apps[i].uses > 0) fprintf(f, "%d %s\n", L.apps[i].uses, L.apps[i].id);
  save_end(f, p, true);
  free(p);
}
void app_launch(App *a) { /* dos clics seguidos no la abren dos veces */
  static uint64_t last;
  static char *prev;
  uint64_t now = now_ms();
  if (prev && !strcmp(prev, a->exec) && now - last < 500) return;
  free(prev);
  prev = strdup(a->exec);
  last = now;
  app_exec(a->exec, a->term);
  app_used(a);
}

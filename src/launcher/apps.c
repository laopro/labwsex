/* launcher/apps.c: lista de apps instaladas, buscarlas y abrirlas */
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
App *app_new(void) {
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
    App *a = app_new();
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
int app_watch = -1;
sd_event_source *app_expiry;
void release_apps(void) {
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
int expire_apps(sd_event_source *src, uint64_t t, void *data) {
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
void load_apps(void) {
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
  char *buf = data_dirs(false), *sv;
  for (char *t = strtok_r(buf, ":", &sv); t; t = strtok_r(NULL, ":", &sv)) {
    char p[1024];
    snprintf(p, sizeof p, "%s/applications", t);
    scan_dir(p, lang, lang2);
  }
  free(buf);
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
static bool ci_starts(const char *s, const char *q) { return s && !strncasecmp(s, q, strlen(q)); }
bool ci_has(const char *s, const char *q) { return s && strcasestr(s, q); }
int app_score(App *a) {
  if (!L.q[0]) return a->setting ? 0 : 1;
  if (ci_starts(a->name, L.q)) return 100;
  for (const char *p = a->name; p && *p; p++) /* inicio de una palabra */
    if ((p == a->name || p[-1] == ' ' || p[-1] == '-') && ci_starts(p, L.q)) return 80;
  if (ci_has(a->name, L.q)) return 60;
  if (ci_has(a->generic, L.q) || ci_has(a->keywords, L.q)) return 40;
  if (!a->setting && ci_has(a->exec, L.q)) return 20;
  return 0;
}
int cmp_app(const void *x, const void *y) {
  App *a = &L.apps[*(const int *)x], *b = &L.apps[*(const int *)y];
  int sa = a->score, sb = b->score;
  if (sa != sb) return sb - sa;
  if (a->setting != b->setting) return a->setting - b->setting; /* a igual coincidencia, primero las apps */
  if (S.menu_frequent && a->uses != b->uses) return b->uses - a->uses;
  return strcasecmp(a->name, b->name);
}
void app_exec(const char *exec, bool term) {
  /* quitar los codigos %f %u etc. del Exec */
  size_t n = strlen(exec);
  char *cmd = malloc(n + 1), *o = cmd;
  for (const char *s = exec; *s; s++) {
    if (*s == '%' && s[1]) { if (s[1] == '%') *o++ = '%'; s++; continue; }
    *o++ = *s;
  }
  *o = 0;
  if (term) { const char *v[] = {term_path, "-e", "sh", "-c", cmd, NULL}; spawn(v, -1); }
  else { const char *v[] = {"sh", "-c", cmd, NULL}; spawn(v, -1); }
  free(cmd);
}
void app_launch(App *a) {
  static uint64_t last;
  static char *prev;
  uint64_t now = now_ms();
  if (prev && !strcmp(prev, a->exec) && now - last < 500) return;
  free(prev);
  prev = strdup(a->exec);
  last = now;
  app_exec(a->exec, a->term);
  save_use(a);
}

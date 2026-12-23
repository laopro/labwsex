/* draw/desktop_entry.c: leer archivos .desktop y buscar el de una app */
#include "draw/draw.h"

static char *desktop_file(const char *id) {
  static const char *const SYS[] = {"/usr/local/share/applications", "/usr/share/applications", "/var/lib/flatpak/exports/share/applications", NULL};
  char *user = path_join(G.home, ".local/share/applications"), *f = NULL, p[1024];
  const char *dirs[8] = {user};
  int n = 1;
  for (int i = 0; SYS[i]; i++) dirs[n++] = SYS[i];
  for (int i = 0; i < n && !f; i++) {
    snprintf(p, sizeof p, "%s/%s.desktop", dirs[i], id);
    if (!access(p, R_OK)) f = strdup(p);
  }
  for (int i = 0; i < n && !f; i++) { /* StartupWMClass=id */
    DIR *d = opendir(dirs[i]);
    struct dirent *e;
    while (d && !f && (e = readdir(d))) {
      if (!strstr(e->d_name, ".desktop")) continue;
      snprintf(p, sizeof p, "%s/%s", dirs[i], e->d_name);
      char *s = read_file(p, NULL), *w = s ? ini_get(s, "Desktop Entry", "StartupWMClass") : NULL;
      if (w && !strcasecmp(w, id)) f = strdup(p);
      free(w); free(s);
    }
    if (d) closedir(d);
  }
  free(user);
  return f;
}
typedef struct DCache { struct DCache *next; char *id, *file; } DCache;
static DCache *dcache;
/* lector unico de archivos .desktop (menu Inicio, iconos del escritorio, "Abrir con"): solo [Desktop Entry];
 * el nombre ya viene traducido (Name[es_MX], luego Name[es], luego Name) */
bool dentry_read(const char *path, const char *lang, const char *lang2, DEntry *e) {
  memset(e, 0, sizeof *e);
  FILE *f = fopen(path, "re");
  if (!f) return false;
  char line[1024], *name = NULL, *l1 = NULL, *l2 = NULL, lk[48];
  bool in = false;
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = 0;
    if (line[0] == '[') { if (in) break; in = !strcmp(line, "[Desktop Entry]"); continue; }
    char *eq = in ? strchr(line, '=') : NULL;
    if (!eq) continue;
    *eq = 0;
    char *k = line, *v = eq + 1, **dst = NULL;
    while (*v == ' ') v++;
    for (char *t = eq - 1; t >= k && *t == ' '; t--) *t = 0;
    if (!strcmp(k, "Name")) dst = &name;
    else if (lang && *lang && (snprintf(lk, sizeof lk, "Name[%s]", lang), !strcmp(k, lk))) dst = &l1;
    else if (lang2 && *lang2 && (snprintf(lk, sizeof lk, "Name[%s]", lang2), !strcmp(k, lk))) dst = &l2;
    else if (!strcmp(k, "GenericName")) dst = &e->generic;
    else if (!strcmp(k, "Exec")) dst = &e->exec;
    else if (!strcmp(k, "Icon")) dst = &e->icon;
    else if (!strcmp(k, "Keywords")) dst = &e->keywords;
    else if (!strcmp(k, "OnlyShowIn")) dst = &e->only;
    else if (!strcmp(k, "NotShowIn")) dst = &e->not;
    else if (!strcmp(k, "URL")) dst = &e->url;
    else if (!strcmp(k, "Type")) { e->app = !strcmp(v, "Application"); e->link = !strcmp(v, "Link"); }
    else if (!strcmp(k, "NoDisplay")) e->nodisplay = !strcmp(v, "true");
    else if (!strcmp(k, "Hidden")) e->hidden = !strcmp(v, "true");
    else if (!strcmp(k, "Terminal")) e->term = !strcmp(v, "true");
    if (dst) { free(*dst); *dst = strdup(v); }
  }
  fclose(f);
  e->name = l1 ? l1 : l2 ? l2 : name;
  if (e->name != l1) free(l1);
  if (e->name != l2) free(l2);
  if (e->name != name) free(name);
  return true;
}
void dentry_free(DEntry *e) {
  free(e->name); free(e->generic); free(e->exec); free(e->icon); free(e->keywords); free(e->only); free(e->not); free(e->url);
  memset(e, 0, sizeof *e);
}
char *desktop_lookup(const char *app_id, const char *key) {
  if (!app_id || !*app_id) return NULL;
  DCache *c;
  for (c = dcache; c && strcmp(c->id, app_id); c = c->next);
  if (!c) {
    c = calloc(1, sizeof *c);
    c->id = strdup(app_id);
    c->file = desktop_file(app_id);
    if (!c->file) {
      char *low = strdup(app_id);
      for (char *q = low; *q; q++) *q = tolower((unsigned char)*q);
      c->file = desktop_file(low);
      free(low);
    }
    c->next = dcache; dcache = c;
  }
  if (!c->file) return NULL;
  if (!strcmp(key, "path")) return strdup(c->file);
  char *s = read_file(c->file, NULL), *v = s ? ini_get(s, "Desktop Entry", key) : NULL;
  free(s);
  return v;
}

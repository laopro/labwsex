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
/* que tan bueno es un "Name" de un .desktop en el idioma del sistema: 3 Name[es_MX], 2 Name[es], 1 Name, 0 no sirve */
int name_rank(const char *key) {
  static char lang[16];
  static bool known;
  if (!known) {
    const char *v = getenv("LC_ALL"); /* el orden que manda POSIX */
    if (!v || !*v) v = getenv("LC_MESSAGES");
    if (!v || !*v) v = getenv("LANG");
    snprintf(lang, sizeof lang, "%.*s", v ? (int)strcspn(v, ".@") : 0, v ? v : "");
    known = true;
  }
  if (strncmp(key, "Name", 4)) return 0;
  if (!key[4]) return 1;
  if (key[4] != '[') return 0;
  size_t n = strcspn(key + 5, "]");
  if (!n || strncmp(key + 5, lang, n)) return 0;
  return n == strlen(lang) ? 3 : n == strcspn(lang, "_") ? 2 : 0;
}
/* lector unico de archivos .desktop (menu Inicio, iconos del escritorio, "Abrir con"): solo [Desktop Entry]; el nombre ya viene traducido */
bool dentry_read(const char *path, DEntry *e) {
  memset(e, 0, sizeof *e);
  FILE *f = fopen(path, "re");
  if (!f) return false;
  char line[1024];
  bool in = false;
  int best = 1, rank;
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = 0;
    if (line[0] == '[') { if (in) break; in = !strcmp(line, "[Desktop Entry]"); continue; }
    char *eq = in ? strchr(line, '=') : NULL;
    if (!eq) continue;
    *eq = 0;
    char *k = line, *v = eq + 1, **dst = NULL;
    while (*v == ' ') v++;
    for (char *t = eq - 1; t >= k && *t == ' '; t--) *t = 0;
    struct { const char *key; char **to; } text[] = {{"GenericName", &e->generic}, {"Exec", &e->exec}, {"Icon", &e->icon}, {"Keywords", &e->keywords},
                                                     {"OnlyShowIn", &e->only}, {"NotShowIn", &e->not}, {"URL", &e->url}};
    for (int i = 0; i < 7; i++) if (!strcmp(k, text[i].key)) dst = text[i].to;
    if (dst) {}
    else if ((rank = name_rank(k)) >= best) { best = rank; dst = &e->name; }
    else if (!strcmp(k, "Type")) { e->app = !strcmp(v, "Application"); e->link = !strcmp(v, "Link"); }
    else if (!strcmp(k, "NoDisplay")) e->nodisplay = !strcmp(v, "true");
    else if (!strcmp(k, "Hidden")) e->hidden = !strcmp(v, "true");
    else if (!strcmp(k, "Terminal")) e->term = !strcmp(v, "true");
    if (dst) { free(*dst); *dst = strdup(v); }
  }
  fclose(f);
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
      if (strcmp(low, app_id)) c->file = desktop_file(low);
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
/* Exec= -> orden para sh: quita %f %u %k...; con file, %f y %u son "$1", %F y %U son "$@" (sin ninguno, "$1" va al final) */
static char *exec_make(const char *exec, bool term, bool file) {
  char *cmd = malloc(strlen(exec) * 2 + 32 + sizeof TERM_SH), *d = cmd;
  bool put = !file;
  if (term) d += sprintf(d, TERM_SH);
  for (const char *o = exec; *o; o++) {
    if (*o != '%' || !o[1]) { *d++ = *o; continue; }
    if (*++o == '%') *d++ = '%';
    else if (file && strchr("fFuU", *o)) { d += sprintf(d, *o < 'a' ? "\"$@\"" : "\"$1\""); put = true; }
  }
  strcpy(d, put ? "" : " \"$1\"");
  return cmd;
}
char *exec_line(const char *exec, bool term) { return exec_make(exec, term, false); }
char *exec_file_line(const char *exec, bool term) { return exec_make(exec, term, true); }
/* acciones del .desktop (Firefox: New Window...): Actions=a;b; y sus [Desktop Action a] con Name y Exec. Devuelve cuantas; se liberan fuera */
int dentry_actions(const char *path, char **names, char **execs, int max) {
  FILE *f = fopen(path, "re");
  if (!f) return 0;
  char line[1024], *list = NULL, *name = NULL, *exec = NULL;
  int n = 0, best = 1, rank;
  bool entry = false, act = false;
  for (;;) {
    bool eof = !fgets(line, sizeof line, f);
    if (!eof) line[strcspn(line, "\r\n")] = 0;
    if (eof || line[0] == '[') {
      if (act && name && exec && n < max) { names[n] = name; execs[n++] = exec; name = exec = NULL; } /* cierra la accion anterior */
      free(name); free(exec);
      name = exec = NULL;
      best = 1;
      if (eof) break;
      entry = !strcmp(line, "[Desktop Entry]");
      char id[256] = "";
      if (!strncmp(line, "[Desktop Action ", 16)) snprintf(id, sizeof id, ";%.*s;", (int)strcspn(line + 16, "]"), line + 16);
      act = *id && list && strstr(list, id);
      continue;
    }
    char *v = strchr(line, '=');
    if (!v) continue;
    *v++ = 0;
    if (entry && !strcmp(line, "Actions")) { free(list); if (asprintf(&list, ";%s;", v) < 0) list = NULL; }
    else if (act && (rank = name_rank(line)) >= best) { free(name); name = strdup(v); best = rank; }
    else if (act && !strcmp(line, "Exec")) { free(exec); exec = strdup(v); }
  }
  free(list);
  fclose(f);
  return n;
}

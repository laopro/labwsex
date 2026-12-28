/* desk/open_with.c: "Open with": las apps que abren todos los archivos elegidos, la predeterminada primero */
#include "desk/desk.h"

/* seen: ultimo tipo de archivo que dijo abrir. Con varios tipos solo quedan las que abren todos */
typedef struct { char *id, *name, *icon, *exec; bool term; int seen; } OApp;
#define MAX_APPS 16
static OApp apps[MAX_APPS];
static int napps;
static struct { char *aliases, *subclasses, *mine, *all, *cache[8]; int n; } ix; /* los indices, solo mientras se arma el menu */

static void app_free(OApp *a) { free(a->id); free(a->name); free(a->icon); free(a->exec); }
static void app_load(const char *id, int turn) {
  for (int i = 0; i < napps; i++) if (!strcmp(apps[i].id, id)) { apps[i].seen = turn; return; }
  char *dirs = data_dirs(true), *sv;
  for (char *d = strtok_r(dirs, ":", &sv); d; d = strtok_r(NULL, ":", &sv)) {
    char p[1024];
    snprintf(p, sizeof p, "%s/applications/%s", d, id);
    DEntry e;
    if (!dentry_read(p, &e)) continue;
    int i = 0;
    while (e.name && i < napps && strcmp(apps[i].name, e.name)) i++; /* la misma app puede venir con dos .desktop */
    if (e.hidden || !e.name || !e.exec) {}
    else if (i < napps) apps[i].seen = turn;
    else if (!turn && napps < MAX_APPS) { apps[napps++] = (OApp){strdup(id), e.name, e.icon, e.exec, e.term, 0}; e.name = e.icon = e.exec = NULL; }
    dentry_free(&e);
    break; /* la primera carpeta que la tiene manda (la del usuario tapa a la del sistema) */
  }
  free(dirs);
}
/* "mime=a.desktop;b.desktop;" de la seccion "sec" (NULL: cualquiera) de un archivo ya leido */
static void apps_from(const char *s, const char *sec, const char *mime, const char *skip, int turn) {
  size_t ml = strlen(mime);
  bool in = !sec;
  for (const char *p = s; p && *p;) {
    size_t n = strcspn(p, "\n");
    if (*p == '[') in = !sec || !strncmp(p, sec, strlen(sec));
    else if (in && n > ml && p[ml] == '=' && !strncmp(p, mime, ml)) {
      char *ids = strndup(p + ml + 1, n - ml - 1), *sv;
      for (char *id = strtok_r(ids, ";\r", &sv); id; id = strtok_r(NULL, ";\r", &sv)) if (!skip || !strstr(skip, id)) app_load(id, turn);
      free(ids);
    }
    p += n + (p[n] == '\n');
  }
}
static char *removed(const char *s, const char *mime) { /* las que la persona quito para ese tipo */
  const char *p = s ? strstr(s, "[Removed Associations]") : NULL;
  size_t ml = strlen(mime);
  while (p && (p = strchr(p, '\n')) && p[1] != '[') if (!strncmp(++p, mime, ml) && p[ml] == '=') return strndup(p + ml + 1, strcspn(p + ml + 1, "\n"));
  return NULL;
}
/* "a b" por renglon en /usr/share/mime: agrega a la lista lo que acompana a cada tipo (en aliases, el otro nombre; en subclasses, su padre) */
static int relatives(const char *s, bool alias, char **list, int n, int max) {
  int from = n;
  for (const char *e; s && *s && n < max; s = *e ? e + 1 : e) {
    e = s + strcspn(s, "\n");
    const char *b = memchr(s, ' ', e - s);
    if (!b) continue;
    int al = b - s, bl = e - b - 1; /* los dos nombres */
    const char *key = alias ? b + 1 : s, *add = alias ? s : b + 1;
    int kl = alias ? bl : al, dl = alias ? al : bl;
    for (int i = 0; i < from; i++) {
      if ((int)strlen(list[i]) != kl || strncmp(list[i], key, kl)) continue;
      if (dl != 24 || strncmp(add, "application/octet-stream", 24)) list[n++] = strndup(add, dl);
      break;
    }
  }
  return n;
}
static void apps_for(const char *mime, int turn) {
  char *list[12] = {strdup(mime)};
  int n = relatives(ix.aliases, true, list, 1, 6);
  n = relatives(ix.subclasses, false, list, n, 10); /* codigo, scripts...: tambien los editores de texto */
  if (!strncmp(mime, "text/", 5) && strcmp(mime, "text/plain")) list[n++] = strdup("text/plain");
  for (int i = 0; i < n; i++) {
    char *skip = removed(ix.all, list[i]);
    apps_from(ix.mine, "[Default Applications]", list[i], NULL, turn);
    apps_from(ix.all, "[Default Applications]", list[i], NULL, turn);
    apps_from(ix.all, "[Added Associations]", list[i], skip, turn);
    for (int k = 0; k < ix.n; k++) apps_from(ix.cache[k], NULL, list[i], skip, turn);
    free(skip); free(list[i]);
  }
}
static void index_open(void) {
  char *cfg = xdg_dir("XDG_CONFIG_HOME", ".config"), *dirs = data_dirs(true), *sv;
  ix.aliases = read_file("/usr/share/mime/aliases", NULL);
  ix.subclasses = read_file("/usr/share/mime/subclasses", NULL);
  ix.mine = read_in(cfg, "labwc-mimeapps.list");
  ix.all = read_in(cfg, "mimeapps.list");
  for (char *d = strtok_r(dirs, ":", &sv); d && ix.n < 8; d = strtok_r(NULL, ":", &sv)) ix.cache[ix.n++] = read_in(d, "applications/mimeinfo.cache");
  free(cfg); free(dirs);
}
static void index_close(void) {
  free(ix.aliases); free(ix.subclasses); free(ix.mine); free(ix.all);
  while (ix.n) free(ix.cache[--ix.n]);
}
void openwith_add(Sel *s) {
  index_open();
  for (int i = 0; i < s->nmime && (!i || napps); i++) {
    apps_for(s->mime[i], i);
    int k = 0;
    for (int j = 0; j < napps; j++) if (apps[j].seen == i) apps[k++] = apps[j]; else app_free(&apps[j]);
    napps = k;
  }
  index_close();
  sel_item(s, "Open with", 0)->submenu = true;
  for (int i = 0; i < napps; i++) {
    OApp *a = &apps[i];
    char *cmd = exec_file_line(a->exec, a->term);
    sel_cmd(s, a->name, cmd, .icon = a->icon, .sub = true, .each = !strstr(cmd, "\"$@\""));
    a->icon = NULL;
    free(cmd);
    app_free(a);
  }
  napps = 0;
  /* varios tipos a la vez: sin tipo, y entonces no ofrece "usar siempre" */
  char cmd[256];
  snprintf(cmd, sizeof cmd, "exec \"$0/bin/labwc-settings\" open-with '%s' \"$@\"", s->nmime == 1 && !strchr(s->mime[0], '\'') ? s->mime[0] : "");
  sel_cmd(s, "Choose another app…", cmd, .sub = true);
}

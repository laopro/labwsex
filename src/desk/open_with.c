/* desk/open_with.c: "Open with": apps que sirven para un tipo de archivo */
#include "desk/desk.h"

OApp openwith[16];
int openwith_n;
char *openwith_path;
void openwith_clear(void) {
  for (int i = 0; i < openwith_n; i++) { free(openwith[i].name); free(openwith[i].icon); free(openwith[i].exec); }
  openwith_n = 0;
  free(openwith_path); openwith_path = NULL;
}
/* busca la .desktop "id" en las carpetas de apps; true si sirve para abrir archivos */
static bool openwith_load(const char *id) {
  char *dirs = data_dirs(true), *sv;
  for (char *d = strtok_r(dirs, ":", &sv); d; d = strtok_r(NULL, ":", &sv)) {
    char p[1024];
    snprintf(p, sizeof p, "%s/applications/%s", d, id);
    DEntry e;
    if (!dentry_read(p, D.lang, D.lang2, &e)) continue;
    bool ok = !e.hidden && e.name && e.exec && openwith_n < 16;
    for (int i = 0; ok && i < openwith_n; i++) if (!strcmp(openwith[i].name, e.name)) ok = false; /* la misma app dos veces */
    if (ok) { openwith[openwith_n++] = (OApp){e.name, e.icon, e.exec, e.term}; e.name = e.icon = e.exec = NULL; }
    dentry_free(&e);
    free(dirs);
    return ok; /* la primera carpeta que la tiene manda (la del usuario tapa a la del sistema) */
  }
  free(dirs);
  return false;
}
/* "mime=a.desktop;b.desktop;" de la seccion "sec" (NULL: cualquiera) del archivo */
static void openwith_from(const char *file, const char *sec, const char *mime) {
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
      for (char *id = strtok_r(p + ml + 1, ";", &sv); id; id = strtok_r(NULL, ";", &sv)) if (*id) openwith_load(id);
    }
    p = e;
  }
  free(s);
}
void openwith_find(const char *mime) {
  char *cfg = xdg_dir("XDG_CONFIG_HOME", ".config"), *ma = path_join(cfg, "mimeapps.list");
  openwith_from(ma, "[Default Applications]", mime);
  openwith_from(ma, "[Added Associations]", mime);
  free(ma); free(cfg);
  char *dirs = data_dirs(true), *sv;
  for (char *d = strtok_r(dirs, ":", &sv); d; d = strtok_r(NULL, ":", &sv)) {
    char p[1024];
    snprintf(p, sizeof p, "%s/applications/mimeinfo.cache", d);
    openwith_from(p, NULL, mime);
  }
  free(dirs);
}
void openwith_run(int i) {
  if (i < 0 || i >= openwith_n || !openwith_path) return;
  char *cmd = exec_file_line(openwith[i].exec, openwith[i].term);
  const char *v[] = {"/bin/sh", "-c", cmd, "sh", openwith_path, NULL};
  spawn(v, -1);
  free(cmd);
}

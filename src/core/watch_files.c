/* core/watch_files.c: vigilar settings.ini, apps predeterminadas y el disparo de miniaturas (inotify) */
#include "core/core.h"

int on_runtime(sd_event_source *s, const struct inotify_event *e, void *u) {
  if (e->len && !strcmp(e->name, "labwc-bar-up")) bar_flag_changed();
  return 0;
}
int on_config(sd_event_source *s, const struct inotify_event *e, void *u) {
  if (e->len && !strcmp(e->name, "wallpaper")) wall_reload();
  if (e->len && !strcmp(e->name, "settings.ini")) { settings_load(); tick_now(); }
  return 0;
}
/* "Hacer predeterminado" desde el navegador, el gestor de archivos, etc. escribe mimeapps.list, pero labwc-mimeapps.list
 * tiene prioridad y lo tapaba. Cuando mimeapps.list cambia, lo que cambio se pone primero tambien en la de labwc. */
static char *mime_prev;
static const char *mime_get(const char *txt, const char *key, size_t kl, size_t *len) { /* valor de key en [Default Applications] */
  bool in = false;
  for (const char *p = txt; p && *p;) {
    size_t n = strcspn(p, "\n");
    if (*p == '[') in = !strncmp(p, "[Default Applications]", 22);
    else if (in && n > kl && p[kl] == '=' && !strncmp(p, key, kl)) { *len = strcspn(p + kl + 1, ";\n"); return p + kl + 1; }
    p += n + (p[n] == '\n');
  }
  *len = 0;
  return NULL;
}
void mime_sync(const char *dir) {
  char *a = path_join(dir, "mimeapps.list"), *b = path_join(dir, "labwc-mimeapps.list"), *t = path_join(dir, ".labwc-mimeapps.tmp");
  char *now = read_file(a, NULL), *mine = mime_prev ? read_file(b, NULL) : NULL;
  if (now && mine) {
    FILE *f = fopen(t, "we");
    bool changed = false, in = false;
    for (const char *p = mine; f && *p;) {
      size_t n = strcspn(p, "\n"), kl = strcspn(p, "=\n"), l1 = 0, l0 = 0;
      const char *v1 = NULL, *v0 = NULL;
      if (*p == '[') in = !strncmp(p, "[Default Applications]", 22);
      else if (in && kl < n) { v1 = mime_get(now, p, kl, &l1); v0 = mime_get(mime_prev, p, kl, &l0); }
      if (l1 && (l1 != l0 || strncmp(v0, v1, l1))) { fprintf(f, "%.*s=%.*s;%.*s\n", (int)kl, p, (int)l1, v1, (int)(n - kl - 1), p + kl + 1); changed = true; }
      else fprintf(f, "%.*s\n", (int)n, p);
      p += n + (p[n] == '\n');
    }
    if (f) fclose(f);
    if (changed) rename(t, b); else unlink(t);
  }
  free(mime_prev);
  mime_prev = now;
  free(mine); free(a); free(b); free(t);
}
int on_dotconfig(sd_event_source *s, const struct inotify_event *e, void *u) {
  if (e->len && !strcmp(e->name, "mimeapps.list")) mime_sync(u);
  return 0;
}

/* desk/open.c: doble clic: abrir carpeta, app, enlace, programa o archivo */
#include "desk/desk.h"

/* Ejecutable con permiso (como Windows con un .exe/.bat): un script (#!) abre en una terminal que se queda
 * abierta solo si fallo; un programa (ELF, AppImage) se ejecuta directo */
static bool run_exec(const char *p) {
  int kind = access(p, X_OK) ? 0 : prog_kind(p);
  if (!kind) return false;
  if (kind == PROG_SCRIPT) {
    const char *v[] = {term_path, "-e", "sh", "-c",
      "cd \"$(dirname \"$1\")\" && \"$1\"; r=$?; [ $r = 0 ] || { printf '\\n[Finished with error %d. Press Enter to close]' $r; read x; }", "sh", p, NULL};
    spawn(v, -1);
  } else {
    const char *v[] = {"sh", "-c", "cd \"$(dirname \"$1\")\" && exec \"$1\"", "sh", p, NULL};
    spawn(v, -1);
  }
  return true;
}
void item_open(Item *t) {
  if (!t->file) { run_files("trash:///"); return; }
  char *p = item_path(t);
  if (t->dir) run_files(p);
  else if (t->app && t->url) { const char *v[] = {"xdg-open", t->url, NULL}; spawn(v, -1); }
  else if (t->app) {
    char *cmd = exec_line(t->exec, t->term);
    spawn_sh(cmd);
    free(cmd);
  } else if (!run_exec(p)) { const char *v[] = {"xdg-open", p, NULL}; spawn(v, -1); }
  free(p);
}
int desk_cell(const char *path) {
  size_t l = D.dir ? strlen(D.dir) : 0;
  if (!l || strncmp(path, D.dir, l) || path[l] != '/' || strchr(path + l + 1, '/')) return -1;
  Item *t = item_find(path + l + 1);
  int c, r;
  if (t && t->col >= 0 && !t->tmp) return t->col * 1000 + t->row;
  return db_get(path + l + 1, &c, &r) ? c * 1000 + r : -1;
}

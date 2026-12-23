/* desk/positions.c: posiciones guardadas de los iconos (~/.config/labwc/desktop-icons) */
#include "desk/desk.h"

void mkdirs(const char *p) {
  char b[1024];
  snprintf(b, sizeof b, "%s", p);
  for (char *s = b + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(b, 0755); *s = '/'; }
  mkdir(b, 0755);
}

/* ---------- posiciones guardadas: "col fila nombre" por linea ---------- */
bool db_get(const char *name, int *c, int *r) {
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
/* casilla para un archivo que esta por llegar: manda sobre la guardada; layout() la lee cuando aparece */
void db_put(const char *name, int c, int r) {
  char *s;
  if (asprintf(&s, "%d %d %s\n%s", c, r, name, D.db ? D.db : "") > 0) { free(D.db); D.db = s; }
}
void db_save(void) {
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
void desk_cell_set(const char *path, int cell) { if (cell >= 0) db_put(strrchr(path, '/') + 1, cell / 1000, cell % 1000); }

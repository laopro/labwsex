/* desk/sort.c: "Sort by": nombre, tamano, tipo o fecha */
#include "desk/desk.h"

/* menu del escritorio de labwc: "labwc-msg desk new-folder" / "labwc-msg desk new-text" */
/* Ordenar por (clic derecho > Sort by): se reacomodan por columnas desde la esquina, la Papelera primero */
static int sort_by;
static const char *item_ext(const Item *t) {
  const char *d = t->file ? strrchr(t->file, '.') : NULL;
  return d && d != t->file ? d + 1 : "";
}
static int cmp_sort(const void *a, const void *b) {
  Item *x = *(Item *const *)a, *y = *(Item *const *)b;
  if (!x->file != !y->file) return x->file ? 1 : -1;
  if (x->dir != y->dir) return x->dir ? -1 : 1; /* carpetas antes, como Windows */
  int r = 0;
  if (sort_by == 1) { long long u = x->sk, v = y->sk; r = (u > v) - (u < v); }
  else if (sort_by == 2) r = strcasecmp(item_ext(x), item_ext(y));
  else if (sort_by == 3) { long long u = x->sk, v = y->sk; r = (v > u) - (v < u); } /* lo mas nuevo primero */
  return r ? r : strcasecmp(x->label ? x->label : "", y->label ? y->label : "");
}
void sort_items(Item **items, int by) {
  sort_by = by;
  qsort(items, D.n, sizeof *items, cmp_sort);
}
void desk_sort(int by) {
  if (!D.out || !D.n) return;
  for (int i = 0; i < D.n && (by == 1 || by == 3); i++) { /* un stat por archivo, no en cada comparacion */
    char *p = item_path(D.it[i]);
    struct stat st;
    D.it[i]->sk = p && !stat(p, &st) ? (by == 1 ? (long long)st.st_size : (long long)st.st_mtime) : 0;
    free(p);
  }
  Item **v = malloc(D.n * sizeof *v);
  memcpy(v, D.it, D.n * sizeof *v);
  sort_items(v, by);
  for (int i = 0; i < D.n; i++) { /* los que no caben: layout les busca hueco */
    v[i]->tmp = false;
    v[i]->col = i / D.rows < D.cols ? i / D.rows : -1;
    v[i]->row = i % D.rows;
  }
  free(v);
  free(D.db); D.db = NULL; /* el orden nuevo reemplaza los lugares guardados */
  db_save();
  grid_layout();
}

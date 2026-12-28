/* desk/scan.c: leer la carpeta Escritorio y crear o quitar iconos */
#include "desk/desk.h"

static int cmp_item(const void *a, const void *b) {
  const Item *x = *(Item *const *)a, *y = *(Item *const *)b;
  if (!x->file != !y->file) return x->file ? 1 : -1; /* la Papelera primero */
  if (x->dir != y->dir) return x->dir ? -1 : 1;
  return strcasecmp(x->label, y->label);
}
Item *item_find(const char *file) {
  for (int i = 0; i < D.n; i++)
    if (file ? D.it[i]->file && !strcmp(D.it[i]->file, file) : !D.it[i]->file) return D.it[i];
  return NULL;
}
static Item *positions_keep(const char *file) {
  Item *t = item_find(file);
  if (!t) {
    t = calloc(1, sizeof *t);
    t->file = file ? strdup(file) : NULL;
    t->col = -1;
    D.it = realloc(D.it, (D.n + 1) * sizeof *D.it);
    D.it[D.n++] = t;
  }
  t->keep = true;
  return t;
}
static void refill(Item *t, bool force) { if (item_fill(t, force) && t->surf.s) surf_dirty(&t->surf); }
void rescan(bool force) { /* force: cambio un ajuste, rehacerlos todos; si no, solo los archivos que cambiaron */
  D.scanned = true;
  for (int i = 0; i < D.n; i++) D.it[i]->keep = false;
  if (S.desk_icons) {
    mime_globs = read_file("/usr/share/mime/globs2", NULL);
    mime_generic = read_file("/usr/share/mime/generic-icons", NULL);
    if (S.desk_trash) { trash_check(); refill(positions_keep(NULL), force); }
    DIR *d = opendir(D.dir);
    struct dirent *e;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.') refill(positions_keep(e->d_name), force);
    if (d) closedir(d);
    free(mime_globs); free(mime_generic);
    mime_globs = mime_generic = NULL;
  }
  int n = 0;
  for (int i = 0; i < D.n; i++) if (D.it[i]->keep) D.it[n++] = D.it[i]; else item_free(D.it[i]);
  D.n = n;
  if (n) qsort(D.it, n, sizeof *D.it, cmp_item);
  grid_layout();
  malloc_trim(0);
}
static int rescan_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  D.timer = NULL;
  rescan(false);
  return 0;
}
int on_dir(sd_event_source *s, const struct inotify_event *e, void *u) {
  if (S.desk_icons && !D.timer) D.timer = timer_after(150, rescan_fire, NULL); /* juntar varios cambios seguidos */
  return 0;
}
int on_trash(sd_event_source *s, const struct inotify_event *e, void *u) { /* solo importa si pasa de vacia a llena o al reves */
  bool full = D.trash_full;
  if (S.desk_trash) trash_check();
  return full == D.trash_full ? 0 : on_dir(s, e, u);
}

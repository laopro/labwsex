/* desk/item_menu.c: menu de clic derecho de un icono */
#include "desk/desk.h"

static void menu_pick(int id, void *data) {
  Item *t = data;
  bool alive = false;
  for (int i = 0; i < D.n; i++) alive |= D.it[i] == t;
  if (!alive) return;
  if (id == DM_OPEN) { for (int i = 0; i < D.n; i++) if (D.it[i]->sel) item_open(D.it[i]);
  } else if (id == DM_RESTORE) {
    const char *v[] = {"thunar", "trash:///", NULL};
    spawn(v, -1);
  } else if (id == DM_BULK) {
    char **v = calloc(D.n + 3, sizeof *v);
    if (!v) return;
    v[0] = "thunar";
    v[1] = "-B";
    int n = 2;
    for (int i = 0; i < D.n; i++)
      if (D.it[i]->sel && D.it[i]->file) v[n++] = item_path(D.it[i]);
    if (n > 2) spawn((const char *const *)v, -1);
    while (n > 2)
      free(v[--n]);
    free(v);
  } else if (id == DM_DELETE)
    trash_selected();
  else if (id == DM_RENAME) rename_start(t);
  else if (id == DM_CUT || id == DM_COPY) copy_selected(id == DM_CUT);
  else if (id == DM_EMPTY) {
    char *bin = path_join(G.cfg, "bin/labwc-settings");
    const char *v[] = {bin, "--empty-trash", NULL};
    pid_t pid = spawn(v, -1);
    if (pid > 0) wait_child(pid, emptied, NULL); else emptied(-1, NULL);
    free(bin);
  }
  else if (id == DM_PROPS) { char *p = item_path(t); file_properties(p); free(p); }
  else if (id >= DM_WITH) openwith_run(id - DM_WITH);
}
void item_menu(Item *t, int x, int y) {
  MItem *m = calloc(16 + 16, sizeof *m);
  int n = 0;
  m[n++] = (MItem){strdup("Open"), DM_OPEN, true};
  openwith_clear();
  if (t->file && !t->app) {
    char *mime = NULL;
    if (t->dir) mime = strdup("inode/directory");
    else {
      mime_globs = read_file("/usr/share/mime/globs2", NULL);
      mime = mime_of(t->file);
      free(mime_globs); mime_globs = NULL;
    }
    if (mime) openwith_find(mime);
    if (mime && strcmp(mime, "text/plain") && (!strncmp(mime, "text/", 5) || strstr(mime, "script")))
      openwith_find("text/plain"); /* scripts, codigo...: tambien los editores de texto (como Thunar) */
    free(mime);
    if (openwith_n) {
      openwith_path = item_path(t);
      m[n++] = (MItem){strdup("Open with"), 0, true, .submenu = true};
      for (int i = 0; i < openwith_n; i++) m[n++] = (MItem){strdup(openwith[i].name), DM_WITH + i, true, .indent = 1, .icon = openwith[i].icon};
    }
  }
  m[n++] = (MItem){strdup(""), 0, false, true};
  if (!t->file && file_properties_ok()) m[n++] = (MItem){strdup("Restore items in Thunar…"), DM_RESTORE, D.trash_full};
  if (!t->file) m[n++] = (MItem){strdup("Empty Recycle Bin"), DM_EMPTY, D.trash_full};
  else {
    m[n++] = (MItem){strdup("Cut"), DM_CUT, true};
    m[n++] = (MItem){strdup("Copy"), DM_COPY, true};
    m[n++] = (MItem){strdup(""), 0, false, true};
    m[n++] = (MItem){strdup("Delete"), DM_DELETE, true};
    int count = 0;
    for (int i = 0; i < D.n; i++)
      if (D.it[i]->sel && D.it[i]->file) count++;
    if (count > 1 && file_properties_ok())
      m[n++] = (MItem){strdup("Rename in Thunar…"), DM_BULK, true};
    else
      m[n++] = (MItem){strdup("Rename"), DM_RENAME, true};
  }
  if (file_properties_ok()) { /* como Windows: al final */
    m[n++] = (MItem){strdup(""), 0, false, true};
    m[n++] = (MItem){strdup("Properties"), DM_PROPS, true};
  }
  menu_show_at(&t->surf, x, y, m, n, menu_pick, t, NULL);
}

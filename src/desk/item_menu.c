/* desk/item_menu.c: menu de clic derecho de un icono. Que ofrece segun el archivo: actions.c, open_with.c y kinds.c */
#include "desk/desk.h"

enum { DM_OPEN = 1, DM_RUN, DM_ALLOW, DM_PIN, DM_DELETE, DM_RENAME, DM_EMPTY, DM_CUT, DM_COPY, DM_PROPS, DM_RESTORE, DM_BULK, DM_CMD = 100 };

/* ---------- lo elegido y sus renglones ---------- */
MItem *sel_item(Sel *s, const char *label, int id) {
  s->m = realloc(s->m, (s->nm + 1) * sizeof *s->m);
  s->m[s->nm] = (MItem){strdup(label), id, true};
  return &s->m[s->nm++];
}
static void line(Sel *s) { if (s->nm && !s->m[s->nm - 1].sep) sel_item(s, "", 0)->sep = true; }
void sel_cmd_add(Sel *s, const char *label, const char *sh, SelCmd c) {
  c.sh = strdup(sh);
  s->cmd = realloc(s->cmd, (s->ncmd + 1) * sizeof *s->cmd);
  s->cmd[s->ncmd] = c;
  MItem *m = sel_item(s, label, DM_CMD + s->ncmd++);
  m->icon = c.icon;
  m->indent = c.sub;
}
static void sel_free(void *data) {
  Sel *s = data;
  for (int i = 0; i < s->n; i++) free(s->path[i]);
  for (int i = 0; i < s->nmime; i++) free(s->mime[i]);
  for (int i = 0; i < s->ncmd; i++) { free(s->cmd[i].sh); free(s->cmd[i].icon); }
  free(s->path); free(s->cmd); free(s);
}
static Sel *sel_new(void) {
  Sel *s = calloc(1, sizeof *s);
  s->path = calloc(D.n + 1, sizeof *s->path);
  s->kinds = ~0u;
  mime_globs = read_file("/usr/share/mime/globs2", NULL);
  int total = 0;
  for (int i = 0; i < D.n; i++) total += D.it[i]->sel && D.it[i]->file;
  for (int i = 0; i < D.n; i++) {
    Item *t = D.it[i];
    if (!t->sel || !t->file) continue;
    char *p = s->path[s->n++] = item_path(t), *mime = file_mime(t, p);
    s->kinds &= file_kinds(t, p, mime, total == 1);
    int k = 0;
    while (k < s->nmime && strcmp(s->mime[k], mime)) k++;
    if (k == s->nmime && k < SEL_MIMES) s->mime[s->nmime++] = mime; else free(mime);
  }
  free(mime_globs); mime_globs = NULL;
  if (!s->n) s->kinds = 0;
  return s;
}

/* ---------- hacerlo ---------- */
static void cmd_done(const char *out, int status, void *what) { file_errors(out, what); }
static void cmd_run(Sel *s, int i) {
  SelCmd *c = &s->cmd[i];
  const char **v = calloc(s->n + 5, sizeof *v);
  v[0] = "/bin/sh"; v[1] = "-c"; v[2] = c->sh; v[3] = G.cfg;
  if (c->each) for (int k = 0; k < MIN(s->n, 15); k++) { v[4] = s->path[k]; spawn(v, -1); } /* la app abre de uno en uno */
  else {
    memcpy(v + 4, s->path, s->n * sizeof *v);
    if (c->wait) capture(v, cmd_done, (void *)c->what); else spawn(v, -1);
  }
  free(v);
}
static void bulk_rename(Sel *s) {
  const char **v = calloc(s->n + 3, sizeof *v);
  v[0] = "thunar"; v[1] = "-B";
  memcpy(v + 2, s->path, s->n * sizeof *v);
  spawn(v, -1);
  free(v);
}
static void empty_trash(void) {
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  const char *v[] = {bin, "--empty-trash", NULL};
  pid_t pid = spawn(v, -1);
  if (pid > 0) wait_child(pid, emptied, NULL); else emptied(-1, NULL);
  free(bin);
}
static void menu_pick(int id, void *data) {
  Sel *s = data;
  Item *t = s->it;
  bool alive = false; /* el icono pudo irse con el menu abierto */
  for (int i = 0; i < D.n; i++) alive |= D.it[i] == t;
  if (id >= DM_CMD) { cmd_run(s, id - DM_CMD); return; }
  if (!alive) return;
  struct stat st;
  switch (id) {
  case DM_OPEN: for (int i = 0; i < D.n; i++) if (D.it[i]->sel) item_open(D.it[i]); break;
  case DM_RUN: case DM_ALLOW: /* con el permiso puesto, abrirlo ya lo ejecuta */
    if (!stat(s->path[0], &st) && !chmod(s->path[0], (st.st_mode & 07777) | S_IXUSR) && id == DM_RUN) item_open(t);
    break;
  case DM_PIN: taskbar_pin(t->file, !taskbar_pinned(t->file)); break;
  case DM_RESTORE: run_files("trash:///"); break;
  case DM_BULK: bulk_rename(s); break;
  case DM_DELETE: trash_selected(); break;
  case DM_RENAME: rename_start(t); break;
  case DM_CUT: case DM_COPY: copy_selected(id == DM_CUT); break;
  case DM_EMPTY: empty_trash(); break;
  case DM_PROPS: file_properties(s->n ? s->path[0] : NULL); break;
  }
}

/* ---------- el menu ---------- */
static void app_items(Sel *s) { /* acceso directo a una app: sus acciones ("New window") y anclarla */
  char *name[8], *exec[8];
  int n = dentry_actions(s->path[0], name, exec, 8);
  for (int i = 0; i < n; i++) {
    char *cmd = exec_line(exec[i], s->it->term);
    sel_cmd(s, name[i], cmd, .sub = false);
    free(cmd); free(name[i]); free(exec[i]);
  }
  size_t l = strlen(s->it->file);
  char *id = strndup(s->it->file, l > 8 ? l - 8 : l), *known = desktop_lookup(id, "Name"); /* solo se ancla lo que esta instalado */
  if (known) sel_item(s, taskbar_pinned(s->it->file) ? "Unpin from taskbar" : "Pin to taskbar", DM_PIN);
  free(id); free(known);
}
void item_menu(Item *t, int x, int y) {
  Sel *s = sel_new();
  s->it = t;
  sel_item(s, "Open", DM_OPEN);
  if (!t->file) {
    line(s);
    if (file_properties_ok()) sel_item(s, "Restore items in Thunar…", DM_RESTORE)->enabled = D.trash_full;
    sel_item(s, "Empty Recycle Bin", DM_EMPTY)->enabled = D.trash_full;
  } else {
    if (s->n == 1 && (s->kinds & K_LOCKED)) sel_item(s, "Run", DM_RUN);
    if (s->n == 1 && (s->kinds & K_LAUNCHER)) sel_item(s, "Allow launching", DM_ALLOW);
    if (s->n == 1 && (s->kinds & K_APP)) app_items(s);
    actions_add(s, false);
    if (!(s->kinds & K_APP)) openwith_add(s);
    line(s);
    sel_item(s, "Cut", DM_CUT);
    sel_item(s, "Copy", DM_COPY);
    actions_add(s, true);
    line(s);
    thunar_actions_add(s);
    line(s);
    sel_item(s, "Delete", DM_DELETE);
    if (s->n > 1 && file_properties_ok()) sel_item(s, "Rename in Thunar…", DM_BULK);
    else sel_item(s, "Rename", DM_RENAME);
  }
  if (file_properties_ok()) { /* como Windows: al final */
    line(s);
    sel_item(s, "Properties", DM_PROPS);
  }
  MItem *m = s->m;
  s->m = NULL; /* los renglones son del menu */
  menu_show_at(&t->surf, x, y, m, s->nm, menu_pick, s, sel_free);
}

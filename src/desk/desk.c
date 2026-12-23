/* desk/desk.c: escritorio: arranque, vigilar la carpeta, crear carpeta o archivo y ordenes "desk ..." */
#include "desk/desk.h"

struct DeskState D;
struct RenameState rename_st;

char *item_path(Item *t) { return t->file ? path_join(D.dir, t->file) : NULL; }
void desk_command(const char *what) {
  if (!strncmp(what, "sort-", 5)) {
    static const char *const by[] = {"name", "size", "type", "date"};
    for (int i = 0; i < 4; i++) if (!strcmp(what + 5, by[i])) desk_sort(i);
    return;
  }
  if (!strcmp(what, "paste")) { clip_paste_files(D.dir); return; }
  bool folder = !strcmp(what, "new-folder");
  if (!folder && strcmp(what, "new-text")) return;
  char name[96], *p = NULL;
  for (int i = 1; i < 1000; i++) {
    if (folder) snprintf(name, sizeof name, i == 1 ? "New folder" : "New folder (%d)", i);
    else snprintf(name, sizeof name, i == 1 ? "New Text Document.txt" : "New Text Document (%d).txt", i);
    free(p);
    p = path_join(D.dir, name);
    if (access(p, F_OK)) break;
  }
  int ok = folder ? mkdir(p, 0755) : (close(open(p, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644)), 0);
  UndoOp *u = undo_new(U_COPY);
  undo_pair(u, folder ? "/" : "", p);
  undo_done(u);
  free(p);
  if (ok < 0) return;
  rescan();
  Item *t = item_find(name);
  if (t && t->surf.s) { select_only(t); rename_start(t); }
}
void desk_screen(void) { if (D.dir) { if (D.scanned) grid_layout(); else rescan(); } }
void desk_reload(void) { if (D.dir) rescan(); }
void desk_redraw(void) { for (int i = 0; i < D.n; i++) if (D.it[i]->surf.s) surf_dirty(&D.it[i]->surf); }
void desk_output_gone(Output *o) {
  if (D.out != o) return;
  if (rename_st.it) rename_end();
  band_end();
  for (int i = 0; i < D.n; i++) item_hide(D.it[i]);
  D.out = NULL;
}
void desk_init(void) {
  /* carpeta Escritorio de user-dirs.dirs (traducida si el sistema esta en otro idioma) */
  char *ud = path_join(G.cfg, "../user-dirs.dirs"), *s = read_file(ud, NULL), *v = s ? strstr(s, "XDG_DESKTOP_DIR=\"") : NULL;
  free(ud);
  if (v) {
    v += 17;
    v[strcspn(v, "\"")] = 0;
    D.dir = !strncmp(v, "$HOME/", 6) ? path_join(G.home, v + 6) : *v == '/' ? strdup(v) : NULL;
  }
  free(s);
  if (!D.dir || !strcmp(D.dir, G.home)) { free(D.dir); D.dir = path_join(G.home, "Desktop"); }
  mkdirs(D.dir);
  char *data = xdg_dir("XDG_DATA_HOME", ".local/share");
  D.trash = path_join(data, "Trash/files");
  free(data);
  mkdirs(D.trash);
  char *db = path_join(G.cfg, "desktop-icons");
  D.db = read_file(db, NULL);
  free(db);
  const char *lc = getenv("LC_ALL");
  if (!lc || !*lc) lc = getenv("LC_MESSAGES");
  if (!lc || !*lc) lc = getenv("LANG");
  if (lc && *lc && strcmp(lc, "C") && strcmp(lc, "POSIX")) {
    snprintf(D.lang, sizeof D.lang, "%s", lc);
    D.lang[strcspn(D.lang, ".@")] = 0;
    snprintf(D.lang2, sizeof D.lang2, "%.*s", (int)strcspn(D.lang, "_"), D.lang);
    if (!strcmp(D.lang, D.lang2)) D.lang2[0] = 0;
  }
  uint32_t m = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB;
  sd_event_add_inotify(G.ev, NULL, D.dir, m, on_dir, NULL);
  sd_event_add_inotify(G.ev, NULL, D.trash, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO, on_dir, NULL);
}

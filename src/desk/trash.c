/* desk/trash.c: mandar a la Papelera, vaciarla y saber si esta llena */
#include "desk/desk.h"

void trash_check(void) {
  DIR *d = opendir(D.trash);
  struct dirent *e;
  bool full = false;
  while (d && !full && (e = readdir(d))) full = strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
  if (d) closedir(d);
  D.trash_full = full;
}
static bool trash_busy;
static void trash_done(int status, void *data) {
  trash_busy = false;
  if (status) notify_local("Files", "dialog-error", "Some items could not be moved to the Recycle Bin", "Check the selected files and permissions.");
  undo_done(data);
}
void trash_selected(void) {
  if (trash_busy) return;
  const char **v = calloc(D.n + 4, sizeof *v);
  if (!v) return;
  char *own[D.n + 1];
  UndoOp *u = undo_new(U_TRASH);
  v[0] = "gio"; v[1] = "trash"; v[2] = "--";
  int n = 0;
  for (int i = 0; i < D.n; i++) {
    Item *t = D.it[i];
    if (!t->sel || !t->file) continue;
    char *path = item_path(t), id[64];
    struct stat st;
    if (!path || lstat(path, &st)) { free(path); continue; }
    snprintf(id, sizeof id, "%llu-%llu", (unsigned long long)st.st_dev, (unsigned long long)st.st_ino);
    undo_pair(u, path, id);
    v[3 + n] = own[n] = path; n++;
  }
  pid_t pid = n ? spawn(v, -1) : 0;
  if (pid > 0) { trash_busy = true; wait_child(pid, trash_done, u); }
  else if (n) trash_done(-1, u);
  else undo_done(u);
  while (n) free(own[--n]);
  free(v);
}
void emptied(int status, void *data) {
  if (status) notify_local("Files", "dialog-error", "Could not empty the Recycle Bin", "Check file permissions.");
}

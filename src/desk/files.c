/* desk/files.c: abrir, copiar y cortar los iconos seleccionados */
#include "desk/desk.h"

void run_files(const char *arg) {
  char *f = path_join(G.cfg, "files");
  const char *v[] = {f, arg, NULL};
  spawn(v, -1);
  free(f);
}
/* Ctrl+C / Ctrl+X: los seleccionados al portapapeles, para pegarlos en cualquier gestor de archivos o en otra carpeta */
void copy_selected(bool cut) {
  char **v = calloc(D.n + 1, sizeof *v);
  int k = 0;
  for (int i = 0; i < D.n; i++) if (D.it[i]->sel && D.it[i]->file) v[k++] = item_path(D.it[i]);
  clip_files(v, k, cut);
  for (int i = 0; i < k; i++) free(v[i]);
  free(v);
}
void cut_sel(void) {
  int a = MIN(rename_st.a, rename_st.b), b = MAX(rename_st.a, rename_st.b);
  memmove(rename_st.s + a, rename_st.s + b, strlen(rename_st.s + b) + 1);
  rename_st.cur = rename_st.a = rename_st.b = a;
}

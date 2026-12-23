/* launcher/app_actions.c: acciones de una app al hacer clic derecho en Inicio */
#include "launcher/launcher.h"

/* acciones del .desktop: Actions=a;b; y sus [Desktop Action a] con Name y Exec */
void pop_free_actions(void) {
  for (int i = 0; i < L.pop_nact; i++) { free(L.pop_name[i]); free(L.pop_exec[i]); }
  L.pop_nact = 0;
}
void load_actions(App *a) {
  pop_free_actions();
  FILE *f = a->path ? fopen(a->path, "re") : NULL;
  if (!f) return;
  const char *lc = getenv("LC_MESSAGES");
  if (!lc || !*lc) lc = getenv("LANG");
  char lk[16] = "";
  if (lc && strlen(lc) >= 2) snprintf(lk, sizeof lk, "Name[%.2s]", lc);
  char line[1024], *list = NULL, *name = NULL, *lname = NULL, *exec = NULL;
  bool entry = false, act = false;
  for (;;) {
    bool eof = !fgets(line, sizeof line, f);
    line[strcspn(line, "\r\n")] = 0;
    if (eof || line[0] == '[') {
      if (act && (lname || name) && exec && L.pop_nact < 8) { /* cierra la accion anterior */
        L.pop_name[L.pop_nact] = strdup(lname ? lname : name); L.pop_exec[L.pop_nact++] = exec; exec = NULL;
      }
      free(name); free(lname); free(exec); name = lname = exec = NULL;
      if (eof) break;
      entry = !strcmp(line, "[Desktop Entry]");
      act = false;
      if (!strncmp(line, "[Desktop Action ", 16) && list) { /* solo las que estan en Actions=, en su orden no importa */
        char id[256];
        snprintf(id, sizeof id, ";%.*s;", (int)(strlen(line) - 17), line + 16);
        act = strstr(list, id) != NULL;
      }
      continue;
    }
    char *eq = strchr(line, '=');
    if (!eq) continue;
    *eq = 0;
    char *v = eq + 1;
    if (entry && !strcmp(line, "Actions")) { free(list); list = malloc(strlen(v) + 3); sprintf(list, ";%s;", v); }
    else if (act && !strcmp(line, "Name")) { free(name); name = strdup(v); }
    else if (act && lk[0] && !strcmp(line, lk)) { free(lname); lname = strdup(v); }
    else if (act && !strcmp(line, "Exec")) { free(exec); exec = strdup(v); }
  }
  free(list);
  fclose(f);
}

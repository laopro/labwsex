/* desk/desk_menu.c: menu de clic derecho del escritorio vacio (lee menu.xml) */
#include "desk/desk.h"

int item_top_offset(void) { return S.bar_top ? BAR_H : 0; } /* el fondo cubre la barra; los iconos no */
/* clic derecho en el escritorio: el menu de labwc (menu.xml), dibujado aqui porque el escritorio ahora recibe los clics */
typedef struct { char **cmd; int n; } DMenu;
static char *xml_attr(const char *tag, const char *end, const char *name) {
  char pat[32];
  snprintf(pat, sizeof pat, "%s=\"", name);
  const char *p = strstr(tag, pat);
  if (!p || p > end) return NULL;
  p += strlen(pat);
  const char *q = strchr(p, '"');
  if (!q || q > end) return NULL;
  char *out = malloc(q - p + 1), *o = out;
  while (p < q) { /* entidades XML */
    static const char *const ent[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}};
    int k = 0;
    for (; k < 5; k++) if (!strncmp(p, ent[k][0], strlen(ent[k][0]))) { *o++ = ent[k][1][0]; p += strlen(ent[k][0]); break; }
    if (k == 5) *o++ = *p++;
  }
  *o = 0;
  return out;
}
static void desk_menu_free(void *d) {
  DMenu *m = d;
  for (int i = 0; i < m->n; i++) free(m->cmd[i]);
  free(m->cmd); free(m);
}
#define DM_PASTE 10000
static void desk_menu_pick(int id, void *d) {
  DMenu *m = d;
  if (id == DM_PASTE) { clip_paste_files(D.dir); return; }
  if (id <= 0 || id > m->n || !m->cmd[id - 1]) return;
  const char *c = m->cmd[id - 1], *k = strstr(c, "/labwc-msg ");
  if (k && !strpbrk(k, "\"'$;&|<>`")) shell_command(k + 11); /* orden para la barra misma: sin abrir procesos */
  else spawn_sh(c);
}
void desk_menu(int x, int y) {
  char *p = path_join(G.cfg, "menu.xml"), *xml = read_file(p, NULL);
  free(p);
  char *r = xml ? strstr(xml, "id=\"root-menu\"") : NULL;
  if (!r) { free(xml); return; }
  r = strchr(r, '>');
  MItem *it = NULL;
  int n = 0, depth = 0;
  DMenu *m = calloc(1, sizeof *m);
  char *label = NULL;
  bool paste = false;
  for (char *t = r ? strchr(r + 1, '<') : NULL; t && depth >= 0; t = strchr(t + 1, '<')) {
    char *e = strchr(t, '>');
    if (!e) break;
    bool self = e[-1] == '/';
    it = realloc(it, (n + 1) * sizeof *it);
    if (!strncmp(t, "</menu", 6)) depth--;
    else if (!strncmp(t, "<menu", 5) && !self) {
      char *l = xml_attr(t, e, "label");
      it[n++] = (MItem){l ? l : strdup(""), 0, true, .indent = depth, .submenu = true};
      depth++;
    } else if (!strncmp(t, "<separator", 10)) {
      it[n++] = (MItem){strdup(""), 0, false, true};
      if (!depth && !paste) { /* como Windows: Pegar despues de lo primero del menu */
        paste = true;
        it = realloc(it, (n + 2) * sizeof *it);
        it[n++] = (MItem){strdup("Paste"), DM_PASTE, clip_has_files()};
        it[n++] = (MItem){strdup(""), 0, false, true};
      }
    }
    else if (!strncmp(t, "<item", 5)) { free(label); label = xml_attr(t, e, "label"); }
    else if (!strncmp(t, "<action", 7) && label) {
      char *nm = xml_attr(t, e, "name"), *cmd = nm && !strcmp(nm, "Execute") ? xml_attr(t, e, "command") : NULL;
      free(nm);
      if (cmd) {
        m->cmd = realloc(m->cmd, (m->n + 1) * sizeof *m->cmd);
        m->cmd[m->n++] = cmd;
        it[n++] = (MItem){label, m->n, true, false, false, false, false, depth};
        label = NULL;
      }
    }
  }
  free(label); free(xml);
  if (!n) { free(it); desk_menu_free(m); return; }
  menu_show_at(&D.out->wall, x, y, it, n, desk_menu_pick, m, desk_menu_free);
}

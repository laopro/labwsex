/* pane/notifications.c: panel de avisos y No molestar */
#include "pane/pane.h"

static char *rt_file(const char *n) { return path_join(G.rt, n); }
static long notif_mark(void) {
  char *p = rt_file("labwc-notif-cleared"), *s = read_file(p, NULL);
  long v = s ? atol(s) : 0;
  free(p); free(s);
  return v;
}
static bool dnd_on(void) {
  char *p = rt_file("labwc-dnd");
  bool on = !access(p, F_OK);
  free(p);
  return on;
}
/* para el menu del clic derecho del icono de avisos */
bool notif_dnd(void) { return dnd_on(); }
void notif_dnd_toggle(void) {
  char *p = rt_file("labwc-dnd");
  if (dnd_on()) unlink(p);
  else { int fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd >= 0) close(fd); }
  free(p);
  bar_dirty_all();
}
void notif_clear_all(void) {
  NoteView v[20];
  int n = notify_history(v, 20);
  long top = notif_mark();
  for (int i = 0; i < n; i++) top = MAX(top, (long)v[i].id);
  char *p = rt_file("labwc-notif-cleared");
  FILE *f = fopen(p, "we");
  if (f) { fprintf(f, "%ld", top); fclose(f); }
  free(p);
  bar_dirty_all();
}
int wifi_set_done(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (P.open && P.kind == PANE_NET) { wifi_query(true); pane_rebuild(); }
  return 0;
}

/* Centro de actividades: avisos y No molestar, de alto completo como Windows 10 */
void notif_rows(void) {
  Row *title = row_add(R_TITLE, 2, "Notifications", NULL);
  row_add(R_TOGGLE, 1, "Do not disturb", NULL)->on = dnd_on();
  row_add(R_SEP, 0, NULL, NULL);
  NoteView v[20];
  int n = notify_history(v, 20), shown = 0;
  long mark = notif_mark(), top = mark;
  for (int i = 0; i < n; i++) {
    if ((long)v[i].id <= mark) continue;
    top = MAX(top, (long)v[i].id);
    const char *app = v[i].app && strcmp(v[i].app, "notify-send") ? v[i].app : "";
    char sub[160];
    snprintf(sub, sizeof sub, "%s%s%s", app, *app && v[i].body && *v[i].body ? " · " : "", v[i].body ? v[i].body : "");
    for (char *c = sub; *c; c++) if (*c == '\n') *c = ' ';
    Row *r = row_add(R_ITEM, 100 + i, v[i].summary, sub); /* sin icono: el Centro de actividades va solo con texto */
    snprintf(r->data, sizeof r->data, "%s", v[i].icon && v[i].icon[0] == '/' ? v[i].icon : v[i].entry ? v[i].entry : "");
    r->busy = v[i].icon && v[i].icon[0] == '/'; /* data es un archivo, no una app */
    shown++;
  }
  if (!shown) row_add(R_TEXT, 0, "No new notifications", NULL);
  else { snprintf(title->sub, sizeof title->sub, "Clear all"); title->val = (int)top; }
}
void notif_act(Row *r, int part) {
  if (r->id == 1) {
    char *p = rt_file("labwc-dnd");
    if (dnd_on()) unlink(p);
    else { int fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd >= 0) close(fd); }
    free(p);
    pane_rebuild();
  } else if (r->id == 2) {
    if (!part || !r->sub[0]) return;
    char *p = rt_file("labwc-notif-cleared");
    FILE *f = fopen(p, "we");
    if (f) { fprintf(f, "%d", r->val); fclose(f); }
    free(p);
    pane_rebuild();
  } else if (r->id >= 100 && r->data[0]) {
    if (r->busy) { const char *a[] = {"xdg-open", r->data, NULL}; pane_run(a); }
    else { const char *a[] = {"gtk-launch", r->data, NULL}; pane_run(a); }
    pane_close();
  }
}

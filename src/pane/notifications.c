/* pane/notifications.c: panel de avisos y No molestar */
#include "pane/pane.h"

/* para el menu del clic derecho del icono de avisos */
bool notif_dnd(void) {
  char *p = path_join(G.rt, "labwc-dnd");
  bool on = !access(p, F_OK);
  free(p);
  return on;
}
void notif_dnd_toggle(void) {
  char *p = path_join(G.rt, "labwc-dnd");
  if (notif_dnd()) unlink(p);
  else save_text(p, "");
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
  row_add(R_TOGGLE, 1, "Do not disturb", NULL)->on = notif_dnd();
  row_add(R_SEP, 0, NULL, NULL);
  NoteView v[20];
  int n = notify_history(v, 20);
  for (int i = 0; i < n; i++) {
    const char *app = v[i].app && strcmp(v[i].app, "notify-send") ? v[i].app : "";
    char sub[160];
    snprintf(sub, sizeof sub, "%s%s%s", app, *app && v[i].body && *v[i].body ? " · " : "", v[i].body ? v[i].body : "");
    for (char *c = sub; *c; c++) if (*c == '\n') *c = ' ';
    Row *r = row_add(R_ITEM, 100 + i, v[i].summary, sub); /* sin icono: el Centro de actividades va solo con texto */
    snprintf(r->data, sizeof r->data, "%s", v[i].icon && v[i].icon[0] == '/' ? v[i].icon : v[i].entry ? v[i].entry : "");
    r->busy = v[i].icon && v[i].icon[0] == '/'; /* data es un archivo, no una app */
  }
  if (!n) row_add(R_TEXT, 0, "No new notifications", NULL);
  else snprintf(title->sub, sizeof title->sub, "Clear all");
}
void notif_act(Row *r, int part) {
  if (r->id == 1) {
    notif_dnd_toggle();
    pane_rebuild();
  } else if (r->id == 2) {
    if (!part || !r->sub[0]) return;
    notify_clear();
    pane_rebuild();
  } else if (r->id >= 100 && r->data[0]) {
    const char *a[] = {r->busy ? "xdg-open" : "gtk-launch", r->data, NULL};
    pane_run(a);
    pane_close();
  }
}

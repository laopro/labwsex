/* notify/local.c: avisos de la propia barra (notify_local, notify_urgent) */
#include "notify/notify.h"

static Note *note_new(const char *app, const char *icon, const char *summary, const char *body, int value) {
  Note *n = calloc(1, sizeof *n);
  n->value = value;
  n->app = strdup(app); n->icon = strdup(icon); n->summary = strdup(summary); n->body = strdup(body ? body : "");
  return n;
}
void notify_urgent(const char *icon, const char *summary, const char *body) { /* bateria: sale aunque este "No molestar" */
  Note *n = note_new("Power", icon, summary, body, -1);
  popup_show(n, 0, -1, 1);
  history_add(n);
}
void notify_local(const char *icon, const char *summary, const char *body) {
  Note *n = note_new(!strcmp(icon, "bluetooth") ? "Bluetooth" : "Files", icon, summary, body, -1);
  bool quiet = dnd_active() || app_muted(n->app);
  if (quiet) n->id = next_id++;
  else popup_show(n, 0, -1, 1);
  history_add(n);
  if (quiet) note_free(n);
}

/* volumen y brillo (teclas): el mismo indicador que mandaba notify-send, sin abrir procesos ni pasar por D-Bus */
void notify_osd(const char *icon, const char *summary, int value) {
  Note *n = note_new("osd", icon, summary, NULL, value);
  n->osd = true;
  n->sync = strdup("osd");
  popup_show(n, 0, -1, 1);
}

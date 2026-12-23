/* notify/local.c: avisos de la propia barra (notify_local, notify_urgent) */
#include "notify/notify.h"

/* avisos propios (automontaje) sin pasar por D-Bus */
void notify_urgent(const char *icon, const char *summary, const char *body) { /* bateria: sale aunque este "No molestar" */
  Note *n = calloc(1, sizeof *n);
  n->value = -1;
  n->app = strdup("Power"); n->icon = strdup(icon); n->summary = strdup(summary); n->body = strdup(body ? body : "");
  popup_show(n, 0, -1, 1);
  history_add(n);
}
void notify_local(const char *icon, const char *summary, const char *body) {
  Note *n = calloc(1, sizeof *n);
  n->value = -1;
  n->app = strdup(!strcmp(icon, "bluetooth") ? "Bluetooth" : "Files"); n->icon = strdup(icon); n->summary = strdup(summary); n->body = strdup(body ? body : "");
  if (dnd_active() || app_muted(n->app)) {
    n->id = next_id++;
    history_add(n);
    note_free(n);
    return;
  }
  popup_show(n, 0, -1, 1);
  history_add(n);
}

/* volumen y brillo (teclas): el mismo indicador que mandaba notify-send, sin abrir procesos ni pasar por D-Bus */
void notify_osd(const char *icon, const char *summary, int value) {
  Note *n = calloc(1, sizeof *n);
  n->value = value;
  n->app = strdup("osd"); n->icon = strdup(icon); n->summary = strdup(summary); n->body = strdup("");
  n->osd = true;
  n->sync = strdup("osd");
  popup_show(n, 0, -1, 1);
}

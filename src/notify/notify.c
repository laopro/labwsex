/* notify/notify.c: arranque de los avisos y ajustes que los cambian */
#include "notify/notify.h"

Note *notes; /* visibles, el mas nuevo primero */
uint32_t next_id = 1;
uint32_t note_id(uint32_t replaces) { /* el que pide la app, sin que luego se le de el mismo a otro aviso */
  if (!replaces) return next_id++;
  if (replaces >= next_id && replaces < INT32_MAX) next_id = replaces + 1;
  return replaces;
}
void notify_settings_changed(void) {
  history_trim(S.notif_history);
  if (popup_stack.s) surf_destroy(&popup_stack); /* se vuelve a crear en el nuevo lugar */
  popups_relayout();
}

void notify_init(void) {
  surf_init(&popup_stack);
  surf_init(&osd);
  history_load();
  history_trim(S.notif_history);
  sd_bus_add_object_vtable(G.user, NULL, "/org/freedesktop/Notifications", "org.freedesktop.Notifications", NOTIF_VT, NULL);
  take_name(NULL, 0, NULL);
}

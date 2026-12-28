/* system/lid.c: que hacer al cerrar la tapa, si se eligio algo distinto de suspender (de eso ya se encarga systemd-logind) */
#include "system/system.h"

/* Mientras fd este abierto, logind no hace nada con la tapa. Si la barra se cae se cierra solo y vuelve a suspender el */
static int fd = -1;
static void act(void) {
  const char *a = on_battery() ? S.lid_bat : S.lid_plug;
  if (fd >= 0 && lid_shut() && strcmp(a, "nothing")) power_do(a); /* con otra pantalla conectada lid_shut es falso: se sigue usando */
}
static int still_shut(sd_event_source *s, uint64_t t, void *u) { sd_event_source_unref(s); act(); return 0; }
void lid_changed(void) { act(); } /* se cerro, o cambio el cargador con ella cerrada */
/* algo la desperto con la tapa cerrada (el cargador, un raton): que no se quede prendida en la mochila. Con margen, por si se esta abriendo */
void lid_awake(void) { if (fd >= 0) timer_after(20000, still_shut, NULL); }
void lid_reload(void) {
  bool own = strcmp(S.lid_bat, "suspend") || strcmp(S.lid_plug, "suspend");
  if (own && fd < 0) fd = logind_inhibit("handle-lid-switch", "Do what was chosen in Settings when the lid closes", "block");
  else if (!own && fd >= 0) { close(fd); fd = -1; }
}

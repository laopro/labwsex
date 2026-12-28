/* system/sleep.c: bloquear antes de dormir y al pedirlo logind */
#include "system/system.h"

static int sleep_fd = -1; /* mientras este abierto, logind espera para dormir */
static sd_event_source *sleep_timeout;
static bool sleeping;

/* ---------- inactividad: bloquear a los 10 min, suspender a los 30 ----------
 * Los videos lo impiden (idle-inhibit, org.freedesktop.ScreenSaver o un reproductor MPRIS sonando). Antes de suspender se bloquea siempre. */
void take_inhibitor(void) {
  if (sleep_fd < 0) sleep_fd = logind_inhibit("sleep", "Lock the screen before sleep", "delay");
}
static void release_inhibitor(void) {
  sleep_timeout = sd_event_source_disable_unref(sleep_timeout);
  if (sleep_fd >= 0) close(sleep_fd);
  sleep_fd = -1;
}
/* Se duerme bloqueado y con las pantallas apagadas; al despertar se prenden con la hora de ahora ya dibujada. Encendidas, se
 * veria la de antes de dormir: systemd congela la sesion hasta unos 0.3 s despues de que la pantalla vuelve.
 * Bloquear sin dormir (Win+L) no suelta la espera: hace falta para la siguiente suspension. */
void screens_dark(void) { if (sleeping) release_inhibitor(); }
void lock_locked(void) { if (sleeping) screens_power(false); }
static int lock_timeout(sd_event_source *s, uint64_t t, void *u) {
  release_inhibitor();
  return 0;
}
int prepare_sleep(sd_bus_message *m, void *u, sd_bus_error *e) {
  int start = 0;
  sd_bus_message_read(m, "b", &start);
  sleeping = start;
  if (!start) {
    sleep_timeout = sd_event_source_disable_unref(sleep_timeout);
    lock_resumed();
    idle_reload(); /* prende las pantallas y cuenta la inactividad desde cero */
    lid_awake();
    take_inhibitor(); /* al final: espera la respuesta de logind */
    return 0;
  }
  lock_sleep(); /* bloqueado (lock_locked) se apagan las pantallas, y apagadas (screens_dark) se suelta la espera */
  if (sleep_fd >= 0 && !sleep_timeout) sleep_timeout = timer_after(3000, lock_timeout, NULL);
  return 0;
}
int lock_signal(sd_bus_message *m, void *u, sd_bus_error *e) {
  lock_now();
  return 0;
}

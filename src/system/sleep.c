/* system/sleep.c: bloquear antes de dormir y al pedirlo logind */
#include "system/system.h"

static void locked(int st, void *u);
static void release_inhibitor(void);

/* ---------- inactividad: bloquear a los 10 min, suspender a los 30 ----------
 * Los videos lo impiden (idle-inhibit, org.freedesktop.ScreenSaver o un reproductor MPRIS sonando). Antes de suspender se bloquea siempre. */
/* la pantalla de bloqueo es propia (screen/lock.c); si labwc no la permite, el script "lock" arma swaylock */
static pid_t lock_spawn(void) {
  char *p = path_join(G.cfg, "lock");
  const char *v[] = {p, "swaylock", NULL};
  pid_t r = spawn(v, -1);
  free(p);
  return r;
}
void lock_with_sleep_hold(void) { lock_now(); }
void lock_fallback(void) {
  if (!proc_running("swaylock")) wait_child(lock_spawn(), locked, NULL);
}
void lock_locked(void) { release_inhibitor(); }
void take_inhibitor(void) {
  if (sleep_fd >= 0 || !G.sys) return;
  sd_bus_message *r = NULL;
  int fd;
  if (sd_bus_call_method(G.sys, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "Inhibit", NULL, &r, "ssss",
                         "sleep", "labwc", "Lock the screen before sleep", "delay") >= 0 &&
      sd_bus_message_read(r, "h", &fd) > 0)
    sleep_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);
  sd_bus_message_unref(r);
}
static void release_inhibitor(void) {
  sleep_timeout = sd_event_source_disable_unref(sleep_timeout);
  if (sleep_fd >= 0) close(sleep_fd);
  sleep_fd = -1;
}
static void locked(int st, void *u) { release_inhibitor(); } /* swaylock -f sale cuando ya bloqueo */
static int lock_timeout(sd_event_source *s, uint64_t t, void *u) {
  release_inhibitor();
  return 0;
}
int prepare_sleep(sd_bus_message *m, void *u, sd_bus_error *e) {
  int start = 0;
  sd_bus_message_read(m, "b", &start);
  if (!start) {
    sleep_timeout = sd_event_source_disable_unref(sleep_timeout);
    take_inhibitor();
    lock_resumed();
    return 0;
  }
  if (proc_running("swaylock")) { release_inhibitor(); return 0; }
  lock_now(); /* suelta la espera al verse bloqueado (lock_locked) */
  if (sleep_fd >= 0 && !sleep_timeout) sleep_timeout = timer_after(3000, lock_timeout, NULL);
  return 0;
}
int lock_signal(sd_bus_message *m, void *u, sd_bus_error *e) {
  lock_with_sleep_hold();
  return 0;
}

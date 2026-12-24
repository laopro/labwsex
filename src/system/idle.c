/* system/idle.c: inactividad: oscurecer, apagar pantallas, bloquear y suspender */
#include "system/system.h"

/* oscurecer antes de lo demas, como Windows 10: brillo al 30 % y se devuelve al tocar algo */
static char dim_dev[64];
static long dim_was; /* 0: no esta oscurecida */
static void undim(void) {
  if (dim_was) backlight_set(dim_dev, dim_was);
  dim_was = 0;
}
static void dim(void) {
  long max, cur = dim_was ? 0 : backlight_get(dim_dev, sizeof dim_dev, &max);
  if (cur <= 1) return; /* sin pantalla de laptop o ya al minimo */
  dim_was = cur;
  backlight_set(dim_dev, MAX(1, cur * 3 / 10));
}
static void screens_out(void) { screens_power(false); }
static void screens_back(void) { screens_power(true); }
static void suspend(void) { power_do("suspend"); }

/* cada cosa con su tiempo. media: espera mientras algo se reproduce, y lo vuelve a mirar cada minuto */
static struct { void (*go)(void), (*back)(void); bool media; struct ext_idle_notification_v1 *n; sd_event_source *again; } W[] = {
    {dim, undim, true}, {lock_now, NULL, true}, {screens_out, screens_back, false}, {suspend, NULL, true}};
enum { W_DIM, W_LOCK, W_SCREEN, W_SLEEP, NW };
static void reached(void *d, struct ext_idle_notification_v1 *n);
static int look_again(sd_event_source *s, uint64_t t, void *u) {
  int i = (int)(intptr_t)u;
  W[i].again = sd_event_source_unref(s);
  reached(u, NULL);
  return 0;
}
static void reached(void *d, struct ext_idle_notification_v1 *n) {
  int i = (int)(intptr_t)d;
  if (W[i].again) return;
  if (W[i].media && media_playing()) W[i].again = timer_after(60000, look_again, d);
  else W[i].go();
}
static void resumed(void *d, struct ext_idle_notification_v1 *n) {
  int i = (int)(intptr_t)d;
  W[i].again = sd_event_source_disable_unref(W[i].again);
  if (W[i].back) W[i].back();
}
static const struct ext_idle_notification_v1_listener EV = {reached, resumed};
static void watch(int i, int ms) { /* 0: nunca */
  if (W[i].n) ext_idle_notification_v1_destroy(W[i].n);
  W[i].n = NULL;
  resumed((void *)(intptr_t)i, NULL);
  if (ms <= 0 || !G.idle || !G.seat) return;
  W[i].n = ext_idle_notifier_v1_get_idle_notification(G.idle, ms, G.seat);
  ext_idle_notification_v1_add_listener(W[i].n, &EV, (void *)(intptr_t)i);
}
static int min_nz(int a, int b) { return a && b ? MIN(a, b) : MAX(a, b); }
void idle_reload(void) { /* minutos de ajustes; con bateria, antes (como Windows) */
  int sus = on_battery() ? S.suspend_min_bat : S.suspend_min, scr = on_battery() ? S.screen_min_bat : S.screen_min;
  int first = min_nz(min_nz(S.lock_min, sus), scr);
  watch(W_DIM, S.dim_idle && first ? first * 60000 - 30000 : 0);
  watch(W_LOCK, S.lock_min * 60000);
  watch(W_SCREEN, scr * 60000);
  watch(W_SLEEP, sus * 60000);
}
void idle_init(void) {
  idle_reload();
  screensaver_init();
  if (!G.sys) return;
  take_inhibitor();
  take_power_key();
  sd_bus_match_signal(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "PrepareForSleep",
                      prepare_sleep, NULL);
  /* "loginctl lock-session" */
  sd_bus_message *r = NULL;
  const char *path = NULL, *sid = getenv("XDG_SESSION_ID");
  int ok = sid ? sd_bus_call_method(G.sys, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "GetSession", NULL,
                                    &r, "s", sid)
               : sd_bus_call_method(G.sys, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "GetSessionByPID",
                                    NULL, &r, "u", (uint32_t)getpid());
  if (ok >= 0 && sd_bus_message_read(r, "o", &path) > 0)
    sd_bus_match_signal(G.sys, NULL, "org.freedesktop.login1", path, "org.freedesktop.login1.Session", "Lock", lock_signal, NULL);
  sd_bus_message_unref(r);
}

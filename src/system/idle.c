/* system/idle.c: inactividad: oscurecer, apagar pantallas, bloquear y suspender */
#include "system/system.h"

/* tiempo cumplido mientras algo se reproduce: no bloquear y volver a mirar cada minuto */
static sd_event_source *recheck[2];
static void idle_act(int which) {
  if (which) power_do("suspend");
  else lock_with_sleep_hold();
}
static int idle_recheck(sd_event_source *s, uint64_t t, void *u) {
  int which = (int)(intptr_t)u;
  sd_event_source_unref(s);
  recheck[which] = NULL;
  if (media_playing()) recheck[which] = timer_after(60000, idle_recheck, u);
  else idle_act(which);
  return 0;
}
static void idled(void *d, struct ext_idle_notification_v1 *n) {
  int which = d != NULL;
  if (recheck[which]) return;
  if (media_playing()) recheck[which] = timer_after(60000, idle_recheck, d);
  else idle_act(which);
}
static void resumed(void *d, struct ext_idle_notification_v1 *n) {
  int which = d != NULL;
  if (recheck[which]) { sd_event_source_disable_unref(recheck[which]); recheck[which] = NULL; }
}
static const struct ext_idle_notification_v1_listener IDLE_EV = {idled, resumed};
/* oscurecer antes de bloquear, como Windows 10: brillo al 30 % y se devuelve al tocar algo */
static bool dimmed;
static void undim(void) {
  if (!dimmed) return;
  dimmed = false;
  const char *v[] = {"brightnessctl", "-q", "-r", NULL};
  spawn(v, -1);
}
static void dim_idled(void *d, struct ext_idle_notification_v1 *n) {
  if (dimmed || media_playing()) return;
  DIR *dir = opendir("/sys/class/backlight");
  struct dirent *e;
  long cur = -1;
  while (dir && (e = readdir(dir))) {
    if (e->d_name[0] == '.') continue;
    char p[300];
    snprintf(p, sizeof p, "/sys/class/backlight/%s/brightness", e->d_name);
    FILE *f = fopen(p, "re");
    if (f) { if (fscanf(f, "%ld", &cur) != 1) cur = -1; fclose(f); }
    break;
  }
  if (dir) closedir(dir);
  if (cur <= 1) return; /* sin pantalla de laptop o ya al minimo */
  char t[24];
  snprintf(t, sizeof t, "%ld", MAX(1, cur * 3 / 10));
  const char *v[] = {"brightnessctl", "-q", "-s", "set", t, NULL};
  if (spawn(v, -1) > 0) dimmed = true;
}
static void dim_resumed(void *d, struct ext_idle_notification_v1 *n) { undim(); }
static const struct ext_idle_notification_v1_listener DIM_EV = {dim_idled, dim_resumed};
static struct ext_idle_notification_v1 *idle_dim;
static struct ext_idle_notification_v1 *idle_lock, *idle_sleep, *idle_scr;
static void scr_idled(void *d, struct ext_idle_notification_v1 *n) { screens_power(false); }
static void scr_resumed(void *d, struct ext_idle_notification_v1 *n) { screens_power(true); }
static const struct ext_idle_notification_v1_listener SCR_EV = {scr_idled, scr_resumed};
static int min_nz(int a, int b) { return a && b ? MIN(a, b) : MAX(a, b); }
void idle_reload(void) { /* minutos de ajustes; 0 = nunca */
  if (idle_lock) ext_idle_notification_v1_destroy(idle_lock);
  if (idle_sleep) ext_idle_notification_v1_destroy(idle_sleep);
  if (idle_dim) ext_idle_notification_v1_destroy(idle_dim);
  if (idle_scr) ext_idle_notification_v1_destroy(idle_scr);
  idle_lock = idle_sleep = idle_dim = idle_scr = NULL;
  screens_power(true);
  resumed(NULL, NULL); resumed((void *)1, NULL);
  undim();
  if (!G.idle || !G.seat) return;
  int sus = G.on_bat ? S.suspend_min_bat : S.suspend_min, scr = G.on_bat ? S.screen_min_bat : S.screen_min; /* como Windows: con bateria, antes */
  int first = min_nz(min_nz(S.lock_min, sus), scr);
  if (S.dim_idle && first) {
    idle_dim = ext_idle_notifier_v1_get_idle_notification(G.idle, first * 60000 - 30000, G.seat);
    ext_idle_notification_v1_add_listener(idle_dim, &DIM_EV, NULL);
  }
  if (S.lock_min) {
    idle_lock = ext_idle_notifier_v1_get_idle_notification(G.idle, S.lock_min * 60000, G.seat);
    ext_idle_notification_v1_add_listener(idle_lock, &IDLE_EV, NULL);
  }
  if (scr) {
    idle_scr = ext_idle_notifier_v1_get_idle_notification(G.idle, scr * 60000, G.seat);
    ext_idle_notification_v1_add_listener(idle_scr, &SCR_EV, NULL);
  }
  if (sus) {
    idle_sleep = ext_idle_notifier_v1_get_idle_notification(G.idle, sus * 60000, G.seat);
    ext_idle_notification_v1_add_listener(idle_sleep, &IDLE_EV, (void *)1);
  }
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

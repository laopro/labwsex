/* system/idle.c: inactividad: oscurecer, apagar pantallas, bloquear y suspender */
#include "system/system.h"

/* oscurecer antes de lo demas, como Windows 10: brillo a la mitad, bajando en medio segundo, y vuelve de golpe al tocar algo.
 * El de antes se anota en ~/.config/labwc/dim: si la barra se reinicia oscurecida (o se apaga la compu), idle_init lo devuelve */
enum { DIM_STEPS = 16, DIM_MS = 500, DIM_BEFORE = 15000, LOCKED_MS = 60000 };
static struct { char dev[64]; long was, to; int step; sd_event_source *t; } dim_st; /* was 0: no esta oscurecida */
static void dim_forget(void) {
  char *p = path_join(G.cfg, "dim");
  unlink(p);
  free(p);
}
static void undim(void) {
  if (!dim_st.was) return;
  dim_st.t = sd_event_source_disable_unref(dim_st.t);
  backlight_set(dim_st.dev, dim_st.was);
  dim_st.was = 0;
  dim_forget();
}
static int dim_step(sd_event_source *s, uint64_t t, void *u) {
  dim_st.t = sd_event_source_unref(s);
  dim_st.step++;
  backlight_set(dim_st.dev, dim_st.was + (dim_st.to - dim_st.was) * dim_st.step / DIM_STEPS);
  if (dim_st.step < DIM_STEPS) dim_st.t = timer_after(DIM_MS / DIM_STEPS, dim_step, NULL);
  return 0;
}
static void dim(void) {
  long max, cur = dim_st.was ? 0 : backlight_get(dim_st.dev, sizeof dim_st.dev, &max);
  if (cur <= 1) return; /* sin pantalla de laptop o ya al minimo */
  char t[128];
  dim_st.was = cur;
  dim_st.to = cur / 2;
  dim_st.step = 0;
  snprintf(t, sizeof t, "%s %ld %ld\n", dim_st.dev, cur, dim_st.to);
  save_cfg("dim", t);
  dim_st.t = timer_after(0, dim_step, NULL);
}
static void dim_restore(void) {
  char *s = read_in(G.cfg, "dim"), dev[64], now_dev[64] = "";
  long was, to, max, now = s ? backlight_get(now_dev, sizeof now_dev, &max) : -1;
  if (s && sscanf(s, "%63s %ld %ld", dev, &was, &to) == 3 && !strcmp(dev, now_dev) && now >= to && now < was) backlight_set(dev, was);
  if (s) dim_forget();
  free(s);
}
static void screens_out(void) { screens_power(false); }
static void screens_back(void) { screens_power(true); }
static void suspend(void) { power_do("suspend"); }

/* cada cosa con su tiempo. wait: desde que nivel de media_playing se espera, y se vuelve a mirar cada minuto. La musica no deja
 * bloquear ni suspender; un video, ademas, tampoco apagar la pantalla */
static struct { void (*go)(void), (*back)(void); int wait, ms; struct ext_idle_notification_v1 *n; sd_event_source *again; } W[] = {
    {dim, undim, MEDIA_SOUND}, {lock_now, NULL, MEDIA_SOUND}, {screens_out, screens_back, MEDIA_VIDEO}, {suspend, NULL, MEDIA_SOUND}};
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
  if (media_playing(W[i].wait) >= W[i].wait) W[i].again = timer_after(60000, look_again, d);
  else W[i].go();
}
static void back(int i) {
  W[i].again = sd_event_source_disable_unref(W[i].again);
  if (W[i].back) W[i].back();
}
static void watch(int i, int ms);
static int min_nz(int a, int b) { return a && b ? MIN(a, b) : MAX(a, b); }
static int screen_ms(void) { /* bloqueada, al minuto: ahi no hay nada que ver (como Windows) */
  int ms = (on_battery() ? S.screen_min_bat : S.screen_min) * 60000;
  return lock_active() && S.screen_locked ? min_nz(ms, LOCKED_MS) : ms;
}
static void resumed(void *d, struct ext_idle_notification_v1 *n) {
  int i = (int)(intptr_t)d;
  back(i);
  if (i == W_SCREEN && W[i].ms != screen_ms()) watch(i, screen_ms()); /* se bloqueo con la pantalla ya apagada */
}
static const struct ext_idle_notification_v1_listener EV = {reached, resumed};
static void watch(int i, int ms) { /* 0: nunca */
  if (W[i].n) ext_idle_notification_v1_destroy(W[i].n);
  W[i].n = NULL;
  W[i].ms = ms;
  back(i);
  if (ms <= 0 || !G.idle || !G.seat) return;
  W[i].n = ext_idle_notifier_v1_get_idle_notification(G.idle, ms, G.seat);
  ext_idle_notification_v1_add_listener(W[i].n, &EV, (void *)(intptr_t)i);
}
void idle_lock_changed(void) { /* se bloqueo o se desbloqueo */
  if (!screens_off() && W[W_SCREEN].ms != screen_ms()) watch(W_SCREEN, screen_ms());
}
void idle_reload(void) { /* minutos de ajustes; con bateria, antes (como Windows) */
  int sus = (on_battery() ? S.suspend_min_bat : S.suspend_min) * 60000, lock = S.lock_min * 60000, scr = screen_ms();
  int first = min_nz(min_nz(lock, sus), scr);
  W[W_DIM].wait = first == scr ? MEDIA_VIDEO : MEDIA_SOUND; /* espera lo mismo que lo que anuncia */
  watch(W_DIM, S.dim_idle && first ? first - DIM_BEFORE : 0);
  watch(W_LOCK, lock);
  watch(W_SCREEN, scr);
  watch(W_SLEEP, sus);
}
void idle_init(void) {
  idle_reload();
  screensaver_init();
  if (!G.sys) return;
  dim_restore();
  lid_reload();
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

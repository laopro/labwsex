/* core/loop.c: bucle principal, reloj, soltar memoria tras 3 s quieto, y abortar si se traba */
#include "core/core.h"

int on_wayland(sd_event_source *s, int fd, uint32_t ev, void *u) {
  /* error de protocolo = fallo nuestro: salir con 1 para que el vigilante reabra; compositor cerrado = 0 */
  if ((ev & (EPOLLERR | EPOLLHUP)) || wl_display_dispatch(G.dpy) < 0) sd_event_exit(G.ev, wl_display_get_error(G.dpy) == EPROTO);
  return 0;
}
/* Tras 3 s sin dibujar nada se sueltan los buffers que labwc ya copio (lo que se ve queda en labwc):
 * la barra, los iconos y lo que este abierto no guardan dos copias de si mismos mientras no cambian. */
static sd_event_source *trim_t;
static uint64_t last_draw;
/* con los medidores encendidos la barra se repinta cada pocos segundos: conserva un buffer (asi solo dibuja el pedazo
 * que cambio) y no cuenta como actividad; si contara, esta limpieza no llegaria nunca */
static bool live_bar(Surf *f) { return f->out && f == &f->out->bar && bar_meters_running(); }
static int trim_fire(sd_event_source *s, uint64_t t, void *u) {
  uint64_t now;
  sd_event_now(G.ev, CLOCK_MONOTONIC, &now);
  if (now - last_draw < 3000000) { /* se dibujo hace poco: esperar */
    sd_event_source_set_time(s, last_draw + 3000000);
    sd_event_source_set_enabled(s, SD_EVENT_ONESHOT);
    return 0;
  }
  sd_event_source_unref(s);
  trim_t = NULL;
  Surf *f;
  wl_list_for_each(f, &G.surfs, link) if (!f->dirty)
    for (int i = live_bar(f); i < 2; i++) if (f->buf[i].b && !f->buf[i].busy) buf_free(&f->buf[i]);
  lock_trim();
  malloc_trim(0);
  return 0;
}
/* Si una sola vuelta del bucle gasta 3 s de CPU, la barra esta trabada: abortar, y el vigilante la reabre. El reloj solo
 * avanza con CPU gastada por la barra, asi que en reposo no la despierta. */
static volatile sig_atomic_t turns;
static void on_stuck(int sig) {
  static sig_atomic_t seen = -1;
  if (turns == seen) { signal(SIGABRT, SIG_DFL); abort(); }
  seen = turns;
}
void stuck_init(void) {
  struct sigaction sa = {.sa_handler = on_stuck, .sa_flags = SA_RESTART};
  struct itimerval it = {{3, 0}, {3, 0}};
  sigaction(SIGVTALRM, &sa, NULL);
  setitimer(ITIMER_VIRTUAL, &it, NULL);
}
static void on_wait(int sig) { signal(SIGABRT, SIG_DFL); abort(); }
/* el bucle de sd-event, con un limite por vuelta: 20 s esperando algo (un disco de red, un programa) tambien es estar
 * trabada. La alarma solo existe mientras se trabaja; en reposo no hay nada armado. */
int main_loop(void) {
  int r, code = 0;
  signal(SIGALRM, on_wait);
  while (sd_event_get_state(G.ev) != SD_EVENT_FINISHED) {
    if ((r = sd_event_prepare(G.ev)) == 0) r = sd_event_wait(G.ev, UINT64_MAX);
    if (r < 0) return r;
    if (!r) continue;
    alarm(20);
    r = sd_event_dispatch(G.ev);
    alarm(0);
    if (r < 0) return r;
  }
  sd_event_get_exit_code(G.ev, &code);
  return code;
}
void surfs_render(void) { /* lo que cambio */
  Surf *f;
  bool drew = false;
  wl_list_for_each(f, &G.surfs, link) if (f->dirty) { surf_render(f); if (!live_bar(f) || f->buf[1].b) drew = true; }
  if (drew) {
    sd_event_now(G.ev, CLOCK_MONOTONIC, &last_draw);
    if (!trim_t) trim_t = timer_after(3000, trim_fire, NULL);
  }
}
int on_post(sd_event_source *s, void *u) {
  turns = (turns + 1) & 0xffffff;
  wl_display_dispatch_pending(G.dpy);
  surfs_render();
  if (wl_display_flush(G.dpy) < 0 && errno != EAGAIN) sd_event_exit(G.ev, 0);
  return 0;
}
/* la barra despierta al cambiar el minuto; cada segundo solo si hay que vigilar el idioma del teclado */
sd_event_source *clock_tick;
uint64_t next_tick(void) {
  uint64_t now;
  sd_event_now(G.ev, CLOCK_REALTIME, &now);
  uint64_t step = bar_needs_seconds() ? 1000000 : 60000000;
  return (now / step + 1) * step;
}
int on_tick(sd_event_source *s, uint64_t t, void *u) {
  bar_tick();
  lock_tick();
  sd_event_source_set_time(s, next_tick());
  sd_event_source_set_enabled(s, SD_EVENT_ON);
  return 0;
}
void tick_now(void) {
  if (!clock_tick) return;
  if (screens_off()) { sd_event_source_set_enabled(clock_tick, SD_EVENT_OFF); return; }
  lock_tick();
  bar_tick();
  sd_event_source_set_time(clock_tick, next_tick());
  sd_event_source_set_enabled(clock_tick, SD_EVENT_ON);
}
int on_quit(sd_event_source *s, const struct signalfd_siginfo *si, void *u) {
  sd_event_exit(G.ev, 0);
  return 0;
}

/* core/main.c: arranque: conectar a Wayland y D-Bus e iniciar cada modulo; vigilante de caidas */
#include "core/core.h"

struct G G;

/* el vigilante (msg.c, que solo carga libc) se queda con este proceso y abre la barra como hija: si falla, la reabre */
static void supervise(void) {
  if (getenv("LABWC_SHELL_NO_RESTART")) return;
  if (getenv("LABWC_SHELL_CHILD")) { unsetenv("LABWC_SHELL_CHILD"); return; }
  char self[PATH_MAX], msg[PATH_MAX + 16];
  ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
  if (n <= 0) return;
  self[n] = 0;
  snprintf(msg, sizeof msg, "%.*s/labwc-msg", (int)(strrchr(self, '/') - self), self);
  execl(msg, "labwc-msg", "--watch", self, (char *)NULL);
}

int main(int argc, char **argv) {
  if (argc == 5 && !strcmp(argv[1], "--clip-thumbnail")) return clip_worker(argv[2], argv[3], atoi(argv[4]));
  supervise();
  const char *h = getenv("HOME"), *rt = getenv("XDG_RUNTIME_DIR"), *c = getenv("XDG_CONFIG_HOME");
  G.home = strdup(h ? h : "/");
  char *lb = path_join(G.home, ".local/bin"), *np; /* ahi esta lo que Thunar usa para abrir la terminal; no todas las distros lo ponen */
  const char *op = getenv("PATH");
  if (op && !strstr(op, lb) && asprintf(&np, "%s:%s", op, lb) > 0) { setenv("PATH", np, 1); free(np); }
  free(lb);
  G.rt = strdup(rt ? rt : "/tmp");
  G.cfg = c && *c ? path_join(c, "labwc") : path_join(G.home, ".config/labwc");
  term_path = path_join(G.cfg, "terminal");
  wl_list_init(&G.outputs);
  wl_list_init(&G.surfs);
  sigset_t m;
  sigemptyset(&m);
  sigaddset(&m, SIGCHLD); sigaddset(&m, SIGTERM); sigaddset(&m, SIGINT); sigaddset(&m, SIGHUP);
  sigprocmask(SIG_BLOCK, &m, NULL);
  signal(SIGPIPE, SIG_IGN);
  mallopt(M_ARENA_MAX, 1);
  mallopt(M_TRIM_THRESHOLD, 128 * 1024);
  mallopt(M_MMAP_THRESHOLD, 64 * 1024); /* lo grande (imagenes, buffers) vuelve al sistema al liberarlo */

  G.dpy = wl_display_connect(NULL);
  if (!G.dpy) { fprintf(stderr, "labwc-shell: no Wayland display\n"); return 0; }
  { /* LABWC_PID del labwc al que de verdad estamos conectados: si la barra se relanzo con variables de otra
     * sesion, "labwc --exit" (Cerrar sesion) y "labwc --reconfigure" irian a un proceso que ya no existe */
    struct ucred cr; socklen_t n = sizeof cr;
    if (!getsockopt(wl_display_get_fd(G.dpy), SOL_SOCKET, SO_PEERCRED, &cr, &n) && cr.pid > 0) {
      char v[16]; snprintf(v, sizeof v, "%d", (int)cr.pid); setenv("LABWC_PID", v, 1);
    }
  }
  sd_event_default(&G.ev);
  G.reg = wl_display_get_registry(G.dpy);
  wl_registry_add_listener(G.reg, &REG_EV, NULL);
  wl_display_roundtrip(G.dpy);
  if (!G.comp || !G.shm || !G.layer || !G.wm) { fprintf(stderr, "labwc-shell: compositor without layer-shell\n"); return 1; }
  settings_load();
  draw_init();
  /* si una conexion D-Bus se pierde, salir con error: el vigilante reabre todo en 1 s (avisos, bandeja, bloqueo...)
   * en vez de seguir vivo sin ellos y que D-Bus abra mako u otro en su lugar */
  if (sd_bus_open_user(&G.user) >= 0) { sd_bus_attach_event(G.user, G.ev, 0); sd_bus_set_exit_on_disconnect(G.user, 1); }
  if (sd_bus_open_system(&G.sys) >= 0) { sd_bus_attach_event(G.sys, G.ev, 0); sd_bus_set_exit_on_disconnect(G.sys, 1); }

  if (G.ddm && G.seat) { G.ddev = wl_data_device_manager_get_data_device(G.ddm, G.seat); wl_data_device_add_listener(G.ddev, &DD_EV, NULL); }
  tasks_init();
  if (G.user) {
    notify_init();
    if (!getenv("LABWC_SAFE_MODE"))
      tray_init();
    else
      notify_local("dialog-warning", "Recovery mode", "Tray, thumbnails and desktop icons paused. Win + Ctrl + Shift + R to retry.");
  }
  if (G.sys) mount_init();
  idle_init();
  clip_init();
  screens_init();
  desk_init();
  lock_init();
  wl_display_roundtrip(G.dpy); /* pantallas: crea barra y fondo en cada una */

  sd_event_add_io(G.ev, NULL, wl_display_get_fd(G.dpy), EPOLLIN, on_wayland, NULL);
  sd_event_add_post(G.ev, NULL, on_post, NULL);
  sd_event_add_time(G.ev, &clock_tick, CLOCK_REALTIME, next_tick(), 250000, on_tick, NULL); /* hasta 0.25 s tarde: deja juntar despertares */
  sd_event_source_set_enabled(clock_tick, SD_EVENT_ON);
  sd_event_add_signal(G.ev, NULL, SIGCHLD, on_sigchld, NULL);
  fifo_init();
  sd_event_add_signal(G.ev, NULL, SIGTERM, on_quit, NULL);
  sd_event_add_signal(G.ev, NULL, SIGINT, on_quit, NULL);
  sd_event_add_signal(G.ev, NULL, SIGHUP, on_quit, NULL);
  sd_event_add_inotify(G.ev, NULL, G.rt, IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_CLOSE_WRITE, on_runtime, NULL);
  sd_event_add_inotify(G.ev, NULL, G.cfg, IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE, on_config, NULL);
  static char *dotc;
  dotc = strdup(G.cfg);
  if (strrchr(dotc, '/')) *strrchr(dotc, '/') = 0;
  mime_sync(dotc); /* solo toma la foto actual */
  sd_event_add_inotify(G.ev, NULL, dotc, IN_CLOSE_WRITE | IN_MOVED_TO, on_dotconfig, dotc);
  bar_tick();
  malloc_trim(0);
  stuck_init();
  int result = main_loop();
  char *ff = path_join(G.rt, "labwc-shell.fifo");
  unlink(ff); /* al recargar: que nadie vea el de una barra que ya no lee */
  return result == 75 ? 75 : result != 0;
}

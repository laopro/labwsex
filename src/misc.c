/* Fondo de pantalla, bloqueo/suspension por inactividad y guardado del portapapeles */
#include "shell.h"
#include "wlr-output-power.h"
#include "wlr-gamma.h"
#include "virtual-keyboard.h"
#include "wlr-virtual-pointer.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <sys/mman.h>
#include <unistd.h>

/* ---------- fondo ----------
 * Color: buffer de 1x1 estirado (casi 0 memoria). Imagen: se decodifica, se escala y el
 * buffer se libera en cuanto el compositor lo suelta. La imagen va en 16 bits con tramado: se ve
 * practicamente igual y la textura que guarda el compositor ocupa la mitad. Los clics pasan a labwc. */
typedef struct { void *data; size_t size; } Shm;
static void released(void *p, struct wl_buffer *b) {
  Shm *s = p;
  munmap(s->data, s->size);
  free(s);
  wl_buffer_destroy(b);
}
static const struct wl_buffer_listener REL = {released};
static struct wl_buffer *one_shot(int w, int h, bool half, uint32_t **px) {
  if (w <= 0 || h <= 0 || (int64_t)w * h > 67108864) return NULL;
  int stride = half ? (w * 2 + 3) & ~3 : w * 4;
  size_t size = (size_t)stride * h;
  int fd = memfd_create("wallpaper", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, size) < 0) { if (fd >= 0) close(fd); return NULL; }
  void *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (data == MAP_FAILED) { close(fd); return NULL; }
  struct wl_shm_pool *pool = wl_shm_create_pool(G.shm, fd, size);
  struct wl_buffer *b = wl_shm_pool_create_buffer(pool, 0, w, h, stride, half ? WL_SHM_FORMAT_RGB565 : WL_SHM_FORMAT_XRGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);
  Shm *s = malloc(sizeof *s);
  s->data = data; s->size = size;
  wl_buffer_add_listener(b, &REL, s);
  *px = data;
  return b;
}
static uint32_t parse_color(const char *s) {
  unsigned v;
  if (s && *s == '#' && strlen(s) >= 7 && sscanf(s + 1, "%6x", &v) == 1) return v;
  return 0x24344d;
}
static void wall_draw(Surf *f) {
  if (!f->configured || !f->w || !f->h) return;
  char *p = path_join(G.cfg, "wallpaper"), *s = read_file(p, NULL);
  free(p);
  if (s) { char *e = s + strlen(s); while (e > s && (e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\r')) *--e = 0; }
  int sc = f->out ? f->out->scale : 1, W = f->w * sc, H = f->h * sc;
  uint32_t *px;
  struct wl_buffer *b = NULL;
  bool half = G.rgb565;
  if (s && *s && *s != '#' && (b = one_shot(W, H, half, &px))) {
    pixman_image_t *dst = pixman_image_create_bits(half ? PIXMAN_r5g6b5 : PIXMAN_x8r8g8b8, W, H, px, half ? (W * 2 + 3) & ~3 : W * 4);
    if (half) pixman_image_set_dither(dst, PIXMAN_DITHER_ORDERED_BLUE_NOISE_64); /* sin franjas en los degradados */
    bool ok = image_cover(s, dst);
    pixman_image_unref(dst);
    if (!ok) { released(wl_buffer_get_user_data(b), b); b = NULL; }
  }
  if (!b && (b = one_shot(1, 1, false, &px))) *px = parse_color(s);
  free(s);
  malloc_trim(0); /* devolver la memoria de decodificar la imagen */
  desk_screen(); /* ya se sabe el tamano de la pantalla */
  if (!b) return;
  if (f->data) wp_viewport_set_destination(f->data, f->w, f->h);
  wl_surface_attach(f->s, b, 0, 0);
  wl_surface_damage_buffer(f->s, 0, 0, INT32_MAX, INT32_MAX);
  wl_surface_commit(f->s);
}
void wall_create(Output *o) {
  Surf *f = &o->wall;
  f->on_configure = wall_draw;
  surf_layer(f, o, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, 15, 0, 0, -1, "wallpaper");
  struct wl_region *none = wl_compositor_create_region(G.comp);
  wl_surface_set_input_region(f->s, none); /* los clics llegan a labwc */
  wl_region_destroy(none);
  if (G.vp) f->data = wp_viewporter_get_viewport(G.vp, f->s);
  wl_surface_commit(f->s);
}
/* sin respuesta propia, sd-bus cierra TODA la conexion si otro (Thunar, KDE) ya tiene el nombre */
static int name_reply(sd_bus_message *m, void *u, sd_bus_error *e) { return 0; }
void wall_reload(void) {
  Output *o;
  wl_list_for_each(o, &G.outputs, link) if (o->wall.configured) wall_draw(&o->wall);
}

/* ---------- inactividad: bloquear a los 10 min, suspender a los 30 ----------
 * Los videos lo impiden (idle-inhibit, org.freedesktop.ScreenSaver o un reproductor MPRIS sonando). Antes de suspender se bloquea siempre. */
/* la pantalla de bloqueo es propia (lock.c); si labwc no la permite, el script "lock" arma swaylock */
static pid_t lock_spawn(void) {
  char *p = path_join(G.cfg, "lock");
  const char *v[] = {p, "swaylock", NULL};
  pid_t r = spawn(v, -1);
  free(p);
  return r;
}
static int sleep_fd = -1;
static sd_event_source *sleep_timeout;
static void lock(void) { lock_now(); }
static void release_inhibitor(void);
static void locked(int st, void *u);
void lock_fallback(void) {
  if (!proc_running("swaylock")) wait_child(lock_spawn(), locked, NULL);
}
void lock_locked(void) { release_inhibitor(); }
/* ¿Hay algo reproduciendose? Apps que piden no bloquear (org.freedesktop.ScreenSaver) o un reproductor
 * MPRIS en "Playing" (Firefox, Chrome, mpv, Spotify...). Solo se pregunta al cumplirse el tiempo. */
typedef struct Hold { struct Hold *next; uint32_t cookie; char *owner; } Hold;
static Hold *holds;
static uint32_t next_cookie = 1;
static bool media_playing(void) {
  if (holds) return true;
  if (!G.user) return false;
  char **names = NULL;
  bool playing = false;
  if (sd_bus_list_names(G.user, &names, NULL) < 0) return false;
  for (char **n = names; n && *n; n++) {
    if (!playing && !strncmp(*n, "org.mpris.MediaPlayer2.", 23) && strcmp(*n, "org.mpris.MediaPlayer2.playerctld")) {
      char *st = NULL;
      if (sd_bus_get_property_string(G.user, *n, "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "PlaybackStatus", NULL, &st) >= 0)
        playing = st && !strcmp(st, "Playing");
      free(st);
    }
    free(*n);
  }
  free(names);
  return playing;
}
static int m_inhibit(sd_bus_message *m, void *u, sd_bus_error *e) {
  Hold *h = calloc(1, sizeof *h);
  h->cookie = next_cookie++;
  h->owner = strdup(sd_bus_message_get_sender(m) ? sd_bus_message_get_sender(m) : "");
  h->next = holds; holds = h;
  return sd_bus_reply_method_return(m, "u", h->cookie);
}
static void hold_drop(bool (*match)(Hold *, const void *), const void *k) {
  for (Hold **p = &holds; *p;)
    if (match(*p, k)) { Hold *h = *p; *p = h->next; free(h->owner); free(h); }
    else p = &(*p)->next;
}
static bool by_cookie(Hold *h, const void *k) { return h->cookie == *(const uint32_t *)k; }
static bool by_owner(Hold *h, const void *k) { return !strcmp(h->owner, k); }
static int m_uninhibit(sd_bus_message *m, void *u, sd_bus_error *e) {
  uint32_t c = 0;
  sd_bus_message_read(m, "u", &c);
  hold_drop(by_cookie, &c);
  return sd_bus_reply_method_return(m, "");
}
static int name_gone(sd_bus_message *m, void *u, sd_bus_error *e) { /* la app se cerro sin avisar */
  const char *n = NULL, *old = NULL, *nw = NULL;
  if (holds && sd_bus_message_read(m, "sss", &n, &old, &nw) > 0 && nw && !*nw) hold_drop(by_owner, n);
  return 0;
}
static const sd_bus_vtable SS_VT[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Inhibit", "ss", "u", m_inhibit, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("UnInhibit", "u", "", m_uninhibit, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
/* "Mostrar en la carpeta" de navegadores y descargas (FileManager1): sin esto DBus arranca Dolphin.
 * Solo vive lo que vive la barra, asi que KDE no cambia. Se abre con el gestor de archivos predeterminado. */
static int m_fm(sd_bus_message *m, void *u, sd_bus_error *e) {
  bool items = !strcmp(sd_bus_message_get_member(m), "ShowItems"); /* archivos: se abre su carpeta */
  char **uris = NULL;
  if (sd_bus_message_read_strv(m, &uris) >= 0 && uris)
    for (int i = 0; uris[i]; i++) {
      char *s = items ? strrchr(uris[i], '/') : NULL;
      if (s && s > uris[i] && s[-1] != '/') *s = 0;
      if (!i) {
        char *bin = path_join(G.cfg, "files");
        const char *v[] = {bin, uris[0], NULL};
        spawn(v, -1);
        free(bin);
      }
      free(uris[i]);
    }
  free(uris);
  return sd_bus_reply_method_return(m, "");
}
static const sd_bus_vtable FM_VT[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("ShowFolders", "ass", "", m_fm, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItems", "ass", "", m_fm, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItemProperties", "ass", "", m_fm, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
static void screensaver_init(void) {
  if (!G.user) return;
  sd_bus_add_object_vtable(G.user, NULL, "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", SS_VT, NULL);
  sd_bus_add_object_vtable(G.user, NULL, "/ScreenSaver", "org.freedesktop.ScreenSaver", SS_VT, NULL);
  sd_bus_request_name_async(G.user, NULL, "org.freedesktop.ScreenSaver", SD_BUS_NAME_QUEUE, name_reply, NULL);
  sd_bus_add_object_vtable(G.user, NULL, "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1", FM_VT, NULL);
  sd_bus_request_name_async(G.user, NULL, "org.freedesktop.FileManager1", SD_BUS_NAME_QUEUE, name_reply, NULL);
  sd_bus_match_signal(G.user, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", name_gone, NULL);
}

/* tiempo cumplido mientras algo se reproduce: no bloquear y volver a mirar cada minuto */
static sd_event_source *recheck[2];
/* suspender (y luego hibernar si se eligio en Settings), hibernar o apagar, por logind */
static int can_hib = -1, can_sth = -1;
static bool logind_can(const char *m) {
  sd_bus_message *r = NULL;
  const char *v = NULL;
  bool ok = G.sys && sd_bus_call_method(G.sys, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", m, NULL, &r, "") >= 0 &&
            sd_bus_message_read(r, "s", &v) > 0 && !strcmp(v, "yes");
  sd_bus_message_unref(r);
  return ok;
}
bool can_hibernate(void) {
  if (can_hib < 0) can_hib = logind_can("CanHibernate");
  return can_hib;
}
void power_do(const char *what) {
  const char *m = !strcmp(what, "hibernate") ? "Hibernate" : !strcmp(what, "poweroff") ? "PowerOff" : "Suspend";
  if (!strcmp(m, "Suspend") && S.hib_after > 0) {
    if (can_sth < 0) can_sth = logind_can("CanSuspendThenHibernate");
    if (can_sth) m = "SuspendThenHibernate";
  }
  if (!strcmp(m, "Hibernate") && !can_hibernate()) m = "Suspend";
  if (G.sys) sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", m, NULL, NULL, "b", 0);
}
static void idle_act(int which) {
  if (which) power_do("suspend");
  else lock();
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

/* el boton de encendido no apaga de golpe: abre el menu de Alt+F4 (rc.xml: XF86PowerOff), o el de la pantalla de bloqueo */
static int pwrkey_fd = -1;
void power_key(void) {
  const char *a = S.power_button;
  if (!strcmp(a, "nothing")) return;
  if (!strcmp(a, "suspend") || !strcmp(a, "hibernate")) { power_do(a); return; }
  if (!strcmp(a, "poweroff")) { const char *v[] = {"systemctl", "poweroff", NULL}; spawn(v, -1); return; }
  if (lock_active()) { if (strcmp(a, "lock")) lock_power_menu(); return; }
  if (!strcmp(a, "lock")) lock_now();
  else shell_command("shutdown");
}
static void take_power_key(void) {
  if (pwrkey_fd >= 0 || !G.sys) return;
  sd_bus_message *r = NULL;
  int fd;
  if (sd_bus_call_method(G.sys, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "Inhibit", NULL, &r, "ssss",
                         "handle-power-key", "labwc", "The power button opens the shut down menu", "block") >= 0 &&
      sd_bus_message_read(r, "h", &fd) > 0)
    pwrkey_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);
  sd_bus_message_unref(r);
}
static void take_inhibitor(void) {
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
static int prepare_sleep(sd_bus_message *m, void *u, sd_bus_error *e) {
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
static int lock_signal(sd_bus_message *m, void *u, sd_bus_error *e) {
  lock();
  return 0;
}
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
/* apagar las pantallas sin uso (lo que mas gasta en una laptop); se prenden al mover el raton o una tecla */
static struct zwlr_output_power_manager_v1 *opm;
static struct zwlr_output_power_v1 *opw[8];
static int nopw;
static void op_mode(void *d, struct zwlr_output_power_v1 *p, uint32_t m) {}
static void op_failed(void *d, struct zwlr_output_power_v1 *p) {}
static const struct zwlr_output_power_v1_listener OP_EV = {op_mode, op_failed};
static void screens_power(bool on) {
  if (!on) {
    if (opm || !G.opm_name || !G.reg) return;
    opm = wl_registry_bind(G.reg, G.opm_name, &zwlr_output_power_manager_v1_interface, 1);
    Output *o;
    wl_list_for_each(o, &G.outputs, link) {
      if (nopw >= 8) break;
      opw[nopw] = zwlr_output_power_manager_v1_get_output_power(opm, o->wl);
      zwlr_output_power_v1_add_listener(opw[nopw], &OP_EV, NULL);
      zwlr_output_power_v1_set_mode(opw[nopw], ZWLR_OUTPUT_POWER_V1_MODE_OFF);
      nopw++;
    }
  } else {
    if (!opm) return;
    for (int i = 0; i < nopw; i++) {
      zwlr_output_power_v1_set_mode(opw[i], ZWLR_OUTPUT_POWER_V1_MODE_ON);
      zwlr_output_power_v1_destroy(opw[i]);
    }
    nopw = 0;
    zwlr_output_power_manager_v1_destroy(opm);
    opm = NULL;
  }
  if (!on) preview_reset();
  bar_meters_changed();
  tick_now();
  wl_display_flush(G.dpy);
}
bool screens_off(void) { return nopw > 0; }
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

/* ---------- portapapeles: cada copia se guarda con cliphist (Win+V) ---------- */
typedef struct { struct ext_data_control_offer_v1 *o; char *mime[48]; int n; } Offer;
static struct ext_data_control_device_v1 *dev;
static char *cliphist;
/* Como en Windows, lo copiado sigue disponible aunque se cierre la app de donde vino.
 * - Solo se actua si el portapapeles queda VACIO un rato (las apps lo vacian un instante al copiar).
 * - Se ofrece exactamente la ultima entrada guardada (su id de cliphist) y con su tipo real:
 *   un texto nunca se pega como imagen ni al reves. No se guarda nada en memoria. */
#define MARK "application/x-labwc-shell-restore" /* reconoce nuestra propia oferta */
static char last_id[24], last_type[64]; /* "text" o "image/png", "image/jpeg"... */
static struct ext_data_control_source_v1 *own;
static sd_event_source *restore_timer;
static unsigned store_seq;
static const char *const TEXT[] = {"text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "STRING", "TEXT", NULL};
static void src_send(void *d, struct ext_data_control_source_v1 *src, const char *mime, int fd) {
  bool want_img = !strncmp(mime, "image/", 6), is_img = !strncmp(last_type, "image/", 6);
  if (*last_id && want_img == is_img) {
    const char *v[] = {cliphist, "decode", last_id, NULL};
    spawn_out(v, fd);
  }
  close(fd);
}
static void src_cancelled(void *d, struct ext_data_control_source_v1 *src) {
  ext_data_control_source_v1_destroy(src);
  if (own == src) own = NULL;
}
static const struct ext_data_control_source_v1_listener SRC_EV = {src_send, src_cancelled};
static void restore(void) {
  if (!*last_id || own || !G.dctl || !dev) return;
  own = ext_data_control_manager_v1_create_data_source(G.dctl);
  ext_data_control_source_v1_add_listener(own, &SRC_EV, NULL);
  if (!strncmp(last_type, "image/", 6)) ext_data_control_source_v1_offer(own, last_type);
  else for (int i = 0; TEXT[i]; i++) ext_data_control_source_v1_offer(own, TEXT[i]);
  ext_data_control_source_v1_offer(own, MARK);
  ext_data_control_device_v1_set_selection(dev, own);
}
static Offer *current;
static int restore_later(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(restore_timer);
  restore_timer = NULL;
  if (!current) restore(); /* sigue vacio: la app que copio se cerro */
  return 0;
}
/* despues de guardar: recordar que entrada es y de que tipo, desde cliphist mismo */
static void got_head(const char *out, int st, void *u) {
  if ((uintptr_t)u != store_seq) return; /* ya hubo otra copia despues */
  const char *tab = strchr(out, '\t');
  if (!tab || tab - out >= (long)sizeof last_id) return;
  memcpy(last_id, out, tab - out);
  last_id[tab - out] = 0;
  const char *bin = strstr(tab, "[[ binary data ");
  if (bin) { /* "[[ binary data 6 KiB png 800x40 ]]" */
    char fmt[16] = "png";
    sscanf(bin, "[[ binary data %*s %*s %15s", fmt);
    snprintf(last_type, sizeof last_type, "image/%s", !strcmp(fmt, "jpg") ? "jpeg" : fmt);
  } else snprintf(last_type, sizeof last_type, "text");
}
static void stored(int status, void *u) {
  const char *v[] = {"/bin/sh", "-c", "cliphist list | head -n 1", NULL};
  capture(v, got_head, u);
}

static void offer_free(Offer *f) {
  if (!f) return;
  for (int i = 0; i < f->n; i++) free(f->mime[i]);
  ext_data_control_offer_v1_destroy(f->o);
  free(f);
}
static void o_offer(void *d, struct ext_data_control_offer_v1 *o, const char *mime) {
  Offer *f = d;
  if (f->n < 48) f->mime[f->n++] = strdup(mime);
}
static const struct ext_data_control_offer_v1_listener OFFER_EV = {o_offer};
static void d_offer(void *d, struct ext_data_control_device_v1 *dv, struct ext_data_control_offer_v1 *o) {
  Offer *f = calloc(1, sizeof *f);
  f->o = o;
  ext_data_control_offer_v1_add_listener(o, &OFFER_EV, f);
}
static bool has(Offer *f, const char *m) {
  for (int i = 0; i < f->n; i++) if (!strcmp(f->mime[i], m)) return true;
  return false;
}
static const char *pick(Offer *f) {
  if (has(f, "x-kde-passwordManagerHint")) return NULL; /* contrasenas: no se guardan */
  for (int t = 0; TEXT[t]; t++) if (has(f, TEXT[t])) return TEXT[t];
  for (int i = 0; i < f->n; i++) if (!strcmp(f->mime[i], "image/png")) return f->mime[i];
  for (int i = 0; i < f->n; i++) if (!strncmp(f->mime[i], "image/", 6)) return f->mime[i];
  return NULL;
}
static void d_selection(void *d, struct ext_data_control_device_v1 *dv, struct ext_data_control_offer_v1 *o) {
  Offer *f = o ? ext_data_control_offer_v1_get_user_data(o) : NULL;
  offer_free(current);
  current = f;
  if (!f) { /* vacio: esperar; si una app pone algo enseguida, no se toca nada */
    if (!restore_timer && *last_id && !own) restore_timer = timer_after(1500, restore_later, NULL);
    return;
  }
  if (restore_timer) { sd_event_source_disable_unref(restore_timer); restore_timer = NULL; }
  if (has(f, MARK) || !cliphist) return; /* nuestra propia copia: ya esta en el historial */
  const char *mime = pick(f);
  if (!mime) { *last_id = 0; return; } /* contrasena u otra cosa: no ofrecer nada viejo en su lugar */
  int p[2];
  if (pipe2(p, O_CLOEXEC)) return;
  ext_data_control_offer_v1_receive(o, mime, p[1]);
  wl_display_flush(G.dpy);
  close(p[1]);
  char max[16];
  snprintf(max, sizeof max, "%d", S.clip_max);
  const char *v[] = {cliphist, "-max-items", max, "-max-dedupe-search", "25", "store", NULL};
  *last_id = 0;
  wait_child(spawn(v, p[0]), stored, (void *)(uintptr_t)++store_seq); /* cliphist lee directo de la app */
  close(p[0]);
}
static void d_finished(void *d, struct ext_data_control_device_v1 *dv) {
  ext_data_control_device_v1_destroy(dv);
  dev = NULL;
}
static void d_primary(void *d, struct ext_data_control_device_v1 *dv, struct ext_data_control_offer_v1 *o) {
  if (o) offer_free(ext_data_control_offer_v1_get_user_data(o));
}
static const struct ext_data_control_device_v1_listener DEV_EV = {d_offer, d_selection, d_finished, d_primary};
static char *which(const char *name) {
  const char *path = getenv("PATH");
  char *dirs = strdup(path ? path : "/usr/bin"), *save, *t, *r = NULL;
  for (t = strtok_r(dirs, ":", &save); t && !r; t = strtok_r(NULL, ":", &save)) {
    char *f = path_join(t, name);
    if (!access(f, X_OK)) r = f; else free(f);
  }
  free(dirs);
  return r;
}
void clip_init(void) {
  if (!G.dctl || !G.seat) return;
  cliphist = which("cliphist"); /* sin cliphist no hay historial, pero copiar archivos del escritorio sigue sirviendo */
  dev = ext_data_control_manager_v1_get_data_device(G.dctl, G.seat);
  ext_data_control_device_v1_add_listener(dev, &DEV_EV, NULL);
}

/* ---------- archivos del escritorio: Ctrl+C / Ctrl+X / Ctrl+V, como cualquier gestor de archivos ---------- */
typedef struct { char *gnome, *uris, *text; bool cut; } FileClip;
static void fsrc_send(void *d, struct ext_data_control_source_v1 *src, const char *mime, int fd) {
  FileClip *c = d;
  const char *s = !strcmp(mime, "x-special/gnome-copied-files") ? c->gnome : !strcmp(mime, "text/uri-list") ? c->uris
                : !strcmp(mime, "application/x-kde-cutselection") ? (c->cut ? "1" : "0") : !strcmp(mime, MARK) ? "" : c->text;
  for (size_t n = strlen(s); n;) {
    ssize_t w = write(fd, s, n);
    if (w <= 0) break;
    s += w; n -= w;
  }
  close(fd);
}
static void fsrc_cancelled(void *d, struct ext_data_control_source_v1 *src) {
  FileClip *c = d;
  free(c->gnome); free(c->uris); free(c->text); free(c);
  ext_data_control_source_v1_destroy(src);
}
static const struct ext_data_control_source_v1_listener FSRC_EV = {fsrc_send, fsrc_cancelled};
static void cat(char **s, size_t *n, const char *a, size_t k) {
  *s = realloc(*s, *n + k + 1);
  memcpy(*s + *n, a, k);
  *n += k;
  (*s)[*n] = 0;
}
void clip_files(char *const *paths, int n, bool cut) {
  if (!dev || !n) return;
  size_t total = 4;
  for (int i = 0; i < n; i++) {
    total += 9;
    for (const unsigned char *p = (const unsigned char *)paths[i]; *p; p++)
      total += isalnum(*p) || strchr("/-._~", *p) ? 1 : 3;
    if (total > (1 << 20)) {
      notify_local("dialog-error", "Too many files", "Copy fewer files at a time.");
      return;
    }
  }
  FileClip *c = calloc(1, sizeof *c);
  size_t gl = 0, ul = 0, tl = 0;
  c->cut = cut;
  cat(&c->gnome, &gl, cut ? "cut" : "copy", cut ? 3 : 4);
  for (int i = 0; i < n; i++) {
    char u[4096 * 3 + 8] = "file://";
    size_t k = 7;
    for (const unsigned char *p = (const unsigned char *)paths[i]; *p && k < sizeof u - 4; p++)
      if (isalnum(*p) || strchr("/-._~", *p)) u[k++] = *p;
      else k += sprintf(u + k, "%%%02X", *p);
    cat(&c->gnome, &gl, "\n", 1); cat(&c->gnome, &gl, u, k);
    cat(&c->uris, &ul, u, k); cat(&c->uris, &ul, "\r\n", 2);
    if (i) cat(&c->text, &tl, "\n", 1);
    cat(&c->text, &tl, paths[i], strlen(paths[i]));
  }
  struct ext_data_control_source_v1 *src = ext_data_control_manager_v1_create_data_source(G.dctl);
  ext_data_control_source_v1_add_listener(src, &FSRC_EV, c);
  static const char *const T[] = {"x-special/gnome-copied-files", "text/uri-list", "application/x-kde-cutselection",
                                  "text/plain;charset=utf-8", "text/plain", "UTF8_STRING", MARK, NULL};
  for (int i = 0; T[i]; i++) if (cut || i != 2) ext_data_control_source_v1_offer(src, T[i]);
  ext_data_control_device_v1_set_selection(dev, src);
  if (restore_timer) { sd_event_source_disable_unref(restore_timer); restore_timer = NULL; }
}

/* pegar: se lee la lista de archivos del portapapeles y se copian (o mueven, si eran cortados) a la carpeta */
typedef struct { char *dir, *buf; size_t n; bool gnome, dnd; } Paste;
static int hexv(int c) { return isdigit(c) ? c - '0' : isxdigit(c) ? (tolower(c) - 'a' + 10) : -1; }
static char *uri_path(const char *u, size_t len) { /* file:///a%20b -> /a b */
  if (len < 8 || strncmp(u, "file://", 7)) return NULL;
  u += 7; len -= 7;
  const char *sl = memchr(u, '/', len); /* file://host/ruta */
  if (!sl) return NULL;
  len -= sl - u; u = sl;
  char *r = malloc(len + 1), *o = r;
  for (size_t i = 0; i < len; i++)
    if (u[i] == '%' && i + 2 < len && hexv(u[i + 1]) >= 0 && hexv(u[i + 2]) >= 0) { *o++ = hexv(u[i + 1]) * 16 + hexv(u[i + 2]); i += 2; }
    else *o++ = u[i];
  *o = 0;
  return r;
}
static char *free_name(const char *dir, const char *base, bool same) { /* como Windows: "a - Copy.txt", "a - Copy (2).txt" */
  char *p = path_join(dir, base);
  if (!same && access(p, F_OK)) return p;
  const char *dot = strrchr(base, '.');
  int stem = dot && dot != base ? (int)(dot - base) : (int)strlen(base);
  for (int i = 1; i < 1000; i++) {
    char nm[512];
    if (i == 1) snprintf(nm, sizeof nm, "%.*s - Copy%s", stem, base, base + stem);
    else snprintf(nm, sizeof nm, "%.*s - Copy (%d)%s", stem, base, i, base + stem);
    free(p);
    p = path_join(dir, nm);
    if (access(p, F_OK)) return p;
  }
  free(p);
  return NULL;
}
/* si algo fallo (sin espacio, sin permiso...) se avisa: antes se quedaba callado */
static void file_errors(const char *out, const char *what) {
  if (!out || !*out) return;
  int n = 0;
  for (const char *p = out; *p; p++) n += *p == '\n';
  char first[256], *o = first;
  const char *p = out, *end = out + strcspn(out, "\n");
  if (end - p > 4 && p[2] == ':' && p[3] == ' ') p += 4; /* "cp: ", "mv: " */
  if (!strncmp(p, "file://", 7)) { const char *c = strstr(p, ": "); if (c && c < end) p = c + 2; } /* gio: "file:///x: ..." */
  while (p < end && o < first + sizeof first - 1) { /* '/ruta/larga/archivo.txt' -> 'archivo.txt' */
    if (*p == '\'' && p[1] == '/') {
      const char *q = memchr(p + 1, '\'', end - p - 1);
      if (q) { const char *b = p + 1; for (const char *x = b; x < q; x++) if (*x == '/') b = x + 1; p = b; *o++ = '\''; continue; }
    }
    if (*p == '/' && p > out && p[-1] == ' ') { /* gio: "... file /ruta/x.txt: razon" */
      const char *q = strstr(p, ": ");
      if (!q || q > end) q = end;
      const char *b = p;
      for (const char *x = p; x < q; x++) if (*x == '/') b = x + 1;
      p = b;
    }
    *o++ = *p++;
  }
  *o = 0;
  char body[320];
  if (n > 1) snprintf(body, sizeof body, "%s (and %d more)", first, n - 1);
  else snprintf(body, sizeof body, "%s", first);
  notify_local("dialog-error", what, body);
}
static void copied(const char *out, int st, void *u) { file_errors(out, "Couldn't copy"); }
static void moved(const char *out, int st, void *u) { file_errors(out, "Couldn't move"); }
static void paste_do(Paste *P) {
  char *s = P->buf ? P->buf : (char *)"";
  bool cut = false;
  if (P->gnome) { cut = !strncmp(s, "cut", 3); s += strcspn(s, "\n"); }
  const char **v = calloc(8, sizeof *v);
  char **own = NULL;
  int n = 0, cap = 8, no = 0;
  v[n++] = "/bin/sh"; v[n++] = "-c";
  /* solo escribe algo si falla: el primer error de cada archivo */
  v[n++] = "op=$1; shift; while [ $# -gt 1 ]; do if [ \"$op\" = mv ]; then e=$(mv -n -- \"$1\" \"$2\" 2>&1); else e=$(cp -a -- \"$1\" \"$2\" 2>&1); fi"
           " || printf '%s\\n' \"${e:-${1##*/}}\" | head -n 1; shift 2; done";
  v[n++] = "sh"; v[n++] = cut ? "mv" : "cp";
  for (char *ln = s; *ln;) {
    size_t k = strcspn(ln, "\r\n");
    char *src = uri_path(ln, k);
    ln += k; ln += strspn(ln, "\r\n");
    if (!src) continue;
    const char *base = strrchr(src, '/');
    base = base && base[1] ? base + 1 : NULL;
    char *par = base ? strndup(src, base - 1 - src) : NULL;
    bool same = par && !strcmp(*par ? par : "/", P->dir);
    free(par);
    char *dst = base && !((cut || P->dnd) && same) ? free_name(P->dir, base, same) : NULL; /* soltar en su misma carpeta: nada */
    size_t sl = strlen(src);
    if (!dst || (!strncmp(P->dir, src, sl) && (P->dir[sl] == '/' || !P->dir[sl]))) { free(src); free(dst); continue; } /* en si misma */
    if (n + 3 > cap) v = realloc(v, (cap *= 2) * sizeof *v);
    own = realloc(own, (no + 2) * sizeof *own);
    v[n++] = own[no++] = src; v[n++] = own[no++] = dst;
  }
  v[n] = NULL;
  if (no) capture(v, cut ? moved : copied, NULL);
  for (int i = 0; i < no; i++) free(own[i]);
  free(own); free(v);
}
static int paste_read(sd_event_source *es, int fd, uint32_t ev, void *u) {
  Paste *P = u;
  char b[4096];
  ssize_t k = read(fd, b, sizeof b);
  if (k > 0 && P->n + k <= (1 << 20)) { cat(&P->buf, &P->n, b, k); return 0; }
  if (k < 0 && errno == EAGAIN) return 0;
  if (!k) paste_do(P);
  else notify_local("dialog-error", "Could not paste files", "The file list is too large or incomplete.");
  sd_event_source_disable_unref(es);
  close(fd);
  free(P->buf); free(P->dir); free(P);
  return 0;
}
bool clip_has_files(void) { return current && (has(current, "x-special/gnome-copied-files") || has(current, "text/uri-list")); }
/* lee una lista de archivos (text/uri-list o la de GNOME) de fd y los copia a dir; se queda con fd */
static void files_read(int fd, const char *dir, bool gnome, bool dnd) {
  Paste *P = calloc(1, sizeof *P);
  P->dir = strdup(dir); P->gnome = gnome; P->dnd = dnd;
  sd_event_add_io(G.ev, NULL, fd, EPOLLIN, paste_read, P);
}
void files_receive(int fd, const char *dir) { files_read(fd, dir, false, true); }
void clip_paste_files(const char *dir) {
  if (!clip_has_files()) return;
  bool g = has(current, "x-special/gnome-copied-files");
  int p[2];
  if (pipe2(p, O_CLOEXEC | O_NONBLOCK)) return;
  ext_data_control_offer_v1_receive(current->o, g ? "x-special/gnome-copied-files" : "text/uri-list", p[1]);
  wl_display_flush(G.dpy);
  close(p[1]);
  files_read(p[0], dir, g, false);
}
/* "file:///a%20b\r\n..." para arrastrar o copiar */
char *file_uris(char *const *paths, int n) {
  char *r = NULL;
  size_t rl = 0;
  for (int i = 0; i < n; i++) {
    char u[4096 * 3 + 8] = "file://";
    size_t k = 7;
    for (const unsigned char *p = (const unsigned char *)paths[i]; *p && k < sizeof u - 4; p++)
      if (isalnum(*p) || strchr("/-._~", *p)) u[k++] = *p;
      else k += sprintf(u + k, "%%%02X", *p);
    cat(&r, &rl, u, k); cat(&r, &rl, "\r\n", 2);
  }
  return r ? r : strdup("");
}
/* Propiedades de un archivo: la ventana de Thunar (por D-Bus; Thunar se abre solo si no estaba). NULL = Papelera */
static int props_reply(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (sd_bus_message_is_method_error(m, NULL)) notify_local("dialog-error", "Properties", "Thunar is needed to show properties");
  return 0;
}
bool file_properties_ok(void) {
  static int ok = -1;
  if (ok < 0) { char *p = which("thunar"); ok = p != NULL; free(p); }
  return ok;
}
void file_properties(const char *path) {
  if (!G.user) return;
  char *u = path ? file_uris((char *const *)&path, 1) : strdup("trash:///");
  char *nl = strchr(u, '\r');
  if (nl) *nl = 0;
  sd_bus_call_method_async(G.user, NULL, "org.xfce.FileManager", "/org/xfce/FileManager", "org.xfce.FileManager", "DisplayFileProperties",
                           props_reply, NULL, "sss", u, "", "");
  free(u);
}

/* ---------- luz nocturna: colores calidos (unos 4000 K) con el control de gamma del compositor ----------
 * Al quitar el control, labwc deja los colores como estaban. No corre nada mientras tanto. */
static struct zwlr_gamma_control_manager_v1 *gmgr;
static void g_size(void *d, struct zwlr_gamma_control_v1 *g, uint32_t size) {
  if (!size || size > 65536) return;
  size_t len = size * 3 * sizeof(uint16_t);
  int fd = memfd_create("gamma", MFD_CLOEXEC);
  if (fd < 0) return;
  if (ftruncate(fd, len) < 0) { close(fd); return; }
  uint16_t *t = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (t == MAP_FAILED) { close(fd); return; }
  static const double k[3] = {1.0, 0.79, 0.58}; /* rojo, verde, azul */
  for (int c = 0; c < 3; c++)
    for (uint32_t i = 0; i < size; i++) t[c * size + i] = (uint16_t)(65535.0 * i / (size - 1) * k[c]);
  munmap(t, len);
  zwlr_gamma_control_v1_set_gamma(g, fd);
  close(fd);
}
static void g_failed(void *d, struct zwlr_gamma_control_v1 *g) {
  Output *o = d;
  zwlr_gamma_control_v1_destroy(g);
  if (o) o->gamma = NULL;
}
static const struct zwlr_gamma_control_v1_listener G_EV = {g_size, g_failed};
void night_apply(void) {
  if (!G.gamma_name || !G.reg) return;
  if (!gmgr) gmgr = wl_registry_bind(G.reg, G.gamma_name, &zwlr_gamma_control_manager_v1_interface, 1);
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    if (S.night && !o->gamma) {
      o->gamma = zwlr_gamma_control_manager_v1_get_gamma_control(gmgr, o->wl);
      zwlr_gamma_control_v1_add_listener(o->gamma, &G_EV, o);
    } else if (!S.night && o->gamma) { zwlr_gamma_control_v1_destroy(o->gamma); o->gamma = NULL; }
  }
  wl_display_flush(G.dpy);
}
void night_output_gone(Output *o) { if (o->gamma) { zwlr_gamma_control_v1_destroy(o->gamma); o->gamma = NULL; } }

/* ---------- quitarle el foco a la ventana al tocar el escritorio ----------
 * labwc deja la ventana activa cuando el escritorio (layer-shell) toma el teclado, y su accion
 * Unfocus solo se puede usar desde un atajo. Se manda esa tecla (XF86Launch9, atajo en rc.xml) por
 * un teclado virtual y luego un clic donde ya esta el raton para que el escritorio recupere el teclado. */
static struct zwp_virtual_keyboard_v1 *vkb;
static struct zwlr_virtual_pointer_v1 *vptr;
bool unfocus_windows(void) {
  if (!G.vkbd_name || !G.vptr_name || !G.seat) return false;
  if (!vkb) {
    static const char km[] = "xkb_keymap {\n"
      "xkb_keycodes \"u\" { minimum = 8; maximum = 9; <K1> = 9; };\n"
      "xkb_types \"u\" { include \"complete\" };\n"
      "xkb_compatibility \"u\" { include \"complete\" };\n"
      "xkb_symbols \"u\" { key <K1> { [ XF86Launch9 ] }; };\n};\n";
    int fd = memfd_create("unfocus-keymap", MFD_CLOEXEC);
    if (fd < 0 || write(fd, km, sizeof km) != sizeof km) { if (fd >= 0) close(fd); return false; }
    struct zwp_virtual_keyboard_manager_v1 *km_ = wl_registry_bind(G.reg, G.vkbd_name, &zwp_virtual_keyboard_manager_v1_interface, 1);
    struct zwlr_virtual_pointer_manager_v1 *pm = wl_registry_bind(G.reg, G.vptr_name, &zwlr_virtual_pointer_manager_v1_interface, 1);
    vkb = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(km_, G.seat);
    vptr = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(pm, G.seat);
    zwp_virtual_keyboard_v1_keymap(vkb, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, sizeof km);
    close(fd);
    zwp_virtual_keyboard_manager_v1_destroy(km_);
    zwlr_virtual_pointer_manager_v1_destroy(pm);
  }
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  uint64_t now = (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
  zwp_virtual_keyboard_v1_key(vkb, (uint32_t)now, 1, WL_KEYBOARD_KEY_STATE_PRESSED);
  zwp_virtual_keyboard_v1_key(vkb, (uint32_t)now, 1, WL_KEYBOARD_KEY_STATE_RELEASED);
  zwlr_virtual_pointer_v1_button(vptr, (uint32_t)now, 0x110, WL_POINTER_BUTTON_STATE_PRESSED);
  zwlr_virtual_pointer_v1_frame(vptr);
  zwlr_virtual_pointer_v1_button(vptr, (uint32_t)now, 0x110, WL_POINTER_BUTTON_STATE_RELEASED);
  zwlr_virtual_pointer_v1_frame(vptr);
  G.synth = 2; G.synth_ms = now;
  return true;
}

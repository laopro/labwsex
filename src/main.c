/* labwc-shell: conexion con Wayland, superficies, buffers, procesos y bucle de eventos */
#include "shell.h"
#include <math.h>
#include <xkbcommon/xkbcommon.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <signal.h>
#include <spawn.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include "ext-session-lock.h"
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>

struct G G;
extern char **environ;

/* ---------- utilidades ---------- */
char *path_join(const char *a, const char *b) {
  char *r;
  if (asprintf(&r, "%s/%s", a, b) < 0) abort();
  return r;
}
char *xdg_dir(const char *var, const char *def) {
  const char *x = getenv(var);
  return x && *x ? strdup(x) : path_join(G.home, def);
}
char *cache_file(const char *name) {
  char *base = xdg_dir("XDG_CACHE_HOME", ".cache"), *dir = path_join(base, "labwc-shell"), *p = path_join(dir, name);
  mkdir(base, 0700); mkdir(dir, 0700);
  free(base); free(dir);
  return p;
}
char *read_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "re");
  if (!f) return NULL;
  size_t cap = 256, n = 0, k;
  char *s = malloc(cap);
  if (!s) { fclose(f); return NULL; }
  while ((k = fread(s + n, 1, cap - n - 1, f)) > 0) {
    n += k;
    if (n + 1 >= cap) {
      char *next = cap < (16u << 20) ? realloc(s, cap * 2) : NULL;
      if (!next) { free(s); fclose(f); return NULL; }
      s = next; cap *= 2;
    }
  }
  fclose(f);
  s[n] = 0;
  if (len) *len = n;
  return s;
}
bool proc_running(const char *comm) {
  DIR *d = opendir("/proc");
  struct dirent *e;
  bool found = false;
  char p[64], buf[32];
  while (d && !found && (e = readdir(d))) {
    if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
    snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) continue;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n > 0) {
      buf[n] = 0;
      buf[strcspn(buf, "\n")] = 0;
      found = !strcmp(buf, comm);
    }
  }
  if (d) closedir(d);
  return found;
}

/* ---------- procesos ---------- */
typedef struct Child {
  struct Child *next;
  pid_t pid;
  void (*fn)(int status, void *data);
  void *data;
} Child;
static Child *children;

pid_t spawn(const char *const argv[], int in_fd) {
  posix_spawnattr_t a;
  posix_spawn_file_actions_t fa;
  sigset_t none;
  sigemptyset(&none);
  posix_spawnattr_init(&a);
  posix_spawnattr_setsigmask(&a, &none);
  posix_spawnattr_setflags(&a, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSID);
  posix_spawn_file_actions_init(&fa);
  int nul = open("/dev/null", O_RDWR | O_CLOEXEC);
  posix_spawn_file_actions_adddup2(&fa, in_fd >= 0 ? in_fd : nul, 0);
  posix_spawn_file_actions_adddup2(&fa, nul, 1);
  pid_t pid = -1;
  if (posix_spawnp(&pid, argv[0], &fa, &a, (char *const *)argv, environ)) pid = -1;
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&a);
  close(nul);
  return pid;
}
pid_t spawn_out(const char *const argv[], int out_fd) {
  posix_spawnattr_t a;
  posix_spawn_file_actions_t fa;
  sigset_t none;
  sigemptyset(&none);
  posix_spawnattr_init(&a);
  posix_spawnattr_setsigmask(&a, &none);
  posix_spawnattr_setflags(&a, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSID);
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&fa, out_fd, 1);
  pid_t pid = -1;
  if (posix_spawnp(&pid, argv[0], &fa, &a, (char *const *)argv, environ)) pid = -1;
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&a);
  return pid;
}
pid_t spawn_sh(const char *cmd) {
  const char *v[] = {"/bin/sh", "-c", cmd, NULL};
  return spawn(v, -1);
}
static void child_watch(pid_t pid, void (*fn)(int, void *), void *data) {
  Child *c = calloc(1, sizeof *c);
  c->pid = pid; c->fn = fn; c->data = data; c->next = children; children = c;
}
static int on_sigchld(sd_event_source *s, const struct signalfd_siginfo *si, void *u) {
  int st;
  pid_t pid;
  while ((pid = waitpid(-1, &st, WNOHANG)) > 0)
    for (Child **p = &children; *p; p = &(*p)->next)
      if ((*p)->pid == pid) {
        Child *c = *p;
        *p = c->next;
        c->fn(st, c->data);
        free(c);
        break;
      }
  return 0;
}
void wait_child(pid_t pid, void (*fn)(int, void *), void *data) { if (pid > 0) child_watch(pid, fn, data); }

typedef struct {
  CaptureFn fn;
  BinaryFn binary;
  void *data;
  char *out;
  size_t n;
} Cap;
static int cap_read(sd_event_source *s, int fd, uint32_t ev, void *u) {
  Cap *c = u;
  char b[4096];
  ssize_t k = read(fd, b, sizeof b);
  if (k > 0 && c->n + k <= (c->binary ? 8u << 20 : 1u << 20)) {
    c->out = realloc(c->out, c->n + k + 1);
    memcpy(c->out + c->n, b, k);
    c->n += k;
    c->out[c->n] = 0;
    return 0;
  }
  if (k < 0 && errno == EAGAIN) return 0;
  if (c->binary) c->binary(c->out, k == 0 ? c->n : 0, c->data);
  else c->fn(c->out ? c->out : "", 0, c->data);
  free(c->out); free(c);
  sd_event_source_disable_unref(s);
  close(fd);
  return 0;
}
static void capture_start(const char *const argv[], CaptureFn fn, BinaryFn binary, void *data) {
  int p[2];
  if (pipe2(p, O_CLOEXEC)) goto fail;
  if (fcntl(p[0], F_SETFL, O_NONBLOCK) < 0) { close(p[0]); close(p[1]); goto fail; }
  posix_spawnattr_t a;
  posix_spawn_file_actions_t fa;
  sigset_t none;
  sigemptyset(&none);
  posix_spawnattr_init(&a);
  posix_spawnattr_setsigmask(&a, &none);
  posix_spawnattr_setflags(&a, POSIX_SPAWN_SETSIGMASK);
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&fa, p[1], 1);
  posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
  pid_t pid;
  int r = posix_spawnp(&pid, argv[0], &fa, &a, (char *const *)argv, environ);
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&a);
  close(p[1]);
  if (r) { close(p[0]); goto fail; }
  Cap *c = calloc(1, sizeof *c);
  c->fn = fn; c->data = data; c->binary = binary;
  if (sd_event_add_io(G.ev, NULL, p[0], EPOLLIN, cap_read, c) >= 0) return;
  free(c);
  close(p[0]);
fail:
  if (binary) binary(NULL, 0, data);
  else fn("", -1, data);
}
void capture(const char *const argv[], CaptureFn fn, void *data) {
  capture_start(argv, fn, NULL, data);
}
void capture_binary(const char *const argv[], BinaryFn fn, void *data) {
  capture_start(argv, NULL, fn, data);
}
void panel(const char *what) { shell_command(what); }

/* ---------- ordenes de fuera (atajos de teclado): echo menu > $XDG_RUNTIME_DIR/labwc-shell.fifo ---------- */
static int on_fifo(sd_event_source *s, int fd, uint32_t rev, void *u) {
  static char acc[256];
  static size_t n;
  char b[128];
  ssize_t k;
  while ((k = read(fd, b, sizeof b)) > 0)
    for (ssize_t i = 0; i < k; i++) {
      if (b[i] == '\n') { acc[n] = 0; if (n) shell_command(acc); n = 0; }
      else if (n < sizeof acc - 1) acc[n++] = b[i];
    }
  return 0;
}
static void fifo_init(void) {
  char *p = path_join(G.rt, "labwc-shell.fifo");
  unlink(p);
  if (!mkfifo(p, 0600)) {
    int fd = open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC); /* RDWR: nunca se queda sin lector */
    if (fd >= 0) sd_event_add_io(G.ev, NULL, fd, EPOLLIN, on_fifo, NULL);
  }
  free(p);
}
sd_event_source *timer_after(uint64_t ms, sd_event_time_handler_t fn, void *data) {
  sd_event_source *s = NULL;
  uint64_t now;
  sd_event_now(G.ev, CLOCK_MONOTONIC, &now);
  sd_event_add_time(G.ev, &s, CLOCK_MONOTONIC, now + ms * 1000, 10000, fn, data);
  return s;
}

/* ---------- buffers ---------- */
static void buf_release(void *d, struct wl_buffer *b) { ((Buf *)d)->busy = false; }
static const struct wl_buffer_listener BUF_EV = {buf_release};
static void buf_free(Buf *b) {
  if (b->img) pixman_image_unref(b->img);
  if (b->b) wl_buffer_destroy(b->b);
  if (b->data) munmap(b->data, b->size);
  memset(b, 0, sizeof *b);
}
static bool buf_alloc(Buf *b, int w, int h, bool half) {
  buf_free(b);
  int stride = half ? (w * 2 + 3) & ~3 : w * 4;
  size_t size = (size_t)stride * h;
  int fd = memfd_create("labwc-shell", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, size) < 0) { if (fd >= 0) close(fd); return false; }
  b->data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (b->data == MAP_FAILED) { b->data = NULL; close(fd); return false; }
  struct wl_shm_pool *pool = wl_shm_create_pool(G.shm, fd, size);
  b->b = wl_shm_pool_create_buffer(pool, 0, w, h, stride, half ? WL_SHM_FORMAT_RGB565 : WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);
  wl_buffer_add_listener(b->b, &BUF_EV, b);
  b->size = size; b->w = w; b->h = h; b->stride = stride;
  b->img = pixman_image_create_bits_no_clear(half ? PIXMAN_r5g6b5 : PIXMAN_a8r8g8b8, w, h, b->data, stride);
  if (half) pixman_image_set_dither(b->img, PIXMAN_DITHER_ORDERED_BLUE_NOISE_64);
  return true;
}
static uint32_t tile_hash(const uint8_t *px, int stride, int bpp, int W, int H, int tx, int ty) {
  uint32_t h = 2166136261u;
  int x0 = tx * 64 * bpp, x1 = MIN(W, tx * 64 + 64) * bpp;
  for (int y = ty * 64; y < MIN(H, ty * 64 + 64); y++) {
    const uint8_t *r = px + (size_t)y * stride;
    for (int x = x0; x + 4 <= x1; x += 4) h = (h ^ *(const uint32_t *)(r + x)) * 16777619u;
    if (x1 & 3) h = (h ^ *(const uint16_t *)(r + x1 - 2)) * 16777619u;
  }
  return h;
}
static void surf_render(Surf *f) {
  if (!f->configured || !f->paint || !f->w || !f->h) return;
  int W = f->w * f->scale, H = f->h * f->scale;
  Buf *b = !f->buf[0].busy ? &f->buf[0] : !f->buf[1].busy ? &f->buf[1] : NULL;
  if (!b) return; /* ambos en uso: se dibuja al liberarse uno */
  int bi = b - f->buf, oi = !bi;
  bool fresh = false;
  bool half = f->rgb565 && G.rgb565;
  if (b->w != W || b->h != H || (b->stride == W * 4) == half) {
    if (!buf_alloc(b, W, H, half)) return;
    fresh = true;
    /* el otro buffer tiene el tamano viejo: liberarlo si no lo usa el compositor */
    Buf *o = &f->buf[oi];
    if (!o->busy) buf_free(o);
  }
  int ntx = (W + 63) / 64, nty = (H + 63) / 64;
  bool newtiles = !f->tiles || f->ntx != ntx || f->nty != nty;
  if (newtiles) {
    free(f->tiles);
    f->tiles = calloc((size_t)ntx * nty, sizeof *f->tiles);
    f->ntx = ntx; f->nty = nty;
  }
  /* Solo lo que cambio (surf_dirty_rect): se recorta el dibujo a ese rectangulo. Si no se sabe, todo. */
  int *d = f->dmg[bi];
  bool part = !fresh && !f->force && !f->dfull[bi] && d[2] > d[0] && d[3] > d[1] && !newtiles;
  int S = f->scale, cx = 0, cy = 0, cw = W, ch = H;
  if (part) {
    cx = MAX(0, d[0] * S); cy = MAX(0, d[1] * S);
    cw = MIN(W, d[2] * S) - cx; ch = MIN(H, d[3] * S) - cy;
    if (cw <= 0 || ch <= 0) { f->dirty = false; memset(d, 0, sizeof f->dmg[bi]); return; }
    pixman_region32_t r;
    pixman_region32_init_rect(&r, cx, cy, cw, ch);
    pixman_image_set_clip_region32(b->img, &r);
    pixman_region32_fini(&r);
  }
  pixman_color_t clear = {0};
  pixman_image_t *src = pixman_image_create_solid_fill(&clear);
  pixman_image_composite32(PIXMAN_OP_SRC, src, NULL, b->img, 0, 0, 0, 0, cx, cy, cw, ch);
  pixman_image_unref(src);
  Ctx c = {b->img, f->scale};
  f->paint(f, &c);
  if (part) pixman_image_set_clip_region32(b->img, NULL);
  f->dirty = false;
  memset(d, 0, sizeof f->dmg[bi]);
  f->dfull[bi] = false;
  /* Ahorro de bateria: comparar con el dibujo anterior por cuadros de 64 px (solo los de la zona dibujada).
   * Si nada cambio no se manda nada (labwc ni se entera); si cambio un pedazo, solo ese se sube a la GPU. */
  int tx0 = cx / 64, ty0 = cy / 64, tx1 = (cx + cw - 1) / 64, ty1 = (cy + ch - 1) / 64;
  int x0 = ntx, y0 = nty, x1 = -1, y1 = -1;
  bool full = f->force || newtiles;
  const uint8_t *px = b->data;
  for (int ty = ty0; ty <= ty1 && f->tiles; ty++)
    for (int tx = tx0; tx <= tx1; tx++) {
      uint32_t h = tile_hash(px, b->stride, half ? 2 : 4, W, H, tx, ty), *t = &f->tiles[ty * ntx + tx];
      if (*t != h) { *t = h; x0 = MIN(x0, tx); x1 = MAX(x1, tx); y0 = MIN(y0, ty); y1 = MAX(y1, ty); }
    }
  f->force = false;
  if (!full && x1 < 0) return; /* identico a lo que ya se ve */
  wl_surface_set_buffer_scale(f->s, f->scale);
  wl_surface_attach(f->s, b->b, 0, 0);
  if (full || !f->tiles) wl_surface_damage_buffer(f->s, 0, 0, W, H);
  else wl_surface_damage_buffer(f->s, x0 * 64, y0 * 64, (x1 - x0 + 1) * 64, (y1 - y0 + 1) * 64);
  wl_surface_commit(f->s);
  b->busy = true;
}
void surf_dirty(Surf *f) { f->dirty = true; f->dfull[0] = f->dfull[1] = true; }
void surf_dirty_rect(Surf *f, int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  f->dirty = true;
  for (int i = 0; i < 2; i++) {
    if (f->dfull[i]) continue;
    int *d = f->dmg[i];
    if (d[2] <= d[0] || d[3] <= d[1]) { d[0] = x; d[1] = y; d[2] = x + w; d[3] = y + h; }
    else { d[0] = MIN(d[0], x); d[1] = MIN(d[1], y); d[2] = MAX(d[2], x + w); d[3] = MAX(d[3], y + h); }
  }
}

/* ---------- superficies ---------- */
static void ls_configure(void *d, struct zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h) {
  Surf *f = d;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  bool changed = !f->configured || (int)w != f->w || (int)h != f->h;
  if (w) f->w = w;
  if (h) f->h = h;
  f->configured = true;
  if (f->on_configure) { if (changed) f->on_configure(f); else wl_surface_commit(f->s); }
  else { if (changed && f->on_resize) f->on_resize(f); surf_dirty(f); f->force = true; }
}
static void ls_closed(void *d, struct zwlr_layer_surface_v1 *ls) {
  Surf *f = d;
  if (f->closed) f->closed(f);
}
static const struct zwlr_layer_surface_v1_listener LS_EV = {ls_configure, ls_closed};

void surf_init(Surf *f) { /* f: en ceros o ya usada */
  if (f->s) surf_destroy(f); /* seguia viva: borrarla sin sacarla de la lista la dejaria dando vueltas sobre si misma */
  memset(f, 0, sizeof *f);
  wl_list_init(&f->link);
}

/* superficies sin pantalla fija (menu Inicio, avisos): usar la escala de la pantalla donde caen */
static void s_enter(void *d, struct wl_surface *s, struct wl_output *wo) {
  Surf *f = d;
  Output *o;
  wl_list_for_each(o, &G.outputs, link) if (o->wl == wo) {
    f->out = o;
    if (f->scale != o->scale) { f->scale = o->scale; surf_dirty(f); f->force = true; }
  }
}
static void s_leave(void *d, struct wl_surface *s, struct wl_output *wo) {}
static const struct wl_surface_listener SURF_EV = {s_enter, s_leave};

static int out_scale(Output *o) {
  if (o) return o->scale;
  Output *x;
  int s = 1;
  wl_list_for_each(x, &G.outputs, link) { s = x->scale; break; }
  return s;
}
void surf_plain(Surf *f, int w, int h) {
  f->scale = out_scale(f->out);
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_add_listener(f->s, &SURF_EV, f);
  f->w = w; f->h = h; f->configured = true; surf_dirty(f); f->force = true;
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}
void surf_layer(Surf *f, Output *o, uint32_t layer, uint32_t anchor, int w, int h, int zone, const char *ns) {
  f->out = o;
  f->scale = out_scale(o);
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_add_listener(f->s, &SURF_EV, f);
  f->ls = zwlr_layer_shell_v1_get_layer_surface(G.layer, f->s, o ? o->wl : NULL, layer, ns);
  zwlr_layer_surface_v1_set_anchor(f->ls, anchor);
  zwlr_layer_surface_v1_set_size(f->ls, w, h);
  zwlr_layer_surface_v1_set_exclusive_zone(f->ls, zone);
  zwlr_layer_surface_v1_add_listener(f->ls, &LS_EV, f);
  f->w = w; f->h = h;
  wl_surface_commit(f->s);
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}
static void lks_configure(void *d, struct ext_session_lock_surface_v1 *l, uint32_t serial, uint32_t w, uint32_t h) {
  Surf *f = d;
  ext_session_lock_surface_v1_ack_configure(l, serial);
  if (w) f->w = w;
  if (h) f->h = h;
  f->configured = true; surf_dirty(f); f->force = true;
}
static const struct ext_session_lock_surface_v1_listener LKS_EV = {lks_configure};
void surf_lock(Surf *f, Output *o, struct ext_session_lock_v1 *lk) {
  f->out = o;
  f->scale = out_scale(o);
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_add_listener(f->s, &SURF_EV, f);
  f->lks = ext_session_lock_v1_get_lock_surface(lk, f->s, o->wl);
  ext_session_lock_surface_v1_add_listener(f->lks, &LKS_EV, f);
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}
void surf_resize(Surf *f, int w, int h) {
  if (f->ls && (w != f->w || h != f->h)) {
    zwlr_layer_surface_v1_set_size(f->ls, w, h);
    f->configured = false;
    wl_surface_commit(f->s);
  }
}

static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial) {
  Surf *f = d;
  xdg_surface_ack_configure(xs, serial);
  f->configured = true;
  surf_dirty(f);
  f->force = true;
}
static const struct xdg_surface_listener XS_EV = {xs_configure};
static void xp_configure(void *d, struct xdg_popup *p, int32_t x, int32_t y, int32_t w, int32_t h) {
  Surf *f = d;
  if (w > 0) f->w = w;
  if (h > 0) f->h = h;
}
static void xp_done(void *d, struct xdg_popup *p) {
  Surf *f = d;
  if (f->closed) f->closed(f);
}
static void xp_repositioned(void *d, struct xdg_popup *p, uint32_t t) {}
static struct xdg_positioner *bar_positioner(int ax, int ay, int aw, int ah, int w, int h, bool up);
/* mismo lugar, otro alto (una lista que se despliega); sin soporte se queda como esta y se desplaza */
bool surf_popup_resize(Surf *f, int ax, int ay, int aw, int ah, int w, int h, bool up) {
  if (!f->xp || xdg_popup_get_version(f->xp) < 3) return false;
  if (w == f->w && h == f->h) return true;
  struct xdg_positioner *p = bar_positioner(ax, ay, aw, ah, w, h, up);
  xdg_popup_reposition(f->xp, p, 0);
  xdg_positioner_destroy(p);
  return true;
}
static const struct xdg_popup_listener XP_EV = {xp_configure, xp_done, xp_repositioned};

static struct xdg_positioner *bar_positioner(int ax, int ay, int aw, int ah, int w, int h, bool up) {
  struct xdg_positioner *p = xdg_wm_base_create_positioner(G.wm);
  xdg_positioner_set_size(p, w, h);
  xdg_positioner_set_anchor_rect(p, ax, ay, MAX(aw, 1), MAX(ah, 1));
  xdg_positioner_set_anchor(p, up ? XDG_POSITIONER_ANCHOR_TOP_LEFT : XDG_POSITIONER_ANCHOR_BOTTOM_LEFT);
  xdg_positioner_set_gravity(p, up ? XDG_POSITIONER_GRAVITY_TOP_RIGHT : XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
  xdg_positioner_set_constraint_adjustment(p, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y |
                                                  XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
  return p;
}
void surf_popup(Surf *f, Surf *parent, int ax, int ay, int aw, int ah, int w, int h, bool up) {
  f->out = parent->out;
  f->scale = parent->scale;
  f->w = w; f->h = h;
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_set_user_data(f->s, f);
  f->xs = xdg_wm_base_get_xdg_surface(G.wm, f->s);
  xdg_surface_add_listener(f->xs, &XS_EV, f);
  struct xdg_positioner *p = bar_positioner(ax, ay, aw, ah, w, h, up);
  f->xp = xdg_surface_get_popup(f->xs, NULL, p);
  xdg_positioner_destroy(p);
  xdg_popup_add_listener(f->xp, &XP_EV, f);
  zwlr_layer_surface_v1_get_popup(parent->ls, f->xp);
  if (!G.popup_nograb) xdg_popup_grab(f->xp, G.seat, G.serial);
  G.popup_nograb = false;
  wl_surface_commit(f->s);
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}

/* submenu: popup hijo de otro popup, a la derecha del renglon (a la izquierda si no cabe) */
void surf_subpopup(Surf *f, Surf *parent, int ax, int ay, int aw, int ah, int w, int h) {
  f->out = parent->out;
  f->scale = parent->scale;
  f->w = w; f->h = h;
  f->s = wl_compositor_create_surface(G.comp);
  wl_surface_set_user_data(f->s, f);
  f->xs = xdg_wm_base_get_xdg_surface(G.wm, f->s);
  xdg_surface_add_listener(f->xs, &XS_EV, f);
  struct xdg_positioner *p = xdg_wm_base_create_positioner(G.wm);
  xdg_positioner_set_size(p, w, h);
  xdg_positioner_set_anchor_rect(p, ax, ay, MAX(aw, 1), MAX(ah, 1));
  xdg_positioner_set_anchor(p, XDG_POSITIONER_ANCHOR_TOP_RIGHT);
  xdg_positioner_set_gravity(p, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
  xdg_positioner_set_constraint_adjustment(p, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
  f->xp = xdg_surface_get_popup(f->xs, parent->xs, p);
  xdg_positioner_destroy(p);
  xdg_popup_add_listener(f->xp, &XP_EV, f);
  wl_surface_commit(f->s);
  wl_list_remove(&f->link);
  wl_list_insert(&G.surfs, &f->link);
}

void surf_destroy(Surf *f) {
  if (G.focus == f) G.focus = NULL;
  wl_list_remove(&f->link);
  wl_list_init(&f->link);
  if (f->xp) xdg_popup_destroy(f->xp);
  if (f->xs) xdg_surface_destroy(f->xs);
  if (f->lks) ext_session_lock_surface_v1_destroy(f->lks);
  if (f->ls) zwlr_layer_surface_v1_destroy(f->ls);
  if (f->s) wl_surface_destroy(f->s);
  buf_free(&f->buf[0]);
  buf_free(&f->buf[1]);
  free(f->tiles);
  f->tiles = NULL;
  f->xp = NULL; f->xs = NULL; f->ls = NULL; f->lks = NULL; f->s = NULL;
  f->configured = false;
}

/* ---------- teclado: solo mientras un panel pide escribir (contrasena Wi-Fi) ---------- */
static struct wl_keyboard *kbd;
static struct xkb_context *xkb_ctx;
static struct xkb_keymap *xkb_map;
static struct xkb_state *xkb_st;
static void k_keymap(void *d, struct wl_keyboard *k, uint32_t fmt, int32_t fd, uint32_t size) {
  if (fmt != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) { close(fd); return; }
  char *m = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (m == MAP_FAILED) return;
  if (!xkb_ctx) xkb_ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  struct xkb_keymap *km = xkb_ctx ? xkb_keymap_new_from_string(xkb_ctx, m, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
  munmap(m, size);
  if (!km) return;
  if (xkb_st) xkb_state_unref(xkb_st);
  if (xkb_map) xkb_keymap_unref(xkb_map);
  xkb_map = km;
  xkb_st = xkb_state_new(km);
}
static int rep_rate = 25, rep_delay = 600;
static uint32_t rep_key;
static sd_event_source *rep_timer;
static void key_dispatch(uint32_t key) {
  if (!xkb_st) return;
  char u[16] = "";
  xkb_keysym_t sym = xkb_state_key_get_one_sym(xkb_st, key + 8);
  xkb_state_key_get_utf8(xkb_st, key + 8, u, sizeof u);
  if (lock_active()) lock_key(sym, u);
  else if (snip_open()) snip_key(sym);
  else if (launcher_open()) launcher_key(sym, u);
  else if (menu_is_open()) menu_key(sym);
  else if (desk_key(sym, u)) {}
  else pane_key(sym, u);
}
static void rep_stop(void) {
  if (rep_timer) { sd_event_source_disable_unref(rep_timer); rep_timer = NULL; }
  rep_key = 0;
}
static int rep_fire(sd_event_source *s, uint64_t t, void *u) {
  if (!rep_key || !kbd) { rep_stop(); return 0; }
  key_dispatch(rep_key);
  uint64_t now;
  sd_event_now(G.ev, CLOCK_MONOTONIC, &now);
  sd_event_source_set_time(s, now + 1000000 / MAX(1, rep_rate));
  sd_event_source_set_enabled(s, SD_EVENT_ON);
  return 0;
}
bool kb_ctrl(void) { return xkb_st && xkb_state_mod_name_is_active(xkb_st, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0; }
bool kb_shift(void) { return xkb_st && xkb_state_mod_name_is_active(xkb_st, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0; }
static void k_enter(void *d, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s, struct wl_array *keys) { desk_kfocus(s, true); }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s) {
  rep_stop();
  launcher_focus_lost(s);
  desk_kfocus(s, false);
}
static void k_key(void *d, struct wl_keyboard *k, uint32_t serial, uint32_t t, uint32_t key, uint32_t state) {
  if (state != WL_KEYBOARD_KEY_STATE_PRESSED) { if (key == rep_key) rep_stop(); return; }
  if (!xkb_st) return;
  rep_stop();
  key_dispatch(key);
  if (kbd && xkb_map && xkb_keymap_key_repeats(xkb_map, key + 8) && rep_rate > 0) {
    rep_key = key;
    rep_timer = timer_after(rep_delay, rep_fire, NULL);
  }
}
static void k_mods(void *d, struct wl_keyboard *k, uint32_t serial, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group) {
  if (xkb_st) xkb_state_update_mask(xkb_st, dep, lat, lock, 0, 0, group);
}
static void k_repeat(void *d, struct wl_keyboard *k, int32_t rate, int32_t delay) { rep_rate = rate; rep_delay = delay; }
static const struct wl_keyboard_listener K_EV = {k_keymap, k_enter, k_leave, k_key, k_mods, k_repeat};
static bool want_kb, has_kb; /* has_kb: el asiento tiene teclado (en sesiones sin teclado pedirlo es un error) */
static void kb_bind(void) {
  if (kbd || !G.seat || !has_kb) return;
  kbd = wl_seat_get_keyboard(G.seat);
  wl_keyboard_add_listener(kbd, &K_EV, NULL);
}
void kb_acquire(void) {
  want_kb = true;
  kb_bind();
}
void kb_release(void) {
  if (lock_active() || launcher_open() || snip_open() || pane_open() || menu_is_open() || desk_wants_kb()) return; /* otro lo sigue usando */
  want_kb = false;
  rep_stop();
  if (kbd) { wl_keyboard_release(kbd); kbd = NULL; }
  if (xkb_st) { xkb_state_unref(xkb_st); xkb_st = NULL; }
  if (xkb_map) { xkb_keymap_unref(xkb_map); xkb_map = NULL; }
  if (xkb_ctx) { xkb_context_unref(xkb_ctx); xkb_ctx = NULL; }
}

/* ---------- puntero ---------- */
static int dir_acc;
static bool axis_wheel = true;
/* touchpad: al soltar el dedo rapido, la lista sigue un rato y se frena (como en el celular) */
static double kv; /* px por ms */
static uint32_t kt;
static sd_event_source *kin;
static void kin_stop(void) { if (kin) { sd_event_source_disable_unref(kin); kin = NULL; } }
static int kin_tick(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  kin = NULL;
  if (!G.focus || !G.focus->scroll_px || fabs(kv) < 0.05) return 0;
  G.focus->scroll_px(G.focus, G.px, G.py, kv * 16);
  kv *= 0.95;
  kin = timer_after(16, kin_tick, NULL);
  return 0;
}
static uint32_t enter_serial;
/* cambiar la forma del puntero mientras esta encima (bordes para cambiar el tamano del Inicio) */
void surf_cursor(Surf *f, int shape) {
  if (f->cursor == shape) return;
  f->cursor = shape;
  if (G.cursor_dev && G.focus == f) wp_cursor_shape_device_v1_set_shape(G.cursor_dev, enter_serial, shape ? shape : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
}
void pointer_surface(struct wl_surface *s, int hx, int hy) {
  if (!G.pointer) return;
  if (s) wl_pointer_set_cursor(G.pointer, enter_serial, s, hx, hy);
  else if (G.cursor_dev) wp_cursor_shape_device_v1_set_shape(G.cursor_dev, enter_serial, G.focus && G.focus->cursor ? G.focus->cursor : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
}
static void p_enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
  enter_serial = serial;
  G.focus = s ? wl_surface_get_user_data(s) : NULL;
  G.px = wl_fixed_to_int(x); G.py = wl_fixed_to_int(y);
  if (G.cursor_dev) wp_cursor_shape_device_v1_set_shape(G.cursor_dev, serial, G.focus && G.focus->cursor ? G.focus->cursor : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
  if (G.focus && G.focus->motion) G.focus->motion(G.focus, G.px, G.py);
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s) {
  kin_stop();
  Surf *f = s ? wl_surface_get_user_data(s) : NULL;
  if (f && f->leave) f->leave(f);
  if (G.focus == f) G.focus = NULL;
}
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
  G.px = wl_fixed_to_int(x); G.py = wl_fixed_to_int(y);
  if (G.focus && G.focus->motion) G.focus->motion(G.focus, G.px, G.py);
}
static void p_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t t, uint32_t button, uint32_t state) {
  kin_stop();
  if (G.synth > 0) { /* el clic con el que el escritorio recupera el teclado */
    G.synth--;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    if ((uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 - G.synth_ms < 500) return;
    G.synth = 0;
  }
  G.serial = serial;
  if (state == WL_POINTER_BUTTON_STATE_PRESSED && G.focus && G.focus->press) G.focus->press(G.focus, G.px, G.py, button, serial);
  else if (state == WL_POINTER_BUTTON_STATE_RELEASED && G.focus && G.focus->release) G.focus->release(G.focus, G.px, G.py, button);
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t axis, wl_fixed_t v) {
  if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL) return;
  if (G.focus && G.focus->scroll_px) { /* rueda: un paso son 15; touchpad: lo que se mueve el dedo */
    double px = wl_fixed_to_double(v) * (axis_wheel ? 4 : 1.5);
    kin_stop();
    if (!axis_wheel) { uint32_t dt = t - kt; kv = kt && dt > 0 && dt < 100 ? 0.6 * kv + 0.4 * px / dt : 0; kt = t; }
    G.focus->scroll_px(G.focus, G.px, G.py, px);
    return;
  }
  dir_acc += wl_fixed_to_int(v);
  while (abs(dir_acc) >= 10) {
    int dir = dir_acc > 0 ? 1 : -1;
    dir_acc -= dir * 10;
    if (G.focus && G.focus->scroll) G.focus->scroll(G.focus, G.px, G.py, dir);
  }
}
static void p_frame(void *d, struct wl_pointer *p) {}
static void p_source(void *d, struct wl_pointer *p, uint32_t s) { axis_wheel = s == WL_POINTER_AXIS_SOURCE_WHEEL; }
static void p_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) {
  dir_acc = 0;
  kt = 0;
  if (a == WL_POINTER_AXIS_VERTICAL_SCROLL && !axis_wheel && G.focus && G.focus->scroll_px && fabs(kv) > 0.3) { kin_stop(); kin = timer_after(16, kin_tick, NULL); }
}
static void p_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v) {}
static const struct wl_pointer_listener P_EV = {p_enter, p_leave, p_motion, p_button, p_axis, p_frame, p_source, p_stop, p_discrete};

static void seat_caps(void *d, struct wl_seat *s, uint32_t caps) {
  has_kb = caps & WL_SEAT_CAPABILITY_KEYBOARD;
  if (has_kb && want_kb) kb_bind();
  else if (!has_kb && kbd) { rep_stop(); wl_keyboard_release(kbd); kbd = NULL; }
  bool has = caps & WL_SEAT_CAPABILITY_POINTER;
  if (has && !G.pointer) {
    G.pointer = wl_seat_get_pointer(s);
    wl_pointer_add_listener(G.pointer, &P_EV, NULL);
    if (G.cursor) G.cursor_dev = wp_cursor_shape_manager_v1_get_pointer(G.cursor, G.pointer);
  } else if (!has && G.pointer) {
    if (G.cursor_dev) wp_cursor_shape_device_v1_destroy(G.cursor_dev);
    wl_pointer_release(G.pointer);
    G.pointer = NULL; G.cursor_dev = NULL;
  }
}
static void seat_name(void *d, struct wl_seat *s, const char *n) {}
static const struct wl_seat_listener SEAT_EV = {seat_caps, seat_name};

/* ---------- arrastrar y soltar: solo para saber sobre que boton de la barra pasa el archivo ---------- */
static struct wl_data_offer *dnd_offer, *new_offer, *uri_offer;
static Surf *dnd_surf;
static void of_offer(void *d, struct wl_data_offer *o, const char *mime) { if (!strcmp(mime, "text/uri-list")) uri_offer = o; }
static void of_src_actions(void *d, struct wl_data_offer *o, uint32_t a) {}
static void of_action(void *d, struct wl_data_offer *o, uint32_t a) {}
static const struct wl_data_offer_listener OF_EV = {of_offer, of_src_actions, of_action};
static void dnd_drop_offer(void) {
  desk_dnd_leave();
  if (dnd_offer) wl_data_offer_destroy(dnd_offer);
  if (uri_offer == dnd_offer) uri_offer = NULL;
  dnd_offer = NULL; dnd_surf = NULL;
  bar_dnd_end();
}
static void dd_offer(void *d, struct wl_data_device *dd, struct wl_data_offer *o) {
  if (new_offer) { if (uri_offer == new_offer) uri_offer = NULL; wl_data_offer_destroy(new_offer); } /* nunca se uso */
  new_offer = o;
  wl_data_offer_add_listener(o, &OF_EV, NULL);
}
static void dd_enter(void *d, struct wl_data_device *dd, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o) {
  dnd_drop_offer();
  dnd_offer = o;
  if (o == new_offer) new_offer = NULL;
  dnd_surf = s ? wl_surface_get_user_data(s) : NULL;
  if (dnd_surf && o && desk_dnd_enter(dnd_surf, wl_fixed_to_int(x), wl_fixed_to_int(y), o, serial, o == uri_offer)) return;
  if (dnd_surf && dnd_surf->data) bar_dnd_motion(dnd_surf, wl_fixed_to_int(x), wl_fixed_to_int(y));
}
static void dd_leave(void *d, struct wl_data_device *dd) { dnd_drop_offer(); }
static void dd_motion(void *d, struct wl_data_device *dd, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
  desk_dnd_motion(wl_fixed_to_int(x), wl_fixed_to_int(y));
  if (dnd_surf && dnd_surf->data) bar_dnd_motion(dnd_surf, wl_fixed_to_int(x), wl_fixed_to_int(y));
}
static void dd_drop(void *d, struct wl_data_device *dd) {
  if (dnd_offer) desk_dnd_drop(dnd_offer);
  dnd_drop_offer();
}
static void dd_selection(void *d, struct wl_data_device *dd, struct wl_data_offer *o) { /* portapapeles: no nos interesa */
  if (o && o == new_offer) { if (uri_offer == o) uri_offer = NULL; wl_data_offer_destroy(o); new_offer = NULL; }
}
static const struct wl_data_device_listener DD_EV = {dd_offer, dd_enter, dd_leave, dd_motion, dd_drop, dd_selection};

/* ---------- pantallas ---------- */
static void o_geometry(void *d, struct wl_output *o, int32_t x, int32_t y, int32_t pw, int32_t ph, int32_t sp, const char *mk, const char *md, int32_t t) {}
static void o_mode(void *d, struct wl_output *o, uint32_t f, int32_t w, int32_t h, int32_t r) {}
static void o_done(void *d, struct wl_output *wo) {
  Output *o = d;
  if (!o->wall.s) wall_create(o);
  if (lock_active()) lock_now(); /* pantalla nueva estando bloqueado: tambien lleva su pantalla de bloqueo */
  screens_changed();
  if (!o->bar.s) bars_sync();
  else if (o->bar.scale != o->scale) {
    o->bar.scale = o->scale; surf_dirty(&o->bar);
    o->wall.scale = o->scale;
    if (o->wall.on_configure) o->wall.on_configure(&o->wall);
  }
}
static void o_scale(void *d, struct wl_output *wo, int32_t s) { ((Output *)d)->scale = s; }
static void o_name(void *d, struct wl_output *o, const char *n) { snprintf(((Output *)d)->conn, sizeof ((Output *)d)->conn, "%s", n); }
static void o_desc(void *d, struct wl_output *o, const char *n) {}
static const struct wl_output_listener OUT_EV = {o_geometry, o_mode, o_done, o_scale, o_name, o_desc};

static void shm_format(void *d, struct wl_shm *s, uint32_t f) { if (f == WL_SHM_FORMAT_RGB565) G.rgb565 = true; }
static const struct wl_shm_listener SHM_EV = {shm_format};

static void wm_ping(void *d, struct xdg_wm_base *wm, uint32_t serial) { xdg_wm_base_pong(wm, serial); }
static const struct xdg_wm_base_listener WM_EV = {wm_ping};

static void global(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t ver) {
#define IS(x) !strcmp(iface, x##_interface.name)
#define BIND(x, v) wl_registry_bind(r, name, &x##_interface, MIN(ver, v))
  if (IS(wl_compositor)) G.comp = BIND(wl_compositor, 4);
  else if (IS(wl_shm)) { G.shm = BIND(wl_shm, 1); wl_shm_add_listener(G.shm, &SHM_EV, NULL); }
  else if (IS(zwlr_layer_shell_v1)) G.layer = BIND(zwlr_layer_shell_v1, 4);
  else if (IS(xdg_wm_base)) { G.wm = BIND(xdg_wm_base, 3); /* 3: un popup puede cambiar de tamano (reposition) */ xdg_wm_base_add_listener(G.wm, &WM_EV, NULL); }
  else if (IS(wp_viewporter)) G.vp = BIND(wp_viewporter, 1);
  else if (IS(zwlr_foreign_toplevel_manager_v1)) G.ftm = BIND(zwlr_foreign_toplevel_manager_v1, 3);
  else if (!strcmp(iface, "zwlr_output_power_manager_v1")) G.opm_name = name;
  else if (!strcmp(iface, "zwlr_gamma_control_manager_v1")) G.gamma_name = name;
  else if (!strcmp(iface, "zwp_virtual_keyboard_manager_v1")) G.vkbd_name = name;
  else if (!strcmp(iface, "zwlr_virtual_pointer_manager_v1")) G.vptr_name = name;
  else if (!strcmp(iface, "ext_session_lock_manager_v1")) G.lock_name = name;
  else if (!strcmp(iface, "ext_foreign_toplevel_list_v1")) G.extl_name = name;
  else if (!strcmp(iface, "ext_foreign_toplevel_image_capture_source_manager_v1")) G.tcap_name = name;
  else if (!strcmp(iface, "ext_image_copy_capture_manager_v1")) G.ccap_name = name;
  else if (IS(wp_cursor_shape_manager_v1)) G.cursor = BIND(wp_cursor_shape_manager_v1, 1);
  else if (IS(ext_idle_notifier_v1)) G.idle = BIND(ext_idle_notifier_v1, 1);
  else if (IS(ext_data_control_manager_v1)) G.dctl = BIND(ext_data_control_manager_v1, 1);
  else if (IS(wl_data_device_manager)) G.ddm = BIND(wl_data_device_manager, 3);
  else if (IS(wl_seat) && !G.seat) { G.seat = BIND(wl_seat, 7); wl_seat_add_listener(G.seat, &SEAT_EV, NULL); }
  else if (IS(wl_output)) {
    Output *o = calloc(1, sizeof *o);
    o->name = name; o->scale = 1;
    surf_init(&o->bar); surf_init(&o->wall);
    o->wl = BIND(wl_output, 4);
    wl_output_add_listener(o->wl, &OUT_EV, o);
    wl_list_insert(G.outputs.prev, &o->link);
    if (S.night) night_apply();
  }
}
static void global_remove(void *d, struct wl_registry *r, uint32_t name) {
  Output *o, *t;
  wl_list_for_each_safe(o, t, &G.outputs, link) if (o->name == name) {
    /* cerrar lo abierto antes de destruir la barra de la que cuelga */
    menu_close();
    pane_close();
    if (tray_box_open()) tray_box(NULL, 0, 0); /* con ella abierta solo la cierra */
    launcher_close();
    snip_close();
    lock_output_gone(o);
    bar_destroy(o);
    night_output_gone(o);
    desk_output_gone(o);
    if (o->wall.data) wp_viewport_destroy(o->wall.data);
    surf_destroy(&o->wall);
    wl_output_release(o->wl);
    Surf *f;
    wl_list_for_each(f, &G.surfs, link) if (f->out == o) f->out = NULL;
    wl_list_remove(&o->link);
    free(o);
    screens_changed();
    bars_sync(); /* si era la principal, la barra pasa a otra */
    desk_screen(); /* los iconos pasan a otra pantalla */
  }
}
static const struct wl_registry_listener REG_EV = {global, global_remove};

void bar_dirty_all(void) {
  Output *o;
  wl_list_for_each(o, &G.outputs, link) surf_dirty(&o->bar);
}

/* ---------- bucle ---------- */
static int on_wayland(sd_event_source *s, int fd, uint32_t ev, void *u) {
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
static void stuck_init(void) {
  struct sigaction sa = {.sa_handler = on_stuck, .sa_flags = SA_RESTART};
  struct itimerval it = {{3, 0}, {3, 0}};
  sigaction(SIGVTALRM, &sa, NULL);
  setitimer(ITIMER_VIRTUAL, &it, NULL);
}
static void on_wait(int sig) { signal(SIGABRT, SIG_DFL); abort(); }
/* el bucle de sd-event, con un limite por vuelta: 20 s esperando algo (un disco de red, un programa) tambien es estar
 * trabada. La alarma solo existe mientras se trabaja; en reposo no hay nada armado. */
static int loop(void) {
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
static int on_post(sd_event_source *s, void *u) {
  turns = (turns + 1) & 0xffffff;
  wl_display_dispatch_pending(G.dpy);
  Surf *f;
  bool drew = false;
  wl_list_for_each(f, &G.surfs, link) if (f->dirty) { surf_render(f); if (!live_bar(f) || f->buf[1].b) drew = true; }
  if (drew) {
    sd_event_now(G.ev, CLOCK_MONOTONIC, &last_draw);
    if (!trim_t) trim_t = timer_after(3000, trim_fire, NULL);
  }
  if (wl_display_flush(G.dpy) < 0 && errno != EAGAIN) sd_event_exit(G.ev, 0);
  return 0;
}
/* la barra despierta al cambiar el minuto; cada segundo solo si hay que vigilar el idioma del teclado */
static sd_event_source *tick;
static uint64_t next_tick(void) {
  uint64_t now;
  sd_event_now(G.ev, CLOCK_REALTIME, &now);
  uint64_t step = bar_needs_seconds() ? 1000000 : 60000000;
  return (now / step + 1) * step;
}
static int on_tick(sd_event_source *s, uint64_t t, void *u) {
  bar_tick();
  lock_tick();
  sd_event_source_set_time(s, next_tick());
  sd_event_source_set_enabled(s, SD_EVENT_ON);
  return 0;
}
void tick_now(void) {
  if (!tick) return;
  if (screens_off()) { sd_event_source_set_enabled(tick, SD_EVENT_OFF); return; }
  lock_tick();
  bar_tick();
  sd_event_source_set_time(tick, next_tick());
  sd_event_source_set_enabled(tick, SD_EVENT_ON);
}
static int on_runtime(sd_event_source *s, const struct inotify_event *e, void *u) {
  if (e->len && !strcmp(e->name, "labwc-bar-up")) bar_flag_changed();
  return 0;
}
static int on_config(sd_event_source *s, const struct inotify_event *e, void *u) {
  if (e->len && !strcmp(e->name, "wallpaper")) wall_reload();
  if (e->len && !strcmp(e->name, "settings.ini")) { settings_load(); tick_now(); }
  return 0;
}
/* "Hacer predeterminado" desde el navegador, el gestor de archivos, etc. escribe mimeapps.list, pero labwc-mimeapps.list
 * tiene prioridad y lo tapaba. Cuando mimeapps.list cambia, lo que cambio se pone primero tambien en la de labwc. */
static char *mime_prev;
static const char *mime_get(const char *txt, const char *key, size_t kl, size_t *len) { /* valor de key en [Default Applications] */
  bool in = false;
  for (const char *p = txt; p && *p;) {
    size_t n = strcspn(p, "\n");
    if (*p == '[') in = !strncmp(p, "[Default Applications]", 22);
    else if (in && n > kl && p[kl] == '=' && !strncmp(p, key, kl)) { *len = strcspn(p + kl + 1, ";\n"); return p + kl + 1; }
    p += n + (p[n] == '\n');
  }
  *len = 0;
  return NULL;
}
static void mime_sync(const char *dir) {
  char *a = path_join(dir, "mimeapps.list"), *b = path_join(dir, "labwc-mimeapps.list"), *t = path_join(dir, ".labwc-mimeapps.tmp");
  char *now = read_file(a, NULL), *mine = mime_prev ? read_file(b, NULL) : NULL;
  if (now && mine) {
    FILE *f = fopen(t, "we");
    bool changed = false, in = false;
    for (const char *p = mine; f && *p;) {
      size_t n = strcspn(p, "\n"), kl = strcspn(p, "=\n"), l1 = 0, l0 = 0;
      const char *v1 = NULL, *v0 = NULL;
      if (*p == '[') in = !strncmp(p, "[Default Applications]", 22);
      else if (in && kl < n) { v1 = mime_get(now, p, kl, &l1); v0 = mime_get(mime_prev, p, kl, &l0); }
      if (l1 && (l1 != l0 || strncmp(v0, v1, l1))) { fprintf(f, "%.*s=%.*s;%.*s\n", (int)kl, p, (int)l1, v1, (int)(n - kl - 1), p + kl + 1); changed = true; }
      else fprintf(f, "%.*s\n", (int)n, p);
      p += n + (p[n] == '\n');
    }
    if (f) fclose(f);
    if (changed) rename(t, b); else unlink(t);
  }
  free(mime_prev);
  mime_prev = now;
  free(mine); free(a); free(b); free(t);
}
static int on_dotconfig(sd_event_source *s, const struct inotify_event *e, void *u) {
  if (e->len && !strcmp(e->name, "mimeapps.list")) mime_sync(u);
  return 0;
}
static int on_quit(sd_event_source *s, const struct signalfd_siginfo *si, void *u) {
  sd_event_exit(G.ev, 0);
  return 0;
}

/* Vigilante: si el proceso falla se vuelve a abrir en 1 s; termina con la sesion (salida 0).
 * Es solo un fork que espera: no carga nada mas. */
static pid_t child;
static void forward(int sig) { if (child > 0) kill(child, sig); _exit(0); }
static void supervise(const char *program) {
  if (getenv("LABWC_SHELL_NO_RESTART")) return;
  if (getenv("LABWC_SHELL_CHILD")) { unsetenv("LABWC_SHELL_CHILD"); return; } /* ya nos vigila labwc-msg --watch */
  char self[PATH_MAX], msg[PATH_MAX + 16];
  ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
  char *sl = n > 0 ? (self[n] = 0, strrchr(self, '/')) : NULL;
  if (sl) {
    snprintf(msg, sizeof msg, "%.*s/labwc-msg", (int)(sl - self), self);
    execl(msg, "labwc-msg", "--watch", self, (char *)NULL); /* no esta: se vigila desde aqui, como antes */
  }
  signal(SIGTERM, forward); signal(SIGINT, forward); signal(SIGHUP, forward);
  for (int fast = 0;;) {
    time_t t0 = time(NULL);
    child = fork();
    if (child == 0) {
      if (fast >= 3) setenv("LABWC_SAFE_MODE", "1", 1);
      signal(SIGTERM, SIG_DFL);
      signal(SIGINT, SIG_DFL);
      signal(SIGHUP, SIG_DFL);
      return;
    }
    if (child < 0) return;
    int st;
    while (waitpid(child, &st, 0) < 0) if (errno != EINTR) _exit(1);
    if (WIFEXITED(st) && WEXITSTATUS(st) == 75 && program[0] == '/')
      execl(program, program, (char *)NULL); /* keep the original session environment */
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) _exit(0);
    fast = time(NULL) - t0 < 5 ? fast + 1 : 0;
    if (fast >= 10) _exit(1); /* falla al arrancar una y otra vez: no insistir */
    sleep(1);
  }
}

int main(int argc, char **argv) {
  if (argc == 5 && !strcmp(argv[1], "--clip-thumbnail")) return clip_worker(argv[2], argv[3], atoi(argv[4]));
  supervise(argv[0]);
  const char *h = getenv("HOME"), *rt = getenv("XDG_RUNTIME_DIR"), *c = getenv("XDG_CONFIG_HOME");
  const char *gt = getenv("GTK_THEME"); /* lo forzaban versiones viejas: que no lo hereden las apps que abre la barra */
  if (gt && (!strcmp(gt, "Adwaita:dark") || !strcmp(gt, "labwsex"))) unsetenv("GTK_THEME");
  G.home = strdup(h ? h : "/");
  G.rt = strdup(rt ? rt : "/tmp");
  G.cfg = c && *c ? path_join(c, "labwc") : path_join(G.home, ".config/labwc");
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
  sd_event_add_time(G.ev, &tick, CLOCK_REALTIME, next_tick(), 250000, on_tick, NULL); /* hasta 0.25 s tarde: deja juntar despertares */
  sd_event_source_set_enabled(tick, SD_EVENT_ON);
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
  int result = loop();
  char *ff = path_join(G.rt, "labwc-shell.fifo");
  unlink(ff); /* al recargar: que nadie vea el de una barra que ya no lee */
  return result == 75 ? 75 : result != 0;
}

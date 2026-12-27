/* Test client: a plain window (another app, for the shell) plus a virtual mouse.
 * Reads "X Y [click|right|scroll|down|up|rightdown|rightup|move]" lines on stdin: move there and click. Prints "ok" after each one.
 * With "shadow" the window draws its own frame like GTK: 800x500 inside a see-through margin. With any other argument there is no
 * window, only the mouse. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <poll.h>
#include <wayland-client.h>
#include "wlr-virtual-pointer.h"
#include "xdg-shell.h"

static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct xdg_wm_base *wm;
static struct zwlr_virtual_pointer_manager_v1 *vpm;
static struct wl_surface *surf;
static struct wl_buffer *buf;
enum { W = 1280, H = 720, SX = 30, SY = 30, SW = 800, SH = 500 };

static void global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
  if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, n, &wl_compositor_interface, 4);
  else if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
  else if (!strcmp(i, "wl_seat")) seat = wl_registry_bind(r, n, &wl_seat_interface, 1);
  else if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
  else if (!strcmp(i, "zwlr_virtual_pointer_manager_v1")) vpm = wl_registry_bind(r, n, &zwlr_virtual_pointer_manager_v1_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) {}
static const struct wl_registry_listener REG = {global, gone};
static void ping(void *d, struct xdg_wm_base *b, uint32_t s) { xdg_wm_base_pong(b, s); }
static const struct xdg_wm_base_listener WM = {ping};
static void conf(void *d, struct xdg_surface *x, uint32_t s) {
  xdg_surface_ack_configure(x, s);
  wl_surface_attach(surf, buf, 0, 0);
  wl_surface_damage(surf, 0, 0, W, H);
  wl_surface_commit(surf);
}
static const struct xdg_surface_listener XS = {conf};
static void tconf(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *a) {}
static void tclose(void *d, struct xdg_toplevel *t) {}
static const struct xdg_toplevel_listener TL = {tconf, tclose};

int main(int argc, char **argv) {
  struct wl_display *dpy = wl_display_connect(NULL);
  if (!dpy) return 1;
  wl_registry_add_listener(wl_display_get_registry(dpy), &REG, NULL);
  wl_display_roundtrip(dpy);
  if (!comp || !shm || !seat || !wm || !vpm) return 2;
  xdg_wm_base_add_listener(wm, &WM, NULL);
  int fd = memfd_create("t", 0), shadow = argc > 1 && !strcmp(argv[1], "shadow");
  if (ftruncate(fd, W * H * 4)) return 3;
  if (shadow) { /* a fading black shadow; inside, letters of a sort, and black at the bottom like a dark page */
    unsigned *px = mmap(NULL, W * H * 4, PROT_WRITE, MAP_SHARED, fd, 0);
    for (int y = 0; y < SH + 2 * SY; y++)
      for (int x = 0; x < SW + 2 * SX; x++) {
        int in = x >= SX && x < SX + SW && y >= SY && y < SY + SH;
        px[y * W + x] = !in ? 0x20000000u : y >= SY + SH - 100 ? 0xff000000u : 0xff406080u + (x / 5 * 7 ^ y / 9 * 13) % 64;
      }
  }
  buf = wl_shm_pool_create_buffer(wl_shm_create_pool(shm, fd, W * H * 4), 0, shadow ? SW + 2 * SX : W, shadow ? SH + 2 * SY : H, W * 4, shadow ? WL_SHM_FORMAT_ARGB8888 : WL_SHM_FORMAT_XRGB8888);
  surf = wl_compositor_create_surface(comp);
  if (argc < 2 || shadow) {
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surf);
  xdg_surface_add_listener(xs, &XS, NULL);
  struct xdg_toplevel *t = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(t, &TL, NULL);
  xdg_toplevel_set_title(t, "test 中文 😀 window");
  if (shadow) xdg_surface_set_window_geometry(xs, SX, SY, SW, SH);
  wl_surface_commit(surf);
  }
  struct zwlr_virtual_pointer_v1 *p = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(vpm, seat);
  wl_display_roundtrip(dpy);
  wl_display_roundtrip(dpy);
  puts("ready"); fflush(stdout);
  char line[64];
  for (;;) {
    struct pollfd pf[2] = {{0, POLLIN, 0}, {wl_display_get_fd(dpy), POLLIN, 0}};
    wl_display_flush(dpy);
    if (poll(pf, 2, -1) < 0) return 4;
    if (pf[1].revents && wl_display_dispatch(dpy) < 0) return 5;
    if (!pf[0].revents) continue;
    if (!fgets(line, sizeof line, stdin)) return 0;
    int x, y;
    char what[16] = "click";
    if (sscanf(line, "%d %d %15s", &x, &y, what) >= 2) {
      zwlr_virtual_pointer_v1_motion_absolute(p, 0, x, y, 1920, 1080);
      zwlr_virtual_pointer_v1_frame(p);
      wl_display_roundtrip(dpy);
      usleep(20000);
      if (!strcmp(what, "scroll")) {
        zwlr_virtual_pointer_v1_axis_source(p, 0);
        zwlr_virtual_pointer_v1_axis_discrete(p, 0, 0, wl_fixed_from_int(15), 1);
        zwlr_virtual_pointer_v1_frame(p);
        wl_display_roundtrip(dpy);
      } else if (!strcmp(what, "slow") || !strcmp(what, "fling") || !strcmp(what, "rest")) { /* two fingers: slowly; let go moving; stop, then let go */
        double step = !strcmp(what, "slow") ? 0.3 : 8;
        int t = 1000, n = step < 1 ? 60 : 8;
        for (int i = 0; i <= n; i++, t += 10) {
          if (i == n && !strcmp(what, "rest")) { t += 300; usleep(300000); }
          zwlr_virtual_pointer_v1_axis_source(p, 1);
          if (i < n) zwlr_virtual_pointer_v1_axis(p, t, 0, wl_fixed_from_double(step));
          else zwlr_virtual_pointer_v1_axis_stop(p, t, 0);
          zwlr_virtual_pointer_v1_frame(p);
          wl_display_roundtrip(dpy);
          usleep(10000);
        }
      } else if (strcmp(what, "move")) for (int down = strcmp(what, "up") && strcmp(what, "rightup"); down >= (!strcmp(what, "down") || !strcmp(what, "rightdown")); down--) {
        zwlr_virtual_pointer_v1_button(p, 0, !strncmp(what, "right", 5) ? 0x111 : 0x110, down);
        zwlr_virtual_pointer_v1_frame(p);
        wl_display_roundtrip(dpy);
      }
    }
    puts("ok"); fflush(stdout);
  }
}

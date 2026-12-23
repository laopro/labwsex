/* system/night_light.c: luz nocturna */
#include "system/system.h"
#include "wlr-gamma.h"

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

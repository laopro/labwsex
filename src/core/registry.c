/* core/registry.c: protocolos de Wayland disponibles y pantallas que entran y salen */
#include "core/core.h"
#include "ext-session-lock.h"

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
const struct wl_registry_listener REG_EV = {global, global_remove};

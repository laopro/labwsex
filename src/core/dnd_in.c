/* core/dnd_in.c: recibir arrastres de archivos de otras apps y repartirlos a la barra o al escritorio */
#include "core/core.h"

static struct wl_data_offer *dnd_offer, *new_offer, *uri_offer;
static Surf *dnd_surf;
static void of_offer(void *d, struct wl_data_offer *o, const char *mime) { if (!strcmp(mime, "text/uri-list")) uri_offer = o; }
static void of_src_actions(void *d, struct wl_data_offer *o, uint32_t a) {}
static uint32_t dnd_action; /* copiar o mover: lo que acordaron la otra app y el compositor */
static void of_action(void *d, struct wl_data_offer *o, uint32_t a) { dnd_action = a; }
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
  dnd_action = 0;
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
  if (dnd_offer && desk_dnd_drop(dnd_offer, dnd_action == WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE)) {
    if (uri_offer == dnd_offer) uri_offer = NULL;
    dnd_offer = NULL;
  }
  dnd_drop_offer();
}
static void dd_selection(void *d, struct wl_data_device *dd, struct wl_data_offer *o) { /* portapapeles: no nos interesa */
  if (o && o == new_offer) { if (uri_offer == o) uri_offer = NULL; wl_data_offer_destroy(o); new_offer = NULL; }
}
const struct wl_data_device_listener DD_EV = {dd_offer, dd_enter, dd_leave, dd_motion, dd_drop, dd_selection};

/* system/wallpaper.c: fondo de pantalla */
#include "system/system.h"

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
    if (!ok) { hold_released(wl_buffer_get_user_data(b), b); b = NULL; }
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
int name_reply(sd_bus_message *m, void *u, sd_bus_error *e) { return 0; }
void wall_reload(void) {
  Output *o;
  wl_list_for_each(o, &G.outputs, link) if (o->wall.configured) wall_draw(&o->wall);
}

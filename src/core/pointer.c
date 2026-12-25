/* core/pointer.c: raton de Wayland: movimiento, clics, rueda con inercia y forma del puntero */
#include "core/core.h"

static int dir_acc;
static bool axis_wheel = true;
/* Desplazamiento fino. "rest" guarda lo que no llega a un pixel: con el dedo lento cada aviso trae menos que eso.
 * Touchpad: al soltar el dedo en movimiento la lista sigue y se frena (como en el celular), un paso por cada cuadro de la pantalla */
static struct { double rest, v; uint32_t t; struct wl_callback *frame; } fine; /* v: px por ms; t: ultimo aviso o cuadro */
static void scroll_by(double px) {
  fine.rest += px;
  int n = (int)fine.rest;
  fine.rest -= n;
  if (n) G.focus->scroll_px(G.focus, G.px, G.py, n);
}
static void glide_stop(void) { if (fine.frame) { wl_callback_destroy(fine.frame); fine.frame = NULL; } }
static void glide_wait(void);
static void glide(void *d, struct wl_callback *cb, uint32_t t) {
  glide_stop();
  if (!G.focus || !G.focus->scroll_px) return;
  uint32_t dt = fine.t ? MIN(t - fine.t, 50) : 16;
  fine.t = t;
  scroll_by(fine.v * dt);
  fine.v *= exp(-0.0032 * dt);
  if (fabs(fine.v) > 0.03) glide_wait(); else fine.t = 0;
}
static const struct wl_callback_listener GLIDE = {glide};
static void glide_wait(void) {
  fine.frame = wl_surface_frame(G.focus->s);
  wl_callback_add_listener(fine.frame, &GLIDE, NULL);
  wl_surface_commit(G.focus->s);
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
  else if (G.cursor_dev)
    wp_cursor_shape_device_v1_set_shape(G.cursor_dev, enter_serial,
        G.focus && G.focus->cursor ? G.focus->cursor : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
}
static void p_enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
  enter_serial = serial;
  G.focus = s ? wl_surface_get_user_data(s) : NULL;
  G.px = wl_fixed_to_int(x); G.py = wl_fixed_to_int(y);
  if (G.cursor_dev)
    wp_cursor_shape_device_v1_set_shape(G.cursor_dev, serial, G.focus && G.focus->cursor ? G.focus->cursor : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
  if (G.focus && G.focus->motion) G.focus->motion(G.focus, G.px, G.py);
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s) {
  glide_stop();
  Surf *f = s ? wl_surface_get_user_data(s) : NULL;
  if (f && f->leave) f->leave(f);
  if (G.focus == f) G.focus = NULL;
}
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
  G.px = wl_fixed_to_int(x); G.py = wl_fixed_to_int(y);
  if (G.focus && G.focus->motion) G.focus->motion(G.focus, G.px, G.py);
}
static void p_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t t, uint32_t button, uint32_t state) {
  glide_stop();
  if (G.synth > 0) { /* el clic con el que el escritorio recupera el teclado */
    G.synth--;
    if (now_ms() - G.synth_ms < 500) return;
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
    if (fine.frame) { glide_stop(); fine.t = 0; }
    if (!axis_wheel) { fine.v = fine.t ? 0.6 * fine.v + 0.4 * px / MAX(1, t - fine.t) : 0; fine.t = t; }
    scroll_by(px);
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
  if (a != WL_POINTER_AXIS_VERTICAL_SCROLL || axis_wheel) return;
  bool moving = fine.t && t - fine.t < 50; /* si el dedo se detuvo antes de soltar, ahi se queda */
  fine.t = 0;
  if (moving && fabs(fine.v) > 0.3 && G.focus && G.focus->scroll_px) { glide_stop(); glide_wait(); }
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
const struct wl_seat_listener SEAT_EV = {seat_caps, seat_name};

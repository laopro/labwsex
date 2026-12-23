/* core/keyboard.c: teclado de Wayland: pedirlo solo cuando algo lo usa, repeticion y a quien va cada tecla */
#include "core/core.h"
#include <xkbcommon/xkbcommon.h>

struct wl_keyboard *kbd;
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
  else if (tray_box_open()) { if (sym == XKB_KEY_Escape) tray_box_close(); }
  else if (desk_key(sym, u)) {}
  else pane_key(sym, u);
}
void rep_stop(void) {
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
bool text_key(char *s, size_t cap, uint32_t sym, const char *utf8) { /* escribir o borrar al final de un cuadro de texto: true si cambio */
  size_t n = strlen(s);
  if (sym == XKB_KEY_BackSpace) {
    if (!n) return false;
    while (n > 1 && (s[n - 1] & 0xc0) == 0x80) n--; /* el caracter completo */
    s[n - 1] = 0;
  } else if (!kb_ctrl() && utf8 && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < cap - 1) strcat(s, utf8);
  else return false;
  return true;
}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s, struct wl_array *keys) { desk_kfocus(s, true); }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s) {
  rep_stop();
  surf_focus_lost(s);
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
bool want_kb, has_kb; /* has_kb: el asiento tiene teclado (en sesiones sin teclado pedirlo es un error) */
void kb_bind(void) {
  if (kbd || !G.seat || !has_kb) return;
  kbd = wl_seat_get_keyboard(G.seat);
  wl_keyboard_add_listener(kbd, &K_EV, NULL);
}
void kb_acquire(void) {
  want_kb = true;
  kb_bind();
}
void kb_release(void) {
  if (lock_active() || launcher_open() || snip_open() || pane_open() || tray_box_open() || menu_is_open() || desk_wants_kb()) return; /* otro lo sigue usando */
  want_kb = false;
  rep_stop();
  if (kbd) { wl_keyboard_release(kbd); kbd = NULL; }
  if (xkb_st) { xkb_state_unref(xkb_st); xkb_st = NULL; }
  if (xkb_map) { xkb_keymap_unref(xkb_map); xkb_map = NULL; }
  if (xkb_ctx) { xkb_context_unref(xkb_ctx); xkb_ctx = NULL; }
}

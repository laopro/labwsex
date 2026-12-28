/* system/labwc_actions.c: teclado virtual: pedirle a labwc lo que solo hace desde un atajo (quitar foco, maximizar, siempre encima, cerrar) y pegar */
#include "system/system.h"
#include "virtual-keyboard.h"
#include "wlr-virtual-pointer.h"

/* ---------- pedirle a labwc lo que solo hace desde un atajo ----------
 * Unas teclas que no existen en ningun teclado, con su accion en rc.xml, mandadas por un teclado virtual. */
static struct zwlr_virtual_pointer_v1 *vptr;
static struct zwp_virtual_keyboard_v1 *keyboard_new(const char *km) {
  size_t len = strlen(km) + 1;
  int fd = G.vkbd_name && G.seat ? memfd_create("labwc-keymap", MFD_CLOEXEC) : -1;
  if (fd < 0 || write(fd, km, len) != (ssize_t)len) { if (fd >= 0) close(fd); return NULL; }
  struct zwp_virtual_keyboard_manager_v1 *m = wl_registry_bind(G.reg, G.vkbd_name, &zwp_virtual_keyboard_manager_v1_interface, 1);
  struct zwp_virtual_keyboard_v1 *k = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(m, G.seat);
  zwp_virtual_keyboard_v1_keymap(k, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, len);
  close(fd);
  zwp_virtual_keyboard_manager_v1_destroy(m);
  return k;
}
/* Ctrl+V (con Mayus en terminales) con las teclas de un teclado de verdad: los navegadores miran la posicion de la tecla,
 * y con las que inventa wtype no pegan */
void paste_keys(bool shift) {
  struct zwp_virtual_keyboard_v1 *k = keyboard_new("xkb_keymap { xkb_keycodes { include \"evdev+aliases(qwerty)\" }; xkb_types { include \"complete\" };\n"
      "xkb_compatibility { include \"complete\" }; xkb_symbols { include \"pc+us+inet(evdev)\" }; };\n");
  if (!k) return;
  const uint32_t keys[] = {29, 42, 47}, mods = 4 | shift; /* Ctrl, Mayus, V; mascara: Control 4, Shift 1 */
  uint32_t t = (uint32_t)now_ms();
  for (int i = 0; i < 3; i++) {
    if (i == 1 && !shift) continue;
    if (i == 2) zwp_virtual_keyboard_v1_modifiers(k, mods, 0, 0, 0);
    zwp_virtual_keyboard_v1_key(k, t, keys[i], WL_KEYBOARD_KEY_STATE_PRESSED);
  }
  for (int i = 2; i >= 0; i--) if (i != 1 || shift) zwp_virtual_keyboard_v1_key(k, t, keys[i], WL_KEYBOARD_KEY_STATE_RELEASED);
  zwp_virtual_keyboard_v1_modifiers(k, 0, 0, 0, 0);
  zwp_virtual_keyboard_v1_destroy(k);
}
bool labwc_do(int action) {
  static struct zwp_virtual_keyboard_v1 *vkb;
  if (!vkb) {
    static const char km[] = "xkb_keymap {\n"
      "xkb_keycodes \"u\" { minimum = 8; maximum = 13; <K1> = 9; <K2> = 10; <K3> = 11; <K4> = 12; <K5> = 13; };\n"
      "xkb_types \"u\" { include \"complete\" };\n"
      "xkb_compatibility \"u\" { include \"complete\" };\n"
      "xkb_symbols \"u\" { key <K1> { [ XF86Launch9 ] }; key <K2> { [ XF86Launch8 ] }; key <K3> { [ XF86Launch7 ] }; key <K4> { [ XF86Launch6 ] };\n"
      "key <K5> { [ XF86Launch5 ] }; };\n};\n";
    if (!(vkb = keyboard_new(km))) return false;
  }
  uint32_t t = (uint32_t)now_ms();
  zwp_virtual_keyboard_v1_key(vkb, t, action, WL_KEYBOARD_KEY_STATE_PRESSED);
  zwp_virtual_keyboard_v1_key(vkb, t, action, WL_KEYBOARD_KEY_STATE_RELEASED);
  return true;
}
/* al tocar el escritorio la ventana pierde el foco. labwc la deja activa aunque el escritorio (layer-shell) tome el
 * teclado: se le pide Unfocus y luego un clic donde ya esta el raton, para que el escritorio recupere el teclado. */
void unfocus_windows(void) {
  if (!G.vptr_name || !labwc_do(DO_UNFOCUS)) return;
  if (!vptr) {
    struct zwlr_virtual_pointer_manager_v1 *pm = wl_registry_bind(G.reg, G.vptr_name, &zwlr_virtual_pointer_manager_v1_interface, 1);
    vptr = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(pm, G.seat);
    zwlr_virtual_pointer_manager_v1_destroy(pm);
  }
  uint64_t now = now_ms();
  zwlr_virtual_pointer_v1_button(vptr, (uint32_t)now, 0x110, WL_POINTER_BUTTON_STATE_PRESSED);
  zwlr_virtual_pointer_v1_frame(vptr);
  zwlr_virtual_pointer_v1_button(vptr, (uint32_t)now, 0x110, WL_POINTER_BUTTON_STATE_RELEASED);
  zwlr_virtual_pointer_v1_frame(vptr);
  G.synth = 2; G.synth_ms = now;
}

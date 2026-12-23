/* launcher/launcher.c: ventana del lanzador (Inicio, energia, Win+V, emojis): abrir, cerrar, tamano y teclado */
#include "launcher/launcher.h"

struct LauncherState L = {.hover = -1};

#define W_CLIP 380
#define W_POWER 218
#define ROW_H 40
#define CLIP_ROW_H 76 /* tarjeta de 70 y 6 de separacion, como Windows 10 */
bool launcher_open(void) { return L.open; }
bool launcher_start(void) { return L.open && L.mode == L_APPS; }
bool launcher_owns(Surf *f) { return L.open && f == &L.surf; }

int rows_visible(void) { return L.mode == L_APPS ? S.menu_rows : L.mode == L_CLIP ? MAX(3, S.clip_rows * 2 / 3) : MAX(1, L.nidx); }
int launcher_row_h(void) { return L.mode == L_CLIP ? CLIP_ROW_H : ROW_H; }
bool has_search(void) { return L.mode == L_APPS; }
int list_y(void) { return L.mode == L_CLIP ? CLIP_HEAD : PAD + (has_search() ? SEARCH_H + 6 : 0) + (L.msg[0] ? MSG_H : 0); }
void launcher_fit(int *w, int *h) { /* que quepa en la pantalla mas chica, sin tapar la barra */
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    if (o->wall.w > 0) *w = MIN(*w, o->wall.w);
    if (o->wall.h > BAR_H) *h = MIN(*h, o->wall.h - BAR_H);
  }
}
int start_rows(void) { /* 14 renglones: lo mismo que mide la busqueda */
  int w = 0, h = 2 * PAD + (L.rows ? L.rows : S.menu_rows) * SROW;
  launcher_fit(&w, &h);
  return (h - 2 * PAD) / SROW;
}
static int tiles_w(void) { return L.npins ? 2 * PAD + TCOLS * TILE + (TCOLS - 1) * TGAP : 0; }
int launcher_width(void) { return L.mode == L_EMOJI ? emoji_w() : L.mode == L_SHUTDOWN ? 440 : L.mode == L_APPS ? S.menu_width + tiles_w() : L.mode == L_CLIP ? W_CLIP : W_POWER; }
int launcher_height(void) { return L.mode == L_EMOJI ? emoji_h() : L.mode == L_SHUTDOWN ? 304 : L.mode == L_APPS ? 2 * PAD + start_rows() * SROW : list_y() + rows_visible() * launcher_row_h() + PAD; }

/* ================= menu de energia ================= */
const char *const power_items[][3] = {
    {"Lock", "system-lock-screen", "\"$HOME\"/.config/labwc/lock"},
    {"Sleep", "system-suspend", "@suspend"},
    {"Hibernate", "system-hibernate", "@hibernate"}, /* solo si el equipo puede */
    {"Sign out", "system-log-out", "labwc --exit"},
    {"Restart", "system-reboot", "systemctl reboot"},
    {"Shut down", "system-shutdown", "systemctl poweroff"},
};

/* ================= filtro ================= */
void launcher_refilter(void) {
  free(L.idx);
  L.idx = NULL;
  L.nidx = 0;
  int total = L.mode == L_APPS ? L.napps : L.mode == L_CLIP ? L.nclips : 6;
  L.idx = malloc(MAX(1, total) * sizeof *L.idx);
  for (int i = 0; i < total; i++) {
    bool ok = true;
    if (L.mode == L_APPS) ok = (L.apps[i].score = app_score(&L.apps[i])) > 0;
    else if (L.mode == L_CLIP && L.q[0]) ok = ci_has(L.clips[i].text, L.q);
    else if (L.mode != L_CLIP && i == 2) ok = can_hibernate();
    if (ok) L.idx[L.nidx++] = i;
  }
  if (L.mode == L_APPS) qsort(L.idx, L.nidx, sizeof *L.idx, cmp_app);
  L.sel = CLAMP(L.sel, 0, MAX(0, L.nidx - 1));
  if (L.sel < L.top) L.top = L.sel;
  if (L.sel >= L.top + rows_visible()) L.top = L.sel - rows_visible() + 1;
  L.top = CLAMP(L.top, 0, MAX(0, L.nidx - rows_visible()));
  L.off = 0;
}

/* ================= acciones ================= */
void launcher_activate(void) {
  if (L.sel < 0 || L.sel >= L.nidx) return;
  int i = L.idx[L.sel];
  if (L.mode == L_CLIP) { clip_use(&L.clips[i]); launcher_close(); return; }
  pwr_run(i);
}
void run_selected_app(void) {
  if (L.mode != L_APPS || L.sel < 0 || L.sel >= L.nidx) { launcher_activate(); return; }
  App *a = &L.apps[L.idx[L.sel]];
  app_launch(a);
  launcher_close();
}
void launcher_move_sel(int d) {
  if (!L.nidx) return;
  L.sel = CLAMP(L.sel + d, 0, L.nidx - 1);
  if (L.sel < L.top) L.top = L.sel;
  if (L.sel >= L.top + rows_visible()) L.top = L.sel - rows_visible() + 1;
  L.off = 0;
  surf_dirty(&L.surf);
}
void reload_clips_keep(void) {
  int sel = L.sel;
  load_clips();
  L.sel = sel;
  launcher_refilter();
  surf_dirty(&L.surf);
}
void launcher_key(uint32_t sym, const char *utf8) {
  if (L.open && L.mode == L_SHUTDOWN) {
    switch (sym) {
    case XKB_KEY_Escape: if (!power_list) { launcher_close(); return; } power_list = false; break;
    case XKB_KEY_Tab: case XKB_KEY_ISO_Left_Tab: power_list = false; power_focus = (power_focus + (kb_shift() ? 1 : 0)) % 3 + 1; break;
    case XKB_KEY_Up: case XKB_KEY_Down: launcher_move_sel(sym == XKB_KEY_Up ? -1 : 1); break;
    case XKB_KEY_space: case XKB_KEY_Return: case XKB_KEY_KP_Enter:
      if (power_list) { power_list = false; power_focus = 2; }
      else if (power_focus == 1) power_list = true;
      else if (power_focus == 3) { launcher_close(); return; }
      else { launcher_activate(); return; }
      break;
    }
    surf_dirty(&L.surf);
    return;
  }
  if (!L.open) return;
  if (L.mode == L_APPS) { start_key(sym, utf8); return; }
  if (L.mode == L_EMOJI && sym != XKB_KEY_Escape) { emoji_key(&L.surf, sym, utf8, L.q, sizeof L.q); return; }
  size_t n = strlen(L.q);
  switch (sym) {
  case XKB_KEY_Escape: launcher_close(); return;
  case XKB_KEY_Return: case XKB_KEY_KP_Enter: run_selected_app(); return;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: case XKB_KEY_ISO_Left_Tab: L.kbd = true; launcher_move_sel(-1); return;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: case XKB_KEY_Tab: L.kbd = true; launcher_move_sel(1); return;
  case XKB_KEY_Page_Up: launcher_move_sel(-rows_visible()); return;
  case XKB_KEY_Page_Down: launcher_move_sel(rows_visible()); return;
  case XKB_KEY_Home: if (!n) { launcher_move_sel(-L.nidx); return; } break;
  case XKB_KEY_End: if (!n) { launcher_move_sel(L.nidx); return; } break;
  case XKB_KEY_Delete: case XKB_KEY_KP_Delete:
    if (L.mode == L_CLIP) {
      if (kb_ctrl() && kb_shift()) clip_clear_all();
      else if (L.nidx) clip_delete(&L.clips[L.idx[L.sel]]);
      return;
    }
    break;
  }
  if (L.mode == L_CLIP && kb_ctrl() && (sym == XKB_KEY_p || sym == XKB_KEY_P)) {
    if (L.nidx) clip_pin(&L.clips[L.idx[L.sel]]);
    return;
  }
  if (!has_search() && L.mode != L_CLIP) return; /* Win+V: sin caja, pero escribir filtra */
  if (sym == XKB_KEY_BackSpace) {
    if (!n) return;
    while (n > 0 && (L.q[n - 1] & 0xc0) == 0x80) n--;
    if (n > 0) n--;
    L.q[n] = 0;
  } else if (!kb_ctrl() && utf8 && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < sizeof L.q - 1) {
    strcat(L.q, utf8);
  } else return;
  L.sel = 0;
  L.top = 0; L.off = 0;
  launcher_refilter();
  surf_dirty(&L.surf);
}

/* ================= abrir / cerrar ================= */
static int launcher_close_later(sd_event_source *s, uint64_t t, void *u) { launcher_close(); return 0; }
void launcher_focus_lost(struct wl_surface *s) {
  /* se fue el foco (clic en otra ventana): cerrar, como fuzzel */
  if (L.open && s && (s == L.surf.s || emoji_has_keys(s))) timer_after(0, launcher_close_later, NULL);
}

void launcher_close(void) {
  search_reset();
  if (!L.open) return;
  pop_free_actions();
  L.open = false;
  kb_release();
  surf_destroy(&L.surf);
  if (L.mode == L_APPS) {
    if (app_watch >= 0) app_expiry = timer_after(30000, expire_apps, NULL);
    if (!app_expiry) release_apps();
  }
  clips_free();
  if (L.mode == L_EMOJI) emoji_free();
  free(L.ent); L.ent = NULL; L.nent = 0;
  free(L.pins); L.pins = NULL; L.npins = 0;
  free(L.idx);
  L.idx = NULL;
  L.nidx = 0;
  icons_reset(); /* los iconos de las apps no se quedan en memoria (la barra recarga los suyos) */
  bar_dirty_all();
  bar_set_layer();
  char *up = path_join(G.rt, "labwc-bar-up");
  unlink(up);
  free(up);
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}

static void open_mode(int mode) {
  L.mode = mode;
  L.q[0] = 0;
  L.msg[0] = 0;
  L.sel = L.top = 0; L.off = 0;
  L.hover = -1;
  L.grid = L.kbd = false;
  L.pop_n = L.ttop = L.resizing = 0;
  L.drag = -1;
  L.pressing = L.moving = false;
  L.hz = Z_NONE;
  if (mode == L_APPS) { load_apps(); load_pins(); start_build(); }
  else if (mode == L_CLIP) {
    load_clips(); /* como Windows 10: sin buscador ni ayuda; escribir igual filtra */
  } else if (mode == L_EMOJI) { emoji_open(); L.acc = 0; }
  else if (mode == L_SHUTDOWN) {
    snprintf(L.msg, sizeof L.msg, "What do you want to do?");
    L.sel = 99;
  }
  if (mode != L_APPS && mode != L_EMOJI) launcher_refilter();
  if (mode == L_SHUTDOWN) { power_focus = 2; power_hover = 0; power_list = false; L.sel = L.nidx - 1; L.top = 0; L.off = 0; } /* "Shut down" marcado */
  L.open = true;
  surf_init(&L.surf);
  L.surf.paint = list_paint;
  L.surf.motion = list_motion;
  L.surf.leave = list_leave;
  L.surf.press = list_press;
  L.surf.release = list_release;
  L.surf.scroll = list_scroll;
  L.surf.scroll_px = list_scroll_px;
  L.surf.closed = launcher_closed;
  uint32_t edge = S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
  uint32_t anchor = mode == L_SHUTDOWN ? 0
                    : mode != L_APPS ? edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT
                                      : edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
  surf_layer(&L.surf, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, anchor, launcher_width(), launcher_height(), 0, "labwc-launcher");
  zwlr_layer_surface_v1_set_keyboard_interactivity(L.surf.ls, mode == L_EMOJI ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
  wl_surface_commit(L.surf.s);
  kb_acquire();
  bar_set_layer();
}

/* abre un modo (L_*); repetirlo lo cierra. 0: solo cerrar */
void launcher_toggle(int mode, bool win_key) {
  bool same = L.open && L.mode == mode, any = L.open || pane_open() || snip_open();
  popups_close();
  if (!mode || same || (win_key && any)) return; /* la tecla Win solo cierra si habia algo abierto */
  if (!wl_list_empty(&G.outputs)) open_mode(mode);
}

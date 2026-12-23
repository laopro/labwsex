/* Panel de emojis de Windows 10 (Win+. o Win+;). La ventana, el teclado y el cierre son los del lanzador (launcher.c).
 * La tabla va dentro del programa como datos de solo lectura: no ocupa memoria hasta abrir el panel. */
#include "shell.h"
#include <ctype.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include "emoji.h"

enum { CELL = 40, COLS = 8, ROWS = 5, SIDE = 8, HEAD = 48, GRID_H = CELL * ROWS, CATS_Y = HEAD + GRID_H + 4, NCAT = 6, NRECENT = 40 };
enum { P_SEARCH, P_RECENT, P_FIRST }; /* las pestanas de abajo: buscar, recientes y las seis categorias */
typedef struct { const char *text, *name, *keys; bool tone; } Emoji;
static struct {
  Emoji *all;
  int n, first[NCAT + 1];
  char recent[NRECENT][48];
  int nrecent, tone; /* tono de piel: 0 amarillo, 1-5 */
  int page, *vis, nvis, sel, top, hot, hotcat, hottone;
  bool hotx, again;  /* again: ya se eligio uno; lo siguiente que se escriba es otra busqueda */
  bool busy;         /* escribiendo en la ventana */
  char pend[256];    /* elegidos mientras tanto */
  sd_event_source *tip;
  bool tip_on;
  bool drag, moved;  /* moved: falta que el compositor coloque el panel en el ultimo sitio pedido */
  int gx, gy, mx, my; /* donde se agarro y margenes hasta la esquina */
} E;
static uintptr_t opened; /* cuantas veces se ha abierto */

int emoji_w(void) { return COLS * CELL + 2 * SIDE; }
int emoji_h(void) { return CATS_Y + CELL + 2; }

/* ---------- recientes y tono: ~/.local/state/labwc-shell/emoji ---------- */
static char *recent_file(void) {
  char *base = xdg_dir("XDG_STATE_HOME", ".local/state"), *d = path_join(base, "labwc-shell"), *p = path_join(d, "emoji");
  mkdir(base, 0700); mkdir(d, 0700);
  free(base); free(d);
  return p;
}
static void recent_load(void) {
  static const char def[] = "😒 😊 💋 😉 😎 ❤️ 😂 🤣 😍 👌 😘 💕 😁 👍 🙌 🤦‍♀️ 🤦‍♂️ 🤷‍♀️ 🤷‍♂️ ✌️ 🤞 🎶 😢 💖 😜 👏 🌹 🎉 🎂 🤳 ✔️ 👀 😃 😆 🤔 🔥 😭 🥺 💀 🙏"; /* los de fabrica en Windows */
  char *p = recent_file(), *s = read_file(p, NULL), *sv, *t;
  free(p);
  E.nrecent = E.tone = 0;
  if (s && *s >= '0' && *s <= '5') E.tone = *s - '0';
  for (t = s ? strtok_r(s, "\n", &sv) : NULL; t && E.nrecent < NRECENT; t = strtok_r(NULL, "\n", &sv))
    if ((*t & 0x80) && strlen(t) < sizeof E.recent[0]) strcpy(E.recent[E.nrecent++], t);
  free(s);
  char *d = strdup(def);
  for (t = strtok_r(d, " ", &sv); t && E.nrecent < NRECENT; t = strtok_r(NULL, " ", &sv)) {
    bool dup = false;
    for (int i = 0; i < E.nrecent; i++) dup |= !strcmp(E.recent[i], t);
    if (!dup) strcpy(E.recent[E.nrecent++], t);
  }
  free(d);
}
static void recent_save(void) {
  char *p = recent_file(), *t = path_join(p, ""); /* "emoji/" -> "emoji~" */
  t[strlen(t) - 1] = '~';
  FILE *f = fopen(t, "we");
  if (f) {
    fprintf(f, "%d\n", E.tone);
    for (int i = 0; i < E.nrecent; i++) fprintf(f, "%s\n", E.recent[i]);
    if (fclose(f) || rename(t, p)) unlink(t);
  }
  free(t); free(p);
}
static void recent_add(const char *s) {
  char b[48];
  snprintf(b, sizeof b, "%s", s);
  int i = 0;
  while (i < E.nrecent && strcmp(E.recent[i], b)) i++;
  if (i == E.nrecent) { if (E.nrecent < NRECENT) E.nrecent++; else i--; }
  memmove(E.recent[1], E.recent[0], i * sizeof E.recent[0]);
  strcpy(E.recent[0], b);
  recent_save();
}

/* ---------- lista ---------- */
static const char *text_of(int i, char out[48]) { /* con su tono de piel: va tras la primera letra, en lugar de U+FE0F */
  if (E.page == P_RECENT) return E.recent[i];
  const char *s = E.all[i].text;
  if (!E.tone || !E.all[i].tone) return s;
  int n = (*s & 0xf8) == 0xf0 ? 4 : 3;
  const char *rest = s + n;
  if (!strncmp(rest, "\xef\xb8\x8f", 3)) rest += 3;
  snprintf(out, 48, "%.*s\xf0\x9f\x8f%c%s", n, s, 0xba + E.tone, rest);
  return out;
}
static void fold(const char *s, char *out, size_t n) { /* minusculas y sin acentos, como la tabla */
  size_t k = 0;
  for (; *s && k + 1 < n; s++) {
    unsigned char c = *s, d = s[1];
    if (c == 0xc3 && d) {
      d |= 0x20;
      const char *v = strchr("\xa1" "a\xa9" "e\xad" "i\xb3" "o\xba" "u\xbc" "u\xb1" "n", d);
      if (v) { out[k++] = v[1]; s++; continue; }
    }
    out[k++] = tolower(c);
  }
  out[k] = 0;
}
static bool matches(const char *keys, const char *q) { /* cada palabra escrita empieza alguna de las suyas */
  while (*q) {
    while (*q == ' ') q++;
    size_t n = strcspn(q, " ");
    if (!n) break;
    const char *k = keys;
    while (k && strncmp(k, q, n)) { k = strchr(k, ' '); if (k) k++; }
    if (!k) return false;
    q += n;
  }
  return true;
}
static void show(int page, const char *q) {
  E.page = page;
  E.nvis = E.sel = E.top = 0;
  E.hot = -1;
  if (page == P_RECENT) for (; E.nvis < E.nrecent; E.nvis++) E.vis[E.nvis] = E.nvis;
  else if (page == P_SEARCH) {
    char f[128];
    fold(q, f, sizeof f);
    for (int i = 0; *f && i < E.n; i++) if (matches(E.all[i].keys, f)) E.vis[E.nvis++] = i;
  } else for (int i = E.first[page - P_FIRST]; i < E.first[page - P_FIRST + 1]; i++) E.vis[E.nvis++] = i;
}
/* ---------- escribirlo en la ventana ----------
 * Como en Windows el panel sigue abierto. El teclado no lo tiene el panel sino una superficie invisible de 1 px: al elegir
 * se quita, labwc le devuelve el foco a la ventana, wtype escribe ahi (sin tocar el portapapeles) y se vuelve a poner. */
static Surf keys;
static void keys_paint(Surf *f, Ctx *c) {}
static void keys_drop(void) { if (keys.s) surf_destroy(&keys); }
static void keys_take(void) {
  surf_init(&keys);
  keys.paint = keys_paint;
  surf_layer(&keys, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 1, 1, 0, "labwc-emoji-keys");
  zwlr_layer_surface_v1_set_keyboard_interactivity(keys.ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
  struct wl_region *none = wl_compositor_create_region(G.comp);
  wl_surface_set_input_region(keys.s, none);
  wl_region_destroy(none);
  wl_surface_commit(keys.s);
}
bool emoji_has_keys(struct wl_surface *s) { return s && s == keys.s; }
static void send_now(void);
static void typed(int status, void *u) {
  if (!E.all || (uintptr_t)u != opened) return; /* se cerro mientras tanto */
  if (E.pend[0]) { send_now(); return; }
  E.busy = false;
  keys_take();
}
static void send_now(void) {
  const char *v[] = {"sh", "-c", "sleep 0.06; command -v wtype >/dev/null && exec wtype -- \"$1\"; printf %s \"$1\" | wl-copy", "sh", E.pend, NULL};
  pid_t p = spawn(v, -1);
  E.pend[0] = 0;
  if (p > 0) wait_child(p, typed, (void *)opened); else typed(0, (void *)opened);
}
static void pick(Surf *f, int k) {
  if (k < 0 || k >= E.nvis) return;
  char b[48], s[48];
  snprintf(s, sizeof s, "%s", text_of(E.vis[k], b));
  E.sel = k;
  E.again = true;
  if (strlen(E.pend) + strlen(s) < sizeof E.pend) strcat(E.pend, s);
  recent_add(s);
  if (E.page == P_RECENT) E.sel = 0;
  surf_dirty(f);
  if (E.busy) return;
  E.busy = true;
  keys_drop();
  send_now();
}
/* ---------- abrir y cerrar ---------- */
void emoji_open(void) {
  memset(&E, 0, sizeof E);
  int cap = 0, cat = 0;
  for (const char *p = EMOJI; p < EMOJI + sizeof EMOJI - 1;) {
    if (*p == 1) { E.first[cat++] = E.n; p++; continue; }
    if (E.n == cap) E.all = reallocarray(E.all, cap += 512, sizeof *E.all);
    Emoji *e = &E.all[E.n++];
    e->tone = *p == 'T';
    e->text = p + 1;
    e->name = e->text + strlen(e->text) + 1;
    e->keys = e->name + strlen(e->name) + 1;
    p = e->keys + strlen(e->keys) + 1;
  }
  E.first[cat] = E.n;
  E.vis = malloc(MAX(E.n, NRECENT) * sizeof *E.vis);
  E.hotcat = E.hottone = -1;
  recent_load();
  show(P_RECENT, "");
  opened++;
  keys_take();
}
static void tip_stop(void) {
  if (E.tip) { sd_event_source_disable_unref(E.tip); E.tip = NULL; }
  E.tip_on = false;
}
void emoji_free(void) {
  tip_stop();
  keys_drop();
  free(E.all); free(E.vis);
  E.all = NULL; E.vis = NULL;
  E.n = E.nvis = 0;
  emoji_font_reset();
  fonts_shrink();
}

/* ---------- dibujo ---------- */
static const char *const CAT_NAME[] = {"Search", "Most recently used", "Smiley faces and animals", "People", "Celebrations and objects", "Food and plants", "Transportation and places", "Symbols"};
/* trazos de 20x20, con el grosor de los de Windows */
static const char *const CAT_ICON[] = {
  "<circle cx='12' cy='8' r='5'/><path d='M8.4 11.6L3 17'/>",
  "<circle cx='10' cy='10' r='7'/><path d='M10 5.5V10.5H13.5'/>",
  "<circle cx='10' cy='10' r='7'/><path d='M6.8 11.5C7.6 14.4 12.4 14.4 13.2 11.5Z M7.5 7.5V8.6 M12.5 7.5V8.6'/>",
  "<circle cx='10' cy='9' r='3.6'/><path d='M4 17V9C4 1 16 1 16 9V17H13V14.6C11.5 15.6 8.5 15.6 7 14.6V17Z M6.6 8.2C9 8 10.5 7 11 5.6C11.6 7 12.4 7.8 13.4 8'/>",
  "<path d='M10 2.5C5.5 2.5 5 7 6 9.2C7 11.4 8.6 12.8 10 12.8C11.4 12.8 13 11.4 14 9.2C15 7 14.5 2.5 10 2.5Z M10 12.8C8.5 14.6 11.6 15.6 10 18'/>",
  "<path d='M3.2 5.2C7.5 2.4 12.5 2.4 16.8 5.2L9 17.5Z M4.6 7.4C8 5.4 12 5.4 15.4 7.4'/><circle cx='8.6' cy='9.4' r='1'/><circle cx='11.2' cy='11' r='1'/>",
  "<path d='M3.6 14H2.4V9.6L4.4 8.8L6 5H12.4L14.8 8.8L17.6 9.8V14H16.2 M7.4 14H12.4 M4.4 8.8H14.8 M9.2 5V8.8'/><circle cx='5.5' cy='14' r='1.8'/><circle cx='14.3' cy='14' r='1.8'/>",
  "<path d='M10 16.5L3.6 10C0.8 6.4 6 1.6 10 6C14 1.6 19.2 6.4 16.4 10Z'/>",
};
static const uint32_t TONE[] = {0xffffc83d, 0xfff7dece, 0xfff3d2a2, 0xffd5ab88, 0xffaf7e57, 0xff7c533e};
static uint32_t mix(uint32_t a, uint32_t b, int t) { /* t de 255 de a sobre b */
  uint32_t r = 0xff000000;
  for (int k = 0; k < 24; k += 8) r |= (((a >> k & 255) * t + (b >> k & 255) * (255 - t)) / 255) << k;
  return r;
}
#define E_HEAD 0xff101010
#define E_BODY 0xff323232
#define TONE_X(f, i) ((f)->w - 48 - (6 - (i)) * 20) /* a la derecha del titulo, en People */
void emoji_paint(Surf *f, Ctx *c, const char *q) {
  char b[160];
  fill(c, 0, 0, f->w, HEAD, E_HEAD);
  fill(c, 0, HEAD, f->w, f->h - HEAD, E_BODY);
  bool people = E.page == P_FIRST + 1;
  if (E.page != P_SEARCH) snprintf(b, sizeof b, people ? "Emoji - Keep typing" : "Emoji - Keep typing to find an emoji");
  else if (!*q) snprintf(b, sizeof b, "Keep typing to find an emoji");
  else if (E.nvis) snprintf(b, sizeof b, "%s - %d emoji%s found", q, E.nvis, E.nvis == 1 ? " is" : "s are");
  else snprintf(b, sizeof b, "%s - No emojis found", q);
  text_draw(c, F_NORMAL, 14, 0, HEAD, f->w - 14 - (people ? 170 : 46), E.page == P_SEARCH && *q ? C_FG : 0xffa0a0a0, b);
  if (E.hotx) fill(c, f->w - 40, 0, 40, 32, C_RED);
  static const char x_icon[] = "<path d='M5 5L15 15M15 5L5 15'/>";
  icon_stroke(c, x_icon, f->w - 28, 8, 16, C_WHITE);
  if (people) for (int i = 0; i < 6; i++) {
    int x = TONE_X(f, i);
    if (i == E.tone || i == E.hottone) fill_round(c, x, HEAD / 2 - 9, 18, 18, 9, i == E.tone ? C_WHITE : C_DIM);
    fill_round(c, x + 2, HEAD / 2 - 7, 14, 14, 7, TONE[i]);
  }
  int nr = (E.nvis + COLS - 1) / COLS;
  for (int r = 0; r < ROWS; r++) for (int k = 0; k < COLS; k++) {
    int i = (E.top + r) * COLS + k, x = SIDE + k * CELL, y = HEAD + 2 + r * CELL;
    if (i >= E.nvis) break;
    if (i == E.sel) fill(c, x, y, CELL, CELL, mix(C_ACCENT, E_BODY, 140));
    else if (i == E.hot) fill(c, x, y, CELL, CELL, 0xff484848);
    char t[48];
    emoji_draw(c, 24, x, y, CELL, CELL, C_FG, text_of(E.vis[i], t));
  }
  if (nr > ROWS) {
    int th = MAX(20, GRID_H * ROWS / nr);
    fill(c, f->w - 5, HEAD + 2 + (GRID_H - th) * E.top / (nr - ROWS), 2, th, 0xff8a8a8a);
  }
  for (int i = 0; i < NCAT + 2; i++) {
    int x = SIDE + i * CELL;
    if (i == E.hotcat) fill(c, x, CATS_Y, CELL, CELL, 0xff484848);
    icon_stroke(c, CAT_ICON[i], x + 10, CATS_Y + 9, 20, i == E.page ? C_ACCENT_HI : C_WHITE);
    if (i == E.page) fill(c, x + 12, CATS_Y + CELL - 5, 16, 2, C_ACCENT_HI);
  }
  frame(c, 0, 0, f->w, f->h, C_BORDER);
  if (E.tip_on && (E.hot >= 0 || E.hotcat >= 0)) { /* globo con el nombre, encima de lo senalado */
    const char *n = E.hotcat >= 0 ? CAT_NAME[E.hotcat] : NULL;
    if (!n && E.page != P_RECENT) n = E.all[E.vis[E.hot]].name;
    if (!n) for (int i = 0; i < E.n && !n; i++) if (!strcmp(E.all[i].text, E.recent[E.hot])) n = E.all[i].name;
    if (!n) return;
    int w = MIN(text_width(c, F_NORMAL, n) + 18, f->w - 4), cx = SIDE + (E.hotcat >= 0 ? E.hotcat : E.hot % COLS) * CELL + CELL / 2;
    int y = E.hotcat >= 0 ? CATS_Y - 30 : HEAD + 2 + (E.hot / COLS - E.top) * CELL - 30, x = CLAMP(cx - w / 2, 2, f->w - w - 2);
    fill(c, x, y, w, 28, 0xff5a5a5a);
    fill(c, x + 1, y + 1, w - 2, 26, C_MENU);
    text_draw(c, F_NORMAL, x + 9, y, 28, w - 16, C_FG, n);
  }
}

/* ---------- teclado y raton ---------- */
static void move(Surf *f, int to) {
  E.sel = CLAMP(to, 0, MAX(0, E.nvis - 1));
  E.top = CLAMP(E.top, E.sel / COLS - ROWS + 1, E.sel / COLS);
  surf_dirty(f);
}
void emoji_key(Surf *f, uint32_t sym, const char *utf8, char *q, size_t cap) { /* Esc ya lo atiende el lanzador */
  size_t n = strlen(q);
  tip_stop();
  switch (sym) {
  case XKB_KEY_Return: case XKB_KEY_KP_Enter: pick(f, E.sel); return;
  case XKB_KEY_Left: case XKB_KEY_KP_Left: move(f, E.sel - 1); return;
  case XKB_KEY_Right: case XKB_KEY_KP_Right: move(f, E.sel + 1); return;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: if (E.sel >= COLS) move(f, E.sel - COLS); return;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: if (E.sel / COLS < (E.nvis - 1) / COLS) move(f, E.sel + COLS); return;
  case XKB_KEY_Page_Up: move(f, E.sel - COLS * ROWS); return;
  case XKB_KEY_Page_Down: move(f, E.sel + COLS * ROWS); return;
  case XKB_KEY_Home: move(f, 0); return;
  case XKB_KEY_End: move(f, E.nvis); return;
  case XKB_KEY_Tab: case XKB_KEY_ISO_Left_Tab:
    q[0] = 0;
    show((E.page - 1 + (sym == XKB_KEY_Tab && !kb_shift() ? 1 : NCAT)) % (NCAT + 1) + 1, q);
    surf_dirty(f);
    return;
  }
  if (sym == XKB_KEY_BackSpace) {
    if (!n) return;
    while (n > 0 && (q[n - 1] & 0xc0) == 0x80) n--;
    if (n > 0) q[n - 1] = 0;
  } else if (!kb_ctrl() && utf8 && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < cap - 1) {
    if (E.again) q[0] = 0;
    strcat(q, utf8);
  } else return;
  E.again = false;
  show(*q ? P_SEARCH : P_RECENT, q);
  surf_dirty(f);
}
static int tip_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  E.tip = NULL;
  E.tip_on = true;
  surf_dirty(u);
  return 0;
}
static int cell_at(int x, int y) {
  if (x < SIDE || x >= SIDE + COLS * CELL || y < HEAD + 2 || y >= HEAD + 2 + GRID_H) return -1;
  int i = (E.top + (y - HEAD - 2) / CELL) * COLS + (x - SIDE) / CELL;
  return i < E.nvis ? i : -1;
}
/* arrastrar por la cabecera, como en Windows. Las coordenadas son relativas al panel: tras moverlo hay que esperar a que
 * el compositor lo aplique, o el mismo desplazamiento se contaria dos veces */
static void drag_ready(void *d, struct wl_callback *cb, uint32_t t) { wl_callback_destroy(cb); E.moved = false; }
static const struct wl_callback_listener DRAG_EV = {drag_ready};
static void drag_to(Surf *f, int x, int y) {
  if (E.moved || (x == E.gx && y == E.gy)) return;
  int W = f->out ? f->out->wall.w : 0, H = f->out ? f->out->wall.h : 0;
  E.mx = MAX(0, E.mx - (x - E.gx));
  E.my = MAX(0, E.my + (S.bar_top ? y - E.gy : E.gy - y));
  if (W) E.mx = MIN(E.mx, MAX(0, W - f->w));
  if (H) E.my = MIN(E.my, MAX(0, H - BAR_H - f->h));
  zwlr_layer_surface_v1_set_margin(f->ls, S.bar_top ? E.my : 0, E.mx, S.bar_top ? 0 : E.my, 0);
  wl_surface_commit(f->s);
  E.moved = true;
  wl_callback_add_listener(wl_display_sync(G.dpy), &DRAG_EV, NULL);
}
void emoji_release(void) { E.drag = false; }
void emoji_motion(Surf *f, int x, int y) {
  if (E.drag) { drag_to(f, x, y); return; }
  int hot = cell_at(x, y), cat = y >= CATS_Y && y < CATS_Y + CELL && x >= SIDE && x < SIDE + COLS * CELL ? (x - SIDE) / CELL : -1, tone = -1;
  bool hx = x >= f->w - 40 && y >= 0 && y < 32;
  if (E.page == P_FIRST + 1 && y >= 0 && y < HEAD && x >= TONE_X(f, 0) && x < TONE_X(f, 6)) tone = (x - TONE_X(f, 0)) / 20;
  if (hot == E.hot && cat == E.hotcat && tone == E.hottone && hx == E.hotx) return;
  E.hot = hot; E.hotcat = cat; E.hottone = tone; E.hotx = hx;
  tip_stop();
  if (hot >= 0 || cat >= 0) E.tip = timer_after(500, tip_fire, f);
  surf_dirty(f);
}
void emoji_leave(Surf *f) {
  E.drag = false;
  E.hot = E.hotcat = E.hottone = -1;
  E.hotx = false;
  tip_stop();
  surf_dirty(f);
}
void emoji_press(Surf *f, int x, int y, char *q) {
  emoji_motion(f, x, y);
  tip_stop();
  if (E.hotx) { launcher_close(); return; }
  if (E.hottone >= 0) { E.tone = E.hottone; recent_save(); surf_dirty(f); }
  else if (E.hotcat >= 0) { q[0] = 0; show(E.hotcat, q); surf_dirty(f); }
  else if (E.hot >= 0) pick(f, E.hot);
  else if (y < HEAD) { E.drag = true; E.gx = x; E.gy = y; }
}
void emoji_scroll(Surf *f, int x, int y, int rows) {
  int t = CLAMP(E.top + rows, 0, MAX(0, (E.nvis + COLS - 1) / COLS - ROWS));
  if (t == E.top) return;
  E.top = t;
  tip_stop();
  E.hot = cell_at(x, y);
  surf_dirty(f);
}

/* launcher/shutdown.c: cuadro "Apagar" de Alt+F4 */
#include "launcher/launcher.h"

/* El "Apagar Windows" de Alt+F4 en Windows 10, en oscuro: franja azul arriba, lista desplegable y botones clasicos */
enum { SD_W = 440, SD_H = 304, SD_TB = 32, SD_BAN = 72, SD_CX = 68, SD_CY = 146, SD_CW = 340, SD_CH = 26, SD_IH = 20, SD_BY = 264, SD_BW = 80, SD_BH = 26 };
enum { D_NONE, D_COMBO, D_OK, D_CANCEL, D_X, D_ROW0 = 10 };
static struct { int row[P_N], n, sel, focus, hover; bool list; } D; /* row: las opciones, sin hibernar si no se puede */

static int hit(int x, int y) {
  if (x >= SD_CX && x < SD_CX + SD_CW) {
    if (y >= SD_CY && y < SD_CY + SD_CH) return D_COMBO;
    if (D.list && y >= SD_CY + SD_CH && y < SD_CY + SD_CH + D.n * SD_IH) return D_ROW0 + (y - SD_CY - SD_CH) / SD_IH;
  }
  if (D.list) return D_NONE;
  if (x >= SD_W - 46 && y < SD_TB) return D_X;
  if (y >= SD_BY && y < SD_BY + SD_BH) {
    if (x >= SD_W - 16 - 2 * SD_BW - 8 && x < SD_W - 16 - SD_BW - 8) return D_OK;
    if (x >= SD_W - 16 - SD_BW && x < SD_W - 16) return D_CANCEL;
  }
  return D_NONE;
}
static void box(Ctx *c, int x, int y, int w, int h, uint32_t line, uint32_t bg) {
  fill(c, x, y, w, h, line);
  fill(c, x + 1, y + 1, w - 2, h - 2, bg);
}
static void paint(Surf *f, Ctx *c) {
  static const char *const DETAIL[P_N] = {
      [P_LOCK] = "Locks your session.",                                  [P_SLEEP] = "Keeps your session in memory and uses less power.",
      [P_HIBERNATE] = "Saves your session to disk and turns off the PC.", [P_SIGN_OUT] = "Closes your apps and signs you out.",
      [P_RESTART] = "Closes all apps and restarts the PC.",              [P_SHUT_DOWN] = "Closes all apps and turns off the PC."};
  int id = D.row[D.sel];
  box(c, 0, 0, SD_W, SD_H, C_BORDER, C_BG);
  fill(c, 1, 1, SD_W - 2, SD_TB - 1, 0xff202020); /* la barra de titulo de las demas ventanas */
  text_draw(c, F_NORMAL, 10, 1, SD_TB - 1, SD_W - 70, C_FG, "Shut Down labwsex");
  if (D.hover == D_X) fill(c, SD_W - 46, 1, 45, SD_TB - 1, C_RED);
  text_draw(c, F_NORMAL, SD_W - 29, 1, SD_TB - 1, 20, D.hover == D_X ? C_WHITE : C_FG, "✕");
  for (int x = 1; x < SD_W - 1; x++) { /* franja azul con degradado, como la de Windows */
    int t = x * 255 / SD_W;
    uint32_t r = 0x1a * t / 255, g = 0x2b + (0x6e - 0x2b) * t / 255, b = 0x6e + (0xd6 - 0x6e) * t / 255;
    fill(c, x, SD_TB, 1, SD_BAN, 0xff000000 | r << 16 | g << 8 | b);
  }
  app_icon(c, S.start_icon[0] ? S.start_icon : "start-here", 24, SD_TB + (SD_BAN - 32) / 2, 32);
  text_draw(c, F_BOLD, 66, SD_TB, SD_BAN, SD_W - 90, C_WHITE, "labwsex");
  draw_icon(c, "computer", 20, SD_CY - 26, 32);
  text_draw(c, F_NORMAL, SD_CX, SD_CY - 30, 26, SD_CW, C_FG, "What do you want the computer to do?");
  box(c, SD_CX, SD_CY, SD_CW, SD_CH, D.focus == D_COMBO || D.hover == D_COMBO || D.list ? C_ACCENT : 0xff8a8a8a, C_BG);
  text_draw(c, F_NORMAL, SD_CX + 6, SD_CY, SD_CH, SD_CW - 30, C_FG, POWER[id].label);
  for (int k = 0; k < 4; k++) { /* la flechita */
    fill(c, SD_CX + SD_CW - 18 + k, SD_CY + 11 + k, 1, 1, 0xffcccccc);
    fill(c, SD_CX + SD_CW - 11 - k, SD_CY + 11 + k, 1, 1, 0xffcccccc);
  }
  text_draw(c, F_NORMAL, SD_CX, SD_CY + SD_CH + 8, 24, SD_CW, C_FG, DETAIL[id]);
  for (int b = D_OK; b <= D_CANCEL; b++) {
    int x = SD_W - 16 - (b == D_OK ? 2 * SD_BW + 8 : SD_BW);
    const char *label = b == D_OK ? "OK" : "Cancel";
    bool hov = D.hover == b, foc = D.focus == b;
    box(c, x, SD_BY, SD_BW, SD_BH, hov || foc ? C_ACCENT : C_BTN_LINE, hov ? C_HOVER : C_BTN);
    if (foc) box(c, x + 1, SD_BY + 1, SD_BW - 2, SD_BH - 2, C_ACCENT, hov ? C_HOVER : C_BTN); /* el boton con el foco: borde azul doble */
    text_draw(c, F_NORMAL, x + (SD_BW - text_width(c, F_NORMAL, label)) / 2, SD_BY, SD_BH, SD_BW - 4, C_FG, label);
  }
  if (!D.list) return;
  box(c, SD_CX, SD_CY + SD_CH, SD_CW, D.n * SD_IH + 2, 0xff8a8a8a, C_BG);
  for (int i = 0; i < D.n; i++) { /* la lista abierta: la opcion elegida del color de acento */
    int y = SD_CY + SD_CH + 1 + i * SD_IH;
    bool on = D.hover >= D_ROW0 ? D.hover == D_ROW0 + i : i == D.sel;
    if (on) fill(c, SD_CX + 1, y, SD_CW - 2, SD_IH, C_ACCENT);
    text_draw(c, F_NORMAL, SD_CX + 6, y, SD_IH, SD_CW - 12, on ? C_WHITE : C_FG, POWER[D.row[i]].label);
  }
}
static void choose(void) {
  int id = D.row[D.sel];
  launcher_close();
  power_do(POWER[id].act);
}
static void move(int d) { D.sel = CLAMP(D.sel + d, 0, D.n - 1); surf_dirty(&L.surf); }
static void motion(Surf *f, int x, int y) {
  int h = hit(x, y);
  if (h != D.hover) { D.hover = h; surf_dirty(f); }
}
static void leave(Surf *f) { D.hover = D_NONE; surf_dirty(f); }
static void press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  if (button != BTN_LEFT) return;
  int h = hit(x, y);
  if (h == D_OK) { choose(); return; }
  if (h == D_CANCEL || h == D_X) { launcher_close(); return; }
  if (h >= D_ROW0) D.sel = h - D_ROW0;
  D.list = h == D_COMBO && !D.list;
  D.focus = D.list ? D_COMBO : D_OK;
  D.hover = D_NONE;
  surf_dirty(f);
}
static void scroll(Surf *f, int x, int y, int dir) { move(dir); }
static void key(uint32_t sym, const char *utf8) {
  switch (sym) {
  case XKB_KEY_Escape: if (!D.list) { launcher_close(); return; } D.list = false; break;
  case XKB_KEY_Tab: D.list = false; D.focus = D.focus % D_CANCEL + 1; break;
  case XKB_KEY_ISO_Left_Tab: D.list = false; D.focus = (D.focus + 1) % D_CANCEL + 1; break;
  case XKB_KEY_Up: case XKB_KEY_KP_Up: move(-1); return;
  case XKB_KEY_Down: case XKB_KEY_KP_Down: move(1); return;
  case XKB_KEY_space: case XKB_KEY_Return: case XKB_KEY_KP_Enter:
    if (D.list) { D.list = false; D.focus = D_OK; }
    else if (D.focus == D_COMBO) D.list = true;
    else if (D.focus == D_CANCEL) { launcher_close(); return; }
    else { choose(); return; }
    break;
  default: return;
  }
  surf_dirty(&L.surf);
}
void shutdown_open(int *w, int *h) {
  D.n = 0;
  for (int i = 0; i < P_N; i++) if (i != P_HIBERNATE || can_hibernate()) D.row[D.n++] = i;
  D.sel = D.n - 1; /* "Shut down" marcado */
  D.focus = D_OK;
  D.hover = D_NONE;
  D.list = false;
  L.key = key;
  L.surf.paint = paint; L.surf.motion = motion; L.surf.leave = leave; L.surf.press = press; L.surf.scroll = scroll;
  *w = SD_W; *h = SD_H;
}

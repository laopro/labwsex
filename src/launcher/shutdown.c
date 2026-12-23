/* launcher/shutdown.c: cuadro "Apagar" de Alt+F4 */
#include "launcher/launcher.h"

bool power_list;
int power_focus, power_hover;
/* El "Apagar Windows" de Alt+F4 en Windows 10, en oscuro: franja azul arriba, lista desplegable y botones clasicos */
enum { SD_W = 440, SD_H = 304, SD_TB = 32, SD_BAN = 72, SD_CX = 68, SD_CY = 146, SD_CW = 340, SD_CH = 26, SD_IH = 20, SD_BY = 264, SD_BW = 80, SD_BH = 26 };
int power_hit(int x, int y) {
  if (power_list && x >= SD_CX && x < SD_CX + SD_CW && y >= SD_CY + SD_CH && y < SD_CY + SD_CH + L.nidx * SD_IH) return 10 + (y - SD_CY - SD_CH) / SD_IH;
  if (x >= SD_CX && x < SD_CX + SD_CW && y >= SD_CY && y < SD_CY + SD_CH) return 1;
  if (power_list) return 0;
  if (x >= SD_W - 46 && y < SD_TB) return 3;
  if (y >= SD_BY && y < SD_BY + SD_BH) {
    if (x >= SD_W - 16 - 2 * SD_BW - 8 && x < SD_W - 16 - SD_BW - 8) return 2;
    if (x >= SD_W - 16 - SD_BW && x < SD_W - 16) return 3;
  }
  return 0;
}
static void sd_box(Ctx *c, int x, int y, int w, int h, uint32_t line, uint32_t bg) {
  fill(c, x, y, w, h, line);
  fill(c, x + 1, y + 1, w - 2, h - 2, bg);
}
void shutdown_paint(Ctx *c) {
  const char *const detail[] = {"Locks your session.", "Keeps your session in memory and uses less power.",
    "Saves your session to disk and turns off the PC.", "Closes your apps and signs you out.",
    "Closes all apps and restarts the PC.", "Closes all apps and turns off the PC."};
  const uint32_t INK = C_FG, FACE = C_BG, BLUE = S.accent; /* oscuro, con la barra de titulo de las demas ventanas */
  int id = L.idx[L.sel];
  sd_box(c, 0, 0, SD_W, SD_H, C_BORDER, FACE);
  fill(c, 1, 1, SD_W - 2, SD_TB - 1, 0xff202020);
  text_draw(c, F_NORMAL, 10, 1, SD_TB - 1, SD_W - 70, INK, "Shut Down labwsex");
  bool xh = power_hover == 3 && L.py < SD_TB;
  if (xh) fill(c, SD_W - 46, 1, 45, SD_TB - 1, 0xffe81123);
  text_draw(c, F_NORMAL, SD_W - 29, 1, SD_TB - 1, 20, xh ? C_WHITE : INK, "✕");
  for (int x = 1; x < SD_W - 1; x++) { /* franja azul con degradado, como la de Windows */
    int t = x * 255 / SD_W;
    uint32_t r = 0x00 + (0x1a - 0x00) * t / 255, g = 0x2b + (0x6e - 0x2b) * t / 255, b = 0x6e + (0xd6 - 0x6e) * t / 255;
    fill(c, x, SD_TB, 1, SD_BAN, 0xff000000 | r << 16 | g << 8 | b);
  }
  app_icon(c, S.start_icon[0] ? S.start_icon : "start-here", 24, SD_TB + (SD_BAN - 32) / 2, 32);
  text_draw(c, F_BOLD, 66, SD_TB, SD_BAN, SD_W - 90, C_WHITE, "labwsex");
  draw_icon(c, "computer", 20, SD_CY - 26, 32);
  text_draw(c, F_NORMAL, SD_CX, SD_CY - 30, 26, SD_CW, INK, "What do you want the computer to do?");
  bool ch = power_focus == 1 || power_hover == 1 || power_list;
  sd_box(c, SD_CX, SD_CY, SD_CW, SD_CH, ch ? BLUE : 0xff8a8a8a, C_BG);
  text_draw(c, F_NORMAL, SD_CX + 6, SD_CY, SD_CH, SD_CW - 30, INK, power_items[id][0]);
  for (int k = 0; k < 4; k++)
    fill(c, SD_CX + SD_CW - 18 + k, SD_CY + 11 + k, 1, 1, 0xffcccccc), fill(c, SD_CX + SD_CW - 11 - k, SD_CY + 11 + k, 1, 1, 0xffcccccc);
  fill(c, SD_CX + SD_CW - 14, SD_CY + 14, 2, 1, 0xffcccccc);
  text_draw(c, F_NORMAL, SD_CX, SD_CY + SD_CH + 8, 24, SD_CW, INK, detail[id]);
  for (int i = 0; i < 2; i++) {
    int x = SD_W - 16 - (2 - i) * SD_BW - (1 - i) * 8;
    const char *label = i ? "Cancel" : "OK";
    bool hov = power_hover == i + 2, foc = power_focus == i + 2;
    sd_box(c, x, SD_BY, SD_BW, SD_BH, hov || foc ? BLUE : C_BTN_LINE, hov ? C_HOVER : C_BTN);
    if (foc) sd_box(c, x + 1, SD_BY + 1, SD_BW - 2, SD_BH - 2, BLUE, hov ? C_HOVER : C_BTN); /* el boton con el foco: borde azul doble */
    text_draw(c, F_NORMAL, x + (SD_BW - text_width(c, F_NORMAL, label)) / 2, SD_BY, SD_BH, SD_BW - 4, INK, label);
  }
  if (power_list) { /* la lista abierta: la opcion elegida del color de acento */
    int y0 = SD_CY + SD_CH;
    sd_box(c, SD_CX, y0, SD_CW, L.nidx * SD_IH + 2, 0xff8a8a8a, C_BG);
    for (int i = 0; i < L.nidx; i++) {
      int y = y0 + 1 + i * SD_IH;
      bool on = power_hover >= 10 ? power_hover == i + 10 : i == L.sel;
      if (on) fill(c, SD_CX + 1, y, SD_CW - 2, SD_IH, BLUE);
      text_draw(c, F_NORMAL, SD_CX + 6, y, SD_IH, SD_CW - 12, on ? C_WHITE : INK, power_items[L.idx[i]][0]);
    }
  }
}

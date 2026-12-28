/* notify/osd.c: indicador en pantalla de volumen y brillo */
#include "notify/notify.h"

void osd_paint(Surf *f, Ctx *c) {
  for (Note *n = notes; n; n = n->next) {
    if (!n->osd) continue;
    fill(c, 0, 0, f->w, f->h, C_BAR);
    int cx = f->w / 2;
    if (n->value < 0) { /* microfono: solo el icono */
      pixman_image_t *ic = note_icon(n, 20 * c->s);
      if (ic) icon_draw(c, ic, cx - 10, (f->h - 20) / 2, 20);
      break;
    }
    bool off = n->summary && strstr(n->summary, "Muted");
    /* medidas de Windows 10: barra gruesa que se llena desde abajo, con el tope blanco */
    int v = CLAMP(n->value, 0, 100), bw = 11, x = cx - bw / 2, top = 20, len = 79, y = top + (len - bw) * (100 - v) / 100;
    fill(c, x, top, bw, len, 0xff6a6a6a);
    fill(c, x, y, bw, top + len - y, C_ACCENT);
    fill(c, x, y, bw, bw, C_FG);
    if (off) for (int k = 0; k < 11; k++) { fill(c, cx - 6 + k, 111 + k, 2, 1, C_FG); fill(c, cx + 4 - k, 111 + k, 2, 1, C_FG); } /* silenciado: una X */
    else {
      char num[8];
      snprintf(num, sizeof num, "%d", v);
      int tw = text_width(c, F_NORMAL, num);
      text_draw(c, F_NORMAL, cx - tw / 2, 104, 24, tw + 2, C_FG, num);
    }
    break;
  }
}

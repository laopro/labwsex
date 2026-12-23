/* pane/project.c: panel Proyectar (Win+P) */
#include "pane/pane.h"

static char proj_mode[12]; /* el modo actual: pc, dup, ext, second, none; vacio mientras se pregunta */
static const char *PROJ[][3] = {{"pc", "PC screen only", "@0"}, {"dup", "Duplicate", "@1"},
                                {"ext", "Extend", "@2"}, {"second", "Second screen only", "@3"}};
void proj_glyph(Ctx *c, int x, int y, int mode, uint32_t col) {
  for (int i = 0; i < 2; i++) {
    int sx = x + i * 23;
    bool active = mode == 1 || mode == 2 || (mode == 0 ? !i : i);
    fill(c, sx, y, 21, 16, col);
    fill(c, sx + 2, y + 2, 17, 12, active ? C_ACCENT : C_BG);
    fill(c, sx + 9, y + 16, 3, 3, col);
    fill(c, sx + 5, y + 19, 11, 1, col);
    if (active) text_draw(c, F_NORMAL, sx + 7, y, 16, 0, C_WHITE, mode == 1 || !i ? "1" : "2");
  }
}
void proj_rows(void) {
  row_add(R_TITLE, 0, "PROJECT", NULL);
  bool single = !strcmp(proj_mode, "none");
  for (int i = 0; i < 4; i++) {
    Row *r = row_add(R_ITEM, 1 + i, PROJ[i][1], NULL);
    r->on = single ? i == 0 : !strcmp(proj_mode, PROJ[i][0]);
    r->off = single || !proj_mode[0];
  }
  if (single) row_add(R_TEXT, 0, "Only one screen is connected", NULL);
  row_add(R_LINK, 10, "Display settings", NULL);
}
static void proj_got(const char *out, int status, void *data) {
  snprintf(proj_mode, sizeof proj_mode, "%.*s", (int)strcspn(out ? out : "", "\n"), out ? out : "");
  pane_rebuild();
}
void proj_query(void) {
  char *p = path_join(G.cfg, "project");
  const char *v[] = {p, "get", NULL};
  proj_mode[0] = 0;
  capture(v, proj_got, NULL);
  free(p);
}
void proj_act(Row *r, int part) {
  if (r->id == 10) { pane_close(); open_settings("Display"); return; }
  if (r->off || r->id < 1 || r->id > 4 || !strcmp(proj_mode, "none")) return;
  char *p = path_join(G.cfg, "project");
  const char *v[] = {p, PROJ[r->id - 1][0], NULL};
  spawn(v, -1);
  free(p);
  pane_close();
}

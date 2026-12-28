/* pane/project.c: panel Proyectar (Win+P) */
#include "pane/pane.h"

static char proj_mode[12]; /* el modo actual: pc, dup, ext, second, none; vacio mientras se pregunta */
static const char *PROJ[][2] = {{"pc", "PC screen only"}, {"dup", "Duplicate"},
                                {"ext", "Extend"}, {"second", "Second screen only"}};
/* dos pantallas de linea fina: llena la que se usa; al duplicar, una encima de la otra */
static void screen(Ctx *c, int x, int y, bool on, uint32_t col, uint32_t bg) {
  fill(c, x - 1, y - 1, 24, 17, bg); /* tapa la de atras */
  frame(c, x, y, 22, 15, col);
  if (on) fill(c, x + 2, y + 2, 18, 11, col);
  fill(c, x + 10, y + 15, 2, 3, col);
  fill(c, x + 6, y + 18, 10, 1, col);
}
void proj_glyph(Ctx *c, int x, int y, int mode, uint32_t col, uint32_t bg) {
  if (mode == 1) { screen(c, x + 17, y - 4, true, col, bg); fill(c, x + 17, y + 11, 22, 4, bg); screen(c, x + 8, y + 3, true, col, bg); return; }
  screen(c, x, y, mode != 3, col, bg);
  screen(c, x + 25, y, mode != 0, col, bg);
}
void proj_rows(void) {
  row_add(R_TITLE, 0, "PROJECT", NULL);
  bool single = !strcmp(proj_mode, "none");
  if (single) row_add(R_TEXT, 0, "Connect another screen to use these options", NULL);
  for (int i = 0; i < 4; i++) {
    Row *r = row_add(R_ITEM, 1 + i, PROJ[i][1], NULL);
    r->on = single ? i == 0 : !strcmp(proj_mode, PROJ[i][0]);
    r->off = single || !proj_mode[0];
  }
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
  if (r->off || r->id < 1 || r->id > 4) return;
  char *p = path_join(G.cfg, "project");
  const char *v[] = {p, PROJ[r->id - 1][0], NULL};
  spawn(v, -1);
  free(p);
  pane_close();
}

/* desk/grid.c: cuadricula: que celda ocupa cada icono */
#include "desk/desk.h"

static Output *pick_output(void) {
  Output *o;
  wl_list_for_each(o, &G.outputs, link) if (o->wall.configured && o->wall.w) return o;
  return NULL;
}
Item *item_at(int c, int r, Item *skip) {
  for (int i = 0; i < D.n; i++) if (D.it[i] != skip && D.it[i]->col == c && D.it[i]->row == r) return D.it[i];
  return NULL;
}
void grid_layout(void) {
  Output *o = S.desk_icons ? pick_output() : NULL;
  if (!o || o != D.out) {
    for (int i = 0; i < D.n; i++) item_hide(D.it[i]);
    band_end();
    wall_input(D.out, false);
    wall_input(o, true);
  }
  D.out = o;
  if (!o) return;
  D.cols = MAX(1, (o->wall.w - GX) / CW);
  D.rows = MAX(1, (o->wall.h - BAR_H - GY) / CH);
  bool changed = false, *used = calloc(D.cols * D.rows, 1); /* celdas ocupadas, por columnas */
  if (!used) return;
  for (int i = 0; i < D.n; i++) { /* su lugar guardado si cabe; los prestados vuelven a intentarlo */
    Item *t = D.it[i];
    int c, r;
    bool saved = db_get(t->file ? t->file : "::trash", &c, &r);
    if (t->col < 0 || t->tmp) { if (saved) { t->col = c; t->row = r; changed |= !t->tmp; t->tmp = false; } else t->col = -1; }
    if (t->col >= D.cols || t->row >= D.rows || t->row < 0) { t->col = -1; t->tmp = saved; }
    bool *cell = t->col >= 0 ? &used[t->col * D.rows + t->row] : NULL;
    if (cell && *cell) t->col = -1; /* dos en la misma celda */
    else if (cell) *cell = true;
  }
  int k = 0, cells = D.cols * D.rows;
  for (int i = 0; i < D.n; i++) { /* lo nuevo (y lo que no cabe): primer hueco libre, por columnas como Windows */
    Item *t = D.it[i];
    if (t->col >= 0) continue;
    while (k < cells && used[k]) k++;
    if (k == cells) break;
    used[k] = true;
    t->col = k / D.rows; t->row = k % D.rows; changed |= !t->tmp;
  }
  free(used);
  for (int i = 0; i < D.n; i++) if (D.it[i]->col >= 0) item_show(D.it[i]); else item_hide(D.it[i]);
  if (changed) db_save();
}
/* soltar lo arrastrado (el icono y los demas seleccionados): cada uno a la celda libre mas cercana;
 * sobre una carpeta se meten, sobre la Papelera se borran */
void nearest_free(Item *t, int c, int r) {
  if (!item_at(c, r, t)) { t->col = c; t->row = r; return; }
  int best = -1;
  for (int cc = 0; cc < D.cols; cc++)
    for (int rr = 0; rr < D.rows; rr++) {
      int dist = (cc - c) * (cc - c) * 4 + (rr - r) * (rr - r) * 3;
      if (!item_at(cc, rr, t) && (best < 0 || dist < best)) { best = dist; t->col = cc; t->row = rr; }
    }
}
void cell_of(Item *t, int *c, int *r) {
  *c = CLAMP((t->x - GX + CW / 2) / CW, 0, D.cols - 1);
  *r = CLAMP((t->y - GY + CH / 2) / CH, 0, D.rows - 1);
}

/* bar/order.c: orden de los iconos de la derecha y arrastrarlos para cambiarlo */
#include "bar/bar.h"

int status_order[NSTAT] = {K_SYS, K_TEMP, K_FREQ, K_BAT, K_NET, K_BT, K_VOL, K_LAYOUT}; /* como Windows 10; los medidores a la izquierda */
static bool status_order_read;
static const char *const STATUS_NAME[] = {[K_NET] = "net", [K_BT] = "bt", [K_VOL] = "vol", [K_LAYOUT] = "layout", [K_BAT] = "bat", [K_SYS] = "meters", [K_TEMP] = "temp", [K_FREQ] = "ghz", [K_NKIND] = NULL};
bool is_meter(int k) { return k == K_SYS || k == K_TEMP || k == K_FREQ; }
bool is_stat(int k) { return k == K_NET || k == K_BT || k == K_VOL || k == K_LAYOUT || k == K_BAT || is_meter(k); }
bool status_drag_gap(int kind) { return status_drag.kind == kind && status_drag.moved; }
void status_order_load(void) {
  if (status_order_read) return;
  status_order_read = true;
  char *p = path_join(G.cfg, "status-order"), *t = read_file(p, NULL);
  free(p);
  int o[NSTAT], n = 0;
  for (char *l = t, *e; l && *l && n < NSTAT; l = e) {
    e = l + strcspn(l, "\n");
    if (*e) *e++ = 0;
    for (int k = 0; k < K_NKIND; k++)
      if (STATUS_NAME[k] && !strcmp(l, STATUS_NAME[k])) { bool dup = false; for (int j = 0; j < n; j++) dup |= o[j] == k; if (!dup) o[n++] = k; }
  }
  free(t);
  if (n < 5) return; /* un archivo raro: el orden de fabrica */
  int m = 0, full[NSTAT]; /* los que falten (archivo de antes de los medidores) van a la izquierda, en su orden de fabrica */
  for (int i = 0; i < NSTAT; i++) { bool in = false; for (int j = 0; j < n; j++) in |= o[j] == status_order[i]; if (!in) full[m++] = status_order[i]; }
  memcpy(full + m, o, n * sizeof *o);
  if (m + n == NSTAT) memcpy(status_order, full, sizeof full);
}
void status_order_save(void) {
  char *p = path_join(G.cfg, "status-order");
  FILE *f = fopen(p, "we");
  if (f) { for (int i = 0; i < NSTAT; i++) fprintf(f, "%s\n", STATUS_NAME[status_order[i]]); fclose(f); }
  free(p);
}
void status_order_move(int kind, int to) { /* kind pasa al lugar de "to" */
  int a = -1, z = -1;
  for (int i = 0; i < NSTAT; i++) { if (status_order[i] == kind) a = i; if (status_order[i] == to) z = i; }
  if (a < 0 || z < 0 || a == z) return;
  int t = status_order[a];
  if (a < z) memmove(&status_order[a], &status_order[a + 1], (z - a) * sizeof *status_order);
  else memmove(&status_order[z + 1], &status_order[z], (a - z) * sizeof *status_order);
  status_order[z] = t;
  bar_dirty_all();
}

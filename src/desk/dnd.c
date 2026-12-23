/* desk/dnd.c: arrastrar iconos a otras apps y soltar archivos en el escritorio */
#include "desk/desk.h"

/* ---------- arrastrar a otras apps (y soltar archivos de otras apps en el escritorio) ----------
 * Al empezar a arrastrar se hace un arrastre de Wayland de verdad: un icono sigue al raton y se puede soltar en
 * cualquier ventana (Thunar, el navegador, un chat...). Al pasar sobre un boton de la barra esa ventana sale al frente.
 * Si se suelta en el mismo escritorio se acomoda como antes (o va a la carpeta / la Papelera). */
static struct {
  struct wl_data_source *src;
  Surf icon;
  char *uris, *text;
  Item *t;
  int n;            /* cuantos se arrastran */
  int c, r; bool *used; /* soltado desde otra app: casilla y las que ya se repartieron */
  bool own;         /* se solto en el mismo Escritorio */
  bool over;        /* el arrastre (propio o de otra app) esta sobre el escritorio */
  Surf *surf; int x, y;
} drag_out;
static bool item_alive(Item *t) { for (int i = 0; i < D.n; i++) if (D.it[i] == t) return true; return false; }
static void drag_ghost_paint(Surf *f, Ctx *c) {
  int sz = ICON + 8;
  fill_round(c, 0, 0, sz, sz, 4, 0x55000000 | (S.accent & 0xffffff));
  Item *t = item_alive(drag_out.t) ? drag_out.t : NULL;
  pixman_image_t *img = t ? item_img(t, ICON * c->s) : NULL;
  if (!img) img = icon_get(t && t->dir ? "folder" : "text-x-generic", ICON * c->s, NULL);
  if (img) icon_draw(c, img, 4, 4, ICON);
  if (drag_out.n > 1) { /* cuantos van, como Windows */
    char b[8];
    snprintf(b, sizeof b, "%d", MIN(drag_out.n, 99));
    int w = MAX(16, text_width(c, F_NORMAL, b) + 8);
    fill_round(c, sz - w, sz - 16, w, 16, 8, 0xff000000 | (S.accent & 0xffffff));
    text_draw(c, F_NORMAL, sz - w + (w - text_width(c, F_NORMAL, b)) / 2, sz - 16, 16, 0, C_WHITE, b);
  }
}
static void drag_end(void) {
  if (drag_out.src) wl_data_source_destroy(drag_out.src);
  drag_out.src = NULL;
  if (drag_out.icon.s) surf_destroy(&drag_out.icon);
  free(drag_out.uris); free(drag_out.text);
  drag_out.uris = drag_out.text = NULL;
  drag_out.t = NULL;
  for (int i = 0; i < D.n; i++) if (D.it[i]->mv) { D.it[i]->mv = false; if (D.it[i]->surf.s) item_show(D.it[i]); }
  D.drag = NULL; D.moving = false; D.last = NULL;
}
static void ds_target(void *d, struct wl_data_source *s, const char *mime) {}
static void ds_send(void *d, struct wl_data_source *s, const char *mime, int fd) {
  const char *p = !strcmp(mime, "text/uri-list") ? drag_out.uris : drag_out.text;
  for (size_t n = p ? strlen(p) : 0; n;) {
    ssize_t w = write(fd, p, n);
    if (w <= 0) break;
    p += w; n -= w;
  }
  close(fd);
}
static void ds_cancelled(void *d, struct wl_data_source *s) { if (s == drag_out.src) { undo_drag_end(false); drag_end(); } else wl_data_source_destroy(s); }
static void ds_performed(void *d, struct wl_data_source *s) {}
static void ds_finished(void *d, struct wl_data_source *s) {
  if (s == drag_out.src) { undo_drag_end(!drag_out.own); drag_end(); } else wl_data_source_destroy(s);
}
static void ds_action(void *d, struct wl_data_source *s, uint32_t a) {}
static const struct wl_data_source_listener DS_EV = {ds_target, ds_send, ds_cancelled, ds_performed, ds_finished, ds_action};
bool drag_start(Item *t) {
  if (!G.ddev || !G.ddm || drag_out.src) return false;
  char **v = calloc(D.n + 1, sizeof *v);
  int k = 0;
  drag_out.n = 0;
  for (int i = 0; i < D.n; i++) if (D.it[i]->mv) { drag_out.n++; if (D.it[i]->file) v[k++] = item_path(D.it[i]); }
  drag_out.uris = file_uris(v, k);
  undo_drag_begin(v, k);
  drag_out.own = false;
  size_t tl = 1;
  for (int i = 0; i < k; i++) tl += strlen(v[i]) + 1;
  drag_out.text = calloc(1, tl);
  for (int i = 0; i < k; i++) { if (i) strcat(drag_out.text, "\n"); strcat(drag_out.text, v[i]); free(v[i]); }
  free(v);
  drag_out.src = wl_data_device_manager_create_data_source(G.ddm);
  wl_data_source_add_listener(drag_out.src, &DS_EV, NULL);
  wl_data_source_offer(drag_out.src, "text/uri-list");
  if (k) { wl_data_source_offer(drag_out.src, "text/plain;charset=utf-8"); wl_data_source_offer(drag_out.src, "text/plain"); }
  wl_data_source_set_actions(drag_out.src, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY | WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
  drag_out.t = t;
  surf_init(&drag_out.icon);
  drag_out.icon.out = D.out;
  drag_out.icon.paint = drag_ghost_paint;
  surf_plain(&drag_out.icon, ICON + 8, ICON + 8);
  wl_data_device_start_drag(G.ddev, drag_out.src, t->surf.s, drag_out.icon.s, D.serial);
  if (t->hover) { t->hover = false; surf_dirty(&t->surf); }
  return true;
}
bool desk_dnd_enter(Surf *f, int x, int y, struct wl_data_offer *o, uint32_t serial, bool uris) {
  drag_out.over = D.out && is_item(f);
  if (!drag_out.over) return false;
  drag_out.surf = f; drag_out.x = x; drag_out.y = y;
  uint32_t both = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY | WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
  if (drag_out.src || uris) { /* se mueve; si la otra app solo deja copiar (un navegador), se copia */
    wl_data_offer_accept(o, serial, "text/uri-list");
    wl_data_offer_set_actions(o, both, WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
  } else wl_data_offer_accept(o, serial, NULL);
  return true;
}
void desk_dnd_motion(int x, int y) { if (drag_out.over) { drag_out.x = x; drag_out.y = y; } }
void desk_dnd_leave(void) { drag_out.over = false; }
/* casilla para un archivo que llega: donde se solto o la siguiente libre hacia abajo, como Windows */
void desk_drop_place(const char *dir, const char *name) {
  if (!drag_out.used || strcmp(dir, D.dir)) return;
  Item *t = item_find(name);
  int n = D.cols * D.rows, k = drag_out.c * D.rows + drag_out.r;
  for (int i = 0; i < n; i++, k = (k + 1) % n) {
    if (drag_out.used[k] || item_at(k / D.rows, k % D.rows, t)) continue;
    drag_out.used[k] = true;
    if (t) { t->col = k / D.rows; t->row = k % D.rows; t->tmp = false; if (t->surf.s) item_show(t); db_save(); return; }
    db_put(name, k / D.rows, k % D.rows);
    return;
  }
}
bool desk_dnd_drop(struct wl_data_offer *o, bool move) {
  if (!drag_out.over || !D.out) return false;
  drag_out.over = false;
  drag_out.own = drag_out.src;
  if (drag_out.src) { /* soltado en el mismo escritorio: acomodar, o a la carpeta / Papelera de abajo */
    Item *t = item_alive(drag_out.t) ? drag_out.t : NULL;
    if (t) {
      int gx = drag_out.x, gy = drag_out.y - item_top_offset();
      if (drag_out.surf != &D.out->wall) { Item *u = (Item *)drag_out.surf; if (item_alive(u)) { gx = u->x + drag_out.x; gy = u->y + drag_out.y; } }
      for (int i = 0; i < D.n; i++) if (D.it[i]->mv) item_place(D.it[i], D.it[i]->sx + gx - D.gx0, D.it[i]->sy + gy - D.gy0);
      items_drop(t);
    }
  } else { /* archivos de otra app: al Escritorio, o a la carpeta sobre la que se soltaron */
    Item *u = drag_out.surf != &D.out->wall ? (Item *)drag_out.surf : NULL;
    int gx = drag_out.x + (u ? u->x : 0), gy = drag_out.y + (u ? u->y : -item_top_offset());
    drag_out.c = CLAMP((gx - GX) / CW, 0, D.cols - 1); drag_out.r = CLAMP((gy - GY) / CH, 0, D.rows - 1);
    free(drag_out.used);
    drag_out.used = calloc((size_t)D.cols * D.rows, sizeof *drag_out.used);
    char *to = u && u->dir && u->file ? item_path(u) : strdup(D.dir);
    int p[2];
    if (pipe2(p, O_CLOEXEC | O_NONBLOCK)) { free(to); return false; }
    wl_data_offer_receive(o, "text/uri-list", p[1]);
    wl_display_flush(G.dpy);
    close(p[1]);
    files_receive(p[0], to, o, move);
    free(to);
    return true;
  }
  wl_data_offer_finish(o);
  return false;
}

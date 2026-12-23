/* core/toplevels.c: lista de ventanas para capturarlas (ext-foreign-toplevel-list): se pide al usarla y se suelta */
#include "shell.h"

static void closed(void *d, struct ext_foreign_toplevel_handle_v1 *h) {}
static void done(void *d, struct ext_foreign_toplevel_handle_v1 *h) {}
static void title(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *v) { Toplevel *t = d; free(t->title); t->title = strdup(v); }
static void app_id(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *v) { Toplevel *t = d; free(t->app_id); t->app_id = strdup(v); }
static void ident(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *v) { Toplevel *t = d; snprintf(t->id, sizeof t->id, "%s", v); }
static const struct ext_foreign_toplevel_handle_v1_listener TOP_EV = {closed, done, title, app_id, ident};
static void added(void *d, struct ext_foreign_toplevel_list_v1 *l, struct ext_foreign_toplevel_handle_v1 *h) {
  Toplevels *w = d;
  Toplevel *t = calloc(1, sizeof *t);
  t->h = h;
  w->v = realloc(w->v, (w->n + 1) * sizeof *w->v);
  w->v[w->n++] = t;
  ext_foreign_toplevel_handle_v1_add_listener(h, &TOP_EV, t);
}
static void finished(void *d, struct ext_foreign_toplevel_list_v1 *l) {}
static const struct ext_foreign_toplevel_list_v1_listener LIST_EV = {added, finished};
static void listed(void *d, struct wl_callback *cb, uint32_t t) {
  Toplevels *w = d;
  wl_callback_destroy(cb);
  w->sync = NULL;
  w->ready();
}
static const struct wl_callback_listener SYNC_EV = {listed};
void toplevels_get(Toplevels *w, void (*ready)(void)) {
  w->ready = ready;
  w->list = wl_registry_bind(G.reg, G.extl_name, &ext_foreign_toplevel_list_v1_interface, 1);
  ext_foreign_toplevel_list_v1_add_listener(w->list, &LIST_EV, w);
  w->sync = wl_display_sync(G.dpy);
  wl_callback_add_listener(w->sync, &SYNC_EV, w);
}
void toplevels_free(Toplevels *w) {
  for (int i = 0; i < w->n; i++) {
    ext_foreign_toplevel_handle_v1_destroy(w->v[i]->h);
    free(w->v[i]->title); free(w->v[i]->app_id); free(w->v[i]);
  }
  free(w->v);
  if (w->sync) wl_callback_destroy(w->sync);
  if (w->list) ext_foreign_toplevel_list_v1_destroy(w->list);
  *w = (Toplevels){0};
}

/* bar/windows.c: lista de ventanas abiertas (foreign-toplevel): eventos, activar, minimizar, menu del boton, mostrar escritorio, Win+Arriba, Alt+Tab */
#include "bar/bar.h"

struct wl_list wins;
bool on_battery; /* lo pone bar_refresh_battery */
/* Mostrar escritorio (Win+D) recuerda que oculto (Win.hidden). Alt+Tab desde el escritorio: al elegir una ventana vuelven
 * tambien las demas detras, como Windows. marks_dead: alguien activo una ventana a mano (las marcas ya no valen) */
bool desk_restore; uint64_t desk_restore_ms, marks_dead_ms, none_ms, from_desk_ms; Win *from_desk;
Win *last_min, *last_lost; /* la ultima ventana que se minimizo estando activa: Win+Flecha arriba la trae de vuelta */
static uint64_t min_ms;

/* ---------- acciones sobre ventanas ---------- */
void win_activate(Win *w) {
  if (w->min) zwlr_foreign_toplevel_handle_v1_unset_minimized(w->h);
  zwlr_foreign_toplevel_handle_v1_activate(w->h, G.seat);
}
void launch_desktop(const char *app_id) {
  char *exec = desktop_lookup(app_id, "Exec");
  if (!exec) return;
  char *o = exec, *d = exec; /* quitar %f %u ... */
  for (; *o; o++) {
    if (*o == '%' && o[1]) { if (o[1] == '%') *d++ = '%'; o++; continue; }
    *d++ = *o;
  }
  *d = 0;
  spawn_sh(exec);
  free(exec);
}
enum { A_NEW = 1, A_RESTORE, A_MIN, A_MAX, A_FULL, A_TOP, A_CLOSE, A_PIN };
/* labwc solo cambia "siempre encima" en la ventana activa y con su atajo (Win+Ctrl+T): activarla y pulsarlo */
static Win *ontop_pending;
static int ontop_tries;
static int ontop_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  Win *w, *hit = NULL;
  wl_list_for_each(w, &wins, link) if (w == ontop_pending) hit = w;
  if (!hit) { ontop_pending = NULL; return 0; }
  if (!hit->active) { /* esperar a que labwc la active (hasta ~1.5 s) */
    if (++ontop_tries < 15) timer_after(100, ontop_fire, NULL); else ontop_pending = NULL;
    return 0;
  }
  if (labwc_do(DO_ONTOP)) hit->ontop = !hit->ontop;
  ontop_pending = NULL;
  return 0;
}
static void task_action(int id, void *data) {
  Win *w = data, *x;
  bool alive = false;
  wl_list_for_each(x, &wins, link) alive |= x == w;
  if (!alive) return;
  switch (id) {
  case A_NEW: launch_desktop(w->app_id); break;
  case A_RESTORE:
    if (w->full) zwlr_foreign_toplevel_handle_v1_unset_fullscreen(w->h);
    else if (!w->min && w->max) zwlr_foreign_toplevel_handle_v1_unset_maximized(w->h);
    win_activate(w);
    break;
  case A_MIN: zwlr_foreign_toplevel_handle_v1_set_minimized(w->h); break;
  case A_MAX: win_activate(w); zwlr_foreign_toplevel_handle_v1_set_maximized(w->h); break;
  case A_FULL:
    win_activate(w);
    if (w->full) zwlr_foreign_toplevel_handle_v1_unset_fullscreen(w->h);
    else zwlr_foreign_toplevel_handle_v1_set_fullscreen(w->h, NULL);
    break;
  case A_TOP:
    win_activate(w);
    if (!ontop_pending) { ontop_tries = 0; timer_after(150, ontop_fire, NULL); }
    ontop_pending = w;
    break;
  case A_CLOSE: zwlr_foreign_toplevel_handle_v1_close(w->h); break;
  case A_PIN: if (w->desk) taskbar_pin(w->desk, !taskbar_pinned(w->desk)); break;
  }
}
void task_menu(Surf *bar, Win *w, int x, int width) {
  MItem *it = calloc(12, sizeof *it);
  int n = 0;
  char *name = desktop_lookup(w->app_id, "Name");
  it[n++] = (MItem){strdup(name ? name : w->title && *w->title ? w->title : "Window"), 0, false, false, false, false, true};
  free(name);
  char *path = desktop_lookup(w->app_id, "path");
  if (path) { it[n++] = (MItem){strdup("New window"), A_NEW, true}; free(path); }
  if (w->desk) it[n++] = (MItem){strdup(taskbar_pinned(w->desk) ? "Unpin from taskbar" : "Pin to taskbar"), A_PIN, true};
  it[n++] = (MItem){strdup(""), 0, false, true};
  /* solo lo que tiene sentido para el estado actual, sin opciones apagadas */
  if (w->min || w->max) it[n++] = (MItem){strdup("Restore"), A_RESTORE, true};
  if (!w->min) it[n++] = (MItem){strdup("Minimize"), A_MIN, true};
  if (!w->max || w->min) it[n++] = (MItem){strdup("Maximize"), A_MAX, true};
  it[n++] = (MItem){strdup(w->full ? "Exit full screen" : "Full screen"), A_FULL, true};
  it[n++] = (MItem){strdup("Always on top"), A_TOP, true, false, true, w->ontop};
  it[n++] = (MItem){strdup(""), 0, false, true};
  it[n++] = (MItem){strdup("Close window"), A_CLOSE, true};
  menu_show(bar, x, width, it, n, task_action, w, NULL);
}
static void marks_clear(void) { Win *w; wl_list_for_each(w, &wins, link) w->hidden = 0; marks_dead_ms = 0; desk_restore = false; }
/* devolver las que oculto Win+D, la mas vieja primero (cada una sale al frente al restaurarse), y front al final arriba */
void restore_hidden(Win *front) {
  for (;;) {
    Win *w, *p = NULL;
    wl_list_for_each(w, &wins, link) if (w->hidden && w != front && (!p || w->act_ms < p->act_ms)) p = w;
    if (!p) break;
    p->hidden = 0;
    if (p->min) zwlr_foreign_toplevel_handle_v1_unset_minimized(p->h);
  }
  marks_clear();
  if (front) win_activate(front);
}
void show_desktop(void) {
  popups_close();
  Win *w, *front = NULL;
  bool any = false;
  if (marks_dead_ms) marks_clear(); /* se abrio otra ventana despues: esto ya es otro "mostrar escritorio" */
  wl_list_for_each(w, &wins, link) any |= !w->min;
  if (any) { /* minimizar todo y recordar que estaba a la vista; la activa al final para no revolver el orden */
    wl_list_for_each(w, &wins, link) w->hidden = w->min ? 0 : w->active ? 2 : 1;
    wl_list_for_each(w, &wins, link) if (w->hidden == 1) zwlr_foreign_toplevel_handle_v1_set_minimized(w->h);
    wl_list_for_each(w, &wins, link) if (w->hidden == 2) zwlr_foreign_toplevel_handle_v1_set_minimized(w->h);
  } else { /* segunda pulsacion: devolverlas */
    wl_list_for_each(w, &wins, link) if (w->hidden == 2) front = w;
    if (!front) { uint64_t t = 0; wl_list_for_each(w, &wins, link) if (w->hidden && w->act_ms >= t) { t = w->act_ms; front = w; } }
    restore_hidden(front);
  }
}

/* ---------- eventos de ventanas ---------- */
static void win_on_title(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, const char *t) {
  Win *w = d;
  if (w->title && !strcmp(w->title, t)) return;
  if (!w->title) w->chg = true;
  free(w->title);
  w->title = strdup(t);
}
static void win_on_app_id(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, const char *id) {
  Win *w = d;
  if (w->app_id && !strcmp(w->app_id, id)) return;
  free(w->app_id); free(w->icon); free(w->desk); free(w->name);
  w->chg = true;
  w->app_id = strdup(id);
  w->icon = desktop_lookup(id, "Icon");
  w->name = desktop_lookup(id, "Name");
  if (!w->icon) w->icon = strdup(id);
  char *path = desktop_lookup(id, "path"), *b = path ? strrchr(path, '/') : NULL;
  w->desk = b ? strdup(b + 1) : NULL;
  free(path);
}
static void win_on_output_enter(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_output *o) { ((Win *)d)->out = o; }
static void win_on_output_leave(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_output *o) {}
static void win_on_state(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_array *a) {
  Win *w = d;
  uint32_t *s;
  w->chg = true;
  bool was_active = w->active, was_min = w->min;
  w->max = w->min = w->active = w->full = false;
  wl_array_for_each(s, a) {
    if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MAXIMIZED) w->max = true;
    if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED) w->min = true;
    if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED) w->active = true;
    if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN) w->full = true;
  }
  if (was_active && !w->active) last_lost = w;
  /* la ultima usada: un enfoque de paso (labwc enfoca otra justo al minimizar o mostrar el escritorio) no cuenta */
  if (w->active && !was_active) {
    uint64_t now = now_ms();
    w->act_prev = w->act_ms; w->act_ms = now;
    Win *o;
    bool other = false, marks = false;
    wl_list_for_each(o, &wins, link) { other |= o != w && o->active; marks |= o->hidden != 0; }
    if (!other && none_ms && now - none_ms > 300) { from_desk = w; from_desk_ms = now; } /* elegida estando en el escritorio */
    none_ms = 0;
    if (desk_restore && now - desk_restore_ms < 30000) { desk_restore = false; restore_hidden(w); }
    else if (marks && !marks_dead_ms) marks_dead_ms = now;
  }
  else if (was_active && !w->active && now_ms() - w->act_ms < 300) w->act_ms = w->act_prev;
  if (was_active && !w->active) { /* se quedo sin ninguna activa: escritorio */
    Win *o;
    bool any = false;
    wl_list_for_each(o, &wins, link) any |= o->active;
    if (!any) none_ms = now_ms();
  }
  if (w->min && !was_min && (was_active || last_lost == w)) { last_min = w; min_ms = now_ms(); }
  else if (last_min && last_min != w && w->active && !was_active && now_ms() - min_ms > 500) last_min = NULL; /* ya tocaste otra ventana (el enfoque automatico justo al minimizar no cuenta) */
  else if (last_min == w && !w->min) last_min = NULL;
  if (w->active && w->app_id) { /* Win+V lo usa para pegar con el atajo correcto */
    static char *last;
    if (!last || strcmp(last, w->app_id)) {
      free(last);
      last = strdup(w->app_id);
      char *p = path_join(G.rt, "labwc-active");
      FILE *f = fopen(p, "we");
      if (f) { fputs(last, f); fclose(f); }
      free(p);
    }
  }
  refocus_set(w);
}
/* Solo cambio el titulo (terminales y navegadores lo cambian a cada rato): redibujar como mucho cada 2 s */
static sd_event_source *title_t;
static uint64_t title_ms;
static int title_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  title_t = NULL;
  title_ms = now_ms();
  bar_dirty_all();
  return 0;
}
static void win_on_done(void *d, struct zwlr_foreign_toplevel_handle_v1 *h) {
  Win *w = d;
  if (!w->chg && !S.task_labels) return; /* solo iconos: el titulo no se ve, no repintar */
  uint64_t now = now_ms();
  if (w->chg || now - title_ms >= 2000) { w->chg = false; title_ms = now; bar_dirty_all(); return; }
  if (!title_t) title_t = timer_after(2000 - (now - title_ms), title_fire, NULL);
}
/* Thunar abierto por D-Bus (Propiedades, "mostrar en carpeta") se queda de fondo con --daemon (~50 MB):
 * se cierra un rato despues de que no quede ninguna ventana suya. Sin auto-arranque: si no esta, no lo levanta */
static sd_event_source *thunar_t;
static bool is_thunar(Win *w) { return w->app_id && !strcasecmp(w->app_id, "thunar"); }
static int thunar_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  thunar_t = NULL;
  Win *w;
  wl_list_for_each(w, &wins, link) if (is_thunar(w)) return 0;
  sd_bus_message *m = NULL;
  if (G.user && sd_bus_message_new_method_call(G.user, &m, "org.xfce.FileManager", "/org/xfce/FileManager", "org.xfce.Thunar", "Terminate") >= 0) {
    sd_bus_message_set_auto_start(m, 0);
    sd_bus_call_async(G.user, NULL, m, NULL, NULL, 0);
    sd_bus_message_unref(m);
  }
  return 0;
}
static void win_on_closed(void *d, struct zwlr_foreign_toplevel_handle_v1 *h) {
  if (last_min == d) last_min = NULL;
  if (last_lost == d) last_lost = NULL;
  if (from_desk == d) from_desk = NULL;
  Win *w = d;
  if (menu_st.open && menu_st.data == w) menu_close();
  if (task_drag.w == w) task_drag.w = NULL;
  if (refocus.w == w) refocus_stop();
  if (ontop_pending == w) ontop_pending = NULL;
  if (dnd_spring.w == w) dnd_spring_stop();
  if (dnd_spring_last == w) dnd_spring_last = NULL;
  wl_list_remove(&w->link);
  nwins--;
  zwlr_foreign_toplevel_handle_v1_destroy(w->h);
  bool th = is_thunar(w);
  free(w->title); free(w->app_id); free(w->icon); free(w->desk); free(w->name); free(w);
  if (th) { if (thunar_t) sd_event_source_disable_unref(thunar_t); thunar_t = timer_after(15000, thunar_fire, NULL); }
  bar_dirty_all();
}
static void win_on_parent(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct zwlr_foreign_toplevel_handle_v1 *p) {}
static const struct zwlr_foreign_toplevel_handle_v1_listener WIN_EV = {win_on_title, win_on_app_id, win_on_output_enter, win_on_output_leave, win_on_state, win_on_done, win_on_closed, win_on_parent};
static void win_on_new(void *d, struct zwlr_foreign_toplevel_manager_v1 *m, struct zwlr_foreign_toplevel_handle_v1 *h) {
  Win *w = calloc(1, sizeof *w);
  w->h = h;
  w->chg = true;
  wl_list_insert(wins.prev, &w->link);
  nwins++;
  zwlr_foreign_toplevel_handle_v1_add_listener(h, &WIN_EV, w);
}
static void win_on_finished(void *d, struct zwlr_foreign_toplevel_manager_v1 *m) {}
const struct zwlr_foreign_toplevel_manager_v1_listener FTM_EV = {win_on_new, win_on_finished};
bool bar_win_active(void) {
  Win *w;
  wl_list_for_each(w, &wins, link) if (w->active) return true;
  return false;
}

/* ---------- atajos ---------- */
void win_up_key(void) { /* Win+Arriba: trae la ventana recien minimizada; si no hay, maximiza o acomoda la activa */
  Win *m = last_min;
  last_min = NULL;
  if (m && m->min) win_activate(m); else labwc_do(DO_MAXIMIZE);
}
void win_close_key(void) { /* Alt+F4, como en Windows: primero lo que la shell tenga abierto; luego la ventana (o el cuadro de apagar) */
  if (!popups_close()) labwc_do(DO_CLOSE);
}
void win_alttab_key(void) { /* Alt+Tab avisa al empezar (labwc no lo repite mientras el selector esta abierto) */
  popups_close();
  Win *w, *a = NULL;
  bool marks = false;
  wl_list_for_each(w, &wins, link) { if (w->active) a = w; marks |= w->hidden != 0; }
  if (!marks) return;
  uint64_t now = now_ms();
  if (!a && !marks_dead_ms) { desk_restore = true; desk_restore_ms = now; } /* al elegir una, vuelven las demas */
  else if (a && a == from_desk && now - from_desk_ms < 500 && marks_dead_ms && now - marks_dead_ms < 500) { marks_dead_ms = 0; restore_hidden(a); } /* toque tan rapido que ya eligio */
}

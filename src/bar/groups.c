/* bar/groups.c: agrupar ventanas de una misma app en un boton, y sus miniaturas al pasar el raton */
#include "bar/bar.h"

static void group_hover_in(bool in);

struct GroupHoverState group_hover; /* miniaturas de un grupo al pasar el raton */
/* ---------- agrupar: las ventanas de una misma app comparten boton ---------- */
static const char *win_group_key(Win *w) { return w->desk ? w->desk : w->app_id; }
bool win_same_app(Win *a, Win *b) { return a == b || (win_group_key(a) && win_group_key(b) && !strcmp(win_group_key(a), win_group_key(b))); }
int group_count(Win *w) {
  int n = 0;
  Win *o;
  wl_list_for_each(o, &wins, link) n += win_same_app(o, w);
  return n;
}
Win *group_active(Win *w) {
  Win *o;
  wl_list_for_each(o, &wins, link) if (o->active && win_same_app(o, w)) return o;
  return w;
}
/* las miniaturas salen al pasar el raton por un grupo y se van al salir de el y de ellas (como Windows 10) */
static bool win_alive(Win *w) { Win *o; wl_list_for_each(o, &wins, link) if (o == w) return true; return false; }
static void group_preview_pick(void *k) { if (win_alive(k)) win_activate(k); }
static void group_preview_close(void *k) { if (win_alive(k)) zwlr_foreign_toplevel_handle_v1_close(((Win *)k)->h); }
void group_hover_open(void) {
  if (!win_alive(group_hover.w) || menu_st.open) return;
  int n = S.task_group ? group_count(group_hover.w) : 1, k = 0; /* sin agrupar: cada boton es una ventana */
  PvItem *it = calloc(n, sizeof *it);
  if (!it) return;
  Win *o;
  wl_list_for_each(o, &wins, link)
    if (k < n && (o == group_hover.w || (S.task_group && win_same_app(o, group_hover.w))))
      it[k++] = (PvItem){o, o->title, o->app_id, o->icon, o->min};
  group_hover.in = false;
  preview_open(group_hover.bar, group_hover.x, group_hover.wd, it, k, group_preview_pick, group_preview_close, group_hover_in);
  free(it);
}
void group_hover_cancel(void) { if (group_hover.t) { sd_event_source_disable_unref(group_hover.t); group_hover.t = NULL; } }
static int group_hover_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  group_hover.t = NULL;
  if (u) group_hover_open();
  else if (preview_is_open() && !group_hover.in) preview_close();
  return 0;
}
void group_hover_over(Surf *bar, Win *lead, int x, int wd) { /* lead: el grupo bajo el raton (NULL: nada) */
  bool open = preview_is_open();
  if (lead && open && lead == group_hover.w) { group_hover_cancel(); return; }
  group_hover_cancel();
  if (lead) {
    if (menu_st.open) return; /* hay un menu abierto */
    group_hover.w = lead; group_hover.bar = bar; group_hover.x = x; group_hover.wd = wd;
    group_hover.t = timer_after(open ? 0 : 400, group_hover_fire, (void *)1);
  } else if (open) group_hover.t = timer_after(300, group_hover_fire, NULL);
}
static void group_hover_in(bool in) {
  if (!preview_is_open()) return;
  group_hover.in = in;
  group_hover_cancel();
  if (!in) group_hover.t = timer_after(300, group_hover_fire, NULL);
}

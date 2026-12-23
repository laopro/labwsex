/* bar/input.c: raton sobre la barra: clic, arrastrar botones, rueda, y arrastrar archivos encima */
#include "bar/bar.h"

static Win *win_at(int idx);

struct TaskDragState task_drag;
struct StatusDragState status_drag = {K_NONE}; /* last: con el que se acaba de cambiar (evita que tiemble) */
static struct { int idx, hx, x0, y0; uint32_t button; bool moved; } tray_drag = {-1}; /* icono de la bandeja apretado (se usa al soltar) */
struct PinDragState pin_drag = {-1};
int nwins;
struct RefocusState refocus;
struct DndSpringState dnd_spring;
Win *dnd_spring_last; /* la ultima que se abrio: volver a otra (incluida la de origen) si funciona */
static uint64_t dnd_spring_last_ms;
void refocus_stop(void) {
  if (refocus.t) { sd_event_source_disable_unref(refocus.t); refocus.t = NULL; }
  refocus.w = NULL;
}
void refocus_set(Win *w) {
  if (!refocus.w) return;
  if (w == refocus.w) { if (w->active) refocus.seen = true; else if (refocus.seen) refocus_stop(); }
  else if (w->active) refocus_stop();
}
static Hit *hit_at(BarData *b, int x) {
  for (int i = 0; i < b->n; i++) if (x >= b->hit[i].x && x < b->hit[i].x + b->hit[i].w) return &b->hit[i];
  return NULL;
}

/* Arrastrar un archivo sobre el boton de una ventana la abre (como en Windows) para poder soltarlo ahi. */
void dnd_spring_stop(void) {
  if (dnd_spring.t) { sd_event_source_disable_unref(dnd_spring.t); dnd_spring.t = NULL; }
  dnd_spring.w = NULL;
}
static int refocus_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  refocus.t = NULL;
  Win *w;
  bool ok = false;
  wl_list_for_each(w, &wins, link) if (w == refocus.w) ok = true;
  if (!ok || --refocus.left <= 0) { refocus.w = NULL; return 0; }
  win_activate(refocus.w);
  refocus.t = timer_after(350, refocus_fire, NULL);
  return 0;
}
static int dnd_spring_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  dnd_spring.t = NULL;
  Win *w;
  wl_list_for_each(w, &wins, link) if (w == dnd_spring.w) {
    win_activate(w);
    dnd_spring_last = w; dnd_spring_last_ms = now_ms();
    refocus_stop();
    refocus.w = w; refocus.left = 60; refocus.seen = false;
    refocus.t = timer_after(350, refocus_fire, NULL);
    break;
  }
  dnd_spring.w = NULL;
  return 0;
}
void bar_dnd_motion(Surf *f, int x, int y) {
  Output *o;
  bool is_bar = false;
  wl_list_for_each(o, &G.outputs, link) if (&o->bar == f) is_bar = true;
  if (!is_bar) { dnd_spring_stop(); return; }
  BarData *b = f->data;
  Hit *h = b ? hit_at(b, x) : NULL;
  Win *w = h && h->kind == K_TASK ? win_at(h->idx) : NULL;
  if (dnd_spring_last && now_ms() - dnd_spring_last_ms > 8000) dnd_spring_last = NULL; /* otro arrastre */
  if (w == dnd_spring.w) return;
  dnd_spring_stop();
  if (w && w != dnd_spring_last) { dnd_spring.w = w; dnd_spring.t = timer_after(450, dnd_spring_fire, NULL); }
}
void bar_dnd_end(void) { dnd_spring_stop(); }

static int pin_under(Hit *t) { /* que anclado hay bajo el raton (su boton o una de sus ventanas) */
  if (!t) return -1;
  if (t->kind == K_PIN) return t->idx;
  Win *w = t->kind == K_TASK ? win_at(t->idx) : NULL;
  return w ? pin_of(w->desk) : -1;
}
void bar_motion(Surf *f, int x, int y) {
  BarData *b = f->data;
  if (status_drag.kind != K_NONE) {
    if (!status_drag.moved && abs(x - status_drag.x0) < 8 && y >= -4 && y <= BAR_H + 4) return;
    if (!status_drag.moved) { status_drag.moved = true; drag_icon(f, bar_stat_img(status_drag.kind, 18 * f->scale)); bar_dirty_all(); }
    if (y < 0 || y > BAR_H) return; /* fuera de la barra: al soltar va a la cajita */
    Hit *t = hit_at(b, x);
    int tk = t && is_stat(t->kind) ? t->kind : K_NONE;
    if (tk != K_NONE && tk != status_drag.kind && tk != status_drag.last) { status_order_move(status_drag.kind, tk); status_drag.last = tk; }
    else if (tk != status_drag.last) status_drag.last = K_NONE;
    return;
  }
  if (tray_drag.idx >= 0 && tray_drag.button == BTN_LEFT) {
    if (!tray_drag.moved && abs(x - tray_drag.x0) < 8 && abs(y - tray_drag.y0) < 8) return;
    if (!tray_drag.moved) { tray_drag.moved = true; drag_icon(f, tray_img(tray_drag.idx, true, 18 * f->scale)); tray_drag_slot(tray_drag.idx); }
    return;
  }
  if (pin_drag.p >= 0) {
    if (!pin_drag.moved && abs(x - pin_drag.x0) < 8) return;
    pin_drag.moved = true; pin_drag.cx = x; anim_on(); bar_dirty_all();
    pin_drag.p = pin_move(pin_drag.p, pin_under(hit_at(b, x)));
    return;
  }
  if (task_drag.w) {
    if (!task_drag.moved && abs(x - task_drag.x0) < 8) return;
    task_drag.moved = true; group_hover_cancel(); preview_close();
    task_drag.cx = x; anim_on(); bar_dirty_all();
    Hit *t = hit_at(b, x);
    int mp = pin_of(task_drag.w->desk);
    if (mp >= 0) { int to = pin_under(t); if (to >= 0 && to != mp) pin_move(mp, to); return; } /* se mueve todo el grupo */
    Win *o = t && t->kind == K_TASK ? win_at(t->idx) : NULL;
    if (o && o != task_drag.w) { /* ocupar el lugar del boton que esta debajo */
      bool right = false;
      Win *w;
      wl_list_for_each(w, &wins, link) { if (w == task_drag.w) { right = true; break; } if (w == o) break; }
      wl_list_remove(&task_drag.w->link);
      if (right) wl_list_insert(&o->link, &task_drag.w->link); /* venia de la izquierda: va detras */
      else wl_list_insert(o->link.prev, &task_drag.w->link);
      bar_dirty_all();
    }
    return;
  }
  Hit *h = hit_at(b, x);
  int k = h ? h->kind : K_NONE, i = h ? h->idx : 0;
  group_hover_over(f, k == K_TASK ? win_at(i) : NULL, h ? h->x : 0, h ? h->w : 0); /* miniaturas, como Windows 10 */
  if (k != b->hk || i != b->hi) { b->hk = k; b->hi = i; surf_dirty(f); tooltip_hover(f, is_meter(k) ? i : k == K_BAT ? TIP_BAT : -1, h ? h->x + h->w / 2 : 0); }
}
void bar_leave(Surf *f) {
  BarData *b = f->data;
  group_hover_over(f, NULL, 0, 0);
  if (b->hk) { b->hk = K_NONE; surf_dirty(f); }
  tooltip_hide();
}
static Win *win_at(int idx) {
  Win *w;
  int i = 0;
  wl_list_for_each(w, &wins, link) if (i++ == idx) return w;
  return NULL;
}
void bar_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  BarData *b = f->data;
  Hit *h = hit_at(b, x);
  tooltip_hide();
  if (menu_st.open) { menu_close(); return; } /* como Windows: un clic en la barra cierra el menu abierto */
  if (tray_box_open() && (!h || h->kind != K_TRAYBOX)) { tray_box_close(); return; } /* y la cajita */
  if (!h) { if (button == BTN_RIGHT) bar_context_menu(f, x); return; }
  bool left = button == BTN_LEFT;
  switch (h->kind) {
  case K_START: if (left) launcher_toggle(L_APPS, true); else if (button == BTN_RIGHT) start_context_menu(f, h->x, h->w); break;
  case K_TASK: {
    Win *w = win_at(h->idx);
    if (!w) break;
    if (left) { task_drag.w = w; task_drag.x0 = task_drag.cx = x; task_drag.hx = h->x; task_drag.hw = h->w; task_drag.moved = false; }
    else if (button == BTN_MIDDLE) zwlr_foreign_toplevel_handle_v1_close(w->h);
    else if (button == BTN_RIGHT) task_menu(f, S.task_group ? group_active(w) : w, h->x, h->w);
    break;
  }
  case K_PIN:
    if (h->idx >= npins) break;
    if (button == BTN_RIGHT) pin_menu(f, h->idx, h->x, h->w);
    else if (left) { pin_drag.p = h->idx; pin_drag.x0 = pin_drag.cx = x; pin_drag.hx = h->x; pin_drag.moved = false; } /* abre al soltar si no se arrastro */
    else pin_launch(h->idx);
    break;
  /* se usa al soltar: arrastrar arriba lo manda a la cajita */
  case K_TRAY:
    tray_drag.idx = h->idx;
    tray_drag.hx = h->x;
    tray_drag.button = button;
    tray_drag.x0 = x;
    tray_drag.y0 = G.py;
    tray_drag.moved = false;
    break;
  case K_TRAYBOX: if (left) tray_box(f, h->x, h->w); break;
  case K_DRIVES: mount_menu(f, h->x, h->w); break;
  case K_NET: case K_BT: case K_VOL: case K_LAYOUT: case K_BAT: case K_SYS: case K_TEMP: case K_FREQ: /* al soltar: abre su panel, o se acomodo arrastrando */
    if (left) {
      status_drag.kind = h->kind;
      status_drag.x0 = x;
      status_drag.hx = h->x;
      status_drag.hw = h->w;
      status_drag.moved = false;
      status_drag.last = K_NONE;
    }
    else if (button == BTN_RIGHT) status_menu(f, is_meter(h->kind) ? K_METER : h->kind, h->idx, h->x, h->w);
    break;
  case K_POWER: if (left) launcher_toggle(L_POWER, false); break;
  case K_NOTIF: if (left) pane_toggle(PANE_NOTIF, f); else if (button == BTN_RIGHT) status_menu(f, K_NOTIF, 0, h->x, h->w); break;
  case K_CLOCK: if (left) pane_toggle(PANE_CAL, f); else if (button == BTN_RIGHT) status_menu(f, K_CLOCK, 0, h->x, h->w); break;
  case K_DESK: if (left) show_desktop(); break;
  }
}
void bar_release(Surf *f, int x, int y, uint32_t button) {
  if (button == BTN_LEFT && tray_box_drop()) return;
  if (status_drag.kind != K_NONE) {
    int k = status_drag.kind;
    status_drag.kind = K_NONE;
    if (button != BTN_LEFT) return;
    if (status_drag.moved) { drag_icon(NULL, NULL); bar_dirty_all(); }
    /* soltado arriba: a la cajita ^ */
    if (status_drag.moved && k != K_LAYOUT && !is_meter(k) && (S.bar_top ? y > BAR_H : y < 0)) { bar_stat_set(k, false); return; }
    if (status_drag.moved) { status_order_save(); return; }
    if (k == K_LAYOUT) layout_menu(f, status_drag.hx, status_drag.hw);
    else if (is_meter(k)) spawn_sh(TERM_SH "btop");
    else pane_toggle(bar_button_pane(k), f);
    return;
  } /* icono de la cajita soltado en la barra: se queda en la barra */
  if (tray_drag.idx >= 0) {
    int i = tray_drag.idx;
    bool moved = tray_drag.moved;
    tray_drag.idx = -1;
    if (moved) { drag_icon(NULL, NULL); tray_drag_slot(-1); }
    bool up = S.bar_top ? y > BAR_H : y < 0; /* soltado fuera de la barra, hacia la cajita */
    if (up && button == BTN_LEFT) tray_hide(i);
    else if (!up && !moved) { Hit *h = hit_at(f->data, x); if (h && h->kind == K_TRAY && h->idx == i) tray_press(f, tray_drag.hx, i, tray_drag.button); }
    return;
  }
  if (pin_drag.p >= 0) {
    int p = pin_drag.p;
    bool moved = pin_drag.moved;
    if (moved) anim_on();
    pin_drag.p = -1;
    if (button != BTN_LEFT) return;
    if (moved) pins_save();
    else if (p < npins) pin_launch(p);
    return;
  }
  Win *w = task_drag.w;
  bool moved = task_drag.moved;
  task_drag.w = NULL;
  if (moved) { anim_on(); bar_dirty_all(); }
  if (!w || button != BTN_LEFT) return;
  if (moved) { if (pin_of(w->desk) >= 0) pins_save(); bar_dirty_all(); return; }
  if (S.task_group && group_count(w) > 1) { /* como Windows: el clic muestra las miniaturas del grupo */
    group_hover_cancel();
    if (!preview_is_open() || group_hover.w != w) {
      group_hover.w = w;
      group_hover.bar = f;
      group_hover.x = task_drag.hx;
      group_hover.wd = task_drag.hw;
      group_hover_open();
    }
    return;
  }
  group_hover_cancel(); preview_close(); /* la imagen ya no vale */
  if (w->active && !w->min) zwlr_foreign_toplevel_handle_v1_set_minimized(w->h);
  else win_activate(w);
}
void bar_scroll(Surf *f, int x, int y, int dir) {
  Hit *h = hit_at(f->data, x);
  if (!h) return;
  if (h->kind == K_VOL) volume_step(-dir);
  else if (h->kind == K_BAT) brightness_step(-dir);
  else if (h->kind == K_TRAY) tray_scroll(h->idx, dir);
}
void bar_closed(Surf *f) { surf_destroy(f); }
